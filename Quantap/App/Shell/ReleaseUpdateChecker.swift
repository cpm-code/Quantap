import AppKit
import Foundation
import Observation

struct ReleaseUpdateInfo: Equatable, Sendable {
    let version: String
    let tag: String
    let pageURL: URL
}

@MainActor
@Observable
final class ReleaseUpdateChecker {
    static let shared = ReleaseUpdateChecker()

    static let endpointURL = URL(string: "https://api.github.com/repos/cpm-code/Quantap/releases?per_page=5")!
    nonisolated static let allowedURLPrefix = "https://github.com/cpm-code/Quantap/"

    var available: ReleaseUpdateInfo?
    @ObservationIgnored private var checked = false

    func checkIfNeeded(isPreview: Bool) {
        guard !isPreview, !checked, ProcessInfo.processInfo.environment["XCTestConfigurationFilePath"] == nil else { return }
        checked = true
        let current = QuantapVersion.current()?.shortVersion ?? ""
        guard !current.isEmpty else { return }
        let userAgent = "Quantap/\(current) (com.quantap.app)"
        Task { [weak self] in
            var req = URLRequest(url: Self.endpointURL)
            req.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
            req.setValue(userAgent, forHTTPHeaderField: "User-Agent")
            let http = await MusicInsightURLFetch.data(for: req)
            guard let body = http.ok, let self else { return }
            if let info = Self.parseRelease(from: body, currentVersion: current) {
                available = info
            }
        }
    }

    nonisolated static func parseVersionTuple(_ raw: String) -> (Int, Int, Int)? {
        var trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.hasPrefix("v") || trimmed.hasPrefix("V") {
            trimmed.removeFirst()
        }
        if let dash = trimmed.firstIndex(of: "-") {
            trimmed = String(trimmed[..<dash])
        }
        let parts = trimmed.split(separator: ".")
        guard parts.count == 3,
              let major = Int(parts[0]), major >= 0,
              let minor = Int(parts[1]), minor >= 0,
              let revision = Int(parts[2]), revision >= 0 else {
            return nil
        }
        return (major, minor, revision)
    }

    nonisolated static func isNewer(candidate: String, than current: String) -> Bool {
        guard let cand = parseVersionTuple(candidate),
              let cur = parseVersionTuple(current) else {
            return false
        }
        return cand > cur
    }

    nonisolated static func parseRelease(from data: Data, currentVersion: String) -> ReleaseUpdateInfo? {
        guard let list = try? JSONSerialization.jsonObject(with: data) as? [[String: Any]],
              let currentTuple = parseVersionTuple(currentVersion) else {
            return nil
        }
        var best: (tuple: (Int, Int, Int), info: ReleaseUpdateInfo)?
        for item in list {
            if (item["draft"] as? Bool) == true { continue }
            guard let tag = item["tag_name"] as? String,
                  let urlText = item["html_url"] as? String,
                  urlText.hasPrefix(allowedURLPrefix),
                  let url = URL(string: urlText),
                  let tuple = parseVersionTuple(tag),
                  tuple > currentTuple else {
                continue
            }
            if let existing = best, tuple <= existing.tuple {
                continue
            }
            let version = "\(tuple.0).\(tuple.1).\(tuple.2)"
            best = (tuple, ReleaseUpdateInfo(version: version, tag: tag, pageURL: url))
        }
        return best?.info
    }
}
