#include "include/flutter_system_events/flutter_system_events_plugin.h"

// Returns a new response owned by the caller.
FlMethodResponse *flutter_system_events_plugin_create_response(
    FlutterSystemEventsPlugin *self, const gchar *method, FlValue *args);

const gchar *flutter_system_events_linux_window_state(gboolean mapped,
                                                      gboolean minimized,
                                                      gboolean active);

#if GLIB_CHECK_VERSION(2, 64, 0)
FlValue *flutter_system_events_linux_memory_payload(
    GMemoryMonitorWarningLevel level);
#endif

const gchar *flutter_system_events_linux_monitor_orientation(gint width,
                                                             gint height);

FlValue *flutter_system_events_linux_battery_payload(gboolean present,
                                                     gdouble percentage,
                                                     guint32 state);
