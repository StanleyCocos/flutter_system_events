# flutter_system_events

[![pub package](https://img.shields.io/pub/v/flutter_system_events.svg)](https://pub.dev/packages/flutter_system_events)
[![coverage](https://codecov.io/gh/StanleyCocos/flutter_system_events/branch/master/graph/badge.svg)](https://codecov.io/gh/StanleyCocos/flutter_system_events)

[English](README.md)

一个 Flutter 系统事件 API：既可以监听类型化事件变化，也可以按需读取当前系统状态。

当 App 需要响应键盘、生命周期、网络、内存、电池、屏幕方向、系统时间、屏幕状态、截屏、设备热状态或亮度变化，但不想自己接入多个平台监听器时，可以使用它。

## 安装

```yaml
dependencies:
  flutter_system_events: ^1.2.0
```

## API

监听全部事件，或只订阅某一类类型化事件：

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

不等待下一次事件，直接读取当前状态：

```dart
await SystemEvents.currentNetwork();
await SystemEvents.currentBattery();
await SystemEvents.currentOrientation();
await SystemEvents.currentScreenBrightness();
await SystemEvents.currentThermal();
```

### 迁移说明

事件流只上报变化。如果旧 UI 依赖 `network`、`battery`、`orientation` 或 `thermal`
的首个事件初始化状态，请先用对应的 `current...()` API 读取当前值，再监听后续变化。
Keyboard 没有当前值 API；请将键盘 UI 初始为隐藏状态，再监听后续可见性变化。

## 使用

初始化一次，然后监听你的 UI 关心的事件流。事件流只上报变化；初始化 UI 状态时请显式读取当前值。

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

也可以从一个流里处理全部事件：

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

## 事件字段

| 事件 | 字段 | 含义 |
| --- | --- | --- |
| `KeyboardEvent` | `visible` | 键盘是否可见。 |
| `KeyboardEvent` | `height` | 键盘高度，单位为逻辑像素。 |
| `LifecycleEvent` | `state` | 当前 App 生命周期状态。 |
| `NetworkEvent` | `online` | 当前是否有可用网络连接。 |
| `NetworkEvent` | `networkType` | 当前网络连接类型。 |
| `MemoryEvent` | `state` | 当前内存压力状态。 |
| `MemoryEvent` | `level` | 平台相关的内存压力等级。 |
| `BatteryEvent` | `level` | 电量，范围 `0` 到 `100`，不可用时为 `-1`。 |
| `BatteryEvent` | `charging` | 设备是否正在充电或已充满。 |
| `BatteryEvent` | `state` | 当前电池状态。 |
| `OrientationEvent` | `orientation` | 当前屏幕方向。 |
| `TimeEvent` | `reason` | 触发系统时间事件的原因。 |
| `ScreenEvent` | `change` | `off`、`on`、`unlocked` 或 `brightness`。 |
| `ScreenEvent` | `brightness` | 当 `change` 为 `brightness` 时，表示 `0.0` 到 `1.0` 的屏幕亮度。 |
| `ScreenshotEvent` | - | 用户截屏时触发。事件不会包含截图图片。 |
| `ThermalEvent` | `state` | 当前设备热状态。 |

## 事件实现方式

`KeyboardEvent`

macOS 和 Linux 的桌面输入接口无法同时取得屏幕键盘的可见性和遮挡高度。[Wayland 文本输入协议](https://wayland.app/protocols/text-input-unstable-v3) 提供输入焦点和文本组合信息。

Windows 10 1607 及以上版本通过 [IInputPaneInterop](https://learn.microsoft.com/en-us/windows/win32/api/inputpaneinterop/nf-inputpaneinterop-iinputpaneinterop-getforwindow) 监听应用窗口的停靠式触控键盘。高度表示窗口被键盘遮挡的区域，单位为逻辑像素。

Android 在全局布局变化时读取 App 窗口可见区域，当被遮挡高度超过根视图高度的 15% 时认为键盘可见。iOS 监听 UIKit 键盘显示/隐藏通知。Web 通过视口高度变化推断键盘状态。

键盘高度是 UI 层面的近似值。悬浮键盘、分裂键盘、硬件键盘、全屏输入模式和特殊窗口 inset 都可能让高度与真实输入区域不完全一致。

官方文档：Android
[`ViewTreeObserver.OnGlobalLayoutListener`](https://developer.android.com/reference/android/view/ViewTreeObserver.OnGlobalLayoutListener)，iOS
[`UIResponder.keyboardWillShowNotification`](https://developer.apple.com/documentation/uikit/uiresponder/keyboardwillshownotification)，Web
[`Window.resize`](https://developer.mozilla.org/en-US/docs/Web/API/Window/resize_event)。

`LifecycleEvent`

Linux 监听 Flutter 视图所在的 GTK 窗口。激活为 `resumed`、可见但失焦为 `inactive`、隐藏或最小化为 `paused`、窗口销毁为 `detached`。

Android 将当前 Activity 的 `Application.ActivityLifecycleCallbacks` 映射为 Dart 生命周期状态。iOS 使用 `UIApplication` 生命周期通知。macOS 和 Windows 使用应用或窗口激活、最小化、关闭事件。Web 使用页面可见性、焦点、失焦和卸载事件。

Dart 状态是统一后的抽象，但各平台原生生命周期并不完全等价。例如 Windows 的 `paused` 表示窗口被最小化，而 iOS 的 `paused` 表示 App 进入后台。

官方文档：Android
[`Application.ActivityLifecycleCallbacks`](https://developer.android.com/reference/android/app/Application.ActivityLifecycleCallbacks)，iOS
[`UIApplication.didBecomeActiveNotification`](https://developer.apple.com/documentation/uikit/uiapplication/didbecomeactivenotification)，macOS
[`NSApplication.didBecomeActiveNotification`](https://developer.apple.com/documentation/appkit/nsapplication/didbecomeactivenotification)，Web
[`Document.visibilitychange`](https://developer.mozilla.org/en-US/docs/Web/API/Document/visibilitychange_event)。

`NetworkEvent`

Linux 使用 [`GNetworkMonitor`](https://docs.gtk.org/gio/iface.NetworkMonitor.html) 监听网络可用性。在线时类型为 `other`，离线时为 `none`。`currentNetwork()` 可独立查询。

Android 使用 `ConnectivityManager.NetworkCallback`。iOS 和 macOS 使用 `NWPathMonitor`。Windows 使用 `InternetGetConnectedState`。Web 使用 `navigator.onLine` 以及浏览器 online/offline 事件。

这个事件表示系统或浏览器视角下的连接状态。`online=true` 只说明平台认为当前有网络连接，不保证某个业务服务器一定可达。

官方文档：Android
[`ConnectivityManager.NetworkCallback`](https://developer.android.com/reference/android/net/ConnectivityManager.NetworkCallback)，Apple
[`NWPathMonitor`](https://developer.apple.com/documentation/network/nwpathmonitor)，Windows
[`InternetGetConnectedState`](https://learn.microsoft.com/windows/win32/api/wininet/nf-wininet-internetgetconnectedstate)，Web
[`Navigator.onLine`](https://developer.mozilla.org/en-US/docs/Web/API/Navigator/onLine)。

`MemoryEvent`

浏览器内存测量提供网页自身的内存用量。网页无法订阅系统低内存通知。参见 [Web 内存测量 API](https://developer.mozilla.org/en-US/docs/Web/API/Performance/measureUserAgentSpecificMemory)。

macOS 监听 [Dispatch 内存压力事件](https://developer.apple.com/documentation/dispatch/dispatch_source_type_memorypressure)，警告映射为 `warning`，严重压力映射为 `low`，`level` 保留对应的原生标记值。

Windows 每五秒及应用激活时查看[系统低内存通知](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-creatememoryresourcenotification)，进入低内存状态时发送 `low`。`level` 表示系统内存负载百分比，无法读取时为 `-1`。

Linux 在 GLib 2.64 及以上版本使用 [`GMemoryMonitor`](https://docs.gtk.org/gio/iface.MemoryMonitor.html)，需要可用的桌面内存监控后端。`level` 保留原生警告等级，低于中等级别为 `warning`，中等及以上为 `low`。

Android 使用 `ComponentCallbacks2`，上报 `onLowMemory` 或 `onTrimMemory` 及原生 trim level。iOS 监听系统内存警告通知。

内存事件只是系统提示。插件只报告压力状态，具体可以安全释放什么资源由你的 App 决定。`level` 是平台相关值，不应跨操作系统直接比较。

官方文档：Android
[`ComponentCallbacks2`](https://developer.android.com/reference/android/content/ComponentCallbacks2)，iOS
[`UIApplication.didReceiveMemoryWarningNotification`](https://developer.apple.com/documentation/uikit/uiapplication/didreceivememorywarningnotification)。

`BatteryEvent`

Linux 使用 [UPower DisplayDevice](https://upower.freedesktop.org/docs/UPower.html) 查询和监听汇总电池状态。UPower 或电池数据不可用时，查询返回 `level=-1` 和 `state=unknown`。

Web 在支持的浏览器和安全上下文中使用 [`Navigator.getBattery()`](https://developer.mozilla.org/en-US/docs/Web/API/Navigator/getBattery)，权限策略可能阻止读取。能力不可用时 `currentBattery()` 返回 `UnsupportedError`。浏览器无法提供真实数据时，可能按规范返回满电和已接通电源。

Windows 通过 `GetSystemPowerStatus` 读取电池状态，并监听[系统电源消息](https://learn.microsoft.com/en-us/windows/win32/power/wm-powerbroadcast-messages)。设备无电池或无法读取时返回 `level=-1` 和 `state=unknown`。

Android 读取 sticky `ACTION_BATTERY_CHANGED` 广播，并监听后续电池广播。iOS 临时开启 `UIDevice` 电池监控，并监听电量/状态通知。macOS 使用 IOKit 电源信息 API。

电池数据不是高精度遥测。它由系统按自己的粒度和频率上报。Apple 官方文档说明，电量变化通知最多约每分钟发送一次。没有电池的设备可能返回 `level=-1` 和 `state=unknown`。

官方文档：Android
[`Intent.ACTION_BATTERY_CHANGED`](https://developer.android.com/reference/android/content/Intent#ACTION_BATTERY_CHANGED)，iOS
[`UIDevice.batteryLevelDidChangeNotification`](https://developer.apple.com/documentation/uikit/uidevice/batteryleveldidchangenotification)，macOS
[`IOPowerSources.h`](https://developer.apple.com/documentation/iokit/iopowersources_h)。

`OrientationEvent`

Linux 在 GTK 3.22 及以上通过 GDK 读取窗口所在显示器的尺寸，必要时回退到主显示器或首个可用显示器。横向和纵向分别映射为 `landscapeLeft` 和 `portraitUp`，正方形或无显示器时返回 `unknown`，不区分实际旋转方向。

浏览器提供 [Screen Orientation API](https://developer.mozilla.org/en-US/docs/Web/API/Screen/orientation) 时支持方向监听和查询。横向的 primary 和 secondary 分别约定映射为 `landscapeLeft` 和 `landscapeRight`，表示浏览器报告的屏幕方向。API 不可用时 `currentOrientation()` 返回 `UnsupportedError`。

Windows 读取应用窗口所在显示器的显示模式，窗口不可用时使用主显示器。显示模式变化或窗口移到另一台显示器时会检查方向。参见 [Windows 显示方向](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/displaying-app-on-portrait-device)。

Android 根据 display rotation 推导方向，并在配置变化时触发。iOS 监听设备方向变化通知。macOS 根据主屏幕尺寸推导方向，并在屏幕参数变化时触发。

方向可能是 `unknown`，尤其是在平台还没有稳定设备方向或屏幕方向时。macOS 上这是屏幕几何方向，不是设备物理旋转。

官方文档：Android
[`Display.getRotation`](<https://developer.android.com/reference/android/view/Display#getRotation()>)，iOS
[`UIDevice.orientationDidChangeNotification`](https://developer.apple.com/documentation/uikit/uidevice/orientationdidchangenotification)，macOS
[`NSApplication.didChangeScreenParametersNotification`](https://developer.apple.com/documentation/appkit/nsapplication/didchangescreenparametersnotification)。

`TimeEvent`

Web 在页面可见时每 30 秒检查本地日期和时区，在页面重新获得焦点、恢复可见或触发 `pageshow` 时也会检查。支持 `dateChanged` 和 `timezoneChanged`，页面隐藏或挂起可能延迟上报。同一天、同一时区内的手动调时无法可靠检测。

Linux 使用[内核 `CLOCK_REALTIME` 定时器](https://man7.org/linux/man-pages/man2/timerfd_create.2.html) 发现系统时钟跳变和本地午夜，并监听 `/etc/localtime` 的变更来检测系统时区变化。渐进式时钟校正不会触发时钟跳变事件。

Windows 通过 `WM_TIMECHANGE` 上报时钟变动。收到相关窗口消息时或监听期间每分钟检查一次系统时区和本地日期，只有发现变化才会发送事件。参见 [`WM_TIMECHANGE`](https://learn.microsoft.com/en-us/windows/win32/sysinfo/wm-timechange)。

Android 监听系统时间、时区和日期广播。iOS 和 macOS 监听系统时间、时区和日历日期变化通知。

时间事件仅上报检测到的系统时间、日期或时区变化。

官方文档：Android
[`Intent.ACTION_TIME_CHANGED`](https://developer.android.com/reference/android/content/Intent#ACTION_TIME_CHANGED)，Android
[`Intent.ACTION_TIMEZONE_CHANGED`](https://developer.android.com/reference/android/content/Intent#ACTION_TIMEZONE_CHANGED)，iOS
[`UIApplication.significantTimeChangeNotification`](https://developer.apple.com/documentation/uikit/uiapplication/significanttimechangenotification)，Apple
[`NSSystemTimeZoneDidChange`](https://developer.apple.com/documentation/foundation/nsnotification/name/1414252-nssystemtimezonedidchange)。

`ScreenEvent`

Windows 使用 [WMI 显示亮度](https://learn.microsoft.com/en-us/windows/win32/wmicoreprov/wmimonitorbrightness)，仅在提供程序确定唯一一台支持亮度的活动显示器时返回读数。亮度变化通过 [WMI 通知](https://learn.microsoft.com/en-us/windows/win32/wmicoreprov/wmimonitorbrightnessevent)上报。硬件或提供程序无法提供唯一读数时，亮度查询返回 `unavailable`。

Web 在支持 [Idle Detection API](https://developer.chrome.com/docs/capabilities/web-apis/idle-detection) 的浏览器中，只在安全上下文且站点已取得 `idle-detection` 权限时上报 `unlocked`。插件使用已有权限，权限申请由宿主网页处理。

Linux 在只有一个内核[背光设备](https://docs.kernel.org/gpu/backlight.html)时，每秒检查驱动公开的已配置亮度，以及明确的熄屏和亮屏状态。应用所在会话通过 [logind](https://www.freedesktop.org/software/systemd/man/org.freedesktop.login1.html) 记录为解锁时上报 `unlocked`。无法确定唯一可读取的背光设备时，亮度查询返回 `unavailable`。

Windows 监听[当前会话的显示器电源](https://learn.microsoft.com/en-us/windows/win32/power/power-setting-guids)和[解锁通知](https://learn.microsoft.com/en-us/windows/win32/termserv/wm-wtssession-change)，屏幕调暗仍视为亮屏。

macOS 使用 [`NSWorkspace` 的屏幕休眠和唤醒通知](https://developer.apple.com/documentation/AppKit/NSWorkspace)，支持 `off` 和 `on`。

Android 监听熄屏、亮屏、用户解锁广播，并观察 `Settings.System.SCREEN_BRIGHTNESS`。iOS 监听屏幕亮度变化，以及解锁后 protected data 变为可用的通知。

iOS 没有可靠的公开 App 级 API 可以直接监听熄屏/亮屏。亮度会归一化到 `0.0` 到 `1.0`；Android 系统亮度本身是整数值，不一定等同于人眼感知到的面板亮度。

官方文档：Android
[`Intent.ACTION_SCREEN_OFF`](https://developer.android.com/reference/android/content/Intent#ACTION_SCREEN_OFF)，Android
[`Settings.System.SCREEN_BRIGHTNESS`](https://developer.android.com/reference/android/provider/Settings.System#SCREEN_BRIGHTNESS)，iOS
[`UIScreen.brightnessDidChangeNotification`](https://developer.apple.com/documentation/uikit/uiscreen/brightnessdidchangenotification)，iOS
[`UIApplication.protectedDataDidBecomeAvailableNotification`](https://developer.apple.com/documentation/uikit/uiapplication/protecteddatadidbecomeavailablenotification)。

`ScreenshotEvent`

macOS、Windows、Linux 和 Web 无法通过这个事件流监听用户在系统中自行完成的截屏。[ScreenCaptureKit](https://developer.apple.com/documentation/ScreenCaptureKit)、[Windows.Graphics.Capture](https://learn.microsoft.com/en-us/windows/uwp/audio-video-camera/screen-capture)、[XDG Screenshot portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.Screenshot.html) 和 [Web Screen Capture API](https://developer.mozilla.org/en-US/docs/Web/API/Screen_Capture_API) 提供的是发起捕获的接口。

iOS 使用 `UIApplication.userDidTakeScreenshotNotification`。Android 使用 `Activity.registerScreenCaptureCallback`，该 API 仅 Android 14+（API 34+）可用，并要求宿主 App 在 manifest 中声明 `android.permission.DETECT_SCREEN_CAPTURE`。

事件不会包含截图图片。Android 13 及以下不支持这个事件。`DETECT_SCREEN_CAPTURE` 是安装时权限，不是运行时权限，因此不需要 `requestPermissions`。Android 在触发截屏检测时会显示系统提示。

官方文档：Android
[`Activity.registerScreenCaptureCallback`](<https://developer.android.com/reference/android/app/Activity#registerScreenCaptureCallback(java.util.concurrent.Executor,%20android.app.Activity.ScreenCaptureCallback)>)，Android
[`Manifest.permission.DETECT_SCREEN_CAPTURE`](https://developer.android.com/reference/android/Manifest.permission#DETECT_SCREEN_CAPTURE)，iOS
[`UIApplication.userDidTakeScreenshotNotification`](https://developer.apple.com/documentation/uikit/uiapplication/userdidtakescreenshotnotification)。

`ThermalEvent`

Windows、Linux 和 Web 无法提供这个事件所需的统一设备热状态。Windows [WMI ThermalState](https://learn.microsoft.com/en-us/windows/win32/cimwin32prov/win32-computersystem) 表示上次启动时的状态。Linux [热区](https://docs.kernel.org/driver-api/thermal/sysfs-api.html) 由各驱动公开温度和阈值。Web 当前的 [Compute Pressure API](https://developer.chrome.com/docs/web-platform/compute-pressure/) 提供 CPU 压力。

Android 使用 `PowerManager.OnThermalStatusChangedListener`，仅 Android 10+（API 29+）可用。iOS 和 macOS 使用 `ProcessInfo.thermalStateDidChangeNotification`。热状态事件流只上报变化；请使用 `currentThermal()` 读取当前热状态。

Android 9 及以下不支持这个事件。Android、iOS 和 macOS 均无需权限。Android 原生热状态比 Apple 平台更多，事件统一使用同一个 Dart 枚举。

官方文档：Android
[`PowerManager.OnThermalStatusChangedListener`](https://developer.android.com/reference/android/os/PowerManager.OnThermalStatusChangedListener)，Apple
[`ProcessInfo.thermalStateDidChangeNotification`](https://developer.apple.com/documentation/foundation/processinfo/thermalstatedidchangenotification)。

## 当前状态查询

| 方法 | Android | iOS | macOS | Windows | Linux | Web |
| --- | --- | --- | --- | --- | --- | --- |
| `currentNetwork()` | 支持 | 支持 | 支持 | 支持 | 支持 | 支持 |
| `currentBattery()` | 支持 | 支持 | 支持 | 支持 | UPower | 取决于浏览器 |
| `currentOrientation()` | 支持 | 支持 | 支持 | 支持 | GTK 3.22+ | 取决于浏览器 |
| `currentScreenBrightness()` | 支持 | 支持 | 不支持 | 单一 WMI 显示器 | 单一背光设备 | 不支持 |
| `currentThermal()` | Android 10+ | 支持 | 支持 | 不支持 | 不支持 | 不支持 |

## 平台支持

下表对应当前源码。[更新日志](CHANGELOG.md)的 Unreleased 小节列出尚未随版本发布的功能。

| 事件 | Android | iOS | macOS | Windows | Linux | Web |
| --- | --- | --- | --- | --- | --- | --- |
| `KeyboardEvent` | 支持 | 支持 | 不支持 | Windows 10 1607+ | 不支持 | 支持 |
| `LifecycleEvent` | 支持 | 支持 | 支持 | 支持 | 支持 | 支持 |
| `NetworkEvent` | 支持 | 支持 | 支持 | 支持 | 支持 | 支持 |
| `MemoryEvent` | 支持 | 支持 | 支持 | 支持 | GLib 2.64+ | 不支持 |
| `BatteryEvent` | 支持 | 支持 | 支持 | 支持 | UPower | 取决于浏览器 |
| `OrientationEvent` | 支持 | 支持 | 支持 | 支持 | GTK 3.22+ | 取决于浏览器 |
| `TimeEvent` | 支持 | 支持 | 支持 | 支持 | 支持 | 部分支持 |
| `ScreenEvent` | 支持 | 部分支持 | 部分支持 | 部分支持 | 部分支持 | 仅在授权后上报解锁 |
| `ScreenshotEvent` | Android 14+ | 支持 | 不支持 | 不支持 | 不支持 | 不支持 |
| `ThermalEvent` | Android 10+ | 支持 | 支持 | 不支持 | 不支持 | 不支持 |

部分支持和有条件的支持以各事件章节所列能力为准。
