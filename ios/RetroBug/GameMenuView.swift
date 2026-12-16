// RetroBug contributors. SPDX-License-Identifier: Apache-2.0
import SwiftUI
import UIKit

private struct GameInfo {
    let package: String?
    let details: String
    let expansion: String

    static func read(_ url: URL, root: String) -> GameInfo {
        var buffer = [CChar](repeating: 0, count: 512)
        let code = url.path.withCString { rb_ios_apk_package($0, &buffer, 512) }
        let name = String(cString: buffer)
        let valid = code >= 0 && name.range(of: #"\A[A-Za-z0-9_]+(?:\.[A-Za-z0-9_]+)+\z"#,
                                            options: .regularExpression) != nil
        let size = (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
        var details = [url.lastPathComponent, ByteCountFormatter.string(fromByteCount: Int64(size), countStyle: .file)]
        guard valid else {
            return GameInfo(package: nil, details: details.joined(separator: "\n"),
                            expansion: "Couldn’t read the package name. Use + Add to import an OBB by filename.")
        }
        details += [name, "Version code \(code)"]
        let folder = URL(fileURLWithPath: root).appendingPathComponent("obb").appendingPathComponent(name)
        let files = ((try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? [])
            .filter { $0.hasSuffix(".\(name).obb") }.sorted()
        return GameInfo(package: name, details: details.joined(separator: "\n"),
                        expansion: files.isEmpty ? "No OBB files found. Some games don’t need them." : files.joined(separator: "\n"))
    }
}

struct GameMenuView: View {
    let game: ImportedGame
    let icon: UIImage?
    @ObservedObject var holo: HoloState
    let onPlay: () -> Void
    let onImport: (String) -> Void
    let onShareLog: () -> Void
    let onDelete: () -> Void
    let onClose: () -> Void

    private enum Tab: String, CaseIterable { case settings = "Settings", data = "Data", delete = "Delete" }
    @State private var selected = Tab.settings
    @State private var showDetails = false
    @State private var scale: Double = 0
    @State private var info: GameInfo?
    private var scaleKey: String { "scale." + game.url.lastPathComponent }
    private var art: Image { icon.map { Image(uiImage: $0) } ?? Image("GameDefault") }

    var body: some View {
        GeometryReader { geo in
            let w = min(680, geo.size.width * 0.94)
            ZStack {
                Color.black.opacity(0.60).ignoresSafeArea().onTapGesture(perform: onClose)
                VStack(spacing: 0) {
                    header(compact: w >= 560 && geo.size.height < 420)
                    HStack(spacing: 0) {
                        ForEach(Tab.allCases, id: \.self) { tab in
                            let active = tab == selected && !showDetails
                            Button {
                                selected = tab
                                showDetails = false
                            } label: {
                                Text(tab.rawValue).font(Holo.medium(15))
                                    .foregroundColor(active ? holo.accent : Holo.text2)
                                    .frame(maxWidth: .infinity, minHeight: 48)
                                    .contentShape(Rectangle())
                                    .overlay(alignment: .bottom) {
                                        Rectangle().fill(active ? holo.accent : Holo.divider).frame(height: active ? 3 : 1)
                                    }
                            }.accessibilityAddTraits(active ? .isSelected : [])
                        }
                    }
                    ScrollView {
                        VStack(alignment: .leading, spacing: 0) { content }
                            .frame(maxWidth: .infinity, alignment: .leading)
                    }.id(showDetails ? "Details" : selected.rawValue)
                }
                .frame(width: w, height: min(470, geo.size.height * 0.90))
                .background(Holo.panel).clipShape(RoundedRectangle(cornerRadius: 22))
            }.frame(maxWidth: .infinity, maxHeight: .infinity)
        }
        .accessibilityAction(.escape, onClose)
        .task(id: game.url) {
            scale = UserDefaults.standard.double(forKey: scaleKey)
            let url = game.url
            let root = GameUIView.dataDir()
            let result = await Task.detached(priority: .userInitiated) { GameInfo.read(url, root: root) }.value
            if !Task.isCancelled { info = result }
        }
    }

    @ViewBuilder private var content: some View {
        if showDetails {
            HoloSection(title: "Game details", accent: holo.accent)
            Text(info?.details ?? "Reading APK…").font(Holo.regular(16)).foregroundColor(Holo.text)
                .lineSpacing(6).padding(20).textSelection(.enabled)
        } else {
            switch selected {
            case .settings:
                HoloSection(title: "Gameplay", accent: holo.accent)
                HoloRow(title: "Render scale", subtitle: "Use a lower resolution for this game to reduce graphics work.",
                        accent: holo.accent, action: changeScale) {
                    HoloValue(text: scale == 0 ? "Default" : "\(Int(scale * 100))%", accent: holo.accent)
                }
                HoloDivider()
                HoloRow(title: "Share log", subtitle: "Share the latest RetroBug session for troubleshooting.",
                        accent: holo.accent, action: onShareLog)
            case .data:
                HoloSection(title: "Game data (OBB)", accent: holo.accent)
                HoloRow(title: "Add OBB", subtitle: info?.expansion ?? "Checking game files…",
                        enabled: info?.package != nil, accent: holo.accent, action: {
                    if let package = info?.package { onImport(package) }
                }) { HoloValue(text: "Choose", accent: holo.accent) }
                HoloSection(title: "Saves", accent: holo.accent)
                HoloRow(title: "Local saves", subtitle: "RetroBug keeps game files on this device. Per-game save transfer isn’t available on iOS yet.")
            case .delete:
                HoloSection(title: "Remove game", accent: holo.accent)
                HoloRow(title: "Remove from RetroBug", subtitle: "Removes the imported APK. Saves and OBB files stay on this device.",
                        accent: holo.accent, action: onDelete) {
                    HoloValue(text: "Remove", accent: Holo.danger)
                }
            }
        }
    }

    private func changeScale() {
        switch scale {
        case 0: scale = 0.75
        case 0.75: scale = 0.5
        case 0.5: scale = 1
        default: scale = 0
        }
        if scale == 0 { UserDefaults.standard.removeObject(forKey: scaleKey) }
        else { UserDefaults.standard.set(scale, forKey: scaleKey) }
    }

    private var title: some View {
        HStack(spacing: 12) {
            art.resizable().scaledToFit().frame(width: 56, height: 56)
            VStack(alignment: .leading, spacing: 3) {
                Text(game.name).font(Holo.medium(20)).foregroundColor(Holo.text).lineLimit(2)
                Text(game.readable ? "Imported APK" : "Unreadable APK").font(Holo.regular(13)).foregroundColor(Holo.text2)
            }
            Spacer(minLength: 0)
            Button(action: onClose) {
                Text("×").font(Holo.medium(24)).foregroundColor(holo.accent).frame(width: 48, height: 48)
            }.accessibilityLabel("Close game menu")
        }
    }

    private var buttons: some View {
        HStack(spacing: 12) {
            Button(action: { showDetails.toggle() }) {
                Text(showDetails ? "Hide" : "Details").frame(maxWidth: .infinity)
            }.buttonStyle(HoloSlabButtonStyle(accent: holo.accent, primary: false))
            Button(action: onPlay) { PlayLabel() }
                .buttonStyle(HoloSlabButtonStyle(accent: holo.accent, primary: true))
                .disabled(!game.readable).opacity(game.readable ? 1 : 0.5)
        }
    }

    private func header(compact: Bool) -> some View {
        Group {
            if compact {
                HStack { title; buttons.frame(width: 234) }
            } else {
                VStack(spacing: 12) { title; buttons }
            }
        }
        .padding(.horizontal, 16).padding(.top, 12).padding(.bottom, 8)
        .background {
            GeometryReader { size in
                art.resizable().scaledToFill().frame(width: size.size.width, height: size.size.height)
                    .blur(radius: 15).clipped()
                    .overlay(LinearGradient(colors: [Color(rgb: 0x1E203D).opacity(0.77),
                                                     Color(rgb: 0x28213D).opacity(0.87), Holo.bg],
                                            startPoint: .topLeading, endPoint: .bottomTrailing))
            }
        }
    }
}
