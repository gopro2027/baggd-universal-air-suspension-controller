// Game controller input for iOS. Pads are paired in the phone's Bluetooth settings; this module
// watches the GameController framework and sends each pad's state to JS as "onPadChange", in the
// layout baggd-ble's GamepadState uses (Bluepad32 bit values, stick up negative). The app maps it
// to valves; nothing here can move anything by itself.
import ExpoModulesCore
import GameController

public final class BaggdGamepadModule: Module {
  // Everything below is touched on the main queue only (GameController's default handler queue).
  private var ids: [ObjectIdentifier: String] = [:]
  private var lastSent: [ObjectIdentifier: [Double]] = [:]
  private var nextId = 1
  private var observers: [NSObjectProtocol] = []

  public func definition() -> ModuleDefinition {
    Name("BaggdGamepad")

    Events("onPadChange", "onPadDisconnect")

    OnCreate {
      DispatchQueue.main.async { self.start() }
    }

    OnDestroy {
      DispatchQueue.main.async { self.stop() }
    }

    // The first listener gets every pad that is already connected.
    OnStartObserving("onPadChange") {
      DispatchQueue.main.async { self.publishAll() }
    }
  }

  private func start() {
    let nc = NotificationCenter.default
    observers.append(nc.addObserver(forName: .GCControllerDidConnect, object: nil, queue: .main) { [weak self] note in
      if let c = note.object as? GCController { self?.attach(c) }
    })
    observers.append(nc.addObserver(forName: .GCControllerDidDisconnect, object: nil, queue: .main) { [weak self] note in
      if let c = note.object as? GCController { self?.detach(c) }
    })
    // A pad released while the app was away would otherwise look held when it comes back.
    observers.append(nc.addObserver(forName: UIApplication.didBecomeActiveNotification, object: nil, queue: .main) { [weak self] _ in
      self?.publishAll()
    })
    GCController.controllers().forEach { attach($0) }
  }

  private func stop() {
    observers.forEach { NotificationCenter.default.removeObserver($0) }
    observers.removeAll()
    GCController.controllers().forEach { $0.extendedGamepad?.valueChangedHandler = nil }
    ids.removeAll()
    lastSent.removeAll()
  }

  private func attach(_ c: GCController) {
    // Only full gamepads. A Siri Remote or other micro gamepad has no second stick.
    guard let pad = c.extendedGamepad else { return }
    let key = ObjectIdentifier(c)
    if ids[key] == nil {
      ids[key] = "ios-\(nextId)"
      nextId += 1
    }
    pad.valueChangedHandler = { [weak self, weak c] p, _ in
      guard let self = self, let c = c else { return }
      self.publish(c, p, force: false)
    }
    publish(c, pad, force: true)
  }

  private func detach(_ c: GCController) {
    let key = ObjectIdentifier(c)
    c.extendedGamepad?.valueChangedHandler = nil
    lastSent.removeValue(forKey: key)
    guard let id = ids.removeValue(forKey: key) else { return }
    sendEvent("onPadDisconnect", ["id": id])
  }

  private func publishAll() {
    for c in GCController.controllers() {
      if let p = c.extendedGamepad, ids[ObjectIdentifier(c)] != nil { publish(c, p, force: true) }
    }
  }

  private func publish(_ c: GCController, _ p: GCExtendedGamepad, force: Bool) {
    let key = ObjectIdentifier(c)
    guard let id = ids[key] else { return }

    var buttons = 0
    if p.buttonA.isPressed { buttons |= 0x0001 }
    if p.buttonB.isPressed { buttons |= 0x0002 }
    if p.buttonX.isPressed { buttons |= 0x0004 }
    if p.buttonY.isPressed { buttons |= 0x0008 }
    if p.leftShoulder.isPressed { buttons |= 0x0010 }
    if p.rightShoulder.isPressed { buttons |= 0x0020 }
    if p.leftTrigger.isPressed { buttons |= 0x0040 }
    if p.rightTrigger.isPressed { buttons |= 0x0080 }
    var dpad = 0
    if p.dpad.up.isPressed { dpad |= 0x01 }
    if p.dpad.down.isPressed { dpad |= 0x02 }
    if p.dpad.right.isPressed { dpad |= 0x04 }
    if p.dpad.left.isPressed { dpad |= 0x08 }
    var misc = 0
    if p.buttonHome?.isPressed == true { misc |= 0x01 }

    // GameController reports stick up as +1; baggd-ble wants up negative.
    let values: [Double] = [
      Double(p.leftThumbstick.xAxis.value),
      -Double(p.leftThumbstick.yAxis.value),
      Double(p.rightThumbstick.xAxis.value),
      -Double(p.rightThumbstick.yAxis.value),
      Double(p.leftTrigger.value),
      Double(p.rightTrigger.value),
      Double(buttons),
      Double(dpad),
      Double(misc),
    ]
    // Stick noise would otherwise send an event per tiny movement.
    if !force, let last = lastSent[key], last.count == values.count {
      var changed = false
      for i in 0..<values.count where abs(values[i] - last[i]) >= (i < 6 ? 0.02 : 0.5) {
        changed = true
        break
      }
      if !changed { return }
    }
    lastSent[key] = values

    sendEvent("onPadChange", [
      "id": id,
      "name": c.vendorName ?? "Game controller",
      "lx": values[0],
      "ly": values[1],
      "rx": values[2],
      "ry": values[3],
      "brake": values[4],
      "throttle": values[5],
      "buttons": buttons,
      "dpad": dpad,
      "misc": misc,
    ])
  }
}
