#include <flutter/method_call.h>
#include <flutter/method_result_functions.h>
#include <flutter/standard_method_codec.h>
#include <gtest/gtest.h>
#include <windows.h>
#include <wtsapi32.h>

#include <memory>
#include <string>
#include <vector>

#include "flutter_system_events_plugin.h"

namespace flutter_system_events {
namespace test {

class RecordingEventSink : public flutter::EventSink<flutter::EncodableValue> {
 public:
  std::vector<flutter::EncodableValue> events;

 protected:
  void SuccessInternal(const flutter::EncodableValue* event = nullptr) override {
    if (event != nullptr) {
      events.push_back(*event);
    }
  }

  void ErrorInternal(const std::string& error_code,
                     const std::string& error_message,
                     const flutter::EncodableValue* error_details) override {
    (void)error_code;
    (void)error_message;
    (void)error_details;
  }

  void EndOfStreamInternal() override {}
};

TEST(FlutterSystemEventsPlugin, Initialize) {
  FlutterSystemEventsPlugin plugin;
  bool success = false;

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>(
          "initialize", std::make_unique<flutter::EncodableValue>()),
      std::make_unique<flutter::MethodResultFunctions<>>(
          [&success](const flutter::EncodableValue* result) { success = true; },
          nullptr, nullptr));

  EXPECT_TRUE(success);
}

TEST(FlutterSystemEventsPlugin, InitializeWithKeyboardDisabled) {
  FlutterSystemEventsPlugin plugin;
  bool success = false;
  flutter::EncodableMap arguments = {
      {flutter::EncodableValue("keyboard"), flutter::EncodableValue(false)},
  };

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>(
          "initialize",
          std::make_unique<flutter::EncodableValue>(arguments)),
      std::make_unique<flutter::MethodResultFunctions<>>(
          [&success](const flutter::EncodableValue* result) { success = true; },
          nullptr, nullptr));

  EXPECT_TRUE(success);
}

TEST(FlutterSystemEventsPlugin, InitializeAcceptsLifecycleConfig) {
  FlutterSystemEventsPlugin plugin;
  bool success = false;
  flutter::EncodableMap arguments = {
      {flutter::EncodableValue("keyboard"), flutter::EncodableValue(false)},
      {flutter::EncodableValue("lifecycle"), flutter::EncodableValue(true)},
  };

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>(
          "initialize",
          std::make_unique<flutter::EncodableValue>(arguments)),
      std::make_unique<flutter::MethodResultFunctions<>>(
          [&success](const flutter::EncodableValue* result) { success = true; },
          nullptr, nullptr));

  EXPECT_TRUE(success);
}

TEST(FlutterSystemEventsPlugin, InitializeAcceptsNetworkConfig) {
  FlutterSystemEventsPlugin plugin;
  bool success = false;
  flutter::EncodableMap arguments = {
      {flutter::EncodableValue("keyboard"), flutter::EncodableValue(false)},
      {flutter::EncodableValue("lifecycle"), flutter::EncodableValue(false)},
      {flutter::EncodableValue("network"), flutter::EncodableValue(true)},
  };

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>(
          "initialize",
          std::make_unique<flutter::EncodableValue>(arguments)),
      std::make_unique<flutter::MethodResultFunctions<>>(
          [&success](const flutter::EncodableValue* result) { success = true; },
          nullptr, nullptr));

  EXPECT_TRUE(success);
}

TEST(FlutterSystemEventsPlugin, InitializeWithNetworkDoesNotEmitInitialEvent) {
  FlutterSystemEventsPlugin plugin;
  auto events = std::make_unique<RecordingEventSink>();
  auto* recorded_events = events.get();
  plugin.SetEventSink(std::move(events));
  bool success = false;
  flutter::EncodableMap arguments = {
      {flutter::EncodableValue("keyboard"), flutter::EncodableValue(false)},
      {flutter::EncodableValue("lifecycle"), flutter::EncodableValue(false)},
      {flutter::EncodableValue("network"), flutter::EncodableValue(true)},
  };

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>(
          "initialize",
          std::make_unique<flutter::EncodableValue>(arguments)),
      std::make_unique<flutter::MethodResultFunctions<>>(
          [&success](const flutter::EncodableValue* result) { success = true; },
          nullptr, nullptr));

  EXPECT_TRUE(success);
  EXPECT_TRUE(recorded_events->events.empty());
}

TEST(FlutterSystemEventsPlugin, InitializeWithKeyboardDoesNotEmitHiddenEvent) {
  FlutterSystemEventsPlugin plugin;
  auto events = std::make_unique<RecordingEventSink>();
  auto* recorded_events = events.get();
  plugin.SetEventSink(std::move(events));
  bool success = false;
  flutter::EncodableMap arguments = {
      {flutter::EncodableValue("keyboard"), flutter::EncodableValue(true)},
      {flutter::EncodableValue("lifecycle"), flutter::EncodableValue(false)},
      {flutter::EncodableValue("network"), flutter::EncodableValue(false)},
  };

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>(
          "initialize",
          std::make_unique<flutter::EncodableValue>(arguments)),
      std::make_unique<flutter::MethodResultFunctions<>>(
          [&success](const flutter::EncodableValue* result) { success = true; },
          nullptr, nullptr));

  EXPECT_TRUE(success);
  EXPECT_TRUE(recorded_events->events.empty());
}

TEST(FlutterSystemEventsPlugin, WindowNetworkMessagesDoNotEmitUnchangedEvent) {
  FlutterSystemEventsPlugin plugin;
  auto events = std::make_unique<RecordingEventSink>();
  auto* recorded_events = events.get();
  plugin.SetEventSink(std::move(events));
  bool success = false;
  flutter::EncodableMap arguments = {
      {flutter::EncodableValue("keyboard"), flutter::EncodableValue(false)},
      {flutter::EncodableValue("lifecycle"), flutter::EncodableValue(false)},
      {flutter::EncodableValue("network"), flutter::EncodableValue(true)},
  };

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>(
          "initialize",
          std::make_unique<flutter::EncodableValue>(arguments)),
      std::make_unique<flutter::MethodResultFunctions<>>(
          [&success](const flutter::EncodableValue* result) { success = true; },
          nullptr, nullptr));
  plugin.HandleWindowProcForTest(nullptr, WM_DEVICECHANGE, 0, 0);
  plugin.HandleWindowProcForTest(nullptr, WM_SETTINGCHANGE, 0, 0);

  EXPECT_TRUE(success);
  EXPECT_TRUE(recorded_events->events.empty());
}

TEST(FlutterSystemEventsPlugin, CurrentNetworkReturnsNetworkEvent) {
  FlutterSystemEventsPlugin plugin;
  bool success = false;

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>(
          "currentNetwork", std::make_unique<flutter::EncodableValue>()),
      std::make_unique<flutter::MethodResultFunctions<>>(
          [&success](const flutter::EncodableValue* result) {
            success = true;
            const auto* event = std::get_if<flutter::EncodableMap>(result);
            ASSERT_NE(event, nullptr);
            EXPECT_EQ(event->at(flutter::EncodableValue("type")),
                      flutter::EncodableValue("network"));
            EXPECT_TRUE(event->find(flutter::EncodableValue("online")) !=
                        event->end());
            EXPECT_TRUE(event->find(flutter::EncodableValue("networkType")) !=
                        event->end());
          },
          nullptr, nullptr));

  EXPECT_TRUE(success);
}

TEST(FlutterSystemEventsPlugin, WindowMessagesEmitLifecycleEventsWhenEnabled) {
  FlutterSystemEventsPlugin plugin;
  auto events = std::make_unique<RecordingEventSink>();
  auto* recorded_events = events.get();
  plugin.SetEventSink(std::move(events));
  const auto initialize = [&plugin](bool enabled) {
    bool success = false;
    flutter::EncodableMap arguments = {
        {flutter::EncodableValue("lifecycle"), flutter::EncodableValue(enabled)},
    };
    plugin.HandleMethodCall(
        flutter::MethodCall<flutter::EncodableValue>(
            "initialize", std::make_unique<flutter::EncodableValue>(arguments)),
        std::make_unique<flutter::MethodResultFunctions<>>(
            [&success](const flutter::EncodableValue*) { success = true; },
            nullptr, nullptr));
    EXPECT_TRUE(success);
  };

  initialize(true);
  plugin.HandleWindowProcForTest(nullptr, WM_ACTIVATEAPP, TRUE, 0);
  plugin.HandleWindowProcForTest(nullptr, WM_ACTIVATEAPP, FALSE, 0);
  plugin.HandleWindowProcForTest(nullptr, WM_SIZE, SIZE_RESTORED, 0);
  plugin.HandleWindowProcForTest(nullptr, WM_SIZE, SIZE_MINIMIZED, 0);
  plugin.HandleWindowProcForTest(nullptr, WM_CLOSE, 0, 0);

  const std::vector<std::string> states = {"resumed", "inactive", "paused",
                                           "detached"};
  ASSERT_EQ(recorded_events->events.size(), states.size());
  for (size_t i = 0; i < states.size(); ++i) {
    const auto* event =
        std::get_if<flutter::EncodableMap>(&recorded_events->events[i]);
    ASSERT_NE(event, nullptr);
    EXPECT_EQ(event->at(flutter::EncodableValue("type")),
              flutter::EncodableValue("lifecycle"));
    EXPECT_EQ(event->at(flutter::EncodableValue("state")),
              flutter::EncodableValue(states[i]));
  }

  initialize(false);
  plugin.HandleWindowProcForTest(nullptr, WM_ACTIVATEAPP, TRUE, 0);
  EXPECT_EQ(recorded_events->events.size(), states.size());
}

TEST(FlutterSystemEventsPlugin, TimeBroadcastRequiresEnabledListener) {
  FlutterSystemEventsPlugin plugin;
  auto events = std::make_unique<RecordingEventSink>();
  auto* recorded_events = events.get();
  plugin.SetEventSink(std::move(events));
  const auto configure = [&plugin](bool enabled) {
    const flutter::EncodableMap arguments = {
        {flutter::EncodableValue("time"), flutter::EncodableValue(enabled)},
    };
    plugin.HandleMethodCall(
        flutter::MethodCall<flutter::EncodableValue>(
            "initialize", std::make_unique<flutter::EncodableValue>(arguments)),
        std::make_unique<flutter::MethodResultFunctions<>>(nullptr, nullptr,
                                                         nullptr));
  };

  configure(true);
  plugin.HandleWindowProcForTest(nullptr, WM_SETTINGCHANGE, 0, 0);
  ASSERT_TRUE(recorded_events->events.empty());
  plugin.HandleWindowProcForTest(nullptr, WM_TIMECHANGE, 0, 0);
  ASSERT_EQ(recorded_events->events.size(), 1u);
  const auto* event =
      std::get_if<flutter::EncodableMap>(&recorded_events->events.front());
  ASSERT_NE(event, nullptr);
  EXPECT_EQ(event->at(flutter::EncodableValue("type")),
            flutter::EncodableValue("time"));
  EXPECT_EQ(event->at(flutter::EncodableValue("reason")),
            flutter::EncodableValue("timeChanged"));

  configure(false);
  plugin.HandleWindowProcForTest(nullptr, WM_TIMECHANGE, 0, 0);
  EXPECT_EQ(recorded_events->events.size(), 1u);

  configure(true);
  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>("dispose", nullptr),
      std::make_unique<flutter::MethodResultFunctions<>>(nullptr, nullptr,
                                                       nullptr));
  plugin.HandleWindowProcForTest(nullptr, WM_TIMECHANGE, 0, 0);
  EXPECT_EQ(recorded_events->events.size(), 1u);
}

TEST(FlutterSystemEventsPlugin, CurrentOrientationReturnsOrientationEvent) {
  FlutterSystemEventsPlugin plugin;
  bool success = false;

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>("currentOrientation",
                                                  nullptr),
      std::make_unique<flutter::MethodResultFunctions<>>(
          [&success](const flutter::EncodableValue* result) {
            success = true;
            const auto* event = std::get_if<flutter::EncodableMap>(result);
            ASSERT_NE(event, nullptr);
            EXPECT_EQ(event->at(flutter::EncodableValue("type")),
                      flutter::EncodableValue("orientation"));
            const auto& orientation =
                event->at(flutter::EncodableValue("orientation"));
            EXPECT_TRUE(orientation == flutter::EncodableValue("portraitUp") ||
                        orientation == flutter::EncodableValue("portraitDown") ||
                        orientation == flutter::EncodableValue("landscapeLeft") ||
                        orientation == flutter::EncodableValue("landscapeRight") ||
                        orientation == flutter::EncodableValue("unknown"));
          },
          nullptr, nullptr));

  EXPECT_TRUE(success);
}

TEST(FlutterSystemEventsPlugin, DisplayMessageDoesNotEmitUnchangedOrientation) {
  FlutterSystemEventsPlugin plugin;
  auto events = std::make_unique<RecordingEventSink>();
  auto* recorded_events = events.get();
  plugin.SetEventSink(std::move(events));
  const flutter::EncodableMap arguments = {
      {flutter::EncodableValue("orientation"), flutter::EncodableValue(true)},
  };
  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>(
          "initialize", std::make_unique<flutter::EncodableValue>(arguments)),
      std::make_unique<flutter::MethodResultFunctions<>>(nullptr, nullptr,
                                                       nullptr));

  plugin.HandleWindowProcForTest(nullptr, WM_DISPLAYCHANGE, 0, 0);
  EXPECT_TRUE(recorded_events->events.empty());
}

TEST(FlutterSystemEventsPlugin, CurrentBatteryReturnsBatteryEvent) {
  FlutterSystemEventsPlugin plugin;
  bool success = false;

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>("currentBattery", nullptr),
      std::make_unique<flutter::MethodResultFunctions<>>(
          [&success](const flutter::EncodableValue* result) {
            success = true;
            const auto* event = std::get_if<flutter::EncodableMap>(result);
            ASSERT_NE(event, nullptr);
            EXPECT_EQ(event->at(flutter::EncodableValue("type")),
                      flutter::EncodableValue("battery"));
            const int level =
                std::get<int>(event->at(flutter::EncodableValue("level")));
            EXPECT_GE(level, -1);
            EXPECT_LE(level, 100);
            const auto& state =
                event->at(flutter::EncodableValue("state"));
            const bool charging = std::get<bool>(
                event->at(flutter::EncodableValue("charging")));
            EXPECT_EQ(charging,
                      state == flutter::EncodableValue("charging") ||
                          state == flutter::EncodableValue("full"));
          },
          nullptr, nullptr));

  EXPECT_TRUE(success);
}

TEST(FlutterSystemEventsPlugin, MemoryWarningRequiresTransitionToLowMemory) {
  std::optional<bool> previous;
  EXPECT_FALSE(RecordLowMemoryState(previous, true));
  EXPECT_FALSE(RecordLowMemoryState(previous, true));
  EXPECT_FALSE(RecordLowMemoryState(previous, false));
  EXPECT_TRUE(RecordLowMemoryState(previous, true));
  EXPECT_FALSE(RecordLowMemoryState(previous, true));
}

TEST(FlutterSystemEventsPlugin, SessionUnlockRequiresEnabledScreenListener) {
  FlutterSystemEventsPlugin plugin;
  auto events = std::make_unique<RecordingEventSink>();
  auto* recorded_events = events.get();
  plugin.SetEventSink(std::move(events));
  const flutter::EncodableMap arguments = {
      {flutter::EncodableValue("screen"), flutter::EncodableValue(true)},
  };
  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>(
          "initialize", std::make_unique<flutter::EncodableValue>(arguments)),
      std::make_unique<flutter::MethodResultFunctions<>>(nullptr, nullptr,
                                                       nullptr));

  plugin.HandleWindowProcForTest(nullptr, WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK,
                                 0);
  EXPECT_TRUE(recorded_events->events.empty());
  plugin.HandleWindowProcForTest(nullptr, WM_WTSSESSION_CHANGE,
                                 WTS_SESSION_UNLOCK, 0);
  ASSERT_EQ(recorded_events->events.size(), 1u);
  const auto& event =
      std::get<flutter::EncodableMap>(recorded_events->events.front());
  EXPECT_EQ(event.at(flutter::EncodableValue("type")),
            flutter::EncodableValue("screen"));
  EXPECT_EQ(event.at(flutter::EncodableValue("change")),
            flutter::EncodableValue("unlocked"));

  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>("dispose", nullptr),
      std::make_unique<flutter::MethodResultFunctions<>>(nullptr, nullptr,
                                                       nullptr));
  plugin.HandleWindowProcForTest(nullptr, WM_WTSSESSION_CHANGE,
                                 WTS_SESSION_UNLOCK, 0);
  EXPECT_EQ(recorded_events->events.size(), 1u);
}

TEST(FlutterSystemEventsPlugin, KeyboardPayloadUsesInputPaneOcclusionInDips) {
  const auto showing = KeyboardEventFromInputPaneHeight(142.5F);
  const auto& event = std::get<flutter::EncodableMap>(showing);
  EXPECT_EQ(event.at(flutter::EncodableValue("type")),
            flutter::EncodableValue("keyboard"));
  EXPECT_EQ(event.at(flutter::EncodableValue("visible")),
            flutter::EncodableValue(true));
  EXPECT_EQ(event.at(flutter::EncodableValue("height")),
            flutter::EncodableValue(142.5));

  const auto hiding = KeyboardEventFromInputPaneHeight(-1.0F);
  const auto& hidden = std::get<flutter::EncodableMap>(hiding);
  EXPECT_EQ(hidden.at(flutter::EncodableValue("visible")),
            flutter::EncodableValue(false));
  EXPECT_EQ(hidden.at(flutter::EncodableValue("height")),
            flutter::EncodableValue(0.0));
}

TEST(FlutterSystemEventsPlugin, BrightnessQueryWithoutVideoProviderIsUnavailable) {
  FlutterSystemEventsPlugin plugin;
  bool unavailable = false;
  plugin.HandleMethodCall(
      flutter::MethodCall<flutter::EncodableValue>("currentScreenBrightness",
                                                  nullptr),
      std::make_unique<flutter::MethodResultFunctions<>>(
          nullptr,
          [&unavailable](const std::string& code, const std::string& message,
                         const flutter::EncodableValue*) {
            unavailable = code == "unavailable";
          },
          nullptr));
  EXPECT_TRUE(unavailable);
}

TEST(FlutterSystemEventsPlugin, UnsupportedMethodsReturnNotImplemented) {
  FlutterSystemEventsPlugin plugin;
  for (const char* method : {"currentThermal", "unknown"}) {
    bool not_implemented = false;
    plugin.HandleMethodCall(
        flutter::MethodCall<flutter::EncodableValue>(
            method, std::make_unique<flutter::EncodableValue>()),
        std::make_unique<flutter::MethodResultFunctions<>>(
            nullptr, nullptr, [&not_implemented]() { not_implemented = true; }));
    EXPECT_TRUE(not_implemented) << method;
  }
}

}  // namespace test
}  // namespace flutter_system_events
