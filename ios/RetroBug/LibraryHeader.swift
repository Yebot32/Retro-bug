// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
import SwiftUI
import AVFoundation

final class LibraryMusic: ObservableObject {
    private var player: AVAudioPlayer?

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

struct LibraryHeader: View {
    @Binding var query: String
    let accent: Color
    let importing: Bool
    let add: () -> Void
    let settings: () -> Void
    @Environment(\.verticalSizeClass) private var height
    @FocusState private var searching: Bool

    var body: some View {
        VStack(spacing: 12) {
            if height != .compact && !searching {
                Image("dusk").resizable().interpolation(.none).scaledToFit()
                    .frame(maxHeight: 136).accessibilityLabel("RetroBug")
            }
            HStack(spacing: 10) {
                HStack {
                    Image(systemName: "magnifyingglass")
                    TextField("Search games", text: $query)
                        .focused($searching).disableAutocorrection(true)
                        .textInputAutocapitalization(.never)
                        .submitLabel(.done).onSubmit { searching = false }
                    if !query.isEmpty {
                        Button { query = "" } label: { Image(systemName: "xmark.circle.fill") }
                            .accessibilityLabel("Clear search")
                    }
                }
                .foregroundColor(Holo.text).padding(.horizontal, 14).frame(height: 46)
                .background(Holo.panel).cornerRadius(15)
                Button(action: add) {
                    HStack(spacing: 6) {
                        Image(systemName: "plus")
                        if UIScreen.main.bounds.width > 540 { Text(importing ? "Importing…" : "Add games") }
                    }
                    .font(Holo.medium(16)).foregroundColor(Holo.bg)
                    .padding(.horizontal, 14).frame(height: 46)
                    .background(accent).cornerRadius(15)
                }.disabled(importing).accessibilityLabel("Add games")
                Button(action: settings) {
                    Image(systemName: "gearshape.fill").foregroundColor(accent)
                        .frame(width: 46, height: 46).background(Holo.panel).cornerRadius(15)
                }.accessibilityLabel("Settings")
            }
        }.padding(.horizontal, 16).padding(.vertical, 10)
    }
}
