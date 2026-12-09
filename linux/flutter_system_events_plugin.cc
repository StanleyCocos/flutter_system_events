#include "include/flutter_system_events/flutter_system_events_plugin.h"

#include <flutter_linux/flutter_linux.h>

#include "flutter_system_events_plugin_private.h"

struct _FlutterSystemEventsPlugin {
  GObject parent_instance;

  // The messenger owns the channel. Its handler clears this borrowed pointer
  // when the channel closes.
  FlEventChannel *event_channel;
  gboolean listening;
  gboolean network_enabled;
  GNetworkMonitor *network_monitor;
  gulong network_handler;
  gboolean network_online;
};

G_DEFINE_TYPE(FlutterSystemEventsPlugin, flutter_system_events_plugin,
              G_TYPE_OBJECT)

static gboolean is_enabled(FlValue *config, const gchar *key,
                           gboolean default_value) {
  if (config == nullptr || fl_value_get_type(config) != FL_VALUE_TYPE_MAP) {
    return default_value;
  }
  FlValue *value = fl_value_lookup_string(config, key);
  return value != nullptr && fl_value_get_type(value) == FL_VALUE_TYPE_BOOL &&
         fl_value_get_bool(value);
}

static FlValue *event_payload(const gchar *type) {
  FlValue *payload = fl_value_new_map();
  fl_value_set_string_take(payload, "type", fl_value_new_string(type));
  return payload;
}

// Takes ownership of the payload whether or not Dart is listening.
static void send_event(FlutterSystemEventsPlugin *self, FlValue *value) {
  g_autoptr(FlValue) payload = value;
  if (self->listening && self->event_channel != nullptr) {
    fl_event_channel_send(self->event_channel, payload, nullptr, nullptr);
  }
}

static FlValue *network_payload(gboolean online) {
  FlValue *payload = event_payload("network");
  fl_value_set_string_take(payload, "online", fl_value_new_bool(online));
  // GNetworkMonitor does not expose the connection's transport.
  fl_value_set_string_take(payload, "networkType",
                           fl_value_new_string(online ? "other" : "none"));
  return payload;
}

static void network_changed_cb(GNetworkMonitor *monitor, gboolean online,
                               FlutterSystemEventsPlugin *self) {
  if (self->network_online != online) {
    self->network_online = online;
    send_event(self, network_payload(online));
  }
}

static void stop_observers(FlutterSystemEventsPlugin *self) {
  if (self->network_handler != 0) {
    g_signal_handler_disconnect(self->network_monitor, self->network_handler);
    self->network_handler = 0;
  }
  g_clear_object(&self->network_monitor);
}

static void start_observers(FlutterSystemEventsPlugin *self) {
  if (!self->listening) {
    return;
  }

  if (self->network_enabled) {
    self->network_monitor =
        G_NETWORK_MONITOR(g_object_ref(g_network_monitor_get_default()));
    self->network_online =
        g_network_monitor_get_network_available(self->network_monitor);
    self->network_handler =
        g_signal_connect(self->network_monitor, "network-changed",
                         G_CALLBACK(network_changed_cb), self);
  }
}

FlMethodResponse *flutter_system_events_plugin_create_response(
    FlutterSystemEventsPlugin *self, const gchar *method, FlValue *args) {
  if (g_strcmp0(method, "initialize") == 0) {
    stop_observers(self);
    self->network_enabled = is_enabled(args, "network", TRUE);
    start_observers(self);
    return FL_METHOD_RESPONSE(fl_method_success_response_new(nullptr));
  }
  if (g_strcmp0(method, "dispose") == 0) {
    self->network_enabled = FALSE;
    stop_observers(self);
    return FL_METHOD_RESPONSE(fl_method_success_response_new(nullptr));
  }
  if (g_strcmp0(method, "currentNetwork") == 0) {
    g_autoptr(FlValue) payload =
        network_payload(g_network_monitor_get_network_available(
            g_network_monitor_get_default()));
    return FL_METHOD_RESPONSE(fl_method_success_response_new(payload));
  }
  return FL_METHOD_RESPONSE(fl_method_not_implemented_response_new());
}

static void flutter_system_events_plugin_dispose(GObject *object) {
  stop_observers(FLUTTER_SYSTEM_EVENTS_PLUGIN(object));
  G_OBJECT_CLASS(flutter_system_events_plugin_parent_class)->dispose(object);
}

static void flutter_system_events_plugin_class_init(
    FlutterSystemEventsPluginClass *klass) {
  G_OBJECT_CLASS(klass)->dispose = flutter_system_events_plugin_dispose;
}

static void flutter_system_events_plugin_init(FlutterSystemEventsPlugin *self) {
}

static void method_call_cb(FlMethodChannel *channel, FlMethodCall *method_call,
                           gpointer user_data) {
  auto *self = FLUTTER_SYSTEM_EVENTS_PLUGIN(user_data);
  g_autoptr(FlMethodResponse) response =
      flutter_system_events_plugin_create_response(
          self, fl_method_call_get_name(method_call),
          fl_method_call_get_args(method_call));
  fl_method_call_respond(method_call, response, nullptr);
}

static FlMethodErrorResponse *listen_cb(FlEventChannel *channel, FlValue *args,
                                        gpointer user_data) {
  auto *self = FLUTTER_SYSTEM_EVENTS_PLUGIN(user_data);
  if (!self->listening) {
    self->listening = TRUE;
    start_observers(self);
  }
  return nullptr;
}

static FlMethodErrorResponse *cancel_cb(FlEventChannel *channel, FlValue *args,
                                        gpointer user_data) {
  auto *self = FLUTTER_SYSTEM_EVENTS_PLUGIN(user_data);
  self->listening = FALSE;
  stop_observers(self);
  return nullptr;
}

static void event_channel_closed(gpointer user_data) {
  auto *self = FLUTTER_SYSTEM_EVENTS_PLUGIN(user_data);
  self->event_channel = nullptr;
  self->listening = FALSE;
  stop_observers(self);
  g_object_unref(self);
}

void flutter_system_events_plugin_register_with_registrar(
    FlPluginRegistrar *registrar) {
  g_autoptr(FlutterSystemEventsPlugin) plugin = FLUTTER_SYSTEM_EVENTS_PLUGIN(
      g_object_new(flutter_system_events_plugin_get_type(), nullptr));
  FlBinaryMessenger *messenger = fl_plugin_registrar_get_messenger(registrar);
  g_autoptr(FlStandardMethodCodec) codec = fl_standard_method_codec_new();
  g_autoptr(FlMethodChannel) channel = fl_method_channel_new(
      messenger, "flutter_system_events", FL_METHOD_CODEC(codec));
  fl_method_channel_set_method_call_handler(
      channel, method_call_cb, g_object_ref(plugin), g_object_unref);

  g_autoptr(FlEventChannel) event_channel = fl_event_channel_new(
      messenger, "flutter_system_events/events", FL_METHOD_CODEC(codec));
  plugin->event_channel = event_channel;
  fl_event_channel_set_stream_handlers(event_channel, listen_cb, cancel_cb,
                                       g_object_ref(plugin),
                                       event_channel_closed);
}
