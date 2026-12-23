// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// RetroBug's own settings, as the Android launcher's Holo preference rows: the accent colour (Holo blue,
// green, orange, purple) and About. Tapping the version seven times turns on the developer tools — the
// engine line, the library to boot, the log — kept out of a player's way, the way Android keeps its own.

import SwiftUI

struct SettingsView: View {
    @ObservedObject var holo: HoloState
    @Binding var libName: String
    let onBack: () -> Void
    let onShareLog: () -> Void
    let updateStatus: String
    let checkUpdates: () -> Void

    @AppStorage("menuMusic") private var menuMusic = true
    @State private var taps = 0
    @State private var toast: String?
    @State private var jitAvailable = false
    @AppStorage("performanceOverlay") private var performanceOverlay = false
    @AppStorage("renderScale") private var renderScale = 1.0
    @AppStorage("runtimeJit") private var runtimeJit = true

    private var versionLine: String {
        Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "?"
    }

    var body: some View {
        VStack(spacing: 0) {
            HoloActionBar(title: "Settings", accent: holo.accent) {
                HoloBarAction(label: "Done", accent: holo.accent, action: onBack)
            }
            ScrollView {
                LazyVStack(spacing: 0) {
                    HoloSection(title: "Personalise", accent: holo.accent)
                    HStack(spacing: 6) {
                        ForEach(LauncherTheme.allCases, id: \.self) { themeTile($0) }
                    }
                    .padding(.horizontal, 12).padding(.top, 12)
                    Text("Hold the KitKat or Oreo banner for a surprise.")
                        .font(Holo.regular(13)).foregroundColor(Holo.text3)
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .padding(.horizontal, 20).padding(.top, 8)
                    HoloRow(title: "Accent colour",
                            subtitle: "Tap to change the highlight colour",
                            accent: holo.accent,
                            action: { holo.nextAccent() }) {
                        HoloValue(text: holo.accentName, accent: holo.accent)
                    }
                    HoloDivider()

                    setting("Menu music", "Stops when you open a game or leave RetroBug.", $menuMusic)
                    HoloSection(title: "Gameplay", accent: holo.accent)
                    setting("Performance overlay", "Shows FPS and CPU mode. Restart the game to apply.", $performanceOverlay)
                    HoloRow(title: "Render scale", subtitle: "Lower resolution reduces graphics work. Applies on launch.",
                            accent: holo.accent, action: {
                        renderScale = renderScale > 0.75 ? 0.75 : renderScale > 0.5 ? 0.5 : 1.0
                    }) {
                        HoloValue(text: "\(Int(renderScale * 100))%", accent: holo.accent)
                    }
                    HoloDivider()
                    HoloRow(title: "Runtime JIT", subtitle: runtimeJit ? (jitAvailable ? "Available for the next game." : "Unavailable in this session. Games can still run with the interpreter.") : "JIT is off.",
                            accent: holo.accent, action: { runtimeJit.toggle() }) {
                        HoloValue(text: runtimeJit ? "Automatic" : "Off", accent: holo.accent)
                    }
                    HoloDivider()

                    HoloSection(title: "About", accent: holo.accent)
                    HoloRow(title: "RetroBug",
                            subtitle: "Play classic 32-bit Android games on your iPhone or iPad.")
                    HoloDivider()

                    HoloRow(title: "Version", subtitle: nil, accent: holo.accent,
                            action: { versionTapped() }) {
                        HoloValue(text: versionLine, accent: holo.accent)
                    }
                    HoloDivider()
                    HoloRow(title: "Check for updates", subtitle: updateStatus,
                            accent: holo.accent, action: checkUpdates)
                    HoloDivider()
                    HoloRow(title: "Share log",
                            subtitle: "Share the latest session for troubleshooting.",
                            accent: holo.accent,
                            action: onShareLog)
                    HoloDivider()

                    HoloSection(title: "Community", accent: holo.accent)
                    communityLink("Discord", "Join Yebot Studios", "https://discord.gg/hPefjfkkVs")
                    communityLink("GitHub", "Source code and releases", "https://github.com/Yebot32/Retro-bug")
                    communityLink("YouTube", "Watch Yebot32’s videos", "https://www.youtube.com/@Yebot32")
                    communityLink("PayPal", "Support development", "https://www.paypal.com/paypalme/Yebot32")

                    if holo.developer {
                        HoloSection(title: "Developer", accent: holo.accent)
                        HoloRow(title: "Engine",
                                subtitle: jitAvailable
                                    ? "A matching translated profile runs first, followed by JIT and the interpreter."
                                    : "A matching translated profile runs first, followed by the interpreter.")
                        HoloDivider()
                        HoloRow(title: "Library to boot",
                                subtitle: "Empty means auto (the largest library in the APK)",
                                accent: holo.accent) {
                            TextField("auto", text: $libName)
                                .font(Holo.regular(15))
                                .foregroundColor(holo.accent)
                                .multilineTextAlignment(.trailing)
                                .autocorrectionDisabled()
                                .textInputAutocapitalization(.never)
                                .frame(width: 240)
                        }
                        HoloDivider()
                        HoloRow(title: "Turn off developer tools", accent: holo.accent,
                                action: { holo.developer = false })
                        HoloDivider()
                    }
                }
                .padding(.bottom, 40)
            }
        }
        .background(Holo.background.ignoresSafeArea())
        .task(id: runtimeJit) {
            jitAvailable = runtimeJit && rb_ios_jit_available() != 0
        }
        .overlay(alignment: .bottom) {
            if let toast = toast {
                HoloToast(text: toast)
            }
        }
    }

    private func themeTile(_ theme: LauncherTheme) -> some View {
        let selected = holo.theme == theme
        return Button { holo.theme = theme } label: {
            VStack(spacing: 6) {
                Image(uiImage: BannerView.preview(theme)).resizable().aspectRatio(960.0 / 224, contentMode: .fit)
                    .cornerRadius(10)
                Text(theme.label).font(Holo.medium(14)).lineLimit(1).minimumScaleFactor(0.7)
                    .foregroundColor(selected ? holo.accent : Holo.text)
            }
            .padding(6)
            .background(HoloCard(accent: holo.accent, active: selected))
        }
        .accessibilityLabel(theme.label + " theme")
        .accessibilityAddTraits(selected ? .isSelected : [])
    }

    private func setting(_ title: String, _ help: String, _ value: Binding<Bool>) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            Toggle(title, isOn: value).font(Holo.regular(17)).foregroundColor(Holo.text).tint(holo.accent)
            Text(help).font(Holo.regular(13)).foregroundColor(Holo.text2)
        }.padding(.horizontal, 20).padding(.vertical, 12)
    }

    private func communityLink(_ title: String, _ subtitle: String, _ url: String) -> some View {
        HoloRow(title: title, subtitle: subtitle, accent: holo.accent, action: {
            guard let destination = URL(string: url) else { return }
            openURL(destination)
        })
    }

    @Environment(\.openURL) private var openURL

    private func versionTapped() {
        if holo.developer {
            show("Developer tools are already on")
            return
        }
        taps += 1
        if taps >= 7 {
            holo.developer = true
            show("Developer tools are on")
        } else if taps >= 4 {
            show("\(7 - taps) more to turn on developer tools")
        }
    }

    private func show(_ text: String) {
        toast = text
        DispatchQueue.main.asyncAfter(deadline: .now() + 2.2) {
            if toast == text { toast = nil }
        }
    }
}
