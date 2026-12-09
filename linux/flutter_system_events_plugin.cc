#include "include/flutter_system_events/flutter_system_events_plugin.h"

#include <flutter_linux/flutter_linux.h>

#include "flutter_system_events_plugin_private.h"

struct _FlutterSystemEventsPlugin {
  GObject parent_instance;

  // The messenger owns the channel. Its handler clears this borrowed pointer
  // when the channel closes.
  FlEventChannel *event_channel;
  gboolean listening;
  GtkWidget *view;  // Weak reference to the Flutter view.
  gboolean lifecycle_enabled;
  GtkWindow *lifecycle_window;  // Weak reference to the view's toplevel.
  const gchar *lifecycle_state;
  gulong hierarchy_handler;

  gboolean network_enabled;
  GNetworkMonitor *network_monitor;
  gulong network_handler;
  gboolean network_online;

#if GLIB_CHECK_VERSION(2, 64, 0)
  gboolean memory_enabled;
  GMemoryMonitor *memory_monitor;
  gulong memory_handler;
#endif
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

const gchar *flutter_system_events_linux_window_state(gboolean mapped,
                                                      gboolean minimized,
                                                      gboolean active) {
  if (!mapped || minimized) {
    return "paused";
  }
  return active ? "resumed" : "inactive";
}

static void set_lifecycle_state(FlutterSystemEventsPlugin *self,
                                const gchar *state) {
  if (g_strcmp0(self->lifecycle_state, state) == 0) {
    return;
  }
  const bool has_baseline = self->lifecycle_state != nullptr;
  self->lifecycle_state = state;
  if (has_baseline) {
    FlValue *payload = event_payload("lifecycle");
    fl_value_set_string_take(payload, "state", fl_value_new_string(state));
    send_event(self, payload);
  }
}

static void update_lifecycle_state(FlutterSystemEventsPlugin *self) {
  GtkWidget *widget = GTK_WIDGET(self->lifecycle_window);
  GdkWindow *window = gtk_widget_get_window(widget);
  const bool minimized = window != nullptr && (gdk_window_get_state(window) &
                                               GDK_WINDOW_STATE_ICONIFIED);
  set_lifecycle_state(self, flutter_system_events_linux_window_state(
                                gtk_widget_get_mapped(widget), minimized,
                                gtk_window_is_active(self->lifecycle_window)));
}

static void lifecycle_mapping_cb(GtkWidget *widget,
                                 FlutterSystemEventsPlugin *self) {
  update_lifecycle_state(self);
}

static void lifecycle_activation_cb(GtkWindow *window, GParamSpec *param,
                                    FlutterSystemEventsPlugin *self) {
  update_lifecycle_state(self);
}

static gboolean lifecycle_window_state_cb(GtkWidget *widget,
                                          GdkEventWindowState *event,
                                          FlutterSystemEventsPlugin *self) {
  set_lifecycle_state(self,
                      flutter_system_events_linux_window_state(
                          gtk_widget_get_mapped(widget),
                          event->new_window_state & GDK_WINDOW_STATE_ICONIFIED,
                          gtk_window_is_active(GTK_WINDOW(widget))));
  return FALSE;
}

static void disconnect_lifecycle_window(FlutterSystemEventsPlugin *self) {
  if (self->lifecycle_window != nullptr) {
    g_signal_handlers_disconnect_by_data(self->lifecycle_window, self);
    g_object_remove_weak_pointer(
        G_OBJECT(self->lifecycle_window),
        reinterpret_cast<gpointer *>(&self->lifecycle_window));
    self->lifecycle_window = nullptr;
  }
}

static void lifecycle_destroy_cb(GtkWidget *widget,
                                 FlutterSystemEventsPlugin *self) {
  set_lifecycle_state(self, "detached");
  disconnect_lifecycle_window(self);
}

static void observe_lifecycle_window(FlutterSystemEventsPlugin *self) {
  GtkWidget *toplevel = gtk_widget_get_toplevel(self->view);
  GtkWindow *window =
      GTK_IS_WINDOW(toplevel) && !gtk_widget_in_destruction(toplevel)
          ? GTK_WINDOW(toplevel)
          : nullptr;
  if (self->lifecycle_window == window) {
    return;
  }
  disconnect_lifecycle_window(self);
  if (window == nullptr) {
    set_lifecycle_state(self, "detached");
    return;
  }

  self->lifecycle_window = window;
  g_object_add_weak_pointer(
      G_OBJECT(window), reinterpret_cast<gpointer *>(&self->lifecycle_window));
  g_signal_connect(window, "notify::is-active",
                   G_CALLBACK(lifecycle_activation_cb), self);
  g_signal_connect_after(window, "map", G_CALLBACK(lifecycle_mapping_cb), self);
  g_signal_connect_after(window, "unmap", G_CALLBACK(lifecycle_mapping_cb),
                         self);
  g_signal_connect(window, "window-state-event",
                   G_CALLBACK(lifecycle_window_state_cb), self);
  g_signal_connect(window, "destroy", G_CALLBACK(lifecycle_destroy_cb), self);
  update_lifecycle_state(self);
}

static void lifecycle_hierarchy_cb(GtkWidget *widget, GtkWidget *old_toplevel,
                                   FlutterSystemEventsPlugin *self) {
  observe_lifecycle_window(self);
}

#if GLIB_CHECK_VERSION(2, 64, 0)
FlValue *flutter_system_events_linux_memory_payload(
    GMemoryMonitorWarningLevel level) {
  FlValue *payload = event_payload("memory");
  const gchar *state =
      level >= G_MEMORY_MONITOR_WARNING_LEVEL_MEDIUM ? "low" : "warning";
  fl_value_set_string_take(payload, "state", fl_value_new_string(state));
  fl_value_set_string_take(payload, "level", fl_value_new_int(level));
  return payload;
}

static void memory_warning_cb(GMemoryMonitor *monitor,
                              GMemoryMonitorWarningLevel level,
                              FlutterSystemEventsPlugin *self) {
  send_event(self, flutter_system_events_linux_memory_payload(level));
}
#endif

static void stop_observers(FlutterSystemEventsPlugin *self) {
  if (self->hierarchy_handler != 0 && self->view != nullptr) {
    g_signal_handler_disconnect(self->view, self->hierarchy_handler);
  }
  self->hierarchy_handler = 0;
  disconnect_lifecycle_window(self);
  self->lifecycle_state = nullptr;

  if (self->network_handler != 0) {
    g_signal_handler_disconnect(self->network_monitor, self->network_handler);
    self->network_handler = 0;
  }
  g_clear_object(&self->network_monitor);

#if GLIB_CHECK_VERSION(2, 64, 0)
  if (self->memory_handler != 0) {
    g_signal_handler_disconnect(self->memory_monitor, self->memory_handler);
    self->memory_handler = 0;
  }
  g_clear_object(&self->memory_monitor);
#endif
}

static void start_observers(FlutterSystemEventsPlugin *self) {
  if (!self->listening) {
    return;
  }

  if (self->lifecycle_enabled && self->view != nullptr) {
    self->hierarchy_handler =
        g_signal_connect(self->view, "hierarchy-changed",
                         G_CALLBACK(lifecycle_hierarchy_cb), self);
    observe_lifecycle_window(self);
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
#if GLIB_CHECK_VERSION(2, 64, 0)
  if (self->memory_enabled) {
    self->memory_monitor = g_memory_monitor_dup_default();
    if (self->memory_monitor != nullptr) {
      self->memory_handler =
          g_signal_connect(self->memory_monitor, "low-memory-warning",
                           G_CALLBACK(memory_warning_cb), self);
    }
  }
#endif
}

FlMethodResponse *flutter_system_events_plugin_create_response(
    FlutterSystemEventsPlugin *self, const gchar *method, FlValue *args) {
  if (g_strcmp0(method, "initialize") == 0) {
    stop_observers(self);
    self->lifecycle_enabled = is_enabled(args, "lifecycle", TRUE);
    self->network_enabled = is_enabled(args, "network", TRUE);
#if GLIB_CHECK_VERSION(2, 64, 0)
    self->memory_enabled = is_enabled(args, "memory", TRUE);
#endif
    start_observers(self);
    return FL_METHOD_RESPONSE(fl_method_success_response_new(nullptr));
  }
  if (g_strcmp0(method, "dispose") == 0) {
    self->lifecycle_enabled = FALSE;
    self->network_enabled = FALSE;
#if GLIB_CHECK_VERSION(2, 64, 0)
    self->memory_enabled = FALSE;
#endif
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
  auto *self = FLUTTER_SYSTEM_EVENTS_PLUGIN(object);
  stop_observers(self);
  if (self->view != nullptr) {
    g_object_remove_weak_pointer(G_OBJECT(self->view),
                                 reinterpret_cast<gpointer *>(&self->view));
    self->view = nullptr;
  }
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
  FlView *view = fl_plugin_registrar_get_view(registrar);
  if (view != nullptr) {
    plugin->view = GTK_WIDGET(view);
    g_object_add_weak_pointer(G_OBJECT(view),
                              reinterpret_cast<gpointer *>(&plugin->view));
  }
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
