import AppKit
import AudioToolbox
import CoreAudio
import Foundation

enum QuantapMaturity: String, CaseIterable, Sendable {
    case alpha
    case beta
    case gold

    var mark: String {
        switch self {
        case .alpha: "α"
        case .beta: "β"
        case .gold: "gold"
        }
    }

    /// Plain sentence for About and the release notes, so the mark is not the only clue.
    var expectation: String {
        switch self {
        case .alpha: "α Alpha. Early. Expect breakage and change."
        case .beta: "β Beta. Usable. Fixes still land on this release."
        case .gold: "Gold. This is the release to keep."
        }
    }

    var policyCode: Int32 {
        switch self {
        case .alpha: 0
        case .beta: 1
        case .gold: 2
        }
    }

    init?(policyCode: Int32) {
        switch policyCode {
        case 0: self = .alpha
        case 1: self = .beta
        case 2: self = .gold
        default: return nil
        }
    }
}

enum QuantapVersionLog {
    static let amount = QuantapLogAmount.quiet

    static func line(_ version: QuantapVersion?) -> String {
        QuantapCString.fill(160) { buf, n in
            quantap_version_log_line(version != nil ? 1 : 0, version ?? QuantapVersion(), buf, n)
        }
    }
}

extension QuantapVersion {
    static let componentMax = 999_999_999
    static let unstampedToken = "unstamped"
    static let unknownCommitToken = "unknown"

    init(major: Int, minor: Int, revision: Int, built: String? = nil, gitCommit: String? = nil, maturity: QuantapMaturity = .alpha) {
        var version = QuantapVersion()
        quantap_version_make(Int32(major), Int32(minor), Int32(revision), built, gitCommit, maturity.policyCode, &version)
        self = version
    }

    var built: String? {
        QuantapCString.fillNonEmpty(40) { quantap_version_built(self, $0, $1) }
    }

    var gitCommit: String? {
        QuantapCString.fillNonEmpty(48) { quantap_version_git_commit(self, $0, $1) }
    }

    var maturity: QuantapMaturity {
        QuantapMaturity(policyCode: maturityCode) ?? .alpha
    }

    var shortVersion: String {
        QuantapCString.fill(48) { quantap_version_short(self, $0, $1) }
    }

    var buildNumber: String {
        QuantapCString.fill(24) { quantap_version_build_number(self, $0, $1) }
    }

    var markedVersion: String {
        QuantapCString.fill(80) { quantap_version_marked(self, $0, $1) }
    }

    var display: String {
        QuantapCString.fill(128) { quantap_version_display(self, $0, $1) }
    }

    var gitTag: String {
        QuantapCString.fill(56) { quantap_version_git_tag(self, $0, $1) }
    }

    var semver: String {
        QuantapCString.fill(80) { quantap_version_semver(self, $0, $1) }
    }

    var aboutBuildLine: String {
        Self.aboutCommitLine(gitCommit)
    }

    static func aboutCommitLine(_ raw: String?) -> String {
        QuantapCString.fill(48) { quantap_version_about_commit_line(raw, $0, $1) }
    }

    static func current(bundle: Bundle = .main) -> QuantapVersion? {
        decode(bundle.infoDictionary)
    }

    static func decode(_ info: [String: Any]?) -> QuantapVersion? {
        guard let info, let short = info["CFBundleShortVersionString"] as? String,
              let build = info["CFBundleVersion"] as? String,
              let rawMaturity = info["QuantapMaturity"] as? String else { return nil }
        let rawBuilt: String?
        if info.keys.contains("QuantapBuildDate") {
            guard let stamp = info["QuantapBuildDate"] as? String else { return nil }
            rawBuilt = stamp
        } else {
            rawBuilt = nil
        }
        let rawCommit: String?
        if info.keys.contains("QuantapGitCommit") {
            guard let commit = info["QuantapGitCommit"] as? String else { return nil }
            rawCommit = commit
        } else {
            rawCommit = nil
        }
        return parse(short: short, build: build, built: rawBuilt, maturity: rawMaturity, gitCommit: rawCommit)
    }

    static func parse(
        short: String,
        build: String,
        built rawBuilt: String?,
        maturity rawMaturity: String,
        gitCommit: String? = nil
    ) -> QuantapVersion? {
        var version = QuantapVersion()
        let ok = short.withCString { shortC in
            build.withCString { buildC in
                rawMaturity.withCString { matC in
                    rawBuilt.withOptionalCString { builtC in
                        gitCommit.withOptionalCString { commitC in
                            quantap_version_parse(shortC, buildC, builtC, matC, commitC, &version)
                        }
                    }
                }
            }
        }
        return ok != 0 ? version : nil
    }

    func bumped(_ kind: QuantapVersionBump) -> QuantapVersion? {
        var next = QuantapVersion()
        return quantap_version_bumped(self, Int32(kind.rawValue), &next) != 0 ? next : nil
    }

    static func component(_ raw: String) -> Int? {
        let value = raw.withCString { quantap_version_component($0) }
        return value >= 0 ? Int(value) : nil
    }

    static func parseBuilt(_ raw: String) -> String? {
        QuantapCString.fillIf(40) { buf, n in
            raw.withCString { quantap_version_parse_built($0, buf, n) != 0 }
        }
    }

    static func semverMetadata(from built: String) -> String? {
        QuantapCString.fillIf(40) { buf, n in
            built.withCString { quantap_version_semver_metadata($0, buf, n) != 0 }
        }
    }
}
