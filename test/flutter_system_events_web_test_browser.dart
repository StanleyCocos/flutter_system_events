import 'dart:async';
// ignore: deprecated_member_use
import 'dart:html' as html;
import 'dart:js_interop';
import 'dart:js_interop_unsafe';

import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_system_events/flutter_system_events_platform_interface.dart';
import 'package:flutter_system_events/flutter_system_events_web.dart';

@JS('window')
external JSObject get _window;

@JS('navigator')
external JSObject get _navigator;

@JS('screen')
external JSObject get _screen;

@JS('screen.orientation')
external JSObject get _screenOrientation;

@JS('document')
external JSObject get _document;

@JS('Date')
external JSObject get _date;

@JS('Intl.DateTimeFormat.prototype')
external JSObject get _dateTimeFormatPrototype;

@JS('Object.getOwnPropertyDescriptor')
external JSObject? _getOwnPropertyDescriptor(JSObject target, String property);

@JS('Object.defineProperty')
external void _defineProperty(
  JSObject target,
  String property,
  JSObject descriptor,
);

@JS('Reflect.deleteProperty')
external bool _deleteProperty(JSObject target, String property);

@JS('EventTarget')
external JSObject get _eventTargetConstructor;

@JS('Proxy')
extension type _BrowserProxy._(JSObject _) implements JSObject {
  external _BrowserProxy(JSObject target, JSObject handler);
}

@JS('EventTarget')
extension type _BrowserEventTarget._(JSObject _) implements JSObject {
  external _BrowserEventTarget();
  external bool dispatchEvent(_BrowserEvent event);
}

@JS('Event')
extension type _BrowserEvent._(JSObject _) implements JSObject {
  external _BrowserEvent(String type);
}

void main() {
  test(
    'initialize with network enabled does not emit initial network event',
    () async {
      final platform = FlutterSystemEventsWeb();
      final events = <SystemEvent>[];
      final subscription = platform.events.listen(events.add);

      await platform.initialize(
        config: const SystemEventsConfig(network: NetworkConfig()),
      );
      await Future<void>.delayed(Duration.zero);

      expect(events, isEmpty);

      await subscription.cancel();
      await platform.dispose();
    },
  );

  test(
    'network events are suppressed when browser state is unchanged',
    () async {
      final platform = FlutterSystemEventsWeb();
      final events = <SystemEvent>[];
      final subscription = platform.events.listen(events.add);

      await platform.initialize(
        config: const SystemEventsConfig(network: NetworkConfig()),
      );

      html.window
        ..dispatchEvent(html.Event('online'))
        ..dispatchEvent(html.Event('offline'));
      await Future<void>.delayed(Duration.zero);

      expect(events, isEmpty);

      await subscription.cancel();
      await platform.dispose();
    },
  );

  test('currentThermal is unsupported on web', () {
    final platform = FlutterSystemEventsWeb();

    expect(platform.currentThermal(), throwsA(isA<UnsupportedError>()));
  });

  test(
    'orientation queries and events use the screen orientation type',
    () async {
      final platform = FlutterSystemEventsWeb();
      final events = <SystemEvent>[];
      addTearDown(platform.dispose);
      addTearDown(platform.events.listen(events.add).cancel);
      final setType = _overrideBrowserProperty(_screenOrientation, 'type');
      final screenOrientation = html.window.screen!.orientation!;
      setType('portrait-primary');

      expect(
        (await platform.currentOrientation()).orientation,
        ScreenOrientation.portraitUp,
      );
      await platform.initialize(
        config: const SystemEventsConfig(orientation: OrientationConfig()),
      );
      screenOrientation.dispatchEvent(html.Event('change'));
      for (final type in [
        'landscape-primary',
        'landscape-primary',
        'landscape-secondary',
        'portrait-secondary',
        'unrecognized',
      ]) {
        setType(type);
        screenOrientation.dispatchEvent(html.Event('change'));
      }
      await Future<void>.delayed(Duration.zero);

      expect(
        events.whereType<OrientationEvent>().map((event) => event.orientation),
        [
          ScreenOrientation.landscapeLeft,
          ScreenOrientation.landscapeRight,
          ScreenOrientation.portraitDown,
          ScreenOrientation.unknown,
        ],
      );

      await platform.dispose();
      setType('portrait-primary');
      screenOrientation.dispatchEvent(html.Event('change'));
      await Future<void>.delayed(Duration.zero);
      expect(events, hasLength(4));
    },
  );

  test('orientation is unsupported when the screen API is missing', () async {
    final platform = FlutterSystemEventsWeb();
    final setOrientation = _overrideBrowserProperty(_screen, 'orientation');
    setOrientation(null);
    addTearDown(platform.dispose);

    await platform.initialize(
      config: const SystemEventsConfig(orientation: OrientationConfig()),
    );
    await expectLater(
      platform.currentOrientation(),
      throwsA(isA<UnsupportedError>()),
    );
  });

  test(
    'battery queries and events report distinct browser snapshots',
    () async {
      final platform = FlutterSystemEventsWeb();
      final events = <SystemEvent>[];
      addTearDown(platform.dispose);
      addTearDown(platform.events.listen(events.add).cancel);
      final manager = _BrowserEventTarget()
        ..setProperty('level'.toJS, 0.42.toJS)
        ..setProperty('charging'.toJS, false.toJS);
      final getBattery = _overrideBrowserJsProperty(_navigator, 'getBattery');
      getBattery(() => Future<JSObject>.value(manager).toJS);

      final initial = await platform.currentBattery();
      expect(
        (initial.level, initial.charging, initial.state),
        (42, false, BatteryState.discharging),
      );
      await platform.initialize(
        config: const SystemEventsConfig(battery: BatteryConfig()),
      );
      await Future<void>.delayed(Duration.zero);
      expect(events, isEmpty);

      manager
        ..setProperty('charging'.toJS, true.toJS)
        ..dispatchEvent(_BrowserEvent('chargingchange'))
        ..dispatchEvent(_BrowserEvent('levelchange'))
        ..setProperty('level'.toJS, 1.toJS)
        ..dispatchEvent(_BrowserEvent('levelchange'));
      await Future<void>.delayed(Duration.zero);
      expect(
        events.whereType<BatteryEvent>().map(
          (event) => (event.level, event.charging, event.state),
        ),
        [(42, true, BatteryState.charging), (100, true, BatteryState.full)],
      );

      await platform.initialize(config: const SystemEventsConfig());
      manager
        ..setProperty('charging'.toJS, false.toJS)
        ..dispatchEvent(_BrowserEvent('chargingchange'));
      await Future<void>.delayed(Duration.zero);
      expect(events, hasLength(2));
      expect((await platform.currentBattery()).state, BatteryState.discharging);
    },
  );

  test(
    'battery is unsupported when absent or rejected by browser policy',
    () async {
      final platform = FlutterSystemEventsWeb();
      addTearDown(platform.dispose);
      final setSecureContext = _overrideBrowserProperty(
        _window,
        'isSecureContext',
      );
      final getBattery = _overrideBrowserJsProperty(_navigator, 'getBattery');
      getBattery(null);
      await expectLater(platform.currentBattery(), throwsUnsupportedError);
      await platform.initialize(
        config: const SystemEventsConfig(battery: BatteryConfig()),
      );

      var requests = 0;
      getBattery(() {
        requests++;
        return Future<JSObject>.error(
          StateError('Permissions policy blocked access'),
        ).toJS;
      });
      setSecureContext(false);
      await expectLater(platform.currentBattery(), throwsUnsupportedError);
      expect(requests, 0);
      setSecureContext(true);
      await expectLater(platform.currentBattery(), throwsUnsupportedError);
      expect(requests, 1);
      await platform.initialize(
        config: const SystemEventsConfig(battery: BatteryConfig()),
      );
      await Future<void>.delayed(Duration.zero);
    },
  );

  test('a pending battery lookup does not block or outlive disposal', () async {
    final platform = FlutterSystemEventsWeb();
    final events = <SystemEvent>[];
    addTearDown(platform.dispose);
    addTearDown(platform.events.listen(events.add).cancel);
    final manager = _BrowserEventTarget()
      ..setProperty('level'.toJS, 0.5.toJS)
      ..setProperty('charging'.toJS, true.toJS);
    final pending = Completer<JSObject>();
    final called = Completer<void>();
    _overrideBrowserJsProperty(_navigator, 'getBattery')(() {
      called.complete();
      return pending.future.toJS;
    });
    await platform.initialize(
      config: const SystemEventsConfig(battery: BatteryConfig()),
    );
    expect(called.isCompleted, isTrue);
    await platform.dispose();
    pending.complete(manager);
    await Future<void>.delayed(Duration.zero);
    manager
      ..setProperty('level'.toJS, 0.25.toJS)
      ..dispatchEvent(_BrowserEvent('levelchange'));
    await Future<void>.delayed(Duration.zero);
    expect(events, isEmpty);
  });

  test('time observes local date and timezone changes', () async {
    final platform = FlutterSystemEventsWeb();
    final events = <SystemEvent>[];
    addTearDown(platform.dispose);
    addTearDown(platform.events.listen(events.add).cancel);
    var day = DateTime(2026, 4, 5, 12).millisecondsSinceEpoch;
    var zone = 'Etc/GMT-8';
    _overrideJsValue(_date, 'now')((() => day.toJS).toJS);
    _overrideJsValue(_dateTimeFormatPrototype, 'resolvedOptions')(
      (() => JSObject()..setProperty('timeZone'.toJS, zone.toJS)).toJS,
    );
    final setHidden = _overrideBrowserProperty(_document, 'hidden');
    setHidden(false);
    void Function(Timer)? poll;
    final timer = Timer(const Duration(days: 1), () {});
    addTearDown(timer.cancel);

    await runZoned(
      () => platform.initialize(
        config: const SystemEventsConfig(time: TimeConfig()),
      ),
      zoneSpecification: ZoneSpecification(
        createPeriodicTimer: (_, _, _, _, callback) {
          poll = callback;
          return timer;
        },
      ),
    );
    await Future<void>.delayed(Duration.zero);
    expect(events, isEmpty);

    day = DateTime(2026, 4, 6, 12).millisecondsSinceEpoch;
    expect(poll, isNotNull);
    poll!(timer);
    await Future<void>.delayed(Duration.zero);
    expect(events.whereType<TimeEvent>().map((event) => event.reason), [
      TimeChangeReason.dateChanged,
    ]);

    setHidden(true);
    zone = 'Asia/Shanghai';
    poll!(timer);
    await Future<void>.delayed(Duration.zero);
    expect(events, hasLength(1));

    setHidden(false);
    html.document.dispatchEvent(html.Event('visibilitychange'));
    html.window.dispatchEvent(html.Event('focus'));
    await Future<void>.delayed(Duration.zero);
    expect(events.whereType<TimeEvent>().map((event) => event.reason), [
      TimeChangeReason.dateChanged,
      TimeChangeReason.timezoneChanged,
    ]);

    await platform.initialize(config: const SystemEventsConfig());
    expect(timer.isActive, isFalse);
    day = DateTime(2026, 4, 7, 12).millisecondsSinceEpoch;
    html.window.dispatchEvent(html.Event('focus'));
    await Future<void>.delayed(Duration.zero);
    expect(events, hasLength(2));
  });

  test(
    'screen emits only unlock transitions and releases the detector',
    () async {
      final platform = FlutterSystemEventsWeb();
      final events = <SystemEvent>[];
      addTearDown(platform.dispose);
      addTearDown(platform.events.listen(events.add).cancel);
      final detector = _BrowserEventTarget();
      var stopped = false;
      void report(String state) {
        detector
          ..setProperty('screenState'.toJS, state.toJS)
          ..dispatchEvent(_BrowserEvent('change'));
      }

      final start = ((JSObject options) {
        final signal = options['signal'] as JSObject;
        signal.callMethod<JSAny?>(
          'addEventListener'.toJS,
          'abort'.toJS,
          (() {
            stopped = true;
          }).toJS,
        );
        report('unlocked');
        return Future<JSAny?>.value().toJS;
      }).toJS;
      _installIdleDetector(detector, start);

      await platform.initialize(
        config: const SystemEventsConfig(screen: ScreenConfig()),
      );
      await Future<void>.delayed(Duration.zero);
      expect(events, isEmpty);

      report('unlocked');
      report('locked');
      report('locked');
      report('unlocked');
      report('unlocked');
      await Future<void>.delayed(Duration.zero);
      expect(events.whereType<ScreenEvent>().map((event) => event.change), [
        ScreenChange.unlocked,
      ]);

      await platform.initialize(config: const SystemEventsConfig());
      expect(stopped, isTrue);
      report('locked');
      report('unlocked');
      await Future<void>.delayed(Duration.zero);
      expect(events, hasLength(1));
    },
  );

  test(
    'screen observation does not persist after permission is denied',
    () async {
      final platform = FlutterSystemEventsWeb();
      final events = <SystemEvent>[];
      addTearDown(platform.dispose);
      addTearDown(platform.events.listen(events.add).cancel);
      final detector = _BrowserEventTarget();
      var starts = 0;
      _installIdleDetector(
        detector,
        ((JSObject _) {
          starts++;
          return Future<JSAny?>.error(StateError('NotAllowedError')).toJS;
        }).toJS,
      );

      await platform.initialize(
        config: const SystemEventsConfig(screen: ScreenConfig()),
      );
      await Future<void>.delayed(Duration.zero);
      expect(starts, 1);

      detector
        ..setProperty('screenState'.toJS, 'locked'.toJS)
        ..dispatchEvent(_BrowserEvent('change'))
        ..setProperty('screenState'.toJS, 'unlocked'.toJS)
        ..dispatchEvent(_BrowserEvent('change'));
      await Future<void>.delayed(Duration.zero);
      expect(events, isEmpty);
      await expectLater(
        platform.currentScreenBrightness(),
        throwsUnsupportedError,
      );
    },
  );

  test('initialization can replace and dispose browser listeners', () async {
    final platform = FlutterSystemEventsWeb();
    final events = <SystemEvent>[];
    addTearDown(platform.dispose);
    addTearDown(platform.events.listen(events.add).cancel);
    const config = SystemEventsConfig(lifecycle: LifecycleConfig());

    await platform.initialize(config: config);
    await platform.initialize(config: config);
    html.window
      ..dispatchEvent(html.Event('focus'))
      ..dispatchEvent(html.Event('blur'))
      ..dispatchEvent(html.Event('beforeunload'));
    await Future<void>.delayed(Duration.zero);

    expect(events.whereType<LifecycleEvent>().map((event) => event.state), [
      LifecycleState.resumed,
      LifecycleState.inactive,
      LifecycleState.detached,
    ]);

    await platform.initialize(config: const SystemEventsConfig());
    html.window.dispatchEvent(html.Event('blur'));
    await Future<void>.delayed(Duration.zero);
    expect(events, hasLength(3));

    await platform.initialize(config: config);
    await platform.dispose();
    html.window.dispatchEvent(html.Event('focus'));
    await Future<void>.delayed(Duration.zero);
    expect(events, hasLength(3));
  });

  test('keyboard emits only when crossing the visibility threshold', () async {
    final platform = FlutterSystemEventsWeb();
    final events = <SystemEvent>[];
    addTearDown(platform.dispose);
    addTearDown(platform.events.listen(events.add).cancel);
    final setHeight = _overrideBrowserProperty(_window, 'innerHeight');
    setHeight(1000);
    await platform.initialize(
      config: const SystemEventsConfig(keyboard: KeyboardConfig()),
    );

    for (final height in [850, 849, 800, 1000]) {
      setHeight(height);
      html.window.dispatchEvent(html.Event('resize'));
    }
    await Future<void>.delayed(Duration.zero);

    expect(
      events.whereType<KeyboardEvent>().map(
        (event) => (event.visible, event.height),
      ),
      [(true, 151.0), (false, 0.0)],
    );
  });

  test('network queries and change events use browser connectivity', () async {
    final platform = FlutterSystemEventsWeb();
    final events = <SystemEvent>[];
    addTearDown(platform.dispose);
    addTearDown(platform.events.listen(events.add).cancel);
    final setOnline = _overrideBrowserProperty(_navigator, 'onLine');
    setOnline(true);
    await platform.initialize(
      config: const SystemEventsConfig(network: NetworkConfig()),
    );
    expect((await platform.currentNetwork()).networkType, NetworkType.other);

    setOnline(false);
    html.window
      ..dispatchEvent(html.Event('offline'))
      ..dispatchEvent(html.Event('offline'));
    expect((await platform.currentNetwork()).networkType, NetworkType.none);
    setOnline(true);
    html.window.dispatchEvent(html.Event('online'));
    await Future<void>.delayed(Duration.zero);

    expect(
      events.whereType<NetworkEvent>().map(
        (event) => (event.online, event.networkType),
      ),
      [(false, NetworkType.none), (true, NetworkType.other)],
    );
  });
}

void Function(Object?) _overrideBrowserProperty(
  JSObject target,
  String property,
) {
  final set = _overrideJsValue(target, property);
  return (value) => set(value.jsify());
}

void _installIdleDetector(_BrowserEventTarget detector, JSFunction start) {
  detector.setProperty('start'.toJS, start);
  _overrideJsValue(_window, 'IdleDetector')(
    _BrowserProxy(
      _eventTargetConstructor,
      JSObject()..setProperty('construct'.toJS, (() => detector).toJS),
    ),
  );
}

void Function(JSPromise<JSObject> Function()?) _overrideBrowserJsProperty(
  JSObject target,
  String property,
) {
  final set = _overrideJsValue(target, property);
  return (value) => set(value?.toJS);
}

void Function(JSAny?) _overrideJsValue(JSObject target, String property) {
  final descriptor = _getOwnPropertyDescriptor(target, property);
  addTearDown(() {
    if (descriptor == null) {
      _deleteProperty(target, property);
    } else {
      _defineProperty(target, property, descriptor);
    }
  });
  return (value) {
    _defineProperty(
      target,
      property,
      JSObject()
        ..setProperty('value'.toJS, value)
        ..setProperty('configurable'.toJS, true.toJS),
    );
  };
}
