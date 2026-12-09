#include "flutter_system_events_plugin.h"

#include <flutter/event_channel.h>
#include <flutter/method_channel.h>
#include <flutter/plugin_registrar_windows.h>
#include <flutter/standard_method_codec.h>

#include <wininet.h>

#include <memory>
#include <optional>
#include <variant>

namespace flutter_system_events {

namespace {

constexpr char kMethodChannelName[] = "flutter_system_events";
constexpr char kEventChannelName[] = "flutter_system_events/events";
constexpr UINT kLocalDateCheckIntervalMs = 60000;

flutter::EncodableValue LifecycleEvent(const char* state) {
  return flutter::EncodableValue(flutter::EncodableMap{
      {flutter::EncodableValue("type"), flutter::EncodableValue("lifecycle")},
      {flutter::EncodableValue("state"), flutter::EncodableValue(state)},
  });
}

flutter::EncodableValue NetworkEvent(bool online) {
  return flutter::EncodableValue(flutter::EncodableMap{
      {flutter::EncodableValue("type"), flutter::EncodableValue("network")},
      {flutter::EncodableValue("online"), flutter::EncodableValue(online)},
      {flutter::EncodableValue("networkType"),
       flutter::EncodableValue(online ? "other" : "none")},
  });
}

bool BoolValue(const flutter::EncodableMap& map, const char* key) {
  const auto enabled = map.find(flutter::EncodableValue(key));
  if (enabled == map.end()) {
    return false;
  }

  const auto* value = std::get_if<bool>(&enabled->second);
  return value != nullptr && *value;
}

}  // namespace

// static
void FlutterSystemEventsPlugin::RegisterWithRegistrar(
    flutter::PluginRegistrarWindows *registrar) {
  auto channel =
      std::make_unique<flutter::MethodChannel<flutter::EncodableValue>>(
          registrar->messenger(), kMethodChannelName,
          &flutter::StandardMethodCodec::GetInstance());

  auto plugin = std::make_unique<FlutterSystemEventsPlugin>(registrar);
  auto plugin_pointer = plugin.get();

  channel->SetMethodCallHandler(
      [plugin_pointer](const auto &call, auto result) {
        plugin_pointer->HandleMethodCall(call, std::move(result));
      });

  auto event_channel =
      std::make_unique<flutter::EventChannel<flutter::EncodableValue>>(
          registrar->messenger(), kEventChannelName,
          &flutter::StandardMethodCodec::GetInstance());
  event_channel->SetStreamHandler(
      std::make_unique<FlutterSystemEventsStreamHandler>(plugin_pointer));

  registrar->AddPlugin(std::move(plugin));
}

FlutterSystemEventsPlugin::FlutterSystemEventsPlugin() {}

FlutterSystemEventsPlugin::FlutterSystemEventsPlugin(
    flutter::PluginRegistrarWindows* registrar)
    : registrar_(registrar) {}

FlutterSystemEventsPlugin::~FlutterSystemEventsPlugin() {
  StopTime();
  StopWindowProc();
}

void FlutterSystemEventsPlugin::HandleMethodCall(
    const flutter::MethodCall<flutter::EncodableValue> &method_call,
    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result) {
  if (method_call.method_name().compare("initialize") == 0) {
    config_ = ParseEventConfig(method_call.arguments());
    if (config_.lifecycle) {
      StartLifecycle();
    }
    if (config_.network) {
      StartNetwork();
    } else {
      StopNetwork();
    }
    StopTime();
    if (config_.time) {
      StartTime();
    }
    StopWindowProcIfUnused();
    result->Success();
  } else if (method_call.method_name().compare("currentNetwork") == 0) {
    result->Success(CurrentNetwork());
  } else if (method_call.method_name().compare("dispose") == 0) {
    StopNetwork();
    StopTime();
    StopWindowProc();
    result->Success();
  } else {
    result->NotImplemented();
  }
}

void FlutterSystemEventsPlugin::SetEventSink(
    std::unique_ptr<flutter::EventSink<flutter::EncodableValue>> events) {
  events_ = std::move(events);
}

void FlutterSystemEventsPlugin::ClearEventSink() { events_.reset(); }

void FlutterSystemEventsPlugin::EmitLifecycle(const char* state) {
  if (events_) {
    events_->Success(LifecycleEvent(state));
  }
}

flutter::EncodableValue FlutterSystemEventsPlugin::CurrentNetwork() {
  return NetworkEvent(CurrentNetworkSnapshot().online);
}

FlutterSystemEventsPlugin::NetworkSnapshot
FlutterSystemEventsPlugin::CurrentNetworkSnapshot() {
  DWORD flags = 0;
  const bool online = InternetGetConnectedState(&flags, 0) != FALSE;
  return NetworkSnapshot{online};
}

void FlutterSystemEventsPlugin::StartLifecycle() {
  StartWindowProc();
}

void FlutterSystemEventsPlugin::StartNetwork() {
  last_network_snapshot_ = CurrentNetworkSnapshot();
  StartWindowProc();
}

void FlutterSystemEventsPlugin::StopNetwork() {
  last_network_snapshot_.reset();
}

void FlutterSystemEventsPlugin::EmitNetwork() {
  const auto snapshot = CurrentNetworkSnapshot();
  if (!last_network_snapshot_.has_value()) {
    last_network_snapshot_ = snapshot;
    return;
  }
  if (snapshot == *last_network_snapshot_) {
    return;
  }
  last_network_snapshot_ = snapshot;
  if (events_) {
    events_->Success(NetworkEvent(snapshot.online));
  }
}

bool FlutterSystemEventsPlugin::TimeZoneSnapshot::operator==(
    const TimeZoneSnapshot& other) const {
  return name == other.name && bias == other.bias &&
         standard_bias == other.standard_bias &&
         daylight_bias == other.daylight_bias &&
         dynamic_daylight_disabled == other.dynamic_daylight_disabled;
}

int FlutterSystemEventsPlugin::CurrentLocalDate() {
  SYSTEMTIME local_time{};
  GetLocalTime(&local_time);
  return local_time.wYear * 10000 + local_time.wMonth * 100 + local_time.wDay;
}

std::optional<FlutterSystemEventsPlugin::TimeZoneSnapshot>
FlutterSystemEventsPlugin::CurrentTimeZone() {
  DYNAMIC_TIME_ZONE_INFORMATION time_zone{};
  if (GetDynamicTimeZoneInformation(&time_zone) == TIME_ZONE_ID_INVALID) {
    return std::nullopt;
  }
  return TimeZoneSnapshot{
      time_zone.TimeZoneKeyName[0] != L'\0' ? time_zone.TimeZoneKeyName
                                             : time_zone.StandardName,
      time_zone.Bias, time_zone.StandardBias, time_zone.DaylightBias,
      time_zone.DynamicDaylightTimeDisabled != FALSE};
}

HWND FlutterSystemEventsPlugin::TopLevelWindow() const {
  auto* view = registrar_ == nullptr ? nullptr : registrar_->GetView();
  return view == nullptr ? nullptr
                         : GetAncestor(view->GetNativeWindow(), GA_ROOT);
}

void FlutterSystemEventsPlugin::StartTime() {
  last_local_date_ = CurrentLocalDate();
  last_time_zone_ = CurrentTimeZone();
  StartWindowProc();
  const HWND hwnd = TopLevelWindow();
  if (hwnd != nullptr &&
      SetTimer(hwnd, reinterpret_cast<UINT_PTR>(this), kLocalDateCheckIntervalMs,
               nullptr) != 0) {
    time_timer_window_ = hwnd;
  }
}

void FlutterSystemEventsPlugin::StopTime() {
  if (time_timer_window_ != nullptr) {
    KillTimer(time_timer_window_, reinterpret_cast<UINT_PTR>(this));
    time_timer_window_ = nullptr;
  }
  last_local_date_.reset();
  last_time_zone_.reset();
}

void FlutterSystemEventsPlugin::CheckTime(bool clock_changed) {
  if (!last_local_date_) {
    return;
  }
  const int date = CurrentLocalDate();
  const bool date_changed = date != *last_local_date_;
  last_local_date_ = date;

  auto time_zone = CurrentTimeZone();
  const bool time_zone_changed =
      time_zone && last_time_zone_ && !(*time_zone == *last_time_zone_);
  if (time_zone) {
    last_time_zone_ = std::move(time_zone);
  }

  if (time_zone_changed) {
    EmitTime("timezoneChanged");
  } else if (clock_changed) {
    EmitTime("timeChanged");
  }
  if (date_changed) {
    EmitTime("dateChanged");
  }
}

void FlutterSystemEventsPlugin::EmitTime(const char* reason) {
  if (events_) {
    events_->Success(flutter::EncodableValue(flutter::EncodableMap{
        {flutter::EncodableValue("type"), flutter::EncodableValue("time")},
        {flutter::EncodableValue("reason"), flutter::EncodableValue(reason)},
    }));
  }
}

void FlutterSystemEventsPlugin::StartWindowProc() {
  if (registrar_ == nullptr || window_proc_id_.has_value()) {
    return;
  }

  window_proc_id_ = registrar_->RegisterTopLevelWindowProcDelegate(
      [this](HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        return HandleWindowProc(hwnd, message, wparam, lparam);
      });
}

void FlutterSystemEventsPlugin::StopWindowProcIfUnused() {
  if (!config_.lifecycle && !config_.network && !config_.time) {
    StopWindowProc();
  }
}

void FlutterSystemEventsPlugin::StopWindowProc() {
  if (registrar_ == nullptr || !window_proc_id_.has_value()) {
    return;
  }

  registrar_->UnregisterTopLevelWindowProcDelegate(*window_proc_id_);
  window_proc_id_.reset();
}

std::optional<LRESULT> FlutterSystemEventsPlugin::HandleWindowProc(
    HWND hwnd,
    UINT message,
    WPARAM wparam,
    LPARAM lparam) {
  (void)lparam;

  switch (message) {
    case WM_TIMECHANGE:
      CheckTime(true);
      break;
    case WM_TIMER:
      if (hwnd == time_timer_window_ &&
          wparam == reinterpret_cast<UINT_PTR>(this)) {
        CheckTime(false);
      }
      break;
    case WM_ACTIVATEAPP:
      CheckTime(false);
      if (config_.lifecycle) {
        EmitLifecycle(wparam ? "resumed" : "inactive");
      }
      if (config_.network) {
        EmitNetwork();
      }
      break;
    case WM_SIZE:
      if (config_.lifecycle && wparam == SIZE_MINIMIZED) {
        EmitLifecycle("paused");
      }
      break;
    case WM_CLOSE:
    case WM_DESTROY:
      if (config_.lifecycle) {
        EmitLifecycle("detached");
      }
      break;
    case WM_SETTINGCHANGE:
      CheckTime(false);
      [[fallthrough]];
    case WM_DEVICECHANGE:
      if (config_.network) {
        EmitNetwork();
      }
      break;
  }

  return std::nullopt;
}

std::optional<LRESULT> FlutterSystemEventsPlugin::HandleWindowProcForTest(
    HWND hwnd,
    UINT message,
    WPARAM wparam,
    LPARAM lparam) {
  return HandleWindowProc(hwnd, message, wparam, lparam);
}

FlutterSystemEventsPlugin::EventConfig
FlutterSystemEventsPlugin::ParseEventConfig(
    const flutter::EncodableValue *arguments) {
  if (arguments == nullptr) {
    return EventConfig();
  }

  const auto *map = std::get_if<flutter::EncodableMap>(arguments);
  if (map == nullptr) {
    return EventConfig();
  }

  EventConfig config;
  config.keyboard = BoolValue(*map, "keyboard");
  config.lifecycle = BoolValue(*map, "lifecycle");
  config.network = BoolValue(*map, "network");
  config.time = BoolValue(*map, "time");
  return config;
}

FlutterSystemEventsStreamHandler::FlutterSystemEventsStreamHandler(
    FlutterSystemEventsPlugin *plugin)
    : plugin_(plugin) {}

FlutterSystemEventsStreamHandler::~FlutterSystemEventsStreamHandler() {}

std::unique_ptr<flutter::StreamHandlerError<flutter::EncodableValue>>
FlutterSystemEventsStreamHandler::OnListenInternal(
    const flutter::EncodableValue *arguments,
    std::unique_ptr<flutter::EventSink<flutter::EncodableValue>> &&events) {
  plugin_->SetEventSink(std::move(events));
  return nullptr;
}

std::unique_ptr<flutter::StreamHandlerError<flutter::EncodableValue>>
FlutterSystemEventsStreamHandler::OnCancelInternal(
    const flutter::EncodableValue *arguments) {
  plugin_->ClearEventSink();
  return nullptr;
}

}  // namespace flutter_system_events
