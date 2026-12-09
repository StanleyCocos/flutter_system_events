#include "flutter_system_events_plugin.h"

#include "wmi_brightness.h"

#include <flutter/event_channel.h>
#include <flutter/method_channel.h>
#include <flutter/plugin_registrar_windows.h>
#include <flutter/standard_method_codec.h>

#include <commctrl.h>
#include <inputpaneinterop.h>
#include <roapi.h>
#include <windows.ui.viewmanagement.h>
#include <wininet.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>
#include <wtsapi32.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string_view>
#include <variant>

namespace flutter_system_events {

namespace {

constexpr char kMethodChannelName[] = "flutter_system_events";
constexpr char kEventChannelName[] = "flutter_system_events/events";
constexpr UINT kLocalDateCheckIntervalMs = 60000;
constexpr UINT kMemoryCheckIntervalMs = 5000;

// Power setting GUIDs defined by Win32.
constexpr GUID kBatteryPercentageRemaining = {
    0xa7ad8041, 0xb45a, 0x4cae, {0x87, 0xa3, 0xee, 0xcb, 0xb4, 0x68, 0xa9, 0xe1}};
constexpr GUID kSessionDisplayStatus = {
    0x2b84c20e, 0xad23, 0x4ddf, {0x93, 0xdb, 0x05, 0xff, 0xbd, 0x7e, 0xfc, 0xa5}};
constexpr GUID kAcDcPowerSource = {
    0x5d3e9a59, 0xe9d5, 0x4b00, {0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48}};

namespace view_management = ABI::Windows::UI::ViewManagement;
namespace foundation = ABI::Windows::Foundation;
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HStringReference;
using InputPaneHandler = foundation::ITypedEventHandler<
    view_management::InputPane*, view_management::InputPaneVisibilityEventArgs*>;

constexpr float kHiddenInputPane = -1.0F;
std::atomic<WPARAM> next_keyboard_token{0};
std::atomic<WPARAM> next_brightness_token{0};

UINT KeyboardMessage() {
  static const UINT message =
      RegisterWindowMessageW(L"flutter_system_events.input_pane");
  return message;
}

void PostKeyboardHeight(HWND hwnd, WPARAM token, float height) {
  // Post to Flutter's UI thread without retaining the plugin or a data pointer.
  uint32_t bits = 0;
  static_assert(sizeof(bits) == sizeof(height));
  std::memcpy(&bits, &height, sizeof(bits));
  PostMessageW(hwnd, KeyboardMessage(), token, static_cast<LPARAM>(bits));
}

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

flutter::EncodableValue BatteryEvent(int level, const char* state) {
  const std::string_view battery_state = state;
  return flutter::EncodableValue(flutter::EncodableMap{
      {flutter::EncodableValue("type"), flutter::EncodableValue("battery")},
      {flutter::EncodableValue("level"), flutter::EncodableValue(level)},
      {flutter::EncodableValue("state"), flutter::EncodableValue(state)},
      {flutter::EncodableValue("charging"),
       flutter::EncodableValue(battery_state == "charging" ||
                               battery_state == "full")},
  });
}

std::optional<flutter::EncodableValue> ReadBattery() {
  constexpr BYTE kCharging = 8;
  constexpr BYTE kNoSystemBattery = 128;
  constexpr BYTE kUnknown = 255;
  SYSTEM_POWER_STATUS status{};
  if (!GetSystemPowerStatus(&status)) {
    return std::nullopt;
  }
  if (status.BatteryFlag != kUnknown &&
      (status.BatteryFlag & kNoSystemBattery) != 0) {
    return BatteryEvent(-1, "unknown");
  }
  const int level = status.BatteryLifePercent <= 100
                        ? static_cast<int>(status.BatteryLifePercent)
                        : -1;
  if (status.ACLineStatus == 1 && level == 100) {
    return BatteryEvent(level, "full");
  }
  if (status.BatteryFlag != kUnknown && (status.BatteryFlag & kCharging) != 0) {
    return BatteryEvent(level, "charging");
  }
  if (status.ACLineStatus == 0 && (level >= 0 || status.BatteryFlag != kUnknown)) {
    return BatteryEvent(level, "discharging");
  }
  return BatteryEvent(level, "unknown");
}

bool IsBatteryPowerSetting(LPARAM lparam) {
  const auto* setting = reinterpret_cast<const POWERBROADCAST_SETTING*>(lparam);
  return setting != nullptr &&
         (IsEqualGUID(setting->PowerSetting, kBatteryPercentageRemaining) ||
          IsEqualGUID(setting->PowerSetting, kAcDcPowerSource));
}

flutter::EncodableValue OrientationEvent(const std::string& orientation) {
  return flutter::EncodableValue(flutter::EncodableMap{
      {flutter::EncodableValue("type"), flutter::EncodableValue("orientation")},
      {flutter::EncodableValue("orientation"),
       flutter::EncodableValue(orientation)},
  });
}

const char* ReadDisplayOrientation(HMONITOR monitor) {
  MONITORINFOEXW monitor_info{};
  monitor_info.cbSize = sizeof(monitor_info);
  DEVMODEW mode{};
  mode.dmSize = sizeof(mode);
  if (monitor == nullptr ||
      !GetMonitorInfoW(monitor, reinterpret_cast<MONITORINFO*>(&monitor_info)) ||
      !EnumDisplaySettingsW(monitor_info.szDevice, ENUM_CURRENT_SETTINGS,
                            &mode) ||
      mode.dmPelsWidth == 0 || mode.dmPelsHeight == 0) {
    return "unknown";
  }

  // The dimensions in the active mode already include the panel rotation.
  const bool portrait = mode.dmPelsHeight > mode.dmPelsWidth;
  const DWORD rotation = (mode.dmFields & DM_DISPLAYORIENTATION) != 0
                             ? mode.dmDisplayOrientation
                             : DMDO_DEFAULT;
  switch (rotation) {
    case DMDO_DEFAULT:
      return portrait ? "portraitUp" : "landscapeLeft";
    case DMDO_90:
      return portrait ? "portraitUp" : "landscapeRight";
    case DMDO_180:
      return portrait ? "portraitDown" : "landscapeRight";
    case DMDO_270:
      return portrait ? "portraitDown" : "landscapeLeft";
    default:
      return "unknown";
  }
}

flutter::EncodableValue ScreenBrightnessEvent(int percent) {
  return flutter::EncodableValue(flutter::EncodableMap{
      {flutter::EncodableValue("type"), flutter::EncodableValue("screen")},
      {flutter::EncodableValue("change"), flutter::EncodableValue("brightness")},
      {flutter::EncodableValue("brightness"),
       flutter::EncodableValue(static_cast<double>(percent) / 100.0)},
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

struct FlutterSystemEventsPlugin::KeyboardListener {
  ~KeyboardListener() {
    if (showing_token) {
      pane->remove_Showing(*showing_token);
    }
    if (hiding_token) {
      pane->remove_Hiding(*hiding_token);
    }
    pane.Reset();
    if (initialized_apartment) {
      RoUninitialize();
    }
  }

  HWND hwnd = nullptr;
  WPARAM message_token = 0;
  bool initialized_apartment = false;
  ComPtr<view_management::IInputPane> pane;
  std::optional<EventRegistrationToken> showing_token;
  std::optional<EventRegistrationToken> hiding_token;
  float last_height = kHiddenInputPane;
};

flutter::EncodableValue KeyboardEventFromInputPaneHeight(float height) {
  return flutter::EncodableValue(flutter::EncodableMap{
      {flutter::EncodableValue("type"), flutter::EncodableValue("keyboard")},
      {flutter::EncodableValue("visible"), flutter::EncodableValue(height >= 0)},
      {flutter::EncodableValue("height"),
       flutter::EncodableValue(height >= 0 ? static_cast<double>(height) : 0.0)},
  });
}

bool RecordLowMemoryState(std::optional<bool>& previous, bool low_memory) {
  const bool entered_low_memory = previous == false && low_memory;
  previous = low_memory;
  return entered_low_memory;
}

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
  StopKeyboard();
  brightness_queries_.clear();
  StopScreen();
  StopMemory();
  StopBattery();
  StopOrientation();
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
    StopKeyboard();
    if (config_.keyboard) {
      StartKeyboard();
    }
    StopBattery();
    if (config_.battery) {
      StartBattery();
    }
    StopMemory();
    if (config_.memory) {
      StartMemory();
    }
    StopScreen();
    if (config_.screen) {
      StartScreen();
    }
    StopOrientation();
    if (config_.orientation) {
      StartOrientation();
    }
    StopTime();
    if (config_.time) {
      StartTime();
    }
    StopWindowProcIfUnused();
    result->Success();
  } else if (method_call.method_name().compare("currentNetwork") == 0) {
    result->Success(CurrentNetwork());
  } else if (method_call.method_name().compare("currentBattery") == 0) {
    auto event = ReadBattery();
    result->Success(event ? *event : BatteryEvent(-1, "unknown"));
  } else if (method_call.method_name().compare("currentOrientation") == 0) {
    result->Success(OrientationEvent(ReadDisplayOrientation(
        MonitorFromWindow(TopLevelWindow(), MONITOR_DEFAULTTOPRIMARY))));
  } else if (method_call.method_name().compare("currentScreenBrightness") ==
             0) {
    QueryScreenBrightness(std::move(result));
  } else if (method_call.method_name().compare("dispose") == 0) {
    StopNetwork();
    StopKeyboard();
    StopBattery();
    StopMemory();
    StopScreen();
    StopOrientation();
    StopTime();
    CancelBrightnessQueries();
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

void FlutterSystemEventsPlugin::StartKeyboard() {
  const HWND hwnd = TopLevelWindow();
  if (hwnd == nullptr || KeyboardMessage() == 0) {
    return;
  }

  auto listener = std::make_unique<KeyboardListener>();
  if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) {
    return;
  }
  listener->initialized_apartment = true;

  ComPtr<IInputPaneInterop> interop;
  if (FAILED(RoGetActivationFactory(
          HStringReference(RuntimeClass_Windows_UI_ViewManagement_InputPane)
              .Get(),
          IID_PPV_ARGS(&interop))) ||
      FAILED(interop->GetForWindow(hwnd, IID_PPV_ARGS(&listener->pane)))) {
    return;
  }

  listener->hwnd = hwnd;
  const WPARAM token = ++next_keyboard_token;
  listener->message_token = token;
  foundation::Rect rect{};
  if (SUCCEEDED(listener->pane->get_OccludedRect(&rect)) && rect.Height > 0) {
    listener->last_height = rect.Height;
  }

  const auto showing = Callback<InputPaneHandler>(
      [hwnd, token](view_management::IInputPane*,
                    view_management::IInputPaneVisibilityEventArgs* args) {
        foundation::Rect occluded{};
        if (args != nullptr && SUCCEEDED(args->get_OccludedRect(&occluded)) &&
            std::isfinite(occluded.Height) && occluded.Height >= 0) {
          PostKeyboardHeight(hwnd, token, occluded.Height);
        }
        return S_OK;
      });
  EventRegistrationToken showing_token{};
  if (!showing ||
      FAILED(listener->pane->add_Showing(showing.Get(), &showing_token))) {
    return;
  }
  listener->showing_token = showing_token;

  const auto hiding = Callback<InputPaneHandler>(
      [hwnd, token](view_management::IInputPane*,
                    view_management::IInputPaneVisibilityEventArgs*) {
        PostKeyboardHeight(hwnd, token, kHiddenInputPane);
        return S_OK;
      });
  EventRegistrationToken hiding_token{};
  if (!hiding ||
      FAILED(listener->pane->add_Hiding(hiding.Get(), &hiding_token))) {
    return;
  }
  listener->hiding_token = hiding_token;

  keyboard_listener_ = std::move(listener);
  StartWindowProc();
}

void FlutterSystemEventsPlugin::StopKeyboard() {
  keyboard_listener_.reset();
}

void FlutterSystemEventsPlugin::CheckKeyboard(WPARAM wparam, LPARAM lparam) {
  if (!keyboard_listener_ || wparam != keyboard_listener_->message_token) {
    return;
  }
  const auto bits = static_cast<uint32_t>(lparam);
  float height = 0;
  std::memcpy(&height, &bits, sizeof(height));
  if (height == keyboard_listener_->last_height) {
    return;
  }
  keyboard_listener_->last_height = height;

  if (events_) {
    events_->Success(KeyboardEventFromInputPaneHeight(height));
  }
}

void FlutterSystemEventsPlugin::StartBattery() {
  battery_monitoring_ = true;
  last_battery_event_ = ReadBattery();
  StartWindowProc();
  const HWND hwnd = TopLevelWindow();
  if (hwnd != nullptr) {
    battery_level_notification_ = RegisterPowerSettingNotification(
        hwnd, &kBatteryPercentageRemaining, DEVICE_NOTIFY_WINDOW_HANDLE);
    battery_source_notification_ = RegisterPowerSettingNotification(
        hwnd, &kAcDcPowerSource, DEVICE_NOTIFY_WINDOW_HANDLE);
  }
}

void FlutterSystemEventsPlugin::StopBattery() {
  battery_monitoring_ = false;
  if (battery_level_notification_ != nullptr) {
    UnregisterPowerSettingNotification(battery_level_notification_);
    battery_level_notification_ = nullptr;
  }
  if (battery_source_notification_ != nullptr) {
    UnregisterPowerSettingNotification(battery_source_notification_);
    battery_source_notification_ = nullptr;
  }
  last_battery_event_.reset();
}

void FlutterSystemEventsPlugin::CheckBattery() {
  if (!battery_monitoring_) {
    return;
  }
  auto event = ReadBattery();
  if (event && (!last_battery_event_ || !(*event == *last_battery_event_))) {
    const bool has_baseline = last_battery_event_.has_value();
    last_battery_event_ = std::move(event);
    if (has_baseline && events_) {
      events_->Success(*last_battery_event_);
    }
  }
}

void FlutterSystemEventsPlugin::StartMemory() {
  const HWND hwnd = TopLevelWindow();
  if (hwnd == nullptr) {
    return;
  }
  low_memory_notification_ =
      CreateMemoryResourceNotification(LowMemoryResourceNotification);
  if (low_memory_notification_ == nullptr) {
    return;
  }

  BOOL low_memory = FALSE;
  if (QueryMemoryResourceNotification(low_memory_notification_, &low_memory)) {
    last_low_memory_ = low_memory != FALSE;
  }

  StartWindowProc();
  if (SetTimer(hwnd, reinterpret_cast<UINT_PTR>(&memory_timer_window_),
               kMemoryCheckIntervalMs, nullptr) != 0) {
    memory_timer_window_ = hwnd;
  }
}

void FlutterSystemEventsPlugin::StopMemory() {
  if (memory_timer_window_ != nullptr) {
    KillTimer(memory_timer_window_,
              reinterpret_cast<UINT_PTR>(&memory_timer_window_));
    memory_timer_window_ = nullptr;
  }
  if (low_memory_notification_ != nullptr) {
    CloseHandle(low_memory_notification_);
    low_memory_notification_ = nullptr;
  }
  last_low_memory_.reset();
}

void FlutterSystemEventsPlugin::CheckMemory() {
  BOOL low_memory = FALSE;
  if (low_memory_notification_ == nullptr ||
      !QueryMemoryResourceNotification(low_memory_notification_, &low_memory) ||
      !RecordLowMemoryState(last_low_memory_, low_memory != FALSE) || !events_) {
    return;
  }

  MEMORYSTATUSEX memory_status{};
  memory_status.dwLength = sizeof(memory_status);
  const int level = GlobalMemoryStatusEx(&memory_status)
                        ? static_cast<int>(memory_status.dwMemoryLoad)
                        : -1;
  events_->Success(flutter::EncodableValue(flutter::EncodableMap{
      {flutter::EncodableValue("type"), flutter::EncodableValue("memory")},
      {flutter::EncodableValue("state"), flutter::EncodableValue("low")},
      {flutter::EncodableValue("level"), flutter::EncodableValue(level)},
  }));
}

void FlutterSystemEventsPlugin::StartScreen() {
  screen_monitoring_ = true;
  StartWindowProc();
  const HWND hwnd = TopLevelWindow();
  if (hwnd != nullptr) {
    display_power_notification_ = RegisterPowerSettingNotification(
        hwnd, &kSessionDisplayStatus, DEVICE_NOTIFY_WINDOW_HANDLE);
    screen_window_ = hwnd;
    session_notification_registered_ =
        WTSRegisterSessionNotification(hwnd, NOTIFY_FOR_THIS_SESSION) != FALSE;
    if (EnsureBrightnessHook(hwnd)) {
      brightness_monitor_token_ = ++next_brightness_token;
      brightness_worker_->SetMonitor(
          WmiBrightnessWorker::Request{hwnd, brightness_monitor_token_});
    }
  }
}

void FlutterSystemEventsPlugin::StopScreen() {
  screen_monitoring_ = false;
  brightness_monitor_token_ = 0;
  if (brightness_worker_) {
    brightness_worker_->SetMonitor(std::nullopt);
  }
  if (display_power_notification_ != nullptr) {
    UnregisterPowerSettingNotification(display_power_notification_);
    display_power_notification_ = nullptr;
  }
  if (session_notification_registered_) {
    WTSUnRegisterSessionNotification(screen_window_);
    session_notification_registered_ = false;
  }
  screen_window_ = nullptr;
  last_display_power_.reset();
  StopBrightnessIfUnused();
}

void FlutterSystemEventsPlugin::CheckDisplayPower(LPARAM lparam) {
  const auto* setting = reinterpret_cast<const POWERBROADCAST_SETTING*>(lparam);
  if (!screen_monitoring_ || setting == nullptr ||
      !IsEqualGUID(setting->PowerSetting, kSessionDisplayStatus) ||
      setting->DataLength != sizeof(DWORD)) {
    return;
  }

  DWORD state = 0;
  std::memcpy(&state, setting->Data, sizeof(state));
  // Win32 reports 0 for off, 1 for on, and 2 for dimmed.
  if (state > 2) {
    return;
  }
  const bool is_on = state != 0;
  const bool changed = last_display_power_ && *last_display_power_ != is_on;
  last_display_power_ = is_on;
  if (changed) {
    EmitScreen(is_on ? "on" : "off");
  }
}

void FlutterSystemEventsPlugin::EmitScreen(const char* change) {
  if (screen_monitoring_ && events_) {
    events_->Success(flutter::EncodableValue(flutter::EncodableMap{
        {flutter::EncodableValue("type"), flutter::EncodableValue("screen")},
        {flutter::EncodableValue("change"), flutter::EncodableValue(change)},
    }));
  }
}

void FlutterSystemEventsPlugin::QueryScreenBrightness(
    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result) {
  const HWND hwnd = TopLevelWindow();
  if (!EnsureBrightnessHook(hwnd)) {
    result->Error("unavailable", "Windows display brightness is unavailable.");
    return;
  }
  const WPARAM token = ++next_brightness_token;
  brightness_queries_.emplace(token, std::move(result));
  brightness_worker_->Read({hwnd, token});
}

void FlutterSystemEventsPlugin::HandleScreenBrightness(WPARAM token,
                                                       LPARAM percent) {
  const bool available = percent >= 0 && percent <= 100;
  if (brightness_monitor_token_ != 0 && token == brightness_monitor_token_) {
    if (available && events_) {
      events_->Success(ScreenBrightnessEvent(static_cast<int>(percent)));
    }
    return;
  }

  auto query = brightness_queries_.extract(token);
  if (!query.empty()) {
    if (available) {
      query.mapped()->Success(ScreenBrightnessEvent(static_cast<int>(percent)));
    } else {
      query.mapped()->Error(
          "unavailable", "Windows display brightness is unavailable.");
    }
  }
}

void FlutterSystemEventsPlugin::CancelBrightnessQueries() {
  if (brightness_worker_) {
    brightness_worker_->CancelReads();
  }
  for (const auto& query : brightness_queries_) {
    query.second->Error("unavailable", "The brightness query was cancelled.");
  }
  brightness_queries_.clear();
  StopBrightnessIfUnused();
}

bool FlutterSystemEventsPlugin::EnsureBrightnessHook(HWND hwnd) {
  if (hwnd == nullptr || WmiBrightnessWorker::Message() == 0) {
    return false;
  }
  if (brightness_window_ != nullptr) {
    return hwnd == brightness_window_;
  }
  if (!SetWindowSubclass(hwnd, BrightnessWindowProc,
                         reinterpret_cast<UINT_PTR>(this),
                         reinterpret_cast<DWORD_PTR>(this))) {
    return false;
  }
  brightness_window_ = hwnd;
  brightness_worker_ = std::make_unique<WmiBrightnessWorker>();
  return true;
}

void FlutterSystemEventsPlugin::StopBrightnessIfUnused() {
  if (brightness_monitor_token_ != 0 || !brightness_queries_.empty()) {
    return;
  }
  if (brightness_window_ != nullptr) {
    RemoveWindowSubclass(brightness_window_, BrightnessWindowProc,
                         reinterpret_cast<UINT_PTR>(this));
    brightness_window_ = nullptr;
  }
  brightness_worker_.reset();
}

LRESULT CALLBACK FlutterSystemEventsPlugin::BrightnessWindowProc(
    HWND hwnd,
    UINT message,
    WPARAM wparam,
    LPARAM lparam,
    UINT_PTR subclass_id,
    DWORD_PTR reference_data) {
  auto* plugin = reinterpret_cast<FlutterSystemEventsPlugin*>(reference_data);
  if (message == WmiBrightnessWorker::Message() &&
      ((wparam != 0 && wparam == plugin->brightness_monitor_token_) ||
       plugin->brightness_queries_.find(wparam) !=
           plugin->brightness_queries_.end())) {
    plugin->HandleScreenBrightness(wparam, lparam);
    plugin->StopBrightnessIfUnused();
    return 0;
  }
  if (message == WM_NCDESTROY) {
    plugin->brightness_monitor_token_ = 0;
    plugin->CancelBrightnessQueries();
  }
  return DefSubclassProc(hwnd, message, wparam, lparam);
}

void FlutterSystemEventsPlugin::StartOrientation() {
  orientation_monitor_ =
      MonitorFromWindow(TopLevelWindow(), MONITOR_DEFAULTTOPRIMARY);
  last_orientation_ = ReadDisplayOrientation(orientation_monitor_);
  StartWindowProc();
}

void FlutterSystemEventsPlugin::StopOrientation() {
  orientation_monitor_ = nullptr;
  last_orientation_.reset();
}

void FlutterSystemEventsPlugin::CheckOrientation(HWND hwnd,
                                                 bool display_mode_changed) {
  if (!last_orientation_) {
    return;
  }
  const auto monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
  if (monitor == orientation_monitor_ && !display_mode_changed) {
    return;
  }
  orientation_monitor_ = monitor;
  const std::string orientation = ReadDisplayOrientation(monitor);
  if (orientation != *last_orientation_ && orientation != "unknown") {
    last_orientation_ = orientation;
    if (events_) {
      events_->Success(OrientationEvent(orientation));
    }
  }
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
  if (!config_.lifecycle && !config_.network && !config_.time &&
      !config_.orientation && !config_.battery && !config_.memory &&
      !config_.screen && !keyboard_listener_) {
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
  if (keyboard_listener_ && hwnd == keyboard_listener_->hwnd) {
    if (message == KeyboardMessage()) {
      CheckKeyboard(wparam, lparam);
      return std::nullopt;
    }
    if (message == WM_DESTROY) {
      StopKeyboard();
    }
  }

  switch (message) {
    case WM_WTSSESSION_CHANGE:
      if (wparam == WTS_SESSION_UNLOCK) {
        EmitScreen("unlocked");
      }
      break;
    case WM_POWERBROADCAST:
      if (wparam == PBT_POWERSETTINGCHANGE) {
        CheckDisplayPower(lparam);
      }
      if (wparam == PBT_APMPOWERSTATUSCHANGE ||
          wparam == PBT_APMRESUMEAUTOMATIC ||
          (wparam == PBT_POWERSETTINGCHANGE && IsBatteryPowerSetting(lparam))) {
        CheckBattery();
      }
      break;
    case WM_DISPLAYCHANGE:
      CheckOrientation(hwnd, true);
      break;
    case WM_MOVE:
      CheckOrientation(hwnd, false);
      break;
    case WM_TIMECHANGE:
      CheckTime(true);
      break;
    case WM_TIMER:
      if (hwnd == time_timer_window_ &&
          wparam == reinterpret_cast<UINT_PTR>(this)) {
        CheckTime(false);
      }
      if (hwnd == memory_timer_window_ &&
          wparam == reinterpret_cast<UINT_PTR>(&memory_timer_window_)) {
        CheckMemory();
      }
      break;
    case WM_ACTIVATEAPP:
      CheckTime(false);
      CheckMemory();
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
      if (message == WM_DESTROY && hwnd == screen_window_) {
        StopScreen();
      }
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
  config.battery = BoolValue(*map, "battery");
  config.memory = BoolValue(*map, "memory");
  config.screen = BoolValue(*map, "screen");
  config.time = BoolValue(*map, "time");
  config.orientation = BoolValue(*map, "orientation");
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
