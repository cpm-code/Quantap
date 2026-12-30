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
    @ObservationIgnored private var inFlight = false
    @ObservationIgnored private var lastFailureAt: Date?
    private static let failureRetryInterval: TimeInterval = 60

    func checkIfNeeded(
        isPreview: Bool,
        now: Date? = nil,
        fetch: (@Sendable (URLRequest) async -> MusicInsightHTTP)? = nil
    ) {
        let bypassXCTestGuard = fetch != nil
        guard !isPreview, !checked, !inFlight, bypassXCTestGuard || !QuantapLog.isRunningUnderXCTest else { return }
        let startTime = now ?? Date()
        if let lastFailureAt, startTime.timeIntervalSince(lastFailureAt) < Self.failureRetryInterval {
            return
        }
        guard let currentInfo = QuantapVersion.current(), !currentInfo.shortVersion.isEmpty else { return }
        let current = currentInfo.shortVersion
        let allowPrerelease = currentInfo.maturity != .gold
        inFlight = true
        let userAgent = "Quantap/\(current) (com.quantap.app)"
        let transport = fetch ?? { await MusicInsightURLFetch.data(for: $0) }
        Task { [weak self] in
            var req = URLRequest(url: Self.endpointURL)
            req.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
            req.setValue(userAgent, forHTTPHeaderField: "User-Agent")
            let http = await transport(req)
            guard let self else { return }
            defer { inFlight = false }
            guard let body = http.ok,
                  let list = try? JSONSerialization.jsonObject(with: body) as? [[String: Any]] else {
                lastFailureAt = now ?? Date()
                return
            }
            checked = true
            lastFailureAt = nil
            if let info = Self.parseRelease(from: list, currentVersion: current, allowPrerelease: allowPrerelease) {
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

    nonisolated static func parseRelease(
        from data: Data,
        currentVersion: String,
        allowPrerelease: Bool = true
    ) -> ReleaseUpdateInfo? {
        guard let list = try? JSONSerialization.jsonObject(with: data) as? [[String: Any]] else {
            return nil
        }
        return parseRelease(from: list, currentVersion: currentVersion, allowPrerelease: allowPrerelease)
    }

    private nonisolated static func parseRelease(
        from list: [[String: Any]],
        currentVersion: String,
        allowPrerelease: Bool
    ) -> ReleaseUpdateInfo? {
        guard let currentTuple = parseVersionTuple(currentVersion) else {
            return nil
        }
        var best: (tuple: (Int, Int, Int), isPrerelease: Bool, info: ReleaseUpdateInfo)?
        for item in list {
            if (item["draft"] as? Bool) == true { continue }
            guard let tag = item["tag_name"] as? String else { continue }
            let isPrerelease = (item["prerelease"] as? Bool) == true || tag.contains("-")
            if !allowPrerelease, isPrerelease { continue }
            guard let urlText = item["html_url"] as? String,
                  urlText.hasPrefix(allowedURLPrefix),
                  let url = URL(string: urlText),
                  let tuple = parseVersionTuple(tag),
                  tuple > currentTuple else {
                continue
            }
            if let existing = best {
                if tuple < existing.tuple { continue }
                if tuple == existing.tuple, isPrerelease || !existing.isPrerelease { continue }
            }
            let version = "\(tuple.0).\(tuple.1).\(tuple.2)"
            best = (tuple, isPrerelease, ReleaseUpdateInfo(version: version, tag: tag, pageURL: url))
        }
        return best?.info
    }
}
