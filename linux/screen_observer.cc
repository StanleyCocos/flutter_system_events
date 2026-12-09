#include "screen_observer.h"

#include <errno.h>
#include <unistd.h>

#include <memory>

static gint64 read_backlight_attribute(const gchar* root, const gchar* device,
                                       const gchar* attribute) {
  g_autofree gchar* path = g_build_filename(root, device, attribute, nullptr);
  g_autofree gchar* contents = nullptr;
  if (!g_file_get_contents(path, &contents, nullptr, nullptr)) {
    return -1;
  }
  gchar* end = nullptr;
  errno = 0;
  const gint64 value = g_ascii_strtoll(contents, &end, 10);
  if (errno != 0 || end == contents || value < 0) {
    return -1;
  }
  while (g_ascii_isspace(*end)) {
    ++end;
  }
  return *end == '\0' ? value : -1;
}

LinuxBacklight read_linux_backlight(const gchar* root) {
  LinuxBacklight sample{nullptr, -1, LinuxBacklightPower::kUnknown};
  g_autoptr(GDir) directory = g_dir_open(root, 0, nullptr);
  if (directory == nullptr) {
    return sample;
  }
  g_autofree gchar* device = nullptr;
  const gchar* entry;
  while ((entry = g_dir_read_name(directory)) != nullptr) {
    g_autofree gchar* path = g_build_filename(root, entry, nullptr);
    if (!g_file_test(path, G_FILE_TEST_IS_DIR)) {
      continue;
    }
    if (device != nullptr) {
      // Multiple interfaces could belong to different displays.
      return sample;
    }
    device = g_strdup(entry);
  }
  if (device == nullptr) {
    return sample;
  }
  // This is the driver's configured brightness, which remains meaningful
  // while the panel is blanked.
  const gint64 level = read_backlight_attribute(root, device, "brightness");
  const gint64 maximum =
      read_backlight_attribute(root, device, "max_brightness");
  if (level >= 0 && maximum > 0 && level <= maximum) {
    sample.brightness = static_cast<gdouble>(level) / maximum;
  }
  const gint64 power = read_backlight_attribute(root, device, "bl_power");
  if (power == 0) {
    sample.power = LinuxBacklightPower::kOn;
  } else if (power == 4) {
    sample.power = LinuxBacklightPower::kOff;
  }
  sample.device = g_steal_pointer(&device);
  return sample;
}

namespace {

constexpr char kLogindName[] = "org.freedesktop.login1";
constexpr char kLogindPath[] = "/org/freedesktop/login1";
constexpr char kLogindManager[] = "org.freedesktop.login1.Manager";
constexpr char kLogindSession[] = "org.freedesktop.login1.Session";

enum class SessionLock { kUnknown, kLocked, kUnlocked };

struct UnlockListener {
  UnlockListener(ScreenEventCallback callback, gpointer user_data)
      : callback(callback), user_data(user_data) {}

  ~UnlockListener() {
    g_cancellable_cancel(cancellable);
    g_object_unref(cancellable);
    if (session != nullptr) {
      g_signal_handlers_disconnect_by_data(session, this);
      g_object_unref(session);
    }
  }

  ScreenEventCallback callback;
  gpointer user_data;
  GCancellable* cancellable = g_cancellable_new();
  GDBusProxy* session = nullptr;
  SessionLock locked = SessionLock::kUnknown;
};

using UnlockRequest = std::weak_ptr<UnlockListener>;

SessionLock read_lock(GDBusProxy* session) {
  g_autoptr(GVariant) locked =
      g_dbus_proxy_get_cached_property(session, "LockedHint");
  if (locked == nullptr ||
      !g_variant_is_of_type(locked, G_VARIANT_TYPE_BOOLEAN)) {
    return SessionLock::kUnknown;
  }
  return g_variant_get_boolean(locked) ? SessionLock::kLocked
                                       : SessionLock::kUnlocked;
}

void lock_changed(GDBusProxy* session, GVariant* changed,
                  const gchar* const* invalidated, gpointer user_data) {
  auto* listener = static_cast<UnlockListener*>(user_data);
  const auto previous = listener->locked;
  listener->locked = read_lock(session);
  if (previous == SessionLock::kLocked &&
      listener->locked == SessionLock::kUnlocked) {
    listener->callback("unlocked", 0, listener->user_data);
  }
}

void session_ready(GObject* source, GAsyncResult* result, gpointer user_data) {
  std::unique_ptr<UnlockRequest> request(
      static_cast<UnlockRequest*>(user_data));
  auto listener = request->lock();
  g_autoptr(GDBusProxy) proxy = g_dbus_proxy_new_finish(result, nullptr);
  if (listener == nullptr || proxy == nullptr) {
    return;
  }
  listener->session = G_DBUS_PROXY(g_steal_pointer(&proxy));
  listener->locked = read_lock(listener->session);
  g_signal_connect(listener->session, "g-properties-changed",
                   G_CALLBACK(lock_changed), listener.get());
}

void session_path_ready(GObject* source, GAsyncResult* result,
                        gpointer user_data) {
  std::unique_ptr<UnlockRequest> request(
      static_cast<UnlockRequest*>(user_data));
  auto listener = request->lock();
  auto* connection = G_DBUS_CONNECTION(source);
  g_autoptr(GVariant) reply =
      g_dbus_connection_call_finish(connection, result, nullptr);
  if (listener == nullptr || reply == nullptr) {
    return;
  }
  const gchar* path = nullptr;
  g_variant_get(reply, "(&o)", &path);
  g_dbus_proxy_new(connection, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, nullptr,
                   kLogindName, path, kLogindSession, listener->cancellable,
                   session_ready, request.release());
}

void system_bus_ready(GObject* source, GAsyncResult* result,
                      gpointer user_data) {
  std::unique_ptr<UnlockRequest> request(
      static_cast<UnlockRequest*>(user_data));
  auto listener = request->lock();
  g_autoptr(GDBusConnection) connection = g_bus_get_finish(result, nullptr);
  if (listener == nullptr || connection == nullptr) {
    return;
  }
  const gchar* session_id = g_getenv("XDG_SESSION_ID");
  const bool has_session_id = session_id != nullptr && *session_id != '\0';
  g_dbus_connection_call(
      connection, kLogindName, kLogindPath, kLogindManager,
      has_session_id ? "GetSession" : "GetSessionByPID",
      has_session_id ? g_variant_new("(s)", session_id)
                     : g_variant_new("(u)", static_cast<guint32>(getpid())),
      G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 2500,
      listener->cancellable, session_path_ready, request.release());
}

}  // namespace

struct ScreenObserver {
  ScreenEventCallback callback;
  gpointer user_data;
  LinuxBacklight backlight;
  guint backlight_source;
  std::shared_ptr<UnlockListener> unlock_listener;
};

static gboolean sample_backlight(gpointer user_data) {
  auto* observer = static_cast<ScreenObserver*>(user_data);
  LinuxBacklight sample = read_linux_backlight();
  const LinuxBacklight previous = observer->backlight;
  observer->backlight = sample;
  const bool same_device = sample.device != nullptr &&
                           g_strcmp0(previous.device, sample.device) == 0;
  g_free(previous.device);
  if (!same_device) {
    return G_SOURCE_CONTINUE;
  }

  if (sample.brightness >= 0 && previous.brightness >= 0 &&
      sample.brightness != previous.brightness) {
    observer->callback("brightness", sample.brightness, observer->user_data);
  }
  if (sample.power != LinuxBacklightPower::kUnknown &&
      previous.power != LinuxBacklightPower::kUnknown &&
      sample.power != previous.power) {
    observer->callback(sample.power == LinuxBacklightPower::kOn ? "on" : "off",
                       0, observer->user_data);
  }
  return G_SOURCE_CONTINUE;
}

ScreenObserver* screen_observer_new(ScreenEventCallback callback,
                                    gpointer user_data) {
  auto* observer =
      new ScreenObserver{callback, user_data, read_linux_backlight(), 0,
                         std::make_shared<UnlockListener>(callback, user_data)};
  observer->backlight_source =
      g_timeout_add_seconds(1, sample_backlight, observer);
  g_bus_get(G_BUS_TYPE_SYSTEM, observer->unlock_listener->cancellable,
            system_bus_ready, new UnlockRequest(observer->unlock_listener));
  return observer;
}

void screen_observer_free(ScreenObserver* observer) {
  g_source_remove(observer->backlight_source);
  g_free(observer->backlight.device);
  delete observer;
}
