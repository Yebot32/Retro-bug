// RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Game controller support for touch-only games, with the same mapping as Android's PadMap: the sticks move an
// on-screen cursor; A is a finger at the cursor, so holding it while steering drags; the d-pad swipes from the
// middle of the screen; the shoulder buttons hold the left or right side; X taps the middle.
import GameController
import UIKit

final class PadControls: NSObject {
    enum Finger: Int, CaseIterable { case a, swipe, left, right, x }

    /// Phase 0 down, 1 move, 2 up; the point is in the view's coordinates.
    private let touch: (Int32, Finger, CGPoint) -> Void
    private weak var view: UIView?
    private let cursor = CAShapeLayer()
    private let shadow = CAShapeLayer()
    private var link: CADisplayLink?
    private var observer: NSObjectProtocol?
    private var fingers: [Finger: CGPoint] = [:]
    private var position = CGPoint.zero
    private var size = CGSize.zero
    private var idle = 3.0
    private var hat = (x: 0, y: 0)
    private var swipe = (age: 0.0, dx: CGFloat(0), dy: CGFloat(0))
    private var held: Set<String> = []

    init(view: UIView, touch: @escaping (Int32, Finger, CGPoint) -> Void) {
        self.view = view
        self.touch = touch
        super.init()
        for (layer, color, width) in [(shadow, UIColor.black.withAlphaComponent(0.8), CGFloat(4)),
                                      (cursor, UIColor.white, CGFloat(2))] {
            layer.path = UIBezierPath(ovalIn: CGRect(x: -12, y: -12, width: 24, height: 24)).cgPath
            layer.fillColor = nil
            layer.strokeColor = color.cgColor
            layer.lineWidth = width
            layer.zPosition = 100
            layer.isHidden = true
            view.layer.addSublayer(layer)
        }
        observer = NotificationCenter.default.addObserver(
            forName: .GCControllerDidConnect, object: nil, queue: .main) { [weak self] _ in self?.watch() }
        watch()
    }

    private func watch() {
        guard !GCController.controllers().isEmpty, link == nil else { return }
        let link = CADisplayLink(target: self, selector: #selector(tick))
        link.add(to: .main, forMode: .common)
        self.link = link
        AppLog.write("controller: buttons and sticks drive touch")
    }

    func stop() {
        link?.invalidate()
        link = nil
        if let observer { NotificationCenter.default.removeObserver(observer) }
        observer = nil
        for finger in Finger.allCases { release(finger) }
        cursor.removeFromSuperlayer()
        shadow.removeFromSuperlayer()
    }

    // Reading the state once a frame needs no handlers on the controller to undo later.
    @objc private func tick(_ link: CADisplayLink) {
        guard let view, view.bounds.width > 0,
              let pad = (GCController.current ?? GCController.controllers().first)?.extendedGamepad else { return }
        if view.bounds.size != size {
            size = view.bounds.size
            position = CGPoint(x: size.width / 2, y: size.height / 2)
        }
        let seconds = min(0.05, link.targetTimestamp - link.timestamp)

        // Whichever stick is pushed further. GameController's up is positive.
        var x = pad.leftThumbstick.xAxis.value, y = -pad.leftThumbstick.yAxis.value
        let rx = pad.rightThumbstick.xAxis.value, ry = -pad.rightThumbstick.yAxis.value
        if abs(rx) + abs(ry) > abs(x) + abs(y) { x = rx; y = ry }
        if abs(x) <= 0.2 { x = 0 }
        if abs(y) <= 0.2 { y = 0 }

        button("a", pad.buttonA.isPressed) { down in
            if down { idle = 0; press(.a, position) } else { release(.a) }
        }
        button("x", pad.buttonX.isPressed) { down in
            if down { press(.x, CGPoint(x: size.width / 2, y: size.height / 2)) } else { release(.x) }
        }
        side(.left, "l", pad.leftShoulder.isPressed || pad.leftTrigger.isPressed, 0.15)
        side(.right, "r", pad.rightShoulder.isPressed || pad.rightTrigger.isPressed, 0.85)
        direction(pad.dpad.left.isPressed ? -1 : pad.dpad.right.isPressed ? 1 : 0,
                  pad.dpad.up.isPressed ? -1 : pad.dpad.down.isPressed ? 1 : 0)

        if x != 0 || y != 0 {
            let step = min(size.width, size.height) * seconds
            position.x = min(max(position.x + CGFloat(x) * step, 0), size.width - 1)
            position.y = min(max(position.y + CGFloat(y) * step, 0), size.height - 1)
            idle = 0
            if fingers[.a] != nil { move(.a, position) }
        } else if fingers[.a] == nil {
            idle += seconds
        }
        if fingers[.swipe] != nil {
            swipe.age += seconds
            let t = CGFloat(min(1, swipe.age / 0.1))
            move(.swipe, CGPoint(x: size.width / 2 + swipe.dx * t, y: size.height / 2 + swipe.dy * t))
            if t >= 1 { release(.swipe) }
        }

        CATransaction.begin()
        CATransaction.setDisableActions(true)
        for layer in [shadow, cursor] {
            layer.isHidden = idle >= 3
            layer.position = position
        }
        CATransaction.commit()
    }

    private func button(_ name: String, _ pressed: Bool, _ change: (Bool) -> Void) {
        guard pressed != held.contains(name) else { return }
        if pressed { held.insert(name) } else { held.remove(name) }
        change(pressed)
    }

    private func side(_ finger: Finger, _ name: String, _ pressed: Bool, _ across: CGFloat) {
        button(name, pressed) { down in
            if down { press(finger, CGPoint(x: size.width * across, y: size.height * 0.8)) } else { release(finger) }
        }
    }

    /// A swipe starts when a direction is first reported.
    private func direction(_ x: Int, _ y: Int) {
        let newX = x != 0 && x != hat.x, newY = y != 0 && y != hat.y
        hat = (x, y)
        guard newX || newY else { return }
        release(.swipe)
        let length = 0.3 * min(size.width, size.height)
        swipe = (0, newX ? CGFloat(x) * length : 0, newX ? 0 : CGFloat(y) * length)
        press(.swipe, CGPoint(x: size.width / 2, y: size.height / 2))
    }

    private func press(_ finger: Finger, _ point: CGPoint) {
        guard fingers[finger] == nil else { return }
        fingers[finger] = point
        touch(0, finger, point)
    }

    private func move(_ finger: Finger, _ point: CGPoint) {
        fingers[finger] = point
        touch(1, finger, point)
    }

    private func release(_ finger: Finger) {
        guard let point = fingers.removeValue(forKey: finger) else { return }
        touch(2, finger, point)
    }
}
