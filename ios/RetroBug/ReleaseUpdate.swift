// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
import SwiftUI

struct ReleaseUpdateSheet: View {
    let release: ReleaseUpdate
    @Environment(\.dismiss) private var dismiss
    @Environment(\.openURL) private var openURL

    @State private var failed = false
    var body: some View {
        NavigationView {
            ScrollView {
                Text("Download the IPA, then sign and install it over RetroBug with Sideloadly using the same account.")
                    .padding()
                if failed { Text("Couldn’t open the download. Check your browser settings.").foregroundColor(.red) }
                let notes = release.body ?? ""
                let markdown = try? AttributedString(markdown: notes,
                    options: .init(interpretedSyntax: .inlineOnlyPreservingWhitespace))
                Text(markdown ?? AttributedString(notes))
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .textSelection(.enabled)
                    .padding()
            }
            .navigationTitle("RetroBug " + release.tagName)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Download IPA") {
                        if let url = release.download {
                            openURL(url) { accepted in
                                if accepted { dismiss() } else { failed = true }
                            }
                        }
                    }
                }
            }
        }
        .navigationViewStyle(.stack)
    }
}
