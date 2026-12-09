# flutter_system_events

[![pub package](https://img.shields.io/pub/v/flutter_system_events.svg)](https://pub.dev/packages/flutter_system_events)
[![coverage](https://codecov.io/gh/StanleyCocos/flutter_system_events/branch/master/graph/badge.svg)](https://codecov.io/gh/StanleyCocos/flutter_system_events)

[中文文档](README.zh-CN.md)

One Flutter API for system events: listen to typed changes, or read the current
system state on demand.

Use it when your app needs to react to keyboard, lifecycle, network, memory,
battery, orientation, time, screen, screenshot, thermal, or brightness changes
without wiring several platform listeners yourself.

## Installation

```yaml
dependencies:
  flutter_system_events: ^1.2.0
```

## API

Listen to all events, or subscribe to one typed event group:

```dart
SystemEvents.events.listen((event) {});
SystemEvents.keyboard.listen((event) {});
SystemEvents.lifecycle.listen((event) {});
SystemEvents.network.listen((event) {});
SystemEvents.memory.listen((event) {});
SystemEvents.battery.listen((event) {});
SystemEvents.orientation.listen((event) {});
SystemEvents.time.listen((event) {});
SystemEvents.screen.listen((event) {});
SystemEvents.screenshot.listen((event) {});
SystemEvents.thermal.listen((event) {});
```

Read current values without waiting for the next event:

```dart
await SystemEvents.currentNetwork();
await SystemEvents.currentBattery();
await SystemEvents.currentOrientation();
await SystemEvents.currentScreenBrightness();
await SystemEvents.currentThermal();
```

### Migration note

Event streams emit changes only. If existing UI code depended on the first
`network`, `battery`, `orientation`, or `thermal` event to initialize state,
read the current value first with the matching `current...()` API, then listen
for changes. Keyboard has no current-value API; initialize keyboard UI as hidden
and listen for later visibility changes.

## Usage

Initialize once, then listen to the stream that matches the state your UI cares
about. Event streams report changes only; read current values explicitly when
initializing UI state.

```dart
import 'dart:async';

import 'package:flutter_system_events/flutter_system_events.dart';

StreamSubscription<NetworkEvent>? networkSubscription;

Future<void> startSystemEvents() async {
  await SystemEvents.initialize();

  final currentNetwork = await SystemEvents.currentNetwork();
  print(
    'current network online=${currentNetwork.online} '
    'type=${currentNetwork.networkType.name}',
  );

  networkSubscription = SystemEvents.network.listen((event) {
    print('network changed online=${event.online} type=${event.networkType.name}');
  });

  final battery = await SystemEvents.currentBattery();
  print('battery level=${battery.level} state=${battery.state.name}');
}

Future<void> stopSystemEvents() async {
  await networkSubscription?.cancel();
  await SystemEvents.dispose();
}
```

You can also handle every event from one stream:

```dart
SystemEvents.events.listen((event) {
  switch (event) {
    case KeyboardEvent(:final visible, :final height):
      print('keyboard visible=$visible height=$height');
    case LifecycleEvent(:final state):
      if (state == LifecycleState.resumed) print('refresh data');
    case NetworkEvent(:final online, :final networkType):
      print('network online=$online type=${networkType.name}');
    case MemoryEvent():
      print('memory pressure');
    case BatteryEvent(:final level, :final charging, :final state):
      print('battery level=$level charging=$charging state=${state.name}');
    case OrientationEvent(:final orientation):
      print('orientation=${orientation.name}');
    case TimeEvent(:final reason):
      print('time reason=${reason.name}');
    case ScreenEvent(:final change, :final brightness):
      print('screen change=${change.name} brightness=$brightness');
    case ScreenshotEvent():
      print('screenshot taken');
    case ThermalEvent(:final state):
      print('thermal state=${state.name}');
    case UnknownSystemEvent(:final rawType, :final reason):
      print('unknown event type=$rawType reason=$reason');
  }
});
```

## Event payloads

| Event | Field | Meaning |
| --- | --- | --- |
| `KeyboardEvent` | `visible` | Whether the keyboard is visible. |
| `KeyboardEvent` | `height` | Keyboard height in logical pixels. |
| `LifecycleEvent` | `state` | Current app lifecycle state. |
| `NetworkEvent` | `online` | Whether a network connection is available. |
| `NetworkEvent` | `networkType` | Current network connection type. |
| `MemoryEvent` | `state` | Current memory pressure state. |
| `MemoryEvent` | `level` | Platform-specific memory pressure level. |
| `BatteryEvent` | `level` | Battery level from `0` to `100`, or `-1` when unavailable. |
| `BatteryEvent` | `charging` | Whether the device is charging or full. |
| `BatteryEvent` | `state` | Current battery state. |
| `OrientationEvent` | `orientation` | Current screen orientation. |
| `TimeEvent` | `reason` | Why a time event was emitted. |
| `ScreenEvent` | `change` | `off`, `on`, `unlocked`, or `brightness`. |
| `ScreenEvent` | `brightness` | Screen brightness from `0.0` to `1.0` when `change` is `brightness`. |
| `ScreenshotEvent` | - | Emitted when the user takes a screenshot. No screenshot image is included. |
| `ThermalEvent` | `state` | Current device thermal state. |

## How events are implemented

`KeyboardEvent`

On macOS and Linux, the desktop input interfaces available to this plugin do
not report both on-screen keyboard visibility and its occlusion height. The
[Wayland text-input protocol](https://wayland.app/protocols/text-input-unstable-v3)
handles text composition and input focus.

On Windows 10 version 1607 or later, the app window listens to the docked
touch input pane through [IInputPaneInterop](https://learn.microsoft.com/en-us/windows/win32/api/inputpaneinterop/nf-inputpaneinterop-iinputpaneinterop-getforwindow).
The height is the part of the window covered by the pane, in logical pixels.

Android reads the app window's visible frame during global layout changes and
treats the keyboard as visible when the hidden area is more than 15% of the root
view height. iOS listens to UIKit keyboard show/hide notifications. Web infers
keyboard visibility from viewport resize events.

Keyboard height is a UI approximation. Floating keyboards, split keyboards,
hardware keyboards, fullscreen input modes, and unusual window insets can make
the reported height different from the actual input surface.

Official docs: Android
[`ViewTreeObserver.OnGlobalLayoutListener`](https://developer.android.com/reference/android/view/ViewTreeObserver.OnGlobalLayoutListener),
iOS
[`UIResponder.keyboardWillShowNotification`](https://developer.apple.com/documentation/uikit/uiresponder/keyboardwillshownotification),
Web
[`Window.resize`](https://developer.mozilla.org/en-US/docs/Web/API/Window/resize_event).

`LifecycleEvent`

Linux observes the GTK window containing the Flutter view. An active window is
`resumed`, an unfocused mapped window is `inactive`, a hidden or minimized
window is `paused`, and destroying the window emits `detached`.

Android maps `Application.ActivityLifecycleCallbacks` for the attached activity.
iOS maps `UIApplication` lifecycle notifications. macOS and Windows map app or
window activation/minimize/close events. Web maps page visibility, focus, blur,
and unload events.

The Dart states are normalized, but the native lifecycle models are not
identical. For example, Windows `paused` means the window was minimized, while
iOS `paused` means the app entered background.

Official docs: Android
[`Application.ActivityLifecycleCallbacks`](https://developer.android.com/reference/android/app/Application.ActivityLifecycleCallbacks),
iOS
[`UIApplication.didBecomeActiveNotification`](https://developer.apple.com/documentation/uikit/uiapplication/didbecomeactivenotification),
macOS
[`NSApplication.didBecomeActiveNotification`](https://developer.apple.com/documentation/appkit/nsapplication/didbecomeactivenotification),
Web
[`Document.visibilitychange`](https://developer.mozilla.org/en-US/docs/Web/API/Document/visibilitychange_event).

`NetworkEvent`

Linux uses [`GNetworkMonitor`](https://docs.gtk.org/gio/iface.NetworkMonitor.html)
to track network availability. It reports `other` while online and `none` while
offline. `currentNetwork()` works independently of event subscriptions.

Android uses `ConnectivityManager.NetworkCallback`. iOS and macOS use
`NWPathMonitor`. Windows uses `InternetGetConnectedState`. Web uses
`navigator.onLine` and browser online/offline events.

This reports the platform's connectivity view. `online=true` means a network is
available according to the OS or browser; it does not prove that a particular
server is reachable.

Official docs: Android
[`ConnectivityManager.NetworkCallback`](https://developer.android.com/reference/android/net/ConnectivityManager.NetworkCallback),
Apple
[`NWPathMonitor`](https://developer.apple.com/documentation/network/nwpathmonitor),
Windows
[`InternetGetConnectedState`](https://learn.microsoft.com/windows/win32/api/wininet/nf-wininet-internetgetconnectedstate),
Web
[`Navigator.onLine`](https://developer.mozilla.org/en-US/docs/Web/API/Navigator/onLine).

`MemoryEvent`

Browser memory measurement describes page memory use. The Web API surface
does not expose system low-memory notifications to pages. See
[Web memory measurement](https://developer.mozilla.org/en-US/docs/Web/API/Performance/measureUserAgentSpecificMemory).

macOS observes a [Dispatch memory pressure source](https://developer.apple.com/documentation/dispatch/dispatch_source_type_memorypressure).
It maps the native warning level to `warning` and critical pressure to `low`.
`level` is the corresponding native flag value.

Windows checks its [low-memory resource notification](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-creatememoryresourcenotification)
every five seconds and on app activation. It emits `low` when entering low
memory. `level` is the current system memory load percentage, or `-1` if unavailable.

Linux uses [`GMemoryMonitor`](https://docs.gtk.org/gio/iface.MemoryMonitor.html)
on GLib 2.64 or later with an available desktop monitor backend. It forwards
the native warning level as `level`, mapping levels below medium to `warning`
and medium or above to `low`.

Android uses `ComponentCallbacks2` and reports `onLowMemory` or `onTrimMemory`
with the native trim level. iOS listens to the system memory warning
notification.

Memory events are hints. The plugin reports pressure; your app decides what can
be released safely. The meaning of `level` is platform-specific and should not
be compared across operating systems.

Official docs: Android
[`ComponentCallbacks2`](https://developer.android.com/reference/android/content/ComponentCallbacks2),
iOS
[`UIApplication.didReceiveMemoryWarningNotification`](https://developer.apple.com/documentation/uikit/uiapplication/didreceivememorywarningnotification).

`BatteryEvent`

Linux uses the [UPower DisplayDevice](https://upower.freedesktop.org/docs/UPower.html)
for aggregate battery status and change notifications. When UPower or a readable
battery is unavailable, the query returns level `-1` and state `unknown`.

Web uses [`Navigator.getBattery()`](https://developer.mozilla.org/en-US/docs/Web/API/Navigator/getBattery)
in supporting browsers in a secure context. A permissions policy may block
this feature. `currentBattery()` throws `UnsupportedError` when unavailable. A
browser may report a full, connected battery when it cannot expose real readings.

Windows reads battery state with `GetSystemPowerStatus` and listens for
[power broadcasts](https://learn.microsoft.com/en-us/windows/win32/power/wm-powerbroadcast-messages).
A system without a readable battery reports level `-1` and state `unknown`.

Android reads the sticky `ACTION_BATTERY_CHANGED` broadcast and listens for
future battery broadcasts. iOS temporarily enables `UIDevice` battery monitoring
and listens for battery level/state notifications. macOS uses IOKit power source
APIs.

Battery values are not precision telemetry. They are reported at the granularity
and cadence chosen by the OS. On Apple platforms, battery level notifications
are documented as not being posted more frequently than once per minute. Devices
without a battery can report `level=-1` and `state=unknown`.

Official docs: Android
[`Intent.ACTION_BATTERY_CHANGED`](https://developer.android.com/reference/android/content/Intent#ACTION_BATTERY_CHANGED),
iOS
[`UIDevice.batteryLevelDidChangeNotification`](https://developer.apple.com/documentation/uikit/uidevice/batteryleveldidchangenotification),
macOS
[`IOPowerSources.h`](https://developer.apple.com/documentation/iokit/iopowersources_h).

`OrientationEvent`

Linux uses GDK monitor geometry on GTK 3.22 or later. It reports the window’s
monitor, or the primary or first available monitor as a fallback. Wider and
taller displays map to `landscapeLeft` and `portraitUp`; square displays and
headless sessions report `unknown`. Geometry does not expose rotation direction.

Web uses the [Screen Orientation API](https://developer.mozilla.org/en-US/docs/Web/API/Screen/orientation)
where available. Primary and secondary landscape types map to `landscapeLeft`
and `landscapeRight` by convention. These values follow the browser’s screen
orientation and do not describe the direction of physical device rotation.
`currentOrientation()` throws `UnsupportedError` if the API is unavailable.

Windows reads the display mode for the app window’s monitor, falling back to
the primary monitor when no window is available. It checks for changes when the
display mode changes or the window moves to another monitor. See
[display orientation on Windows](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/displaying-app-on-portrait-device).

Android derives orientation from display rotation and emits when configuration
changes. iOS listens to device orientation notifications. macOS derives
orientation from the main screen geometry and emits when screen parameters
change.

Orientation can be `unknown`, especially before the platform has a stable device
or display orientation. On macOS this is screen geometry, not physical device
rotation.

Official docs: Android
[`Display.getRotation`](<https://developer.android.com/reference/android/view/Display#getRotation()>),
iOS
[`UIDevice.orientationDidChangeNotification`](https://developer.apple.com/documentation/uikit/uidevice/orientationdidchangenotification),
macOS
[`NSApplication.didChangeScreenParametersNotification`](https://developer.apple.com/documentation/appkit/nsapplication/didchangescreenparametersnotification).

`TimeEvent`

Web checks the local date and time zone every 30 seconds while the page is
visible and rechecks on focus, visibility restoration, or `pageshow`. It emits
`dateChanged` and `timezoneChanged`, with delays possible while a tab is hidden
or suspended. This cannot reliably detect a manual clock change within the same
local date and time zone.

Linux uses the kernel [`CLOCK_REALTIME` timer](https://man7.org/linux/man-pages/man2/timerfd_create.2.html)
to observe clock jumps and local midnight. It watches `/etc/localtime` for
changes to the system time zone. Gradual clock corrections do not emit a
clock-jump event.

Windows reports clock updates from `WM_TIMECHANGE`. It compares the configured
time zone and local calendar date when relevant window messages arrive or once
per minute while listening. The timer emits only detected changes. See
[`WM_TIMECHANGE`](https://learn.microsoft.com/en-us/windows/win32/sysinfo/wm-timechange).

Android listens to time, timezone, and date broadcasts. iOS and macOS listen to
system time, timezone, and calendar-day notifications.

Time events report detected changes to the system clock, date, or time zone.

Official docs: Android
[`Intent.ACTION_TIME_CHANGED`](https://developer.android.com/reference/android/content/Intent#ACTION_TIME_CHANGED),
Android
[`Intent.ACTION_TIMEZONE_CHANGED`](https://developer.android.com/reference/android/content/Intent#ACTION_TIMEZONE_CHANGED),
iOS
[`UIApplication.significantTimeChangeNotification`](https://developer.apple.com/documentation/uikit/uiapplication/significanttimechangenotification),
Apple
[`NSSystemTimeZoneDidChange`](https://developer.apple.com/documentation/foundation/nsnotification/name/1414252-nssystemtimezonedidchange).

`ScreenEvent`

Windows uses [WMI monitor brightness](https://learn.microsoft.com/en-us/windows/win32/wmicoreprov/wmimonitorbrightness)
when the provider identifies exactly one active brightness-capable display.
It reports changes using [WMI brightness notifications](https://learn.microsoft.com/en-us/windows/win32/wmicoreprov/wmimonitorbrightnessevent).
A brightness query returns `unavailable` if the hardware or provider cannot
supply a single reading.

Web reports `unlocked` in secure contexts where the browser supports the
[Idle Detection API](https://developer.chrome.com/docs/capabilities/web-apis/idle-detection)
and the site already has the `idle-detection` permission. The plugin starts
listening using the existing permission and does not request permission itself.

Linux polls the kernel [backlight attributes](https://docs.kernel.org/gpu/backlight.html)
once per second while listening when there is exactly one backlight device. It
reports configured brightness and explicit off/on states when exposed by the
driver. It reports `unlocked` when [logind](https://www.freedesktop.org/software/systemd/man/org.freedesktop.login1.html)
records that the app’s session became unlocked. Brightness queries return
`unavailable` if a single readable device cannot be identified.

Windows listens for [session display power](https://learn.microsoft.com/en-us/windows/win32/power/power-setting-guids)
and [session unlock](https://learn.microsoft.com/en-us/windows/win32/termserv/wm-wtssession-change)
notifications. Screen dimming is treated as powered on.

macOS uses [`NSWorkspace` screen sleep and wake notifications](https://developer.apple.com/documentation/AppKit/NSWorkspace)
for `off` and `on`. The macOS implementation reports those two transitions.

Android listens for screen off, screen on, and user-present broadcasts, and
observes `Settings.System.SCREEN_BRIGHTNESS`. iOS listens for screen brightness
changes and protected data becoming available after unlock.

iOS does not expose reliable public app-level screen off/on notifications.
Brightness is normalized to `0.0` through `1.0`; Android system brightness is
stored as an integer value and may not match perceived panel brightness.

Official docs: Android
[`Intent.ACTION_SCREEN_OFF`](https://developer.android.com/reference/android/content/Intent#ACTION_SCREEN_OFF),
Android
[`Settings.System.SCREEN_BRIGHTNESS`](https://developer.android.com/reference/android/provider/Settings.System#SCREEN_BRIGHTNESS),
iOS
[`UIScreen.brightnessDidChangeNotification`](https://developer.apple.com/documentation/uikit/uiscreen/brightnessdidchangenotification),
iOS
[`UIApplication.protectedDataDidBecomeAvailableNotification`](https://developer.apple.com/documentation/uikit/uiapplication/protecteddatadidbecomeavailablenotification).

`ScreenshotEvent`

On macOS, Windows, Linux, and Web, a user’s independent operating-system
screenshot is unavailable to this event stream.
[ScreenCaptureKit](https://developer.apple.com/documentation/ScreenCaptureKit),
[Windows.Graphics.Capture](https://learn.microsoft.com/en-us/windows/uwp/audio-video-camera/screen-capture),
the [XDG Screenshot portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.Screenshot.html),
and the [Web Screen Capture API](https://developer.mozilla.org/en-US/docs/Web/API/Screen_Capture_API)
are interfaces for starting a capture.

iOS uses `UIApplication.userDidTakeScreenshotNotification`. Android uses
`Activity.registerScreenCaptureCallback`, which is available on Android 14+
(API 34+) and requires `android.permission.DETECT_SCREEN_CAPTURE` in the host
app manifest.

No screenshot image is included. Android 13 and earlier do not support this
event. `DETECT_SCREEN_CAPTURE` is an install-time permission, not a runtime
permission, so no `requestPermissions` flow is needed. Android shows a system
notice when screenshot detection is triggered.

Official docs: Android
[`Activity.registerScreenCaptureCallback`](<https://developer.android.com/reference/android/app/Activity#registerScreenCaptureCallback(java.util.concurrent.Executor,%20android.app.Activity.ScreenCaptureCallback)>),
Android
[`Manifest.permission.DETECT_SCREEN_CAPTURE`](https://developer.android.com/reference/android/Manifest.permission#DETECT_SCREEN_CAPTURE),
iOS
[`UIApplication.userDidTakeScreenshotNotification`](https://developer.apple.com/documentation/uikit/uiapplication/userdidtakescreenshotnotification).

`ThermalEvent`

The portable thermal severity state is unavailable on Windows, Linux, and Web.
Windows’ [WMI ThermalState](https://learn.microsoft.com/en-us/windows/win32/cimwin32prov/win32-computersystem)
describes the last boot. Linux [thermal zones](https://docs.kernel.org/driver-api/thermal/sysfs-api.html)
expose sensor readings and thresholds per driver. The current Web
[Compute Pressure API](https://developer.chrome.com/docs/web-platform/compute-pressure/)
exposes CPU pressure.

Android uses `PowerManager.OnThermalStatusChangedListener`, available on Android
10+ (API 29+). iOS and macOS use `ProcessInfo.thermalStateDidChangeNotification`.
Thermal streams emit changes only; use `currentThermal()` to read the current
thermal state.

Android 9 and earlier do not support this event. Android, iOS, and macOS do
not require a permission. Android exposes more native thermal states than Apple
platforms. The event uses the shared Dart enum.

Official docs: Android
[`PowerManager.OnThermalStatusChangedListener`](https://developer.android.com/reference/android/os/PowerManager.OnThermalStatusChangedListener),
Apple
[`ProcessInfo.thermalStateDidChangeNotification`](https://developer.apple.com/documentation/foundation/processinfo/thermalstatedidchangenotification).

## Current value queries

| Method | Android | iOS | macOS | Windows | Linux | Web |
| --- | --- | --- | --- | --- | --- | --- |
| `currentNetwork()` | Yes | Yes | Yes | Yes | Yes | Yes |
| `currentBattery()` | Yes | Yes | Yes | Yes | UPower | Browser-dependent |
| `currentOrientation()` | Yes | Yes | Yes | Yes | GTK 3.22+ | Browser-dependent |
| `currentScreenBrightness()` | Yes | Yes | No | Single WMI display | Single backlight | No |
| `currentThermal()` | Android 10+ | Yes | Yes | No | No | No |

## Platform support

The table describes this source tree. See the [changelog](CHANGELOG.md) for
features listed under Unreleased.

| Event | Android | iOS | macOS | Windows | Linux | Web |
| --- | --- | --- | --- | --- | --- | --- |
| `KeyboardEvent` | Yes | Yes | No | Windows 10 1607+ | No | Yes |
| `LifecycleEvent` | Yes | Yes | Yes | Yes | Yes | Yes |
| `NetworkEvent` | Yes | Yes | Yes | Yes | Yes | Yes |
| `MemoryEvent` | Yes | Yes | Yes | Yes | GLib 2.64+ | No |
| `BatteryEvent` | Yes | Yes | Yes | Yes | UPower | Browser-dependent |
| `OrientationEvent` | Yes | Yes | Yes | Yes | GTK 3.22+ | Browser-dependent |
| `TimeEvent` | Yes | Yes | Yes | Yes | Yes | Partial |
| `ScreenEvent` | Yes | Partial | Partial | Partial | Partial | Unlock only with permission |
| `ScreenshotEvent` | Android 14+ | Yes | No | No | No | No |
| `ThermalEvent` | Android 10+ | Yes | Yes | No | No | No |

Partial or conditional support reflects the platform capabilities described above.
