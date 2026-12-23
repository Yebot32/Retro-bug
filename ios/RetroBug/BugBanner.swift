// RetroBug contributors. SPDX-License-Identifier: Apache-2.0
import SwiftUI
import AVFoundation
import CoreMotion

/// Acceleration in m/s², with the same gravity filter and three alternating peaks as Android.
private struct ShakeDetector {
    var gravity = SIMD3<Double>.zero
    var previous = SIMD3<Double>.zero
    var last = 0.0
    var peak = 0.0
    var peaks = 0

    mutating func sample(_ data: CMAccelerometerData) -> Bool {
        let t = data.timestamp * 1000
        let a = data.acceleration
        let value = SIMD3(a.x, a.y, a.z) * 9.80665
        let dt = t - last
        last = t
        guard dt > 0, dt <= 300 else { gravity = value; peaks = 0; return false }
        gravity += (value - gravity) * (dt / (185 + dt))
        let delta = value - gravity
        if t - peak > 340 { peaks = 0 }
        let strength = (delta * delta).sum()
        guard strength >= 81, peaks == 0 || (t - peak >= 65 && (delta * previous).sum() <= -0.4 * strength)
        else { return false }
        previous = delta
        peak = t
        peaks += 1
        return peaks == 3
    }
}

struct BugBanner: UIViewRepresentable {
    let active: Bool
    let music: LibraryMusic
    @Binding var caption: String?

    func makeUIView(context: Context) -> BannerView {
        let view = BannerView(frame: .zero)
        view.onLine = { line in
            DispatchQueue.main.async { caption = line }
            music.speaking(line != nil)
        }
        return view
    }
    func updateUIView(_ view: BannerView, context: Context) { view.enabled = active }
    static func dismantleUIView(_ view: BannerView, coordinator: ()) { view.enabled = false }
}

final class BannerView: UIView {
    private static let lines = [
        "Oh, hello! You found me!", "Me? I exist thanks to Yebot32!", "Like RetroBug? Bring a friend next time.",
            "Hey! Stop shaking me. I mean it.", "I said stop!"
    ]
    private static let envelopes: [String] = [
        "00333311333211000000012102222110000000000",
        "0033333210000013333103310000003310022323210022110102100000000",
        "0013320133010222032100000000033310033311210000211000000000",
        "0000333310003310113202211000000033333332011000000000000000000000000000000000000000000000000000000000000000000000",
        "000033003320002321100000000000000000000000000233010133221000133103200110000000000000000000000000000000000000000000"
    ]
    private static let mouths = envelopes.map { text in text.utf8.map { $0 - 48 } }
    private static let idle = UIImage(named: "LibraryLandscape")
    private static let hills = UIImage(named: "scenery.png")
    private static let word = UIImage(named: "letters.png")
    private let motion = CMMotionManager()
    private var detector = ShakeDetector()
    private var angry = false
    private var display: CADisplayLink?
    private var start = 0.0
    private var voice: AVAudioPlayer?
    private var scene = -1
    private static let special = 5
    private static let breezeSeconds = 6.0
    private let theme = Holo.theme
    private lazy var wallpaper = Self.wallpaper(theme)
    private var welcome = 0.0
    private var ambient: CADisplayLink?
    private var secondLine = false
    private var duration = 0
    var onLine: ((String?) -> Void)?
    var enabled = false {
        didSet {
            guard enabled != oldValue else { return }
            if !enabled { finish() }
            listen()
        }
    }

    override init(frame: CGRect) {
        super.init(frame: frame)
        isOpaque = false
        contentMode = .redraw
        isAccessibilityElement = true
        accessibilityTraits = .button
        accessibilityLabel = "RetroBug"
        accessibilityHint = "Tap to say hello. Shake or hold for a surprise."
        if theme != .dusk { accessibilityLabel = "RetroBug, " + theme.label }
        // An iPad on a stand can play the same reactions without moving the device.
        let hold = UILongPressGestureRecognizer(target: self, action: #selector(holdBanner(_:)))
        let touch = UITapGestureRecognizer(target: self, action: #selector(tap))
        touch.require(toFail: hold)
        addGestureRecognizer(hold)
        addGestureRecognizer(touch)
        accessibilityCustomActions = [
            UIAccessibilityCustomAction(name: "Shake the banner", target: self, selector: #selector(accessibleShake))
        ]
    }
    required init?(coder: NSCoder) { fatalError("Use init()") }
    override func didMoveToWindow() {
        super.didMoveToWindow()
        ambient?.invalidate()
        ambient = nil
        if window == nil { finish() }
        else if theme != .dusk && !UIAccessibility.isReduceMotionEnabled {
            // The sparkles drift for a few seconds after the library appears.
            welcome = CACurrentMediaTime()
            let link = CADisplayLink(target: self, selector: #selector(breathe))
            link.preferredFramesPerSecond = 20
            link.add(to: .main, forMode: .common)
            ambient = link
        }
        listen()
    }
    @objc private func breathe() {
        if CACurrentMediaTime() - welcome >= Self.breezeSeconds {
            ambient?.invalidate()
            ambient = nil
        }
        if scene < 0 { setNeedsDisplay() }
    }
    override func accessibilityActivate() -> Bool { tap(); return true }
    @objc private func accessibleShake() -> Bool { shake(); return true }
    @objc private func tap() { react(Int.random(in: 0..<3)) }
    @objc private func holdBanner(_ gesture: UILongPressGestureRecognizer) {
        guard gesture.state == .began else { return }
        if theme == .dusk { shake() } else { react(Self.special) }
    }
    private func shake() {
        guard scene < 0 && enabled else { return }
        react(angry ? 4 : 3)
        angry.toggle()
    }
    private func listen() {
        guard enabled, window != nil, scene < 0, motion.isAccelerometerAvailable else {
            motion.stopAccelerometerUpdates()
            return
        }
        guard !motion.isAccelerometerActive else { return }
        detector = ShakeDetector()
        motion.accelerometerUpdateInterval = 0.02
        motion.startAccelerometerUpdates(to: .main) { [weak self] sample, _ in
            guard let self, let sample, self.scene < 0, self.enabled else { return }
            if self.detector.sample(sample) { self.shake() }
        }
    }
    private func react(_ choice: Int) {
        guard enabled, window != nil, scene < 0 else { return }
        scene = choice
        listen()
        secondLine = false
        let special = choice == Self.special
        duration = special ? 2450 : Self.mouths[choice].count * 50 + 320
        onLine?(special ? (theme == .kitkat ? "Android 4.4" : "Android 8.0") : Self.lines[choice])
        if !special, let url = Bundle.main.url(forResource: "bug\(choice)", withExtension: "wav") {
            voice = try? AVAudioPlayer(contentsOf: url)
            voice?.prepareToPlay()
        }
        let playing = voice?.play() == true
        start = CACurrentMediaTime()
        let link = CADisplayLink(target: self, selector: #selector(tick))
        link.preferredFramesPerSecond = UIAccessibility.isReduceMotionEnabled ? 10 : 60
        display = link
        link.add(to: .main, forMode: .common)
        AppLog.write("banner: scene \(choice) voice started=\(playing)")
    }
    private var milliseconds: Int { max(0, Int((CACurrentMediaTime() - start) * 1000)) }
    @objc private func tick() {
        let ms = milliseconds
        if ms >= duration { finish(); return }
        if (scene == 3 || scene == 4) && !secondLine && ms >= (scene == 4 ? 2250 : 4270) {
            secondLine = true
            onLine?(scene == 4 ? "Next time, you fix it." : "Sigh…")
        }
        if !UIAccessibility.isReduceMotionEnabled { setNeedsDisplay() }
    }
    private func finish() {
        guard scene >= 0 else { return }
        display?.invalidate()
        display = nil
        voice?.stop()
        voice = nil
        scene = -1
        onLine?(nil)
        setNeedsDisplay()
        listen()
    }
    private static func wallpaper(_ theme: LauncherTheme) -> UIImage? {
        if theme == .dusk { return hills }
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        return UIGraphicsImageRenderer(size: CGSize(width: 960, height: 224), format: format)
            .image { _ in RBDrawWallpaper(Int32(theme.rawValue)) }
    }

    private static var previews: [LauncherTheme: UIImage] = [:]

    /** The banner as the library draws it at rest. */
    static func preview(_ theme: LauncherTheme) -> UIImage {
        if let made = previews[theme] { return made }
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        let image = UIGraphicsImageRenderer(size: CGSize(width: 960, height: 224), format: format).image { _ in
            if theme != .dusk, let hills = wallpaper(theme), let word = word {
                RBDrawMascot(hills, word, Int32(theme.rawValue), -1, 0, 1000, 0, 0)
            } else {
                idle?.draw(in: CGRect(x: 0, y: 0, width: 960, height: 224))
            }
        }
        previews[theme] = image
        return image
    }

    override func draw(_ rect: CGRect) {
        guard let context = UIGraphicsGetCurrentContext() else { return }
        let scale = min(bounds.width / 960, bounds.height / 224)
        context.translateBy(x: bounds.midX - 480 * scale, y: bounds.midY - 112 * scale)
        context.scaleBy(x: scale, y: scale)
        let ms = milliseconds
        let elapsed = CACurrentMediaTime() - welcome
        let breeze = ambient == nil ? 0 : Float(elapsed / Self.breezeSeconds * 2 * .pi)
        let playing = scene >= 0 && ms < duration && !UIAccessibility.isReduceMotionEnabled
        guard playing || theme != .dusk, let hills = wallpaper, let word = Self.word else {
            context.interpolationQuality = .none
            Self.idle?.draw(in: CGRect(x: 0, y: 0, width: 960, height: 224))
            return
        }
        if !playing {
            RBDrawMascot(hills, word, Int32(theme.rawValue), -1, ambient == nil ? 0 : Int32(elapsed * 1000),
                         1000, 0, breeze)
            return
        }
        var mouth: Float = 0
        if scene != Self.special {
            let samples = Self.mouths[scene]
            let i = ms / 50
            let a = i < samples.count ? Float(samples[i]) : 0
            let b = i+1 < samples.count ? Float(samples[i+1]) : 0
            let f = Float(ms % 50) / 50
            mouth = 2 * (a + (b-a)*f*f*(3-2*f))
        }
        RBDrawMascot(hills, word, Int32(theme.rawValue), Int32(scene), Int32(ms), Int32(duration), mouth, breeze)
    }
}
