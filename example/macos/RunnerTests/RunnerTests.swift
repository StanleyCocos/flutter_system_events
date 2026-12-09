import FlutterMacOS
import XCTest

@testable import flutter_system_events

class RunnerTests: XCTestCase {
  func testMemoryPressurePayloadUsesNativeSeverityAndIgnoresRecovery() {
    XCTAssertNil(memoryPressureEvent(.normal))
    XCTAssertEqual(memoryPressureEvent(.warning)?["type"] as? String, "memory")
    XCTAssertEqual(memoryPressureEvent(.warning)?["state"] as? String, "warning")
    XCTAssertEqual(memoryPressureEvent(.warning)?["level"] as? Int,
                   Int(DispatchSource.MemoryPressureEvent.warning.rawValue))

    let pressure: DispatchSource.MemoryPressureEvent = [.warning, .critical]
    XCTAssertEqual(memoryPressureEvent(pressure)?["state"] as? String, "low")
    XCTAssertEqual(memoryPressureEvent(pressure)?["level"] as? Int,
                   Int(DispatchSource.MemoryPressureEvent.critical.rawValue))
  }

  func testScreenSleepAndWakeAreObservedOnlyWhileEnabled() {
    let plugin = FlutterSystemEventsPlugin()
    var changes: [String] = []
    XCTAssertNil(plugin.onListen(withArguments: nil) { value in
      if let event = value as? [String: String], let change = event["change"] {
        XCTAssertEqual(event["type"], "screen")
        changes.append(change)
      }
    })
    let enable = FlutterMethodCall(methodName: "initialize", arguments: ["screen": true])
    plugin.handle(enable) { XCTAssertNil($0) }
    plugin.handle(enable) { XCTAssertNil($0) }
    XCTAssertTrue(changes.isEmpty)

    let center = NSWorkspace.shared.notificationCenter
    center.post(name: NSWorkspace.screensDidSleepNotification, object: NSWorkspace.shared)
    center.post(name: NSWorkspace.screensDidSleepNotification, object: NSWorkspace.shared)
    center.post(name: NSWorkspace.screensDidWakeNotification, object: NSWorkspace.shared)
    XCTAssertEqual(changes, ["off", "on"])

    plugin.handle(FlutterMethodCall(methodName: "dispose", arguments: nil)) { XCTAssertNil($0) }
    center.post(name: NSWorkspace.screensDidSleepNotification, object: NSWorkspace.shared)
    XCTAssertEqual(changes, ["off", "on"])
  }

  func testCurrentThermalReportsThePlatformStateWithoutInitialization() {
    let plugin = FlutterSystemEventsPlugin()
    let received = expectation(description: "currentThermal returns")

    plugin.handle(FlutterMethodCall(methodName: "currentThermal", arguments: nil)) { value in
      let event = value as? [String: Any]
      XCTAssertEqual(event?["type"] as? String, "thermal")
      XCTAssertNotNil(event?["state"] as? String)
      received.fulfill()
    }

    waitForExpectations(timeout: 1)
  }

  func testThermalOnlyEmitsChangesUntilDisabled() {
    let plugin = FlutterSystemEventsPlugin()
    var state = ProcessInfo.ThermalState.nominal
    plugin.readThermalState = { state }
    var states: [String] = []
    XCTAssertNil(plugin.onListen(withArguments: nil) { value in
      if let event = value as? [String: String], let state = event["state"] {
        XCTAssertEqual(event["type"], "thermal")
        states.append(state)
      }
    })
    plugin.handle(FlutterMethodCall(methodName: "initialize", arguments: ["thermal": true])) {
      XCTAssertNil($0)
    }
    let center = NotificationCenter.default
    let notification = ProcessInfo.thermalStateDidChangeNotification
    center.post(name: notification, object: nil)
    XCTAssertTrue(states.isEmpty)

    state = .fair
    center.post(name: notification, object: nil)
    center.post(name: notification, object: nil)
    state = .serious
    center.post(name: notification, object: nil)
    XCTAssertEqual(states, ["fair", "serious"])

    plugin.handle(FlutterMethodCall(methodName: "initialize", arguments: ["thermal": false])) {
      XCTAssertNil($0)
    }
    state = .critical
    center.post(name: notification, object: nil)
    XCTAssertEqual(states, ["fair", "serious"])
  }

  func testLifecycleNotificationsStopAfterReconfigurationAndDispose() {
    let plugin = FlutterSystemEventsPlugin()
    var states: [String] = []
    XCTAssertNil(plugin.onListen(withArguments: nil) { value in
      if let event = value as? [String: Any], let state = event["state"] as? String {
        XCTAssertEqual(event["type"] as? String, "lifecycle")
        states.append(state)
      }
    })
    let enable = FlutterMethodCall(methodName: "initialize", arguments: ["lifecycle": true])
    plugin.handle(enable) { XCTAssertNil($0) }
    plugin.handle(enable) { XCTAssertNil($0) }

    let notifications = NotificationCenter.default
    notifications.post(name: NSApplication.didBecomeActiveNotification, object: nil)
    notifications.post(name: NSApplication.willResignActiveNotification, object: nil)
    notifications.post(name: NSApplication.didResignActiveNotification, object: nil)
    notifications.post(name: NSApplication.willTerminateNotification, object: nil)
    XCTAssertEqual(states, ["resumed", "inactive", "paused", "detached"])

    plugin.handle(FlutterMethodCall(methodName: "initialize", arguments: ["lifecycle": false])) {
      XCTAssertNil($0)
    }
    notifications.post(name: NSApplication.didResignActiveNotification, object: nil)
    XCTAssertEqual(states.count, 4)

    plugin.handle(enable) { XCTAssertNil($0) }
    plugin.handle(FlutterMethodCall(methodName: "dispose", arguments: nil)) { XCTAssertNil($0) }
    notifications.post(name: NSApplication.didBecomeActiveNotification, object: nil)
    XCTAssertEqual(states.count, 4)
  }

  func testTimeNotificationsMapToReasonsAndStopAfterCancellation() {
    let plugin = FlutterSystemEventsPlugin()
    var reasons: [String] = []
    plugin.handle(FlutterMethodCall(methodName: "initialize", arguments: ["time": true])) {
      XCTAssertNil($0)
    }
    defer {
      plugin.handle(FlutterMethodCall(methodName: "dispose", arguments: nil)) { XCTAssertNil($0) }
    }
    XCTAssertNil(plugin.onListen(withArguments: nil) { value in
      if let event = value as? [String: Any], let reason = event["reason"] as? String {
        XCTAssertEqual(event["type"] as? String, "time")
        reasons.append(reason)
      }
    })

    let notifications = NotificationCenter.default
    notifications.post(name: .NSSystemClockDidChange, object: nil)
    notifications.post(name: .NSSystemTimeZoneDidChange, object: nil)
    notifications.post(name: .NSCalendarDayChanged, object: nil)
    XCTAssertEqual(reasons, ["timeChanged", "timezoneChanged", "dateChanged"])

    XCTAssertNil(plugin.onCancel(withArguments: nil))
    notifications.post(name: .NSSystemClockDidChange, object: nil)
    XCTAssertEqual(reasons.count, 3)
  }

  func testInitialize() {
    let plugin = FlutterSystemEventsPlugin()
    let call = FlutterMethodCall(methodName: "initialize", arguments: [])
    let resultExpectation = expectation(description: "result block must be called.")

    plugin.handle(call) { result in
      XCTAssertNil(result)
      resultExpectation.fulfill()
    }

    waitForExpectations(timeout: 1)
  }

  func testKeyboardInitializeDoesNotEmitHiddenEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: Any?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["keyboard": true])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    XCTAssertNil(event)
  }

  func testKeyboardDisabledDoesNotEmitEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: Any?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["keyboard": false])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    XCTAssertNil(event)
  }

  func testLifecycleInitializeObservesActiveEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: [String: Any]?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value as? [String: Any]
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["lifecycle": true])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    NotificationCenter.default.post(name: NSApplication.didBecomeActiveNotification, object: nil)

    XCTAssertEqual(event?["type"] as? String, "lifecycle")
    XCTAssertEqual(event?["state"] as? String, "resumed")
  }

  func testLifecycleDisabledDoesNotEmitEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: Any?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["lifecycle": false])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    NotificationCenter.default.post(name: NSApplication.didBecomeActiveNotification, object: nil)

    XCTAssertNil(event)
  }

  func testCurrentNetworkReturnsNetworkEvent() {
    let plugin = FlutterSystemEventsPlugin()
    let resultExpectation = expectation(description: "currentNetwork returns.")

    plugin.handle(FlutterMethodCall(methodName: "currentNetwork", arguments: nil)) { result in
      let event = result as? [String: Any]

      XCTAssertEqual(event?["type"] as? String, "network")
      XCTAssertNotNil(event?["online"] as? Bool)
      XCTAssertNotNil(event?["networkType"] as? String)
      resultExpectation.fulfill()
    }

    waitForExpectations(timeout: 5)
  }

  func testTimeInitializeObservesTimezoneEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: [String: Any]?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value as? [String: Any]
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["time": true])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    NotificationCenter.default.post(name: NSNotification.Name.NSSystemTimeZoneDidChange, object: nil)

    XCTAssertEqual(event?["type"] as? String, "time")
    XCTAssertEqual(event?["reason"] as? String, "timezoneChanged")
  }

  func testTimeDisabledDoesNotEmitEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: Any?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["time": false])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    NotificationCenter.default.post(name: NSNotification.Name.NSSystemTimeZoneDidChange, object: nil)

    XCTAssertNil(event)
  }

  func testCurrentBatteryReturnsBatteryEvent() {
    let plugin = FlutterSystemEventsPlugin()

    plugin.handle(FlutterMethodCall(methodName: "currentBattery", arguments: nil)) { result in
      let event = result as? [String: Any]

      XCTAssertEqual(event?["type"] as? String, "battery")
      XCTAssertNotNil(event?["level"] as? Int)
      XCTAssertNotNil(event?["charging"] as? Bool)
      XCTAssertNotNil(event?["state"] as? String)
    }
  }

  func testCurrentOrientationReturnsOrientationEvent() {
    let plugin = FlutterSystemEventsPlugin()

    plugin.handle(FlutterMethodCall(methodName: "currentOrientation", arguments: nil)) { result in
      let event = result as? [String: Any]

      XCTAssertEqual(event?["type"] as? String, "orientation")
      XCTAssertNotNil(event?["orientation"] as? String)
    }
  }

  func testOrientationInitializeDoesNotEmitCurrentEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: Any?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["orientation": true])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    XCTAssertNil(event)
  }

  func testNetworkSnapshotComparesConnectivityStateOnly() {
    XCTAssertEqual(
      NetworkSnapshot(event: ["type": "network", "online": true, "networkType": "wifi"]),
      NetworkSnapshot(event: ["type": "network", "online": true, "networkType": "wifi"])
    )
    XCTAssertNotEqual(
      NetworkSnapshot(event: ["type": "network", "online": true, "networkType": "wifi"]),
      NetworkSnapshot(event: ["type": "network", "online": false, "networkType": "none"])
    )
  }

  func testBatterySnapshotComparesBatteryStateOnly() {
    XCTAssertEqual(
      BatterySnapshot(event: ["type": "battery", "level": 100, "charging": true, "state": "full"]),
      BatterySnapshot(event: ["type": "battery", "level": 100, "charging": true, "state": "full"])
    )
  }

  func testOrientationSnapshotComparesOrientationOnly() {
    XCTAssertEqual(
      OrientationSnapshot(event: ["type": "orientation", "orientation": "portraitUp"]),
      OrientationSnapshot(event: ["type": "orientation", "orientation": "portraitUp"])
    )
  }
}
