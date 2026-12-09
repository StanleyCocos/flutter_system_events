#include "wmi_brightness.h"

#include <wbemidl.h>
#include <wrl.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <vector>

namespace flutter_system_events {
namespace {

using Microsoft::WRL::ComPtr;
using OwnedBstr = std::unique_ptr<OLECHAR, decltype(&SysFreeString)>;

constexpr auto kNotificationCheckInterval = std::chrono::milliseconds(500);
constexpr LONG kBrightnessReadTimeoutMs = 500;

OwnedBstr MakeBstr(const wchar_t* value) {
  return OwnedBstr(SysAllocString(value), SysFreeString);
}

ComPtr<IWbemServices> ConnectToWmi() {
  ComPtr<IWbemLocator> locator;
  if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator)))) {
    return nullptr;
  }

  ComPtr<IWbemServices> services;
  auto resource = MakeBstr(L"ROOT\\WMI");
  if (!resource ||
      FAILED(locator->ConnectServer(resource.get(), nullptr, nullptr, nullptr,
                                    WBEM_FLAG_CONNECT_USE_MAX_WAIT, nullptr,
                                    nullptr, &services)) ||
      FAILED(CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT,
                               RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                               RPC_C_IMP_LEVEL_IMPERSONATE, nullptr,
                               EOAC_NONE))) {
    return nullptr;
  }
  return services;
}

ComPtr<IEnumWbemClassObject> Subscribe(IWbemServices* services) {
  auto language = MakeBstr(L"WQL");
  auto query = MakeBstr(
      L"SELECT * FROM WmiMonitorBrightnessEvent WHERE Active = TRUE");
  ComPtr<IEnumWbemClassObject> notifications;
  if (!language || !query ||
      FAILED(services->ExecNotificationQuery(
          language.get(), query.get(),
          WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr,
          &notifications))) {
    return nullptr;
  }
  return notifications;
}

std::optional<int> ReadPercent(IWbemServices* services) {
  auto language = MakeBstr(L"WQL");
  auto query = MakeBstr(
      L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active = TRUE");
  ComPtr<IEnumWbemClassObject> matches;
  if (!language || !query ||
      FAILED(services->ExecQuery(
          language.get(), query.get(),
          WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr,
          &matches))) {
    return std::nullopt;
  }

  // The Dart API has no monitor identifier. Only report an unambiguous value.
  IWbemClassObject* results[2]{};
  ULONG count = 0;
  const auto next = matches->Next(kBrightnessReadTimeoutMs, 2, results, &count);
  ComPtr<IWbemClassObject> display;
  ComPtr<IWbemClassObject> second_display;
  display.Attach(results[0]);
  second_display.Attach(results[1]);
  if (next != WBEM_S_FALSE || count != 1 || !display) {
    return std::nullopt;
  }

  VARIANT brightness{};
  const auto get = display->Get(L"CurrentBrightness", 0, &brightness, nullptr,
                                nullptr);
  std::optional<int> percent;
  if (SUCCEEDED(get) && brightness.vt == VT_UI1 && brightness.bVal <= 100) {
    percent = brightness.bVal;
  }
  VariantClear(&brightness);
  return percent;
}

bool HasBrightnessNotification(ComPtr<IEnumWbemClassObject>& notifications) {
  bool changed = false;
  // Coalesce events from rapid steps by querying the latest value once.
  for (int i = 0; i < 32; ++i) {
    ComPtr<IWbemClassObject> event;
    ULONG count = 0;
    const auto status = notifications->Next(0, 1, &event, &count);
    if (FAILED(status) || status == WBEM_S_FALSE) {
      notifications.Reset();
    }
    if (!notifications || count == 0) {
      break;
    }
    changed = true;
  }
  return changed;
}

void PostBrightness(WmiBrightnessWorker::Request request,
                    std::optional<int> percent) {
  PostMessageW(request.window, WmiBrightnessWorker::Message(), request.token,
               percent.value_or(-1));
}

}  // namespace

struct WmiBrightnessWorker::State {
  void Run();

  std::mutex mutex;
  std::condition_variable wake;
  bool stopping = false;
  std::optional<Request> monitor;
  std::vector<Request> reads;
};

WmiBrightnessWorker::WmiBrightnessWorker()
    : state_(std::make_shared<State>()),
      thread_([state = state_] { state->Run(); }) {}

WmiBrightnessWorker::~WmiBrightnessWorker() {
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->stopping = true;
    state_->monitor.reset();
    state_->reads.clear();
    // Request cancellation without waiting for the WMI provider's response.
    CoCancelCall(GetThreadId(thread_.native_handle()), 0);
  }
  state_->wake.notify_one();
  thread_.detach();
}

void WmiBrightnessWorker::SetMonitor(std::optional<Request> monitor) {
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->monitor = monitor;
  }
  state_->wake.notify_one();
}

void WmiBrightnessWorker::Read(Request request) {
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->reads.push_back(request);
  }
  state_->wake.notify_one();
}

void WmiBrightnessWorker::CancelReads() {
  std::lock_guard<std::mutex> lock(state_->mutex);
  state_->reads.clear();
}

UINT WmiBrightnessWorker::Message() {
  static const UINT message =
      RegisterWindowMessageW(L"flutter_system_events.wmi_brightness");
  return message;
}

void WmiBrightnessWorker::State::Run() {
  const bool com_available =
      SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
  const bool cancel_available =
      com_available && SUCCEEDED(CoEnableCallCancellation(nullptr));
  ComPtr<IWbemServices> services;
  ComPtr<IEnumWbemClassObject> notifications;
  std::optional<int> last_percent;
  WPARAM active_token = 0;

  for (;;) {
    std::optional<Request> monitor_request;
    std::vector<Request> read_requests;
    {
      std::unique_lock<std::mutex> lock(mutex);
      const auto ready = [&] {
        return stopping || !reads.empty() ||
               (monitor ? monitor->token : 0) != active_token;
      };
      if (notifications) {
        wake.wait_for(lock, kNotificationCheckInterval, ready);
      } else {
        wake.wait(lock, ready);
      }
      if (stopping) {
        break;
      }
      monitor_request = monitor;
      read_requests.swap(reads);
    }

    const WPARAM token = monitor_request ? monitor_request->token : 0;
    const bool monitor_changed = active_token != token;
    if (monitor_changed) {
      active_token = token;
      notifications.Reset();
      last_percent.reset();
    }
    const bool starting_monitor = monitor_changed && monitor_request.has_value();

    if (com_available && !services && (starting_monitor || !read_requests.empty())) {
      services = ConnectToWmi();
    }
    if (starting_monitor && services) {
      notifications = Subscribe(services.Get());
    }
    const bool brightness_changed =
        notifications && HasBrightnessNotification(notifications);
    if (starting_monitor || brightness_changed || !read_requests.empty()) {
      const auto percent = services ? ReadPercent(services.Get()) : std::nullopt;
      {
        std::lock_guard<std::mutex> lock(mutex);
        if (stopping) {
          break;
        }
        for (const auto& read : read_requests) {
          PostBrightness(read, percent);
        }
        if (brightness_changed && monitor && monitor->token == token &&
            last_percent && percent && *last_percent != *percent) {
          PostBrightness(*monitor, percent);
        }
      }
      if (starting_monitor || brightness_changed) {
        last_percent = percent;
      }
    }
    if (!monitor_request) {
      services.Reset();
    }
  }

  notifications.Reset();
  services.Reset();
  if (cancel_available) {
    CoDisableCallCancellation(nullptr);
  }
  if (com_available) {
    CoUninitialize();
  }
}

}  // namespace flutter_system_events
