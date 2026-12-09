import 'dart:async';
// ignore: deprecated_member_use
import 'dart:html' as html;
import 'dart:js_interop';
import 'dart:js_interop_unsafe';

import 'package:flutter_web_plugins/flutter_web_plugins.dart';

import 'flutter_system_events_platform_interface.dart';

/// A web implementation of the FlutterSystemEventsPlatform of the FlutterSystemEvents plugin.
class FlutterSystemEventsWeb extends FlutterSystemEventsPlatform {
  /// Constructs a FlutterSystemEventsWeb
  FlutterSystemEventsWeb();

  final _controller = StreamController<SystemEvent>.broadcast();
  final _subscriptions = <StreamSubscription<html.Event>>[];
  var _keyboardVisible = false;
  _NetworkSnapshot? _lastNetworkSnapshot;
  double? _viewportHeight;
  var _listenerGeneration = 0;
  void Function()? _stopBattery;
  Timer? _timeTimer;
  void Function()? _stopScreen;

  static void registerWith(Registrar registrar) {
    FlutterSystemEventsPlatform.instance = FlutterSystemEventsWeb();
  }

  @override
  Future<void> initialize({
    SystemEventsConfig config = const SystemEventsConfig.defaults(),
  }) async {
    final disposal = dispose();
    final generation = _listenerGeneration;
    await disposal;
    if (generation != _listenerGeneration) return;

    if (config.keyboard != null) {
      _viewportHeight = html.window.innerHeight?.toDouble();
      _subscriptions.add(html.window.onResize.listen((_) => _emitKeyboard()));
    }
    if (config.lifecycle != null) {
      _subscriptions
        ..add(html.document.onVisibilityChange.listen((_) => _emitLifecycle()))
        ..add(
          html.window.onFocus.listen(
            (_) => _addLifecycle(LifecycleState.resumed),
          ),
        )
        ..add(
          html.window.onBlur.listen(
            (_) => _addLifecycle(LifecycleState.inactive),
          ),
        )
        ..add(
          html.window.onBeforeUnload.listen(
            (_) => _addLifecycle(LifecycleState.detached),
          ),
        );
    }
    if (config.network != null) {
      _lastNetworkSnapshot = _NetworkSnapshot.fromEvent(_networkEvent());
      _subscriptions
        ..add(html.window.onOnline.listen((_) => _emitNetwork()))
        ..add(html.window.onOffline.listen((_) => _emitNetwork()));
    }
    if (config.orientation != null) {
      final screen = html.window.screen?.orientation;
      if (screen != null) {
        var previous = _screenOrientation(screen);
        _subscriptions.add(
          screen.onChange.listen((_) {
            final orientation = _screenOrientation(screen);
            if (orientation == previous) return;
            previous = orientation;
            _controller.add(OrientationEvent(orientation: orientation));
          }),
        );
      }
    }
    if (config.battery != null) {
      unawaited(_observeBattery(generation));
    }
    if (config.time != null) _observeTime();
    if (config.screen != null) unawaited(_observeScreen());
  }

  @override
  Future<void> dispose() async {
    _listenerGeneration++;
    final subscriptions = _subscriptions.toList();
    _subscriptions.clear();
    _stopBattery?.call();
    _stopBattery = null;
    _timeTimer?.cancel();
    _timeTimer = null;
    _stopScreen?.call();
    _stopScreen = null;
    _keyboardVisible = false;
    _lastNetworkSnapshot = null;
    _viewportHeight = null;
    await Future.wait(
      subscriptions.map((subscription) => subscription.cancel()),
    );
  }

  @override
  Stream<SystemEvent> get events => _controller.stream;

  @override
  Future<NetworkEvent> currentNetwork() async {
    return _networkEvent();
  }

  @override
  Future<BatteryEvent> currentBattery() async {
    return _batteryEvent(await _readBattery());
  }

  @override
  Future<OrientationEvent> currentOrientation() async {
    final screen = html.window.screen?.orientation;
    if (screen == null) {
      throw UnsupportedError('The Screen Orientation API is unavailable.');
    }
    return OrientationEvent(orientation: _screenOrientation(screen));
  }

  @override
  Future<ScreenEvent> currentScreenBrightness() async {
    throw UnsupportedError(
      'currentScreenBrightness() is not supported on Web.',
    );
  }

  @override
  Future<ThermalEvent> currentThermal() async {
    throw UnsupportedError('currentThermal() is not supported on Web.');
  }

  void _emitKeyboard() {
    final currentHeight = html.window.innerHeight?.toDouble();
    final baseHeight = _viewportHeight;
    if (currentHeight == null || baseHeight == null) return;

    if (currentHeight > baseHeight) _viewportHeight = currentHeight;

    final height = (baseHeight - currentHeight)
        .clamp(0, double.infinity)
        .toDouble();
    final visible = height > baseHeight * 0.15;
    if (visible == _keyboardVisible) return;

    _keyboardVisible = visible;
    _controller.add(
      KeyboardEvent(visible: visible, height: visible ? height : 0),
    );
  }

  void _emitLifecycle() {
    _addLifecycle(
      html.document.hidden == true
          ? LifecycleState.paused
          : LifecycleState.resumed,
    );
  }

  void _addLifecycle(LifecycleState state) {
    _controller.add(LifecycleEvent(state: state));
  }

  void _emitNetwork() {
    final event = _networkEvent();
    final snapshot = _NetworkSnapshot.fromEvent(event);
    final lastSnapshot = _lastNetworkSnapshot;
    if (lastSnapshot == null) {
      _lastNetworkSnapshot = snapshot;
      return;
    }
    if (snapshot == lastSnapshot) return;
    _lastNetworkSnapshot = snapshot;
    _controller.add(event);
  }

  NetworkEvent _networkEvent() {
    final online = html.window.navigator.onLine == true;
    return NetworkEvent(
      online: online,
      networkType: online ? NetworkType.other : NetworkType.none,
    );
  }

  ScreenOrientation _screenOrientation(html.ScreenOrientation screen) {
    return switch (screen.type) {
      'portrait-primary' => ScreenOrientation.portraitUp,
      'portrait-secondary' => ScreenOrientation.portraitDown,
      'landscape-primary' => ScreenOrientation.landscapeLeft,
      'landscape-secondary' => ScreenOrientation.landscapeRight,
      _ => ScreenOrientation.unknown,
    };
  }

  Future<void> _observeBattery(int generation) async {
    final _BatteryManager manager;
    try {
      manager = await _readBattery();
    } on UnsupportedError {
      return;
    }
    if (generation != _listenerGeneration) return;

    var previous = _batteryEvent(manager);
    final onChange = (() {
      final event = _batteryEvent(manager);
      if (event.level == previous.level && event.state == previous.state) {
        return;
      }
      previous = event;
      _controller.add(event);
    }).toJS;
    manager
      ..addEventListener('chargingchange', onChange)
      ..addEventListener('levelchange', onChange);
    _stopBattery = () {
      manager
        ..removeEventListener('chargingchange', onChange)
        ..removeEventListener('levelchange', onChange);
    };
  }

  Future<_BatteryManager> _readBattery() async {
    if (_isSecureContext != true ||
        _batteryNavigator['getBattery']?.typeofEquals('function') != true) {
      throw UnsupportedError('The Battery Status API is unavailable.');
    }
    try {
      return await _batteryNavigator.getBattery().toDart;
    } on Object {
      throw UnsupportedError(
        'The browser did not grant access to battery status.',
      );
    }
  }

  BatteryEvent _batteryEvent(_BatteryManager manager) {
    final level = manager.level;
    final charging = manager.charging;
    final state = switch (charging) {
      true when level == 1 => BatteryState.full,
      true => BatteryState.charging,
      false => BatteryState.discharging,
      null => BatteryState.unknown,
    };
    return BatteryEvent(
      level: level != null && level >= 0 && level <= 1
          ? (level * 100).round()
          : -1,
      charging: charging == true,
      state: state,
    );
  }

  void _observeTime() {
    final canReadTimeZone =
        _intl?['DateTimeFormat']?.typeofEquals('function') == true;
    var previousDate = _localDate();
    var previousZone = canReadTimeZone ? _timeZone() : null;

    void check() {
      if (html.document.hidden == true) return;
      final date = _localDate();
      final zone = canReadTimeZone ? _timeZone() : null;
      if (date != previousDate) {
        _controller.add(const TimeEvent(reason: TimeChangeReason.dateChanged));
      }
      if (zone != null && previousZone != null && zone != previousZone) {
        _controller.add(
          const TimeEvent(reason: TimeChangeReason.timezoneChanged),
        );
      }
      previousDate = date;
      previousZone = zone;
    }

    _timeTimer = Timer.periodic(const Duration(seconds: 30), (_) => check());
    _subscriptions
      ..add(html.document.onVisibilityChange.listen((_) => check()))
      ..add(html.window.onFocus.listen((_) => check()))
      ..add(html.window.onPageShow.listen((_) => check()));
  }

  (int, int, int) _localDate() {
    final now = DateTime.now();
    return (now.year, now.month, now.day);
  }

  String? _timeZone() => _DateTimeFormat().resolvedOptions().timeZone;

  Future<void> _observeScreen() async {
    if (_isSecureContext != true || _idleDetectorConstructor == null) return;

    final detector = _IdleDetector();
    final cancellation = _AbortController();
    String? previous;
    final onChange = (() {
      final state = detector.screenState;
      if (state == null) return;
      final wasLocked = previous == 'locked';
      previous = state;
      if (wasLocked && state == 'unlocked') {
        _controller.add(const ScreenEvent(change: ScreenChange.unlocked));
      }
    }).toJS;
    detector.addEventListener('change', onChange);

    void stop() {
      detector.removeEventListener('change', onChange);
      cancellation.abort();
    }

    _stopScreen = stop;
    try {
      // start() checks the existing idle-detection permission.
      final options = JSObject()..['signal'] = cancellation.signal;
      await detector.start(options).toDart;
      if (identical(_stopScreen, stop)) previous ??= detector.screenState;
    } on Object {
      if (!identical(_stopScreen, stop)) return;
      _stopScreen = null;
      stop();
    }
  }
}

@JS('Intl')
external JSObject? get _intl;

@JS('Intl.DateTimeFormat')
extension type _DateTimeFormat._(JSObject _) {
  external _DateTimeFormat();
  external _DateTimeFormatOptions resolvedOptions();
}

extension type _DateTimeFormatOptions(JSObject _) {
  external String? get timeZone;
}

@JS('isSecureContext')
external bool? get _isSecureContext;

@JS('navigator')
external _BatteryNavigator get _batteryNavigator;

extension type _BatteryNavigator(JSObject _) implements JSObject {
  external JSPromise<_BatteryManager> getBattery();
}

extension type _BatteryManager(JSObject _) implements _WebEventTarget {
  external double? get level;
  external bool? get charging;
}

extension type _WebEventTarget(JSObject _) implements JSObject {
  external void addEventListener(String type, JSFunction callback);
  external void removeEventListener(String type, JSFunction callback);
}

@JS('IdleDetector')
external JSFunction? get _idleDetectorConstructor;

@JS('IdleDetector')
extension type _IdleDetector._(JSObject _) implements _WebEventTarget {
  external _IdleDetector();
  external String? get screenState;
  external JSPromise<JSAny?> start(JSObject options);
}

@JS('AbortController')
extension type _AbortController._(JSObject _) {
  external _AbortController();
  external JSObject get signal;
  external void abort();
}

final class _NetworkSnapshot {
  const _NetworkSnapshot({required this.online, required this.networkType});

  factory _NetworkSnapshot.fromEvent(NetworkEvent event) {
    return _NetworkSnapshot(
      online: event.online,
      networkType: event.networkType,
    );
  }

  final bool online;
  final NetworkType networkType;

  @override
  bool operator ==(Object other) {
    return other is _NetworkSnapshot &&
        other.online == online &&
        other.networkType == networkType;
  }

  @override
  int get hashCode => Object.hash(online, networkType);
}
