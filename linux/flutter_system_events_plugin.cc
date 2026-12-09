#include "include/flutter_system_events/flutter_system_events_plugin.h"

#include <flutter_linux/flutter_linux.h>

#include <cmath>

#include "flutter_system_events_plugin_private.h"
#include "screen_observer.h"
#include "time_observer.h"

struct _FlutterSystemEventsPlugin {
  GObject parent_instance;

  // The messenger owns the channel. Its handler clears this borrowed pointer
  // when the channel closes.
  FlEventChannel *event_channel;
  gboolean listening;
  GtkWidget *view;  // Weak reference to the Flutter view.
  gboolean lifecycle_enabled;
  GtkWindow *lifecycle_window;  // Weak reference to the view's toplevel.
  gulong lifecycle_window_handlers[5];
  const gchar *lifecycle_state;
  gulong hierarchy_handler;

#if GTK_CHECK_VERSION(3, 22, 0)
  gboolean orientation_enabled;
  const gchar *orientation;
  GtkWidget *orientation_window;  // Weak reference to the view's toplevel.
  gulong orientation_configure_handler;
  gulong orientation_hierarchy_handler;
  gulong orientation_view_screen_handler;
  GdkScreen *orientation_screen;
  gulong orientation_monitors_handler;
#endif

  gboolean battery_enabled;
  GCancellable *battery_request;
  GDBusProxy *battery_proxy;
  FlValue *battery_value;

  gboolean screen_enabled;
  ScreenObserver *screen_observer;

  gboolean time_enabled;
  TimeObserver *time_observer;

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
    for (gulong handler : self->lifecycle_window_handlers) {
      g_signal_handler_disconnect(self->lifecycle_window, handler);
    }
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
  self->lifecycle_window_handlers[0] = g_signal_connect(
      window, "notify::is-active", G_CALLBACK(lifecycle_activation_cb), self);
  self->lifecycle_window_handlers[1] = g_signal_connect_after(
      window, "map", G_CALLBACK(lifecycle_mapping_cb), self);
  self->lifecycle_window_handlers[2] = g_signal_connect_after(
      window, "unmap", G_CALLBACK(lifecycle_mapping_cb), self);
  self->lifecycle_window_handlers[3] =
      g_signal_connect(window, "window-state-event",
                       G_CALLBACK(lifecycle_window_state_cb), self);
  self->lifecycle_window_handlers[4] = g_signal_connect(
      window, "destroy", G_CALLBACK(lifecycle_destroy_cb), self);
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

const gchar *flutter_system_events_linux_monitor_orientation(gint width,
                                                             gint height) {
  if (width <= 0 || height <= 0 || width == height) {
    return "unknown";
  }
  // GDK 3 exposes the oriented monitor geometry but not its rotation angle.
  return width > height ? "landscapeLeft" : "portraitUp";
}

static FlValue *orientation_payload(const gchar *orientation) {
  FlValue *payload = event_payload("orientation");
  fl_value_set_string_take(payload, "orientation",
                           fl_value_new_string(orientation));
  return payload;
}

static const gchar *read_orientation(GtkWidget *view) {
#if GTK_CHECK_VERSION(3, 22, 0)
  GdkDisplay *display = view != nullptr ? gtk_widget_get_display(view)
                                        : gdk_display_get_default();
  if (display != nullptr && gdk_display_get_n_monitors(display) > 0) {
    GtkWidget *toplevel =
        view != nullptr ? gtk_widget_get_toplevel(view) : nullptr;
    GdkWindow *window =
        toplevel != nullptr ? gtk_widget_get_window(toplevel) : nullptr;
    GdkMonitor *monitor =
        window != nullptr ? gdk_display_get_monitor_at_window(display, window)
                          : gdk_display_get_primary_monitor(display);
    if (monitor == nullptr) {
      monitor = gdk_display_get_monitor(display, 0);
    }
    if (monitor != nullptr) {
      GdkRectangle geometry;
      gdk_monitor_get_geometry(monitor, &geometry);
      return flutter_system_events_linux_monitor_orientation(geometry.width,
                                                             geometry.height);
    }
  }
#endif
  return "unknown";
}

#if GTK_CHECK_VERSION(3, 22, 0)
static void update_orientation(FlutterSystemEventsPlugin *self) {
  const gchar *orientation = read_orientation(self->view);
  if (g_strcmp0(self->orientation, orientation) == 0) {
    return;
  }
  const bool has_baseline = self->orientation != nullptr;
  self->orientation = orientation;
  if (has_baseline) {
    send_event(self, orientation_payload(orientation));
  }
}

static gboolean orientation_configure_cb(GtkWidget *widget,
                                         GdkEventConfigure *event,
                                         FlutterSystemEventsPlugin *self) {
  update_orientation(self);
  return FALSE;
}

static void orientation_monitors_cb(GdkScreen *screen,
                                    FlutterSystemEventsPlugin *self) {
  update_orientation(self);
}

static void disconnect_orientation_window(FlutterSystemEventsPlugin *self) {
  if (self->orientation_window != nullptr) {
    g_signal_handler_disconnect(self->orientation_window,
                                self->orientation_configure_handler);
    g_object_remove_weak_pointer(
        G_OBJECT(self->orientation_window),
        reinterpret_cast<gpointer *>(&self->orientation_window));
    self->orientation_window = nullptr;
  }
  self->orientation_configure_handler = 0;
}

static void disconnect_orientation_screen(FlutterSystemEventsPlugin *self) {
  if (self->orientation_screen != nullptr) {
    g_signal_handler_disconnect(self->orientation_screen,
                                self->orientation_monitors_handler);
    g_clear_object(&self->orientation_screen);
  }
  self->orientation_monitors_handler = 0;
}

static void observe_orientation_target(FlutterSystemEventsPlugin *self) {
  GdkScreen *screen = self->view != nullptr ? gtk_widget_get_screen(self->view)
                                            : gdk_screen_get_default();
  if (screen != self->orientation_screen) {
    disconnect_orientation_screen(self);
    if (screen != nullptr) {
      self->orientation_screen = GDK_SCREEN(g_object_ref(screen));
      self->orientation_monitors_handler =
          g_signal_connect(screen, "monitors-changed",
                           G_CALLBACK(orientation_monitors_cb), self);
    }
  }

  GtkWidget *toplevel =
      self->view != nullptr ? gtk_widget_get_toplevel(self->view) : nullptr;
  GtkWidget *window = GTK_IS_WINDOW(toplevel) ? toplevel : nullptr;
  if (window != self->orientation_window) {
    disconnect_orientation_window(self);
    if (window != nullptr) {
      self->orientation_window = window;
      g_object_add_weak_pointer(
          G_OBJECT(window),
          reinterpret_cast<gpointer *>(&self->orientation_window));
      self->orientation_configure_handler =
          g_signal_connect(window, "configure-event",
                           G_CALLBACK(orientation_configure_cb), self);
    }
  }
  update_orientation(self);
}

static void orientation_hierarchy_cb(GtkWidget *widget, GtkWidget *old_toplevel,
                                     FlutterSystemEventsPlugin *self) {
  observe_orientation_target(self);
}

static void orientation_view_screen_cb(GtkWidget *widget, GdkScreen *old_screen,
                                       FlutterSystemEventsPlugin *self) {
  observe_orientation_target(self);
}

static void stop_orientation(FlutterSystemEventsPlugin *self) {
  if (self->view != nullptr && self->orientation_hierarchy_handler != 0) {
    g_signal_handler_disconnect(self->view,
                                self->orientation_hierarchy_handler);
    g_signal_handler_disconnect(self->view,
                                self->orientation_view_screen_handler);
  }
  self->orientation_hierarchy_handler = 0;
  self->orientation_view_screen_handler = 0;
  disconnect_orientation_window(self);
  disconnect_orientation_screen(self);
  self->orientation = nullptr;
}

static void start_orientation(FlutterSystemEventsPlugin *self) {
  if (self->view != nullptr) {
    self->orientation_hierarchy_handler =
        g_signal_connect(self->view, "hierarchy-changed",
                         G_CALLBACK(orientation_hierarchy_cb), self);
    self->orientation_view_screen_handler =
        g_signal_connect(self->view, "screen-changed",
                         G_CALLBACK(orientation_view_screen_cb), self);
  }
  observe_orientation_target(self);
}
#endif

static constexpr char kUPowerName[] = "org.freedesktop.UPower";
static constexpr char kUPowerDisplayDevice[] =
    "/org/freedesktop/UPower/devices/DisplayDevice";
static constexpr char kUPowerDeviceInterface[] =
    "org.freedesktop.UPower.Device";

FlValue *flutter_system_events_linux_battery_payload(gboolean present,
                                                     gdouble percentage,
                                                     guint32 state) {
  const gchar *status = "unknown";
  if (present) {
    switch (state) {
      case 1:  // Charging.
        status = "charging";
        break;
      case 2:  // Discharging.
        status = "discharging";
        break;
      case 4:  // Fully charged.
        status = "full";
        break;
    }
  }
  const int level = present && percentage >= 0 && percentage <= 100
                        ? static_cast<int>(std::lround(percentage))
                        : -1;
  FlValue *payload = event_payload("battery");
  fl_value_set_string_take(payload, "level", fl_value_new_int(level));
  fl_value_set_string_take(payload, "state", fl_value_new_string(status));
  fl_value_set_string_take(
      payload, "charging",
      fl_value_new_bool(present && (state == 1 || state == 4)));
  return payload;
}

static FlValue *read_battery(GDBusProxy *proxy) {
  g_autofree gchar *owner =
      proxy != nullptr ? g_dbus_proxy_get_name_owner(proxy) : nullptr;
  if (owner == nullptr) {
    return flutter_system_events_linux_battery_payload(FALSE, -1, 0);
  }

  g_autoptr(GVariant) present =
      g_dbus_proxy_get_cached_property(proxy, "IsPresent");
  g_autoptr(GVariant) percentage =
      g_dbus_proxy_get_cached_property(proxy, "Percentage");
  g_autoptr(GVariant) state = g_dbus_proxy_get_cached_property(proxy, "State");
  return flutter_system_events_linux_battery_payload(
      present != nullptr &&
          g_variant_is_of_type(present, G_VARIANT_TYPE_BOOLEAN) &&
          g_variant_get_boolean(present),
      percentage != nullptr &&
              g_variant_is_of_type(percentage, G_VARIANT_TYPE_DOUBLE)
          ? g_variant_get_double(percentage)
          : -1,
      state != nullptr && g_variant_is_of_type(state, G_VARIANT_TYPE_UINT32)
          ? g_variant_get_uint32(state)
          : 0);
}

static void new_battery_proxy(GCancellable *cancellable,
                              GAsyncReadyCallback callback,
                              gpointer user_data) {
  g_dbus_proxy_new_for_bus(G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, nullptr,
                           kUPowerName, kUPowerDisplayDevice,
                           kUPowerDeviceInterface, cancellable, callback,
                           user_data);
}

static void current_battery_ready(GObject *source, GAsyncResult *result,
                                  gpointer user_data) {
  g_autoptr(FlMethodCall) call = FL_METHOD_CALL(user_data);
  g_autoptr(GDBusProxy) proxy =
      g_dbus_proxy_new_for_bus_finish(result, nullptr);
  g_autoptr(FlValue) payload = read_battery(proxy);
  fl_method_call_respond_success(call, payload, nullptr);
}

static void update_battery(FlutterSystemEventsPlugin *self) {
  g_autoptr(FlValue) payload = read_battery(self->battery_proxy);
  if (!fl_value_equal(self->battery_value, payload)) {
    fl_value_unref(self->battery_value);
    self->battery_value = fl_value_ref(payload);
    send_event(self, g_steal_pointer(&payload));
  }
}

static void battery_properties_cb(GDBusProxy *proxy, GVariant *changed,
                                  const gchar *const *invalidated,
                                  FlutterSystemEventsPlugin *self) {
  update_battery(self);
}

static void battery_owner_cb(GDBusProxy *proxy, GParamSpec *param,
                             FlutterSystemEventsPlugin *self) {
  update_battery(self);
}

struct BatteryRequest {
  GWeakRef plugin;
  GCancellable *cancellable;
};

static void battery_observer_ready(GObject *source, GAsyncResult *result,
                                   gpointer user_data) {
  auto *request = static_cast<BatteryRequest *>(user_data);
  g_autoptr(FlutterSystemEventsPlugin) self =
      FLUTTER_SYSTEM_EVENTS_PLUGIN(g_weak_ref_get(&request->plugin));
  g_autoptr(GCancellable) cancellable = request->cancellable;
  g_weak_ref_clear(&request->plugin);
  g_free(request);

  g_autoptr(GDBusProxy) proxy =
      g_dbus_proxy_new_for_bus_finish(result, nullptr);
  if (self == nullptr || self->battery_request != cancellable) {
    return;
  }
  g_clear_object(&self->battery_request);
  if (proxy == nullptr) {
    return;
  }
  self->battery_proxy = G_DBUS_PROXY(g_steal_pointer(&proxy));
  self->battery_value = read_battery(self->battery_proxy);
  g_signal_connect(self->battery_proxy, "g-properties-changed",
                   G_CALLBACK(battery_properties_cb), self);
  g_signal_connect(self->battery_proxy, "notify::g-name-owner",
                   G_CALLBACK(battery_owner_cb), self);
}

static void start_battery(FlutterSystemEventsPlugin *self) {
  self->battery_request = g_cancellable_new();
  auto *request = g_new0(BatteryRequest, 1);
  g_weak_ref_init(&request->plugin, G_OBJECT(self));
  request->cancellable = G_CANCELLABLE(g_object_ref(self->battery_request));
  new_battery_proxy(self->battery_request, battery_observer_ready, request);
}

static void stop_battery(FlutterSystemEventsPlugin *self) {
  if (self->battery_request != nullptr) {
    g_cancellable_cancel(self->battery_request);
    g_clear_object(&self->battery_request);
  }
  if (self->battery_proxy != nullptr) {
    g_signal_handlers_disconnect_by_data(self->battery_proxy, self);
    g_clear_object(&self->battery_proxy);
  }
  g_clear_pointer(&self->battery_value, fl_value_unref);
}

static FlValue *screen_payload(const gchar *change, gdouble brightness) {
  FlValue *payload = event_payload("screen");
  fl_value_set_string_take(payload, "change", fl_value_new_string(change));
  if (g_strcmp0(change, "brightness") == 0) {
    fl_value_set_string_take(payload, "brightness",
                             fl_value_new_float(brightness));
  }
  return payload;
}

static void screen_event_cb(const gchar *change, gdouble brightness,
                            gpointer user_data) {
  send_event(FLUTTER_SYSTEM_EVENTS_PLUGIN(user_data),
             screen_payload(change, brightness));
}

static void time_event_cb(const gchar *reason, gpointer user_data) {
  FlValue *payload = event_payload("time");
  fl_value_set_string_take(payload, "reason", fl_value_new_string(reason));
  send_event(FLUTTER_SYSTEM_EVENTS_PLUGIN(user_data), payload);
}

static void stop_observers(FlutterSystemEventsPlugin *self) {
  stop_battery(self);
  g_clear_pointer(&self->screen_observer, screen_observer_free);
  g_clear_pointer(&self->time_observer, time_observer_free);
#if GTK_CHECK_VERSION(3, 22, 0)
  stop_orientation(self);
#endif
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

#if GTK_CHECK_VERSION(3, 22, 0)
  if (self->orientation_enabled) {
    start_orientation(self);
  }
#endif

  if (self->lifecycle_enabled && self->view != nullptr) {
    self->hierarchy_handler =
        g_signal_connect(self->view, "hierarchy-changed",
                         G_CALLBACK(lifecycle_hierarchy_cb), self);
    observe_lifecycle_window(self);
  }

  if (self->screen_enabled) {
    self->screen_observer = screen_observer_new(screen_event_cb, self);
  }

  if (self->battery_enabled) {
    start_battery(self);
  }

  if (self->time_enabled) {
    self->time_observer = time_observer_new(time_event_cb, self);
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
#if GTK_CHECK_VERSION(3, 22, 0)
    self->orientation_enabled = is_enabled(args, "orientation", TRUE);
#endif
    self->network_enabled = is_enabled(args, "network", TRUE);
    self->time_enabled = is_enabled(args, "time", TRUE);
    self->battery_enabled = is_enabled(args, "battery", FALSE);
    self->screen_enabled = is_enabled(args, "screen", TRUE);
#if GLIB_CHECK_VERSION(2, 64, 0)
    self->memory_enabled = is_enabled(args, "memory", TRUE);
#endif
    start_observers(self);
    return FL_METHOD_RESPONSE(fl_method_success_response_new(nullptr));
  }
  if (g_strcmp0(method, "dispose") == 0) {
    self->lifecycle_enabled = FALSE;
#if GTK_CHECK_VERSION(3, 22, 0)
    self->orientation_enabled = FALSE;
#endif
    self->network_enabled = FALSE;
    self->time_enabled = FALSE;
    self->battery_enabled = FALSE;
    self->screen_enabled = FALSE;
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
  if (g_strcmp0(method, "currentOrientation") == 0) {
    g_autoptr(FlValue) payload =
        orientation_payload(read_orientation(self->view));
    return FL_METHOD_RESPONSE(fl_method_success_response_new(payload));
  }
  if (g_strcmp0(method, "currentScreenBrightness") == 0) {
    const LinuxBacklight sample = read_linux_backlight();
    g_free(sample.device);
    if (sample.brightness < 0) {
      return FL_METHOD_RESPONSE(fl_method_error_response_new(
          "unavailable", "Screen brightness unavailable.", nullptr));
    }
    g_autoptr(FlValue) payload =
        screen_payload("brightness", sample.brightness);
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
  if (g_strcmp0(fl_method_call_get_name(method_call), "currentBattery") == 0) {
    if (self->battery_proxy != nullptr) {
      g_autoptr(FlValue) payload = read_battery(self->battery_proxy);
      fl_method_call_respond_success(method_call, payload, nullptr);
    } else {
      new_battery_proxy(nullptr, current_battery_ready,
                        g_object_ref(method_call));
    }
    return;
  }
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
