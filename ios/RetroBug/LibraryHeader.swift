// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
import SwiftUI
import AVFoundation
import UIKit

final class LibraryMusic: ObservableObject {
    private var player: AVAudioPlayer?

    func speaking(_ active: Bool) {
        player?.setVolume(active ? 0.16 : 0.65, fadeDuration: 0.12)
    }

    func update(_ active: Bool) {
        guard active else { player?.pause(); return }
        guard let url = Bundle.main.url(forResource: "firefly", withExtension: "m4a") else {
            AppLog.write("music: missing menu loop")
            return
        }
        do {
            if player == nil {
                player = try AVAudioPlayer(contentsOf: url)
                player?.numberOfLoops = -1
                player?.volume = 0.65
            }
            if player?.isPlaying == false, player?.play() == false {
                AppLog.write("music: unable to start playback")
            }
        } catch { AppLog.write("music: \(error.localizedDescription)") }
    }
}


struct LibraryHeader<Content: View>: View {
    @Binding var query: String
    let accent: Color
    let count: Int
    let importing: Bool
    let active: Bool
    let music: LibraryMusic
    let add: () -> Void
    let settings: () -> Void
    @ViewBuilder let content: () -> Content
    @State private var caption: String?
    @FocusState private var searching: Bool

    var body: some View {
        GeometryReader { geo in
            let wide = geo.size.width >= 700
            let bannerWidth = min(540, geo.size.width * (wide ? 0.45 : 1))
            let bannerHeight = bannerWidth * 224 / 960
            let hide = !wide && (geo.size.height < 425 || searching)
            let banner = BugBanner(active: active && !hide, music: music, caption: $caption)
                .frame(width: bannerWidth, height: bannerHeight)
            VStack(alignment: .leading, spacing: 0) {
                if wide {
                    HStack(spacing: 24) { banner; controls }
                } else {
                    if !hide { banner.frame(maxWidth: .infinity).padding(.bottom, 12) }
                    controls
                }
                Text(caption ?? "Hold a game for settings and saves")
                    .font(Holo.regular(13)).foregroundColor(caption == nil ? Holo.text3 : accent)
                    .lineLimit(1).minimumScaleFactor(0.8)
                    .padding(.leading, 6).padding(.vertical, 12)
                content().frame(maxWidth: .infinity, maxHeight: .infinity)
            }
            .frame(width: geo.size.width, height: geo.size.height, alignment: .top)
        }
    }

    private var controls: some View {
        VStack(spacing: 12) {
            HStack(spacing: 0) {
                Text(count == 1 ? "1 game" : "\(count) games")
                    .font(Holo.medium(19)).foregroundColor(Holo.text)
                    .lineLimit(1).minimumScaleFactor(0.75)
                Spacer(minLength: 4)
                HoloBarAction(label: "Settings", accent: accent) { searching = false; settings() }
                Button { searching = false; add() } label: {
                    Text(importing ? "Adding…" : "+ Add")
                        .font(Holo.medium(16)).foregroundColor(Holo.darkOnAccent)
                        .padding(.horizontal, 14).frame(height: 48)
                        .background(accent).cornerRadius(12)
                }.disabled(importing).accessibilityLabel("Add games")
            }
            HStack(spacing: 0) {
                TextField("", text: $query, prompt: Text("Search games").foregroundColor(Holo.text2))
                    .font(Holo.regular(16)).accessibilityLabel("Search games")
                    .foregroundColor(Holo.text).focused($searching).disableAutocorrection(true)
                    .textInputAutocapitalization(.never).submitLabel(.done).onSubmit { searching = false }
                    .padding(.horizontal, 12)
                if !query.isEmpty { HoloBarAction(label: "Clear", accent: Holo.text) { query = "" } }
            }
            .frame(height: 48).background(Holo.theme == .dusk ? Holo.panelRaised : Holo.panel).cornerRadius(24)
            .overlay(RoundedRectangle(cornerRadius: 24)
                .strokeBorder(Holo.theme == .dusk ? Color.clear : Holo.divider, lineWidth: 2))
        }
    }
}
