// Compile with ios/RetroBug/ReleaseFeed.swift on the macOS build host.
import Foundation

@main struct ReleaseFeedTests {
    static func main() throws {
        let fixture = """
        {"tag_name":"v0.1.3","draft":false,"prerelease":false,"body":null,"assets":[
        {"state":"uploaded","name":"RetroBug-v0.1.3-Android.apk","browser_download_url":"https://github.com/Yebot32/Retro-bug/releases/download/v0.1.3/RetroBug-v0.1.3-Android.apk"},
        {"state":"uploaded","name":"RetroBug-v0.1.3-iOS.ipa","browser_download_url":"https://github.com/Yebot32/Retro-bug/releases/download/v0.1.3/RetroBug-v0.1.3-iOS.ipa"}]}
        """
        func check(_ payload: String, _ current: String) throws -> Bool {
            try ReleaseUpdate.parse(Data(payload.utf8)).available(for: current)
        }
        for version in ["0.1.1", "0.1.2", "0.1.3", "0.1.4"] {
            let result = try check(fixture, version)
            precondition(result == (version == "0.1.1" || version == "0.1.2"))
        }
        let newer = try check(fixture.replacingOccurrences(of: "0.1.3", with: "0.1.10"), "0.1.3")
        precondition(newer)
        for (from, to) in [("github.com", "example.org"), ("uploaded", "new"), ("false", "true"),
                           ("download/v0.1.3", "download/v0.1.2"), ("0.1.3", "0.1.3-beta")] {
            let result = try? check(fixture.replacingOccurrences(of: from, with: to), "0.1.2")
            precondition(result == nil)
        }
        print("iOS GitHub release checks passed")
    }
}
