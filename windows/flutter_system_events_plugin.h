#ifndef FLUTTER_PLUGIN_FLUTTER_SYSTEM_EVENTS_PLUGIN_H_
#define FLUTTER_PLUGIN_FLUTTER_SYSTEM_EVENTS_PLUGIN_H_

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <map>
#include <memory>
#include <optional>
#include <string>

#include <flutter/encodable_value.h>
#include <flutter/event_stream_handler.h>
#include <flutter/method_channel.h>
#include <flutter/plugin_registrar_windows.h>

namespace flutter_system_events {

class WmiBrightnessWorker;

// Records the native low-memory signal and returns whether it just became set.
bool RecordLowMemoryState(std::optional<bool>& previous, bool low_memory);
flutter::EncodableValue KeyboardEventFromInputPaneHeight(float height);

class FlutterSystemEventsPlugin : public flutter::Plugin {
 public:
  static void RegisterWithRegistrar(flutter::PluginRegistrarWindows *registrar);

  FlutterSystemEventsPlugin();
  explicit FlutterSystemEventsPlugin(flutter::PluginRegistrarWindows *registrar);

  virtual ~FlutterSystemEventsPlugin();

  // Disallow copy and assign.
  FlutterSystemEventsPlugin(const FlutterSystemEventsPlugin&) = delete;
  FlutterSystemEventsPlugin& operator=(const FlutterSystemEventsPlugin&) = delete;

  // Called when a method is called on this plugin's channel from Dart.
  void HandleMethodCall(
      const flutter::MethodCall<flutter::EncodableValue> &method_call,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);

  void SetEventSink(
      std::unique_ptr<flutter::EventSink<flutter::EncodableValue>> events);
  void ClearEventSink();

  // Test-only helper for exercising window messages without a registrar.
  std::optional<LRESULT> HandleWindowProcForTest(HWND hwnd,
                                                 UINT message,
                                                 WPARAM wparam,
                                                 LPARAM lparam);

 private:
  struct KeyboardListener;

  struct EventConfig {
    bool keyboard = true;
    bool lifecycle = true;
    bool network = true;
    bool battery = false;
    bool memory = true;
    bool screen = true;
    bool time = true;
    bool orientation = true;
  };

  struct NetworkSnapshot {
    bool online = false;

    bool operator==(const NetworkSnapshot& other) const {
      return online == other.online;
    }

    bool operator!=(const NetworkSnapshot& other) const {
      return !(*this == other);
    }
  };

  struct TimeZoneSnapshot {
    std::wstring name;
    LONG bias;
    LONG standard_bias;
    LONG daylight_bias;
    bool dynamic_daylight_disabled;

    bool operator==(const TimeZoneSnapshot& other) const;
  };

  void EmitLifecycle(const char *state);
  flutter::EncodableValue CurrentNetwork();
  NetworkSnapshot CurrentNetworkSnapshot();
  void EmitNetwork();
  void StartLifecycle();
  void StartNetwork();
  void StopNetwork();
  void StartKeyboard();
  void StopKeyboard();
  void CheckKeyboard(WPARAM wparam, LPARAM lparam);
  void StartBattery();
  void StopBattery();
  void CheckBattery();
  void StartMemory();
  void StopMemory();
  void CheckMemory();
  void StartScreen();
  void StopScreen();
  void CheckDisplayPower(LPARAM lparam);
  void EmitScreen(const char* change);
  void QueryScreenBrightness(
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  void HandleScreenBrightness(WPARAM token, LPARAM percent);
  void CancelBrightnessQueries();
  bool EnsureBrightnessHook(HWND hwnd);
  void StopBrightnessIfUnused();
  static LRESULT CALLBACK BrightnessWindowProc(HWND hwnd,
                                               UINT message,
                                               WPARAM wparam,
                                               LPARAM lparam,
                                               UINT_PTR subclass_id,
                                               DWORD_PTR reference_data);
  HWND TopLevelWindow() const;
  void StartOrientation();
  void StopOrientation();
  void CheckOrientation(HWND hwnd, bool display_mode_changed);
  void StartTime();
  void StopTime();
  void CheckTime(bool clock_changed);
  void EmitTime(const char* reason);
  static int CurrentLocalDate();
  static std::optional<TimeZoneSnapshot> CurrentTimeZone();
  void StartWindowProc();
  void StopWindowProcIfUnused();
  void StopWindowProc();
  std::optional<LRESULT> HandleWindowProc(HWND hwnd,
                                          UINT message,
                                          WPARAM wparam,
                                          LPARAM lparam);
  EventConfig ParseEventConfig(const flutter::EncodableValue *arguments);

  flutter::PluginRegistrarWindows *registrar_ = nullptr;
  std::optional<int> window_proc_id_;
  EventConfig config_;
  std::optional<NetworkSnapshot> last_network_snapshot_;
  std::unique_ptr<KeyboardListener> keyboard_listener_;
  HPOWERNOTIFY battery_level_notification_ = nullptr;
  HPOWERNOTIFY battery_source_notification_ = nullptr;
  bool battery_monitoring_ = false;
  std::optional<flutter::EncodableValue> last_battery_event_;
  HANDLE low_memory_notification_ = nullptr;
  HWND memory_timer_window_ = nullptr;
  std::optional<bool> last_low_memory_;
  std::unique_ptr<WmiBrightnessWorker> brightness_worker_;
  WPARAM brightness_monitor_token_ = 0;
  HWND brightness_window_ = nullptr;
  std::map<WPARAM,
           std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>>>
      brightness_queries_;
  bool screen_monitoring_ = false;
  HPOWERNOTIFY display_power_notification_ = nullptr;
  HWND screen_window_ = nullptr;
  bool session_notification_registered_ = false;
  std::optional<bool> last_display_power_;
  HMONITOR orientation_monitor_ = nullptr;
  std::optional<std::string> last_orientation_;
  std::optional<int> last_local_date_;
  std::optional<TimeZoneSnapshot> last_time_zone_;
  HWND time_timer_window_ = nullptr;
  std::unique_ptr<flutter::EventSink<flutter::EncodableValue>> events_;
};

class FlutterSystemEventsStreamHandler
    : public flutter::StreamHandler<flutter::EncodableValue> {
 public:
  explicit FlutterSystemEventsStreamHandler(FlutterSystemEventsPlugin *plugin);
  virtual ~FlutterSystemEventsStreamHandler();

 protected:
  std::unique_ptr<flutter::StreamHandlerError<flutter::EncodableValue>>
  OnListenInternal(
      const flutter::EncodableValue *arguments,
      std::unique_ptr<flutter::EventSink<flutter::EncodableValue>> &&events)
      override;

  std::unique_ptr<flutter::StreamHandlerError<flutter::EncodableValue>>
  OnCancelInternal(const flutter::EncodableValue *arguments) override;

 private:
  FlutterSystemEventsPlugin *plugin_;
};

}  // namespace flutter_system_events

#endif  // FLUTTER_PLUGIN_FLUTTER_SYSTEM_EVENTS_PLUGIN_H_
