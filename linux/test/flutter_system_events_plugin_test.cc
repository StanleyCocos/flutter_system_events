#include <glib/gstdio.h>
#include <gtest/gtest.h>

#include "flutter_system_events_plugin_private.h"
#include "screen_observer.h"
#include "time_observer.h"

namespace flutter_system_events {
namespace test {

static FlutterSystemEventsPlugin *new_plugin() {
  return FLUTTER_SYSTEM_EVENTS_PLUGIN(
      g_object_new(flutter_system_events_plugin_get_type(), nullptr));
}

TEST(FlutterSystemEventsPlugin, AcceptsInitializeAndDispose) {
  g_autoptr(FlutterSystemEventsPlugin) plugin = new_plugin();
  for (const char *method : {"initialize", "dispose"}) {
    g_autoptr(FlMethodResponse) response =
        flutter_system_events_plugin_create_response(plugin, method, nullptr);
    ASSERT_TRUE(FL_IS_METHOD_SUCCESS_RESPONSE(response)) << method;
    FlValue *result = fl_method_success_response_get_result(
        FL_METHOD_SUCCESS_RESPONSE(response));
    EXPECT_EQ(result, nullptr) << method;
  }
}

TEST(FlutterSystemEventsPlugin, ReadsCurrentNetworkWithoutInitializing) {
  g_autoptr(FlutterSystemEventsPlugin) plugin = new_plugin();
  g_autoptr(FlMethodResponse) response =
      flutter_system_events_plugin_create_response(plugin, "currentNetwork",
                                                   nullptr);
  ASSERT_TRUE(FL_IS_METHOD_SUCCESS_RESPONSE(response));
  FlValue *payload = fl_method_success_response_get_result(
      FL_METHOD_SUCCESS_RESPONSE(response));
  ASSERT_EQ(fl_value_get_type(payload), FL_VALUE_TYPE_MAP);
  EXPECT_STREQ(fl_value_get_string(fl_value_lookup_string(payload, "type")),
               "network");
  const bool online =
      g_network_monitor_get_network_available(g_network_monitor_get_default());
  EXPECT_EQ(fl_value_get_bool(fl_value_lookup_string(payload, "online")),
            online);
  EXPECT_STREQ(
      fl_value_get_string(fl_value_lookup_string(payload, "networkType")),
      online ? "other" : "none");
}

TEST(FlutterSystemEventsPlugin, ClassifiesGtkWindowLifecycle) {
  EXPECT_STREQ(flutter_system_events_linux_window_state(TRUE, FALSE, TRUE),
               "resumed");
  EXPECT_STREQ(flutter_system_events_linux_window_state(TRUE, FALSE, FALSE),
               "inactive");
  EXPECT_STREQ(flutter_system_events_linux_window_state(TRUE, TRUE, TRUE),
               "paused");
  EXPECT_STREQ(flutter_system_events_linux_window_state(FALSE, FALSE, TRUE),
               "paused");
}

#if GLIB_CHECK_VERSION(2, 64, 0)
TEST(FlutterSystemEventsPlugin, PreservesMemoryPressureSeverityAndLevel) {
  for (auto level : {G_MEMORY_MONITOR_WARNING_LEVEL_LOW,
                     G_MEMORY_MONITOR_WARNING_LEVEL_MEDIUM,
                     G_MEMORY_MONITOR_WARNING_LEVEL_CRITICAL}) {
    g_autoptr(FlValue) payload =
        flutter_system_events_linux_memory_payload(level);
    EXPECT_STREQ(fl_value_get_string(fl_value_lookup_string(payload, "type")),
                 "memory");
    EXPECT_EQ(fl_value_get_int(fl_value_lookup_string(payload, "level")),
              level);
    EXPECT_STREQ(
        fl_value_get_string(fl_value_lookup_string(payload, "state")),
        level >= G_MEMORY_MONITOR_WARNING_LEVEL_MEDIUM ? "low" : "warning");
  }
}
#endif

TEST(FlutterSystemEventsPlugin, ReportsMonitorAspectAsOrientation) {
  EXPECT_STREQ(flutter_system_events_linux_monitor_orientation(1080, 1920),
               "portraitUp");
  EXPECT_STREQ(flutter_system_events_linux_monitor_orientation(1920, 1080),
               "landscapeLeft");
  EXPECT_STREQ(flutter_system_events_linux_monitor_orientation(1080, 1080),
               "unknown");
  EXPECT_STREQ(flutter_system_events_linux_monitor_orientation(0, 0),
               "unknown");
}

TEST(FlutterSystemEventsPlugin, ReadsOrientationWithoutInitializing) {
  g_autoptr(FlutterSystemEventsPlugin) plugin = new_plugin();
  g_autoptr(FlMethodResponse) response =
      flutter_system_events_plugin_create_response(plugin, "currentOrientation",
                                                   nullptr);
  ASSERT_TRUE(FL_IS_METHOD_SUCCESS_RESPONSE(response));
  FlValue *payload = fl_method_success_response_get_result(
      FL_METHOD_SUCCESS_RESPONSE(response));
  EXPECT_STREQ(fl_value_get_string(fl_value_lookup_string(payload, "type")),
               "orientation");
  EXPECT_STREQ(
      fl_value_get_string(fl_value_lookup_string(payload, "orientation")),
      "unknown");
}

TEST(FlutterSystemEventsPlugin, SchedulesTheNextLocalDateAcrossDst) {
#if GLIB_CHECK_VERSION(2, 68, 0)
  g_autoptr(GTimeZone) zone = g_time_zone_new_identifier("Europe/Berlin");
#else
  g_autoptr(GTimeZone) zone = g_time_zone_new("Europe/Berlin");
#endif
  ASSERT_NE(zone, nullptr);
  g_autoptr(GDateTime) now = g_date_time_new(zone, 2026, 3, 29, 0, 0, 0);
  g_autoptr(GDateTime) midnight =
      flutter_system_events_linux_next_midnight(now, zone);
  ASSERT_NE(midnight, nullptr);
  EXPECT_EQ(g_date_time_get_day_of_month(midnight), 30);
  EXPECT_EQ(g_date_time_get_hour(midnight), 0);
  EXPECT_EQ(g_date_time_difference(midnight, now), 23 * G_TIME_SPAN_HOUR);
}

TEST(FlutterSystemEventsPlugin, ConvertsUPowerDisplayBatteryState) {
  struct Case {
    bool present;
    double percentage;
    guint32 upower_state;
    gint64 level;
    const char *state;
    bool charging;
  };
  const Case cases[] = {
      {true, 24.6, 1, 25, "charging", true},
      {true, 75.2, 2, 75, "discharging", false},
      {true, 100, 4, 100, "full", true},
      {true, 101, 5, -1, "unknown", false},
      {false, 100, 4, -1, "unknown", false},
  };
  for (const auto &expected : cases) {
    g_autoptr(FlValue) payload = flutter_system_events_linux_battery_payload(
        expected.present, expected.percentage, expected.upower_state);
    EXPECT_STREQ(fl_value_get_string(fl_value_lookup_string(payload, "type")),
                 "battery");
    EXPECT_EQ(fl_value_get_int(fl_value_lookup_string(payload, "level")),
              expected.level);
    EXPECT_STREQ(fl_value_get_string(fl_value_lookup_string(payload, "state")),
                 expected.state);
    EXPECT_EQ(fl_value_get_bool(fl_value_lookup_string(payload, "charging")),
              expected.charging);
  }
}

TEST(FlutterSystemEventsPlugin, ReadsAnUnambiguousLinuxBacklight) {
  g_autofree gchar *root =
      g_dir_make_tmp("flutter-backlight-test-XXXXXX", nullptr);
  ASSERT_NE(root, nullptr);
  g_autofree gchar *panel = g_build_filename(root, "panel", nullptr);
  ASSERT_EQ(g_mkdir(panel, 0700), 0);
  g_autofree gchar *brightness = g_build_filename(panel, "brightness", nullptr);
  g_autofree gchar *maximum =
      g_build_filename(panel, "max_brightness", nullptr);
  g_autofree gchar *power = g_build_filename(panel, "bl_power", nullptr);
  EXPECT_TRUE(g_file_set_contents(brightness, "15\n", -1, nullptr));
  EXPECT_TRUE(g_file_set_contents(maximum, "60\n", -1, nullptr));
  EXPECT_TRUE(g_file_set_contents(power, "4\n", -1, nullptr));
  auto sample = read_linux_backlight(root);
  EXPECT_DOUBLE_EQ(sample.brightness, 0.25);
  EXPECT_EQ(sample.power, LinuxBacklightPower::kOff);
  g_free(sample.device);
  g_autofree gchar *second = g_build_filename(root, "second", nullptr);
  EXPECT_EQ(g_mkdir(second, 0700), 0);
  sample = read_linux_backlight(root);
  EXPECT_LT(sample.brightness, 0);
  EXPECT_EQ(sample.power, LinuxBacklightPower::kUnknown);
  g_free(sample.device);

  g_rmdir(second);
  g_remove(brightness);
  g_remove(maximum);
  g_remove(power);
  g_rmdir(panel);
  g_rmdir(root);
}

TEST(FlutterSystemEventsPlugin, RejectsUnsupportedMethods) {
  g_autoptr(FlutterSystemEventsPlugin) plugin = new_plugin();
  for (const char *method : {"currentThermal", "unknown"}) {
    g_autoptr(FlMethodResponse) response =
        flutter_system_events_plugin_create_response(plugin, method, nullptr);
    EXPECT_TRUE(FL_IS_METHOD_NOT_IMPLEMENTED_RESPONSE(response)) << method;
  }
}

}  // namespace test
}  // namespace flutter_system_events
