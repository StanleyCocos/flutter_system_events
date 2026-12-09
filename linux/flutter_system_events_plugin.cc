#include "include/flutter_system_events/flutter_system_events_plugin.h"

#include <flutter_linux/flutter_linux.h>

#include "flutter_system_events_plugin_private.h"

struct _FlutterSystemEventsPlugin {
  GObject parent_instance;
};

G_DEFINE_TYPE(FlutterSystemEventsPlugin, flutter_system_events_plugin, g_object_get_type())

FlMethodResponse* flutter_system_events_plugin_create_response(
    const gchar* method) {
  if (g_strcmp0(method, "initialize") == 0 ||
      g_strcmp0(method, "dispose") == 0) {
    return FL_METHOD_RESPONSE(fl_method_success_response_new(nullptr));
  }
  return FL_METHOD_RESPONSE(fl_method_not_implemented_response_new());
}

static void flutter_system_events_plugin_dispose(GObject* object) {
  G_OBJECT_CLASS(flutter_system_events_plugin_parent_class)->dispose(object);
}

static void flutter_system_events_plugin_class_init(FlutterSystemEventsPluginClass* klass) {
  G_OBJECT_CLASS(klass)->dispose = flutter_system_events_plugin_dispose;
}

static void flutter_system_events_plugin_init(FlutterSystemEventsPlugin* self) {}

static void method_call_cb(FlMethodChannel* channel, FlMethodCall* method_call,
                           gpointer user_data) {
  g_autoptr(FlMethodResponse) response =
      flutter_system_events_plugin_create_response(
          fl_method_call_get_name(method_call));
  fl_method_call_respond(method_call, response, nullptr);
}

void flutter_system_events_plugin_register_with_registrar(FlPluginRegistrar* registrar) {
  FlutterSystemEventsPlugin* plugin = FLUTTER_SYSTEM_EVENTS_PLUGIN(
      g_object_new(flutter_system_events_plugin_get_type(), nullptr));

  g_autoptr(FlStandardMethodCodec) codec = fl_standard_method_codec_new();
  g_autoptr(FlMethodChannel) channel =
      fl_method_channel_new(fl_plugin_registrar_get_messenger(registrar),
                            "flutter_system_events",
                            FL_METHOD_CODEC(codec));
  fl_method_channel_set_method_call_handler(channel, method_call_cb,
                                            g_object_ref(plugin),
                                            g_object_unref);

  g_object_unref(plugin);
}
