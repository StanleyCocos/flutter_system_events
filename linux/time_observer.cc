#include "time_observer.h"

#include <errno.h>
#include <glib-unix.h>
#include <sys/timerfd.h>
#include <unistd.h>

struct TimeObserver {
  TimeEventCallback callback;
  gpointer user_data;
  gint clock_fd;
  guint clock_source;
  GFileMonitor* timezone_monitor;
  gchar* timezone_identity;
  gint local_date;
};

static constexpr char kLocalTimePath[] = "/etc/localtime";

GDateTime* flutter_system_events_linux_next_midnight(GDateTime* now,
                                                     GTimeZone* zone) {
  g_autoptr(GDateTime) tomorrow = g_date_time_add_days(now, 1);
  if (tomorrow == nullptr) {
    return nullptr;
  }
  return g_date_time_new(zone, g_date_time_get_year(tomorrow),
                         g_date_time_get_month(tomorrow),
                         g_date_time_get_day_of_month(tomorrow), 0, 0, 0);
}

static gchar* read_timezone_identity() {
  // A system may set /etc/localtime to a symlink or copy the TZif file.
  gchar* target = g_file_read_link(kLocalTimePath, nullptr);
  if (target != nullptr) {
    return target;
  }
  g_autofree gchar* bytes = nullptr;
  gsize size = 0;
  if (!g_file_get_contents(kLocalTimePath, &bytes, &size, nullptr)) {
    return nullptr;
  }
  return g_compute_checksum_for_data(
      G_CHECKSUM_SHA256, reinterpret_cast<const guchar*>(bytes), size);
}

static bool refresh_clock_schedule(TimeObserver* observer, bool emit_date) {
  g_autoptr(GTimeZone) zone = g_time_zone_new_local();
  g_autoptr(GDateTime) now = g_date_time_new_now(zone);
  if (now == nullptr) {
    return false;
  }

  const gint date = g_date_time_get_year(now) * 10000 +
                    g_date_time_get_month(now) * 100 +
                    g_date_time_get_day_of_month(now);
  if (emit_date && observer->local_date != 0 && observer->local_date != date) {
    observer->callback("dateChanged", observer->user_data);
  }
  observer->local_date = date;
  if (observer->clock_fd < 0) {
    return false;
  }

  g_autoptr(GDateTime) midnight =
      flutter_system_events_linux_next_midnight(now, zone);
  if (midnight == nullptr) {
    return false;
  }
  itimerspec timer{};
  timer.it_value.tv_sec = g_date_time_to_unix(midnight);
  if (timerfd_settime(observer->clock_fd,
                      TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &timer,
                      nullptr) == 0) {
    return true;
  }
  // Rearming can consume a pending cancellation while successfully installing
  // the timer.
  if (errno == ECANCELED) {
    observer->callback("timeChanged", observer->user_data);
    return true;
  }
  return false;
}

static gboolean clock_ready(gint fd, GIOCondition condition,
                            gpointer user_data) {
  auto* observer = static_cast<TimeObserver*>(user_data);
  guint64 expirations;
  ssize_t size;
  do {
    size = read(fd, &expirations, sizeof(expirations));
  } while (size < 0 && errno == EINTR);

  if (size < 0 && errno == EAGAIN && (condition & (G_IO_ERR | G_IO_HUP)) == 0) {
    return G_SOURCE_CONTINUE;
  }
  const bool time_changed = size < 0 && errno == ECANCELED;
  if (time_changed) {
    observer->callback("timeChanged", observer->user_data);
  }
  if ((time_changed || size == static_cast<ssize_t>(sizeof(expirations))) &&
      refresh_clock_schedule(observer, true)) {
    return G_SOURCE_CONTINUE;
  }
  observer->clock_source = 0;
  close(observer->clock_fd);
  observer->clock_fd = -1;
  return G_SOURCE_REMOVE;
}

static void timezone_changed(GFileMonitor* monitor, GFile* file,
                             GFile* other_file, GFileMonitorEvent event,
                             gpointer user_data) {
  g_autoptr(GFile) timezone = g_file_new_for_path(kLocalTimePath);
  if (!g_file_equal(file, timezone) &&
      (other_file == nullptr || !g_file_equal(other_file, timezone))) {
    return;
  }
  auto* observer = static_cast<TimeObserver*>(user_data);
  g_autofree gchar* identity = read_timezone_identity();
  if (identity == nullptr ||
      g_strcmp0(identity, observer->timezone_identity) == 0) {
    return;
  }

  g_free(observer->timezone_identity);
  observer->timezone_identity = g_steal_pointer(&identity);
  observer->callback("timezoneChanged", observer->user_data);
  refresh_clock_schedule(observer, true);
}

TimeObserver* time_observer_new(TimeEventCallback callback,
                                gpointer user_data) {
  auto* observer = g_new0(TimeObserver, 1);
  observer->callback = callback;
  observer->user_data = user_data;
  observer->clock_fd =
      timerfd_create(CLOCK_REALTIME, TFD_CLOEXEC | TFD_NONBLOCK);
  if (refresh_clock_schedule(observer, false)) {
    observer->clock_source =
        g_unix_fd_add(observer->clock_fd,
                      static_cast<GIOCondition>(G_IO_IN | G_IO_ERR | G_IO_HUP),
                      clock_ready, observer);
  }

  g_autoptr(GFile) etc = g_file_new_for_path("/etc");
  observer->timezone_monitor = g_file_monitor_directory(
      etc, G_FILE_MONITOR_WATCH_MOVES, nullptr, nullptr);
  if (observer->timezone_monitor != nullptr) {
    observer->timezone_identity = read_timezone_identity();
    g_signal_connect(observer->timezone_monitor, "changed",
                     G_CALLBACK(timezone_changed), observer);
  }
  return observer;
}

void time_observer_free(TimeObserver* observer) {
  if (observer->clock_source != 0) {
    g_source_remove(observer->clock_source);
  }
  if (observer->clock_fd >= 0) {
    close(observer->clock_fd);
  }
  if (observer->timezone_monitor != nullptr) {
    g_signal_handlers_disconnect_by_data(observer->timezone_monitor, observer);
    g_file_monitor_cancel(observer->timezone_monitor);
    g_object_unref(observer->timezone_monitor);
  }
  g_free(observer->timezone_identity);
  g_free(observer);
}
