#ifndef FLUTTER_SYSTEM_EVENTS_LINUX_SCREEN_OBSERVER_H_
#define FLUTTER_SYSTEM_EVENTS_LINUX_SCREEN_OBSERVER_H_

#include <gio/gio.h>

enum class LinuxBacklightPower { kUnknown, kOn, kOff };

struct LinuxBacklight {
  gchar* device;       // Owned by the caller.
  gdouble brightness;  // -1 when unavailable.
  LinuxBacklightPower power;
};

LinuxBacklight read_linux_backlight(const gchar* root = "/sys/class/backlight");

struct ScreenObserver;
using ScreenEventCallback = void (*)(const gchar* change, gdouble brightness,
                                     gpointer user_data);

ScreenObserver* screen_observer_new(ScreenEventCallback callback,
                                    gpointer user_data);
void screen_observer_free(ScreenObserver* observer);

#endif  // FLUTTER_SYSTEM_EVENTS_LINUX_SCREEN_OBSERVER_H_
