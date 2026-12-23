// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// The game view: a CAEAGLLayer-backed UIView, the session's render thread, touch forwarding and a small
// status/error overlay. The engine's C surface is rb_ios.h (platform/ios).

import SwiftUI
import UIKit
import QuartzCore

struct GameView: View {
    let apk: URL
    let lib: String
    let portrait: Bool
    @Environment(\.dismiss) private var dismiss
    @AppStorage("performanceOverlay") private var performanceOverlay = false
    @AppStorage("renderScale") private var renderScale = 1.0
    @AppStorage("runtimeJit") private var runtimeJit = true

    var body: some View {
        GeometryReader { geometry in
            let width = geometry.size.width
            let height = geometry.size.height
            let gameWidth = portrait && width > height ? height * height / width : width
            let overrideScale = UserDefaults.standard.double(forKey: "scale." + apk.lastPathComponent)
            GameSurface(apk: apk, lib: lib, performanceOverlay: performanceOverlay,
                        renderScale: overrideScale > 0 ? overrideScale : renderScale, runtimeJit: runtimeJit,
                        portrait: portrait)
                .frame(width: gameWidth, height: height)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(.black)
                .overlay(alignment: .leading) {
                    Color.clear.frame(width: 20)
                        .contentShape(Rectangle())
                        .gesture(DragGesture(minimumDistance: 20).onEnded { drag in
                            if drag.translation.width > 70 &&
                                drag.translation.width > abs(drag.translation.height) * 1.5 {
                                dismiss()
                            }
                        })
                        .accessibilityHidden(true)
                }
        }
        .ignoresSafeArea()
        .accessibilityAction(.escape) { dismiss() }
        .statusBarHidden(true)
        .onAppear { if portrait { Orientation.use(portrait: true) } }
        .onDisappear { if portrait { Orientation.use(portrait: false) } }
    }
}

private struct GameSurface: UIViewRepresentable {
    let apk: URL
    let lib: String
    let performanceOverlay: Bool
    let renderScale: Double
    let runtimeJit: Bool
    let portrait: Bool

    func makeUIView(context: Context) -> GameUIView {
        GameUIView(apk: apk, lib: lib, performanceOverlay: performanceOverlay,
                   renderScale: renderScale, runtimeJit: runtimeJit, portrait: portrait)
    }

    func updateUIView(_ uiView: GameUIView, context: Context) {}

    static func dismantleUIView(_ uiView: GameUIView, coordinator: ()) {
        uiView.endSession()
    }
}

final class GameUIView: UIView {
    private let apk: URL
    private let lib: String
    private let performanceOverlay: Bool
    private let runtimeJit: Bool
    private let portrait: Bool
    private let openedAt = CACurrentMediaTime()
    private var turnRequests = 0
    private var session: OpaquePointer?
    private var started = false
    private var lastSize = CGSize.zero

    private let errorLabel = UILabel()
    private let bootLabel = UILabel()
    private var beganLoading = CACurrentMediaTime()
    private let performanceLabel = UILabel()
    private var timer: Timer?
    private var lastFrameSample: (frames: Int32, time: TimeInterval)?

    private var touchIds: [ObjectIdentifier: Int32] = [:]
    private var nextTouch: Int32 = 0
    private var pad: PadControls?
    private var padIds: [PadControls.Finger: Int32] = [:]

    override class var layerClass: AnyClass { CAEAGLLayer.self }

    init(apk: URL, lib: String, performanceOverlay: Bool, renderScale: Double, runtimeJit: Bool, portrait: Bool) {
        self.portrait = portrait
        self.apk = apk
        self.lib = lib
        self.performanceOverlay = performanceOverlay
        self.runtimeJit = runtimeJit
        super.init(frame: .zero)
        backgroundColor = .black
        isMultipleTouchEnabled = true
        contentScaleFactor = UIScreen.main.scale * CGFloat(min(1.0, max(0.5, renderScale)))
        layer.contentsScale = contentScaleFactor
        if let eagl = layer as? CAEAGLLayer {
            eagl.drawableProperties = [
                kEAGLDrawablePropertyRetainedBacking: false,
                kEAGLDrawablePropertyColorFormat: kEAGLColorFormatRGBA8,
            ]
        }
        for label in [errorLabel, bootLabel] {
            label.numberOfLines = 0
            label.textColor = .white
            label.font = .systemFont(ofSize: 12, weight: .regular)
            label.translatesAutoresizingMaskIntoConstraints = false
            label.layer.shadowColor = UIColor.black.cgColor
            label.layer.shadowOpacity = 0.8
            label.layer.shadowRadius = 3
            addSubview(label)
        }
        bootLabel.text = "Opening " + apk.deletingPathExtension().lastPathComponent + "…"
        bootLabel.textAlignment = .center
        errorLabel.font = UIFont(name: "Roboto-Regular", size: 16) ?? .systemFont(ofSize: 16)
        errorLabel.textAlignment = .center
        bootLabel.font = .systemFont(ofSize: 15, weight: .medium)
        bootLabel.textColor = UIColor(red: 1, green: 0.96, blue: 0.87, alpha: 1)
        NSLayoutConstraint.activate([
            bootLabel.widthAnchor.constraint(lessThanOrEqualTo: widthAnchor, multiplier: 0.9),
            errorLabel.centerXAnchor.constraint(equalTo: centerXAnchor),
            errorLabel.widthAnchor.constraint(lessThanOrEqualToConstant: 520),
            errorLabel.leadingAnchor.constraint(greaterThanOrEqualTo: leadingAnchor, constant: 12),
            errorLabel.trailingAnchor.constraint(lessThanOrEqualTo: trailingAnchor, constant: -12),
            errorLabel.centerYAnchor.constraint(equalTo: centerYAnchor),
            bootLabel.centerXAnchor.constraint(equalTo: centerXAnchor),
            bootLabel.centerYAnchor.constraint(equalTo: centerYAnchor),
        ])
        if performanceOverlay {
            performanceLabel.font = .monospacedDigitSystemFont(ofSize: 12, weight: .medium)
            performanceLabel.textColor = .white
            performanceLabel.backgroundColor = UIColor.black.withAlphaComponent(0.7)
            performanceLabel.translatesAutoresizingMaskIntoConstraints = false
            addSubview(performanceLabel)
            NSLayoutConstraint.activate([
                performanceLabel.topAnchor.constraint(equalTo: safeAreaLayoutGuide.topAnchor, constant: 12),
                performanceLabel.trailingAnchor.constraint(equalTo: safeAreaLayoutGuide.trailingAnchor, constant: -12),
            ])
        }
        boot()
        pad = PadControls(view: self) { [weak self] kind, finger, point in self?.padTouch(kind, finger, point) }
        // The render thread stops drawing and calls the game's nativeOnPause/Resume itself; this only
        // flips a flag, so a backgrounding app never blocks on the guest.
        NotificationCenter.default.addObserver(
            self, selector: #selector(appWillResignActive), name: UIApplication.willResignActiveNotification,
            object: nil)
        NotificationCenter.default.addObserver(
            self, selector: #selector(appDidBecomeActive), name: UIApplication.didBecomeActiveNotification,
            object: nil)
    }

    required init?(coder: NSCoder) { fatalError("not used") }

    deinit {
        NotificationCenter.default.removeObserver(self)
        timer?.invalidate()
        if let s = session {
            rb_ios_stop_async(s)
        }
    }

    @objc private func appWillResignActive() {
        guard let s = session else { return }
        AppLog.write("game: app resign active -> pause")
        rb_ios_pause(s)
    }

    @objc private func appDidBecomeActive() {
        guard let s = session else { return }
        AppLog.write("game: app active -> resume")
        rb_ios_resume(s)
    }

    static func dataDir() -> String {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
        let dir = base.appendingPathComponent("RetroBug", isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir.path
    }

    private func boot() {
        var err = [CChar](repeating: 0, count: 16384)
        let dir = GameUIView.dataDir()
        AppLog.write("game: booting \(apk.lastPathComponent) lib=\(lib) dir=\(dir)")
        var created: OpaquePointer?
        apk.path.withCString { apkPtr in
            lib.withCString { libPtr in
                dir.withCString { dirPtr in
                    AppLog.url.path.withCString { logPtr in
                        created = rb_ios_create(apkPtr, libPtr, dirPtr, logPtr, 2, &err, Int32(err.count))
                    }
                }
            }
        }
        guard let created else {
            let text = String(cString: err)
            AppLog.write("game: create FAILED: \(text)")
            bootLabel.isHidden = true
            errorLabel.text = failureMessage(text)
            return
        }
        AppLog.write("game: session created")
        session = created
        rb_ios_set_runtime_jit(created, runtimeJit ? 1 : 0)
        timer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in
            self?.refreshStatus()
        }
    }

    // Keep raw diagnostics in the log. The overlay has room for a reason and a way back.
    private func failureMessage(_ text: String) -> String {
        let reason: String
        if text.contains("no bootstrap for") {
            reason = "RetroBug for iOS doesn’t support this game’s engine yet."
        } else if text.contains("no Tier I semantics") {
            reason = "This game uses an ARM instruction the interpreter doesn’t support yet."
        } else if text.contains("did not register UnityPlayer") {
            reason = "This version of Unity uses a graphics interface RetroBug doesn’t support yet."
        } else if text.contains("not a method or field ID") || text.contains("GetObjectClass: null") {
            reason = "An Android service this game needs is missing on iOS."
        } else if text.contains("guest memory") {
            reason = "The game stopped after a memory access error."
        } else if text.contains("exit_group") {
            reason = "The game exited unexpectedly."
        } else {
            reason = String(text.prefix(190))
        }
        return reason + "\n\nReturn to the library and hold the game to share its log."
    }

    private var lastError = ""

    private func refreshStatus() {
        guard let s = session else { return }
        var err = [CChar](repeating: 0, count: 4096)
        rb_ios_last_error(s, &err, Int32(err.count))
        let text = String(cString: err)
        if !text.isEmpty && text != lastError {
            lastError = text
            AppLog.write("game: error: \(text)")
            bootLabel.isHidden = true
            errorLabel.text = failureMessage(text)
        }
        let frames = rb_ios_frame_count(s)
        bootLabel.isHidden = frames > 0 || !(errorLabel.text ?? "").isEmpty
        if !bootLabel.isHidden {
            let elapsed = Int(CACurrentMediaTime() - beganLoading)
            let mode = rb_ios_session_engine(s)
            let label = mode == 2 ? "JIT" : mode == 1 ? "AOT" : "Loading"
            let time = String(format: "%d:%02d", elapsed / 60, elapsed % 60)
            let name = apk.deletingPathExtension().lastPathComponent
            bootLabel.text = "\(name)\n\n\(label)  ·  \(time)\nWaiting for the first frame" +
                (elapsed >= 8 ? "\n\nSwipe from the left edge to return to your library." : "")
        }
        if performanceOverlay && frames > 0 {
            let time = CACurrentMediaTime()
            if let previous = lastFrameSample, frames >= previous.frames, time > previous.time {
                let fps = Double(frames - previous.frames) / (time - previous.time)
                let engine = rb_ios_session_engine(s)
                let mode = engine == 2 ? "JIT" : engine == 1 ? "AOT" : "Interpreter"
                performanceLabel.text = String(format: " %.1f FPS · %@ ", fps, mode)
            }
            lastFrameSample = (frames, time)
        }
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        guard let s = session, bounds.width > 1, bounds.height > 1 else { return }
        // The engine cannot be restarted inside a running app, so a later size change only rescales the picture.
        if started { return }
        // A portrait game starts once the screen has finished turning. If the system refuses to turn, it
        // starts anyway, narrowed, after five seconds.
        if portrait && CACurrentMediaTime() - openedAt < 5 {
            let full = window?.bounds.size ?? .zero
            if full.width > full.height || abs(bounds.width - full.width) > 1 {
                // The first request can arrive before this screen is allowed to turn, so it is asked again.
                // A request made while the screen is still opening can be accepted and then dropped, and
                // repeating it changes nothing. Asking for landscape in between makes the next one count.
                turnRequests += 1
                Orientation.use(portrait: turnRequests % 5 != 0)
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.2) { [weak self] in self?.setNeedsLayout() }
                return
            }
        }
        lastSize = bounds.size
        beganLoading = CACurrentMediaTime()
        lastFrameSample = nil
        let scale = contentScaleFactor
        let w = Int32(bounds.width * scale)
        let h = Int32(bounds.height * scale)
        let screen = window?.windowScene?.screen ?? UIScreen.main
        let rotation: Int32
        switch window?.windowScene?.interfaceOrientation {
        case .landscapeLeft: rotation = 1
        case .portraitUpsideDown: rotation = 2
        case .landscapeRight: rotation = 3
        default: rotation = 0
        }
        rb_ios_set_display_info(s, rotation, Int32((160 * screen.scale).rounded()),
                               Float(screen.maximumFramesPerSecond))
        var err = [CChar](repeating: 0, count: 4096)
        let pointer = UnsafeMutableRawPointer(Unmanaged.passUnretained(layer).toOpaque())
        AppLog.write("game: start \(bounds.width)x\(bounds.height) @\(scale) -> \(w)x\(h) px")
        let ok = rb_ios_start(s, pointer, w, h, &err, Int32(err.count))
        started = ok != 0
        if started {
            AppLog.write("game: render thread started")
        } else {
            let text = String(cString: err)
            AppLog.write("game: start FAILED: \(text)")
            bootLabel.isHidden = true
            errorLabel.text = failureMessage(text)
        }
    }

    override func willMove(toWindow newWindow: UIWindow?) {
        super.willMove(toWindow: newWindow)
        if newWindow == nil { endSession() }
    }

    func endSession() {
        pad?.stop()
        pad = nil
        guard let s = session else { return }
        session = nil
        timer?.invalidate()
        timer = nil
        touchIds.removeAll()
        AppLog.write("game: leaving for the library (background shutdown)")
        rb_ios_stop_async(s)
    }

    // ---- touches: Cocos2d-x's Java layer scales MotionEvent coordinates by contentScaleFactor and forwards
    // (id, x, y, source). Here the points already are in our view, so the scale is the screen's.
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        for touch in touches {
            let id = nextTouch
            nextTouch += 1
            touchIds[ObjectIdentifier(touch)] = id
            send(0, touch)
        }
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        for touch in touches { send(1, touch) }
    }

    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        for touch in touches {
            send(2, touch)
            touchIds.removeValue(forKey: ObjectIdentifier(touch))
        }
    }

    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        for touch in touches {
            send(3, touch)
            touchIds.removeValue(forKey: ObjectIdentifier(touch))
        }
    }

    private func send(_ kind: Int32, _ touch: UITouch) {
        guard let id = touchIds[ObjectIdentifier(touch)] else { return }
        send(kind, id, touch.location(in: self))
    }

    // A controller's fingers share the touch ids with real ones.
    private func padTouch(_ kind: Int32, _ finger: PadControls.Finger, _ point: CGPoint) {
        if kind == 0 {
            padIds[finger] = nextTouch
            nextTouch += 1
        }
        guard let id = padIds[finger] else { return }
        send(kind, id, point)
    }

    private func send(_ kind: Int32, _ id: Int32, _ point: CGPoint) {
        guard let s = session else { return }
        let scale = Float(contentScaleFactor)
        // Touches are in the size the game started at, which a later turn of the screen does not change.
        let fit = started && bounds.width > 0 ? Float(lastSize.width / bounds.width) : 1
        let x = Float(point.x) * fit * scale
        let y = Float(point.y) * fit * scale
        switch kind {
        case 0: rb_ios_touch_begin(s, id, x, y)
        case 1: rb_ios_touch_move(s, id, x, y)
        case 2: rb_ios_touch_end(s, id, x, y)
        default: rb_ios_touch_cancel(s, id, x, y)
        }
    }
}
