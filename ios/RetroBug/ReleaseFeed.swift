// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
import Foundation

struct ReleaseUpdate: Decodable {
    struct Asset: Decodable {
        let name: String
        let state: String
        let browserDownloadUrl: URL
    }

    let tagName: String
    let draft: Bool
    let prerelease: Bool
    let body: String?
    let assets: [Asset]

    enum Failure: LocalizedError {
        case http(Int), invalid, missing
        var errorDescription: String? {
            switch self {
            case .http(403), .http(429): return "GitHub limited update checks. Try again later."
            case .http(let code): return "GitHub returned HTTP \(code). Try again later."
            case .invalid: return "Couldn’t verify the GitHub release or installed version."
            case .missing: return "The new release has no verified iOS download yet. Try again later."
            }
        }
    }

    static func check() async throws -> ReleaseUpdate {
        let endpoint = URL(string: "https://api.github.com/repos/Yebot32/Retro-bug/releases/latest")!
        var request = URLRequest(url: endpoint, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 15)
        request.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
        request.setValue("RetroBug-iOS", forHTTPHeaderField: "User-Agent")
        let (data, response) = try await URLSession.shared.data(for: request)
        guard let http = response as? HTTPURLResponse else { throw Failure.invalid }
        guard http.statusCode == 200 else { throw Failure.http(http.statusCode) }
        return try parse(data)
    }

    static func parse(_ data: Data) throws -> ReleaseUpdate {
        let decoder = JSONDecoder()
        decoder.keyDecodingStrategy = .convertFromSnakeCase
        guard data.count <= 1_000_000, let release = try? decoder.decode(Self.self, from: data),
              !release.draft, !release.prerelease, version(release.tagName) != nil
        else { throw Failure.invalid }
        return release
    }

    func available(for installed: String) throws -> Bool {
        guard let current = Self.version(installed), let latest = Self.version(tagName) else { throw Failure.invalid }
        guard current.lexicographicallyPrecedes(latest) else { return false }
        guard download != nil else { throw Failure.missing }
        return true
    }

    private static func version(_ text: String) -> [Int]? {
        let trimmed = text.hasPrefix("v") ? text.dropFirst() : text[...]
        let parts = trimmed.split(separator: ".", omittingEmptySubsequences: false)
        guard parts.count == 3 else { return nil }
        let numbers = parts.compactMap { part -> Int? in
            guard !part.isEmpty, part.utf8.allSatisfy({ (48...57).contains($0) }) else { return nil }
            return Int(part)
        }
        return numbers.count == 3 ? numbers : nil
    }

    var download: URL? {
        assets.first { asset in
            let name = asset.name.lowercased()
            let url = asset.browserDownloadUrl
            return name.hasPrefix("retrobug") && name.hasSuffix(".ipa") && asset.state == "uploaded"
                && url.scheme == "https" && url.host == "github.com"
                && url.user == nil && url.password == nil && url.port == nil
                && url.query == nil && url.fragment == nil && !asset.name.contains("/")
                && url.path == "/Yebot32/Retro-bug/releases/download/" + tagName + "/" + asset.name
        }?.browserDownloadUrl
    }
}
