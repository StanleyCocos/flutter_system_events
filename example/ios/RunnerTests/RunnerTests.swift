import Flutter
import UIKit
import XCTest

@testable import flutter_system_events

class RunnerTests: XCTestCase {
  func testKeyboardNotificationsReportFrameHeightAndVisibility() {
    let plugin = FlutterSystemEventsPlugin()
    var events: [[String: Any]] = []
    XCTAssertNil(plugin.onListen(withArguments: nil) { value in
      if let event = value as? [String: Any] { events.append(event) }
    })
    plugin.handle(FlutterMethodCall(methodName: "initialize", arguments: ["keyboard": true])) {
      XCTAssertNil($0)
    }
    defer {
      plugin.handle(FlutterMethodCall(methodName: "dispose", arguments: nil)) { XCTAssertNil($0) }
    }

    let center = NotificationCenter.default
    center.post(name: UIResponder.keyboardWillShowNotification, object: nil, userInfo: [
      UIResponder.keyboardFrameEndUserInfoKey: CGRect(x: 0, y: 300, width: 360, height: 240.5),
    ])
    center.post(name: UIResponder.keyboardWillShowNotification, object: nil)
    center.post(name: UIResponder.keyboardWillHideNotification, object: nil)

    XCTAssertEqual(events.compactMap { $0["type"] as? String }, ["keyboard", "keyboard", "keyboard"])
    XCTAssertEqual(events.compactMap { $0["visible"] as? Bool }, [true, true, false])
    XCTAssertEqual(events.compactMap { ($0["height"] as? NSNumber)?.doubleValue }, [240.5, 0, 0])
  }

  func testSystemNotificationsMapToConfiguredEvents() {
    let plugin = FlutterSystemEventsPlugin()
    var events: [[String: Any]] = []
    XCTAssertNil(plugin.onListen(withArguments: nil) { value in
      if let event = value as? [String: Any] { events.append(event) }
    })
    let flags = ["lifecycle": true, "memory": true, "time": true, "screen": true]
    plugin.handle(FlutterMethodCall(methodName: "initialize", arguments: flags)) { XCTAssertNil($0) }
    defer {
      plugin.handle(FlutterMethodCall(methodName: "dispose", arguments: nil)) { XCTAssertNil($0) }
    }

    let notifications: [(Notification.Name, String, String, String)] = [
      (UIApplication.didBecomeActiveNotification, "lifecycle", "state", "resumed"),
      (UIApplication.willResignActiveNotification, "lifecycle", "state", "inactive"),
      (UIApplication.didEnterBackgroundNotification, "lifecycle", "state", "paused"),
      (UIApplication.willTerminateNotification, "lifecycle", "state", "detached"),
      (UIApplication.didReceiveMemoryWarningNotification, "memory", "state", "warning"),
      (UIApplication.significantTimeChangeNotification, "time", "reason", "timeChanged"),
      (.NSSystemTimeZoneDidChange, "time", "reason", "timezoneChanged"),
      (.NSCalendarDayChanged, "time", "reason", "dateChanged"),
      (UIScreen.brightnessDidChangeNotification, "screen", "change", "brightness"),
      (UIApplication.protectedDataDidBecomeAvailableNotification, "screen", "change", "unlocked"),
    ]
    for (notification, type, key, expected) in notifications {
      events.removeAll()
      NotificationCenter.default.post(name: notification, object: nil)
      XCTAssertEqual(events.count, 1, notification.rawValue)
      XCTAssertEqual(events.first?["type"] as? String, type)
      XCTAssertEqual(events.first?[key] as? String, expected)
    }
  }

  func testReinitializationAndDisposeRemoveExistingObservers() {
    let plugin = FlutterSystemEventsPlugin()
    var count = 0
    XCTAssertNil(plugin.onListen(withArguments: nil) { _ in count += 1 })
    let initialize = FlutterMethodCall(methodName: "initialize", arguments: ["screenshot": true])
    plugin.handle(initialize) { XCTAssertNil($0) }
    plugin.handle(initialize) { XCTAssertNil($0) }
    NotificationCenter.default.post(name: UIApplication.userDidTakeScreenshotNotification, object: nil)
    XCTAssertEqual(count, 1)

    XCTAssertNil(plugin.onCancel(withArguments: nil))
    NotificationCenter.default.post(name: UIApplication.userDidTakeScreenshotNotification, object: nil)
    XCTAssertEqual(count, 1)

    XCTAssertNil(plugin.onListen(withArguments: nil) { _ in count += 1 })
    plugin.handle(FlutterMethodCall(methodName: "dispose", arguments: nil)) { XCTAssertNil($0) }
    NotificationCenter.default.post(name: UIApplication.userDidTakeScreenshotNotification, object: nil)
    XCTAssertEqual(count, 1)
  }

  func testCurrentScreenBrightnessUsesDoublePayload() {
    let plugin = FlutterSystemEventsPlugin()
    let received = expectation(description: "currentScreenBrightness returns")
    plugin.handle(FlutterMethodCall(methodName: "currentScreenBrightness", arguments: nil)) { value in
      let event = value as? [String: Any]
      XCTAssertEqual(event?["type"] as? String, "screen")
      XCTAssertEqual(event?["change"] as? String, "brightness")
      XCTAssertEqual(event?["brightness"] as? Double, Double(UIScreen.main.brightness))
      received.fulfill()
    }
    waitForExpectations(timeout: 1)
  }

  func testOrientationPayloadMapsEveryDeviceOrientation() {
    let scenarios: [(UIDeviceOrientation, String)] = [
      (.portrait, "portraitUp"), (.portraitUpsideDown, "portraitDown"),
      (.landscapeLeft, "landscapeLeft"), (.landscapeRight, "landscapeRight"),
      (.faceUp, "unknown"), (.faceDown, "unknown"), (.unknown, "unknown"),
    ]
    for (orientation, expected) in scenarios {
      let event = orientationEvent(from: orientation)
      XCTAssertEqual(event["type"] as? String, "orientation")
      XCTAssertEqual(event["orientation"] as? String, expected)
    }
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

  func testScreenshotEnabledEmitsScreenshotEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: [String: Any]?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value as? [String: Any]
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["screenshot": true])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    NotificationCenter.default.post(name: UIApplication.userDidTakeScreenshotNotification, object: nil)

    XCTAssertEqual(event?["type"] as? String, "screenshot")
  }

  func testScreenshotDisabledDoesNotEmitScreenshotEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: Any?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["screenshot": false])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    NotificationCenter.default.post(name: UIApplication.userDidTakeScreenshotNotification, object: nil)

    XCTAssertNil(event)
  }

  func testThermalEnabledDoesNotEmitInitialOrUnchangedEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: Any?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["thermal": true])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    NotificationCenter.default.post(name: ProcessInfo.thermalStateDidChangeNotification, object: nil)

    XCTAssertNil(event)
  }

  func testThermalDisabledDoesNotEmitThermalEvent() {
    let plugin = FlutterSystemEventsPlugin()
    var event: Any?

    _ = plugin.onListen(withArguments: nil) { value in
      event = value
    }

    let call = FlutterMethodCall(methodName: "initialize", arguments: ["thermal": false])
    plugin.handle(call) { result in
      XCTAssertNil(result)
    }

    NotificationCenter.default.post(name: ProcessInfo.thermalStateDidChangeNotification, object: nil)

    XCTAssertNil(event)
  }

  func testThermalStateEventMapsProcessInfoStates() {
    XCTAssertEqual(thermalEvent(from: .nominal)["state"] as? String, "nominal")
    XCTAssertEqual(thermalEvent(from: .fair)["state"] as? String, "fair")
    XCTAssertEqual(thermalEvent(from: .serious)["state"] as? String, "serious")
    XCTAssertEqual(thermalEvent(from: .critical)["state"] as? String, "critical")
  }

  func testCurrentThermalReturnsThermalEvent() {
    let plugin = FlutterSystemEventsPlugin()

    plugin.handle(FlutterMethodCall(methodName: "currentThermal", arguments: nil)) { result in
      let event = result as? [String: Any]

      XCTAssertEqual(event?["type"] as? String, "thermal")
      XCTAssertNotNil(event?["state"] as? String)
    }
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

  func testThermalSnapshotComparesThermalStateOnly() {
    XCTAssertEqual(
      ThermalSnapshot(event: ["type": "thermal", "state": "nominal"]),
      ThermalSnapshot(event: ["type": "thermal", "state": "nominal"])
    )
  }
}
