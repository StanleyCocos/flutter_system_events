#include <gtest/gtest.h>

#include "flutter_system_events_plugin_private.h"

namespace flutter_system_events {
namespace test {

TEST(FlutterSystemEventsPlugin, AcceptsInitializeAndDispose) {
  for (const char* method : {"initialize", "dispose"}) {
    g_autoptr(FlMethodResponse) response =
        flutter_system_events_plugin_create_response(method);
    ASSERT_TRUE(FL_IS_METHOD_SUCCESS_RESPONSE(response)) << method;
    FlValue* result = fl_method_success_response_get_result(
        FL_METHOD_SUCCESS_RESPONSE(response));
    EXPECT_EQ(result, nullptr) << method;
  }
}

TEST(FlutterSystemEventsPlugin, RejectsUnsupportedMethods) {
  for (const char* method : {"currentNetwork", "currentBattery",
                             "currentOrientation", "currentScreenBrightness",
                             "currentThermal", "unknown"}) {
    g_autoptr(FlMethodResponse) response =
        flutter_system_events_plugin_create_response(method);
    EXPECT_TRUE(FL_IS_METHOD_NOT_IMPLEMENTED_RESPONSE(response)) << method;
  }
}

}  // namespace test
}  // namespace flutter_system_events
