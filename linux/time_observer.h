#ifndef FLUTTER_SYSTEM_EVENTS_LINUX_TIME_OBSERVER_H_
#define FLUTTER_SYSTEM_EVENTS_LINUX_TIME_OBSERVER_H_

#include <gio/gio.h>

struct TimeObserver;
using TimeEventCallback = void (*)(const gchar* reason, gpointer user_data);

TimeObserver* time_observer_new(TimeEventCallback callback, gpointer user_data);
void time_observer_free(TimeObserver* observer);

// Returns the next local midnight, accounting for daylight saving transitions.
GDateTime* flutter_system_events_linux_next_midnight(GDateTime* now,
                                                     GTimeZone* zone);

#endif  // FLUTTER_SYSTEM_EVENTS_LINUX_TIME_OBSERVER_H_
