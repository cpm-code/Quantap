import AppKit
@testable import Quantap
import SwiftUI
import Testing

struct QuantapVersionTests: @unchecked Sendable {
    let stamped = "2026-09-24T09:14:05+0800"
    let sample = QuantapVersion(major: 0, minor: 1, revision: 1, built: "2026-09-24T09:14:05+0800")

    @Test func appleFieldsAreThreeIntegersAndTheBuildCounter() {
        #expect(sample.shortVersion == "0.1.1")
        #expect(sample.buildNumber == "1")
        #expect(sample.maturity == .alpha)
        #expect(sample.markedVersion == "0.1.1 α")
        #expect(sample.display == "0.1.1 α · \(stamped)")
        #expect(sample.shortVersion.split(separator: ".").count == 3)
        #expect(!(sample.shortVersion.contains(stamped)))
        #expect(!(sample.buildNumber.contains(":")))
        #expect(!(sample.buildNumber.contains("T")))
        #expect(sample.gitTag == "v0.1.1")
        #expect(!(sample.gitTag.contains("+")))
        #expect(!(sample.gitTag.contains(stamped)))
        #expect(!(sample.gitTag.contains("α")))
        #expect(!(sample.shortVersion.contains("α")))
        #expect(!(sample.semver.contains("α")))
        #expect(sample.semver == "0.1.1+20260924T091405.p0800")
        #expect(sample.aboutBuildLine == "")
        #expect(!(sample.aboutBuildLine.contains(stamped)))
        #expect(!(sample.aboutBuildLine.contains(sample.buildNumber)))
        #expect(QuantapVersion.aboutCommitLine("abc1234") == "abc1234")
        #expect(QuantapVersion.aboutCommitLine(nil) == "")
        #expect(QuantapVersion.aboutCommitLine("") == "")
        #expect(QuantapVersion.aboutCommitLine(QuantapVersion.unknownCommitToken) == "")
    }

    @Test func displayWithoutADateIsTheThreeIntegers() {
        let bare = QuantapVersion(major: 0, minor: 0, revision: 0, built: nil)
        #expect(bare.display == "0.0.0 α")
        #expect(bare.markedVersion == "0.0.0 α")
        #expect(bare.semver == "0.0.0")
        #expect(bare.aboutBuildLine == "")
        #expect(bare.gitTag == "v0.0.0")
        #expect(QuantapVersion.semverMetadata(from: "unstamped") == nil)
    }

    @Test func semverMetadataEncodesTheOffsetSign() {
        #expect(QuantapVersion.semverMetadata(from: "2024-02-29T00:00:00Z") == "20240229T000000.Z")
        #expect(QuantapVersion.semverMetadata(from: "2026-01-01T23:59:59-0530") == "20260101T235959.m0530")
        #expect(QuantapVersion.semverMetadata(from: "nope") == nil)
        #expect(QuantapVersion.semverMetadata(from: "") == nil)
    }

    @Test func parseAcceptsAMatchingBuildAndOptionalDate() {
        let info: [String: Any] = [
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": "1",
            "QuantapBuildDate": stamped,
            "QuantapMaturity": "alpha",
        ]
        #expect(versionKey(QuantapVersion.decode(info)) == versionKey(sample))
        var withCommit = info
        withCommit["QuantapGitCommit"] = "abc1234"
        #expect(versionKey(QuantapVersion.decode(withCommit)) == versionKey(QuantapVersion(major: 0, minor: 1, revision: 1, built: stamped, gitCommit: "abc1234")))
        var unknownCommit = info
        unknownCommit["QuantapGitCommit"] = QuantapVersion.unknownCommitToken
        #expect(QuantapVersion.decode(unknownCommit)?.gitCommit == QuantapVersion.unknownCommitToken)
        #expect(QuantapVersion.decode(unknownCommit)?.aboutBuildLine == "")
        var unstamped = info
        unstamped["QuantapBuildDate"] = QuantapVersion.unstampedToken
        #expect(QuantapVersion.decode(unstamped)?.built == nil)
        var missing = info
        missing.removeValue(forKey: "QuantapBuildDate")
        #expect(QuantapVersion.decode(missing)?.built == nil)
        #expect(QuantapVersion.parse(short: "2.0.9", build: "9", built: "2024-02-29T00:00:00Z", maturity: "beta")?.gitTag == "v2.0.9")
    }

    @Test func parseRejectsShapeAndRangeErrors() {
        let badShorts = [
            "", "0.1", "0.1.1.2", "0.1.1 ", " 0.1.1", "0..1", ".1.1", "0.1.",
            "01.1.1", "0.01.1", "0.1.01", "0.1.1a", "v0.1.1", "0.1.-1",
            "0.1.1000000000", "1000000000.0.0", "０.1.1",
        ]
        for short in badShorts {
            #expect(QuantapVersion.parse(short: short, build: "1", built: nil, maturity: "alpha") == nil, "\(short)")
        }
        #expect(QuantapVersion.parse(short: "0.1.1", build: "2", built: nil, maturity: "alpha") == nil)
        #expect(QuantapVersion.parse(short: "0.1.1", build: "01", built: nil, maturity: "alpha") == nil)
        #expect(QuantapVersion.parse(short: "0.1.1", build: "1.0", built: nil, maturity: "alpha") == nil)
        #expect(QuantapVersion.parse(short: "0.1.1", build: "", built: nil, maturity: "alpha") == nil)
        #expect(QuantapVersion.parse(short: "0.1.1", build: "1", built: "yesterday", maturity: "alpha") == nil)
        #expect(QuantapVersion.parse(short: "0.1.1", build: "1", built: "", maturity: "alpha") == nil)
        #expect(QuantapVersion.parse(short: "0.1.1", build: "1", built: " ", maturity: "alpha") == nil)
        #expect(QuantapVersion.parse(short: "0.1.1", build: "1", built: nil, maturity: "rc") == nil)
        #expect(QuantapVersion.parse(short: "0.1.1", build: "1", built: nil, maturity: "Alpha") == nil)
        #expect(QuantapVersion.parse(short: "0.1.1", build: "1", built: nil, maturity: "α") == nil)
        #expect(QuantapVersion.parse(short: "0.1.1", build: "1", built: nil, maturity: "") == nil)
        #expect(QuantapVersion.component("0") == 0)
        #expect(QuantapVersion.component("999999999") == 999_999_999)
        #expect(QuantapVersion.component("1000000000") == nil)
        #expect(QuantapVersion.component("") == nil)
        #expect(QuantapVersion.component("00") == nil)
        #expect(QuantapVersion.component("-1") == nil)
        #expect(QuantapVersion.component("+1") == nil)
        #expect(QuantapVersion.component("1 ") == nil)
        #expect(QuantapVersion.component("1.0") == nil)
    }

    @Test func decodeRejectsMissingOrMistypedKeys() {
        #expect(QuantapVersion.decode(nil) == nil)
        #expect(QuantapVersion.decode([:]) == nil)
        #expect(QuantapVersion.decode(["CFBundleShortVersionString": "0.1.1"]) == nil)
        #expect(QuantapVersion.decode(["CFBundleVersion": "1"]) == nil)
        #expect(QuantapVersion.decode([
            "CFBundleShortVersionString": 1,
            "CFBundleVersion": "1",
        ]) == nil)
        #expect(QuantapVersion.decode([
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": 1,
        ]) == nil)
        #expect(QuantapVersion.decode([
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": "1",
            "QuantapBuildDate": 2_026,
        ]) == nil)
        #expect(QuantapVersion.decode([
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": "1",
            "QuantapMaturity": 1,
        ]) == nil)
        #expect(QuantapVersion.decode([
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": "1",
            "QuantapMaturity": "nope",
        ]) == nil)
        #expect(QuantapVersion.decode([
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": "1",
            "QuantapMaturity": "alpha",
            "QuantapGitCommit": 7,
        ]) == nil)
    }

    @Test func builtStampAcceptsRealInstantsAndRejectsTheRest() {
        let good = [
            "2026-09-24T09:14:05+0800",
            "2026-09-24T09:14:05-0800",
            "2026-09-24T09:14:05Z",
            "2024-02-29T23:59:59+0000",
            "2000-02-29T12:00:00Z",
            "2026-01-01T00:00:00-0000",
            "0001-01-01T00:00:00+1400",
            "9999-12-31T23:59:59+2359",
        ]
        for stamp in good {
            #expect(QuantapVersion.parseBuilt(stamp) == stamp, "\(stamp)")
        }
        let bad = [
            "unstamped",
            "2026-09-24T09:14:05+08:00",
            "2026-09-24 09:14:05+0800",
            "2026-09-24t09:14:05Z",
            "2026-9-24T09:14:05Z",
            "2025-02-29T00:00:00Z",
            "1900-02-29T00:00:00Z",
            "2100-02-29T00:00:00Z",
            "2026-02-31T00:00:00Z",
            "2026-13-01T00:00:00Z",
            "2026-00-01T00:00:00Z",
            "2026-09-00T00:00:00Z",
            "2026-09-24T24:00:00Z",
            "2026-09-24T09:60:00Z",
            "2026-09-24T09:14:60Z",
            "0000-01-01T00:00:00Z",
            "2026-09-24T09:14:05+2400",
            "2026-09-24T09:14:05+0860",
            "2026-09-24T09:14:05",
            "",
        ]
        for stamp in bad {
            #expect(QuantapVersion.parseBuilt(stamp) == nil, "\(stamp)")
        }
    }

    @Test func buildBumpsRevisionAndReleaseOrUpdateLeaveIt() {
        let dated = sample
        for kind in [QuantapVersionBump.release, .update, .build] {
            #expect(dated.bumped(kind)?.built == nil, "\(kind)")
        }
        #expect(versionKey(dated.bumped(.release)) == versionKey(QuantapVersion(major: 1, minor: 0, revision: 1, built: nil)))
        #expect(versionKey(dated.bumped(.update)) == versionKey(QuantapVersion(major: 0, minor: 2, revision: 1, built: nil)))
        #expect(versionKey(dated.bumped(.build)) == versionKey(QuantapVersion(major: 0, minor: 1, revision: 2, built: nil)))
        let alreadyZero = QuantapVersion(major: 1, minor: 0, revision: 4, built: stamped)
        #expect(alreadyZero.bumped(.release)?.minor == 0)
        #expect(alreadyZero.bumped(.release)?.major == 2)
        #expect(alreadyZero.bumped(.release)?.revision == 4)
        #expect(alreadyZero.bumped(.update)?.revision == 4)
        #expect(alreadyZero.bumped(.build)?.revision == 5)
        #expect(alreadyZero.bumped(.build)?.maturity == .alpha)
        let beta = QuantapVersion(major: 0, minor: 1, revision: 1, built: stamped, maturity: .beta)
        #expect(beta.bumped(.release)?.maturity == .beta)
        #expect(beta.bumped(.update)?.maturity == .beta)
        #expect(beta.bumped(.build)?.maturity == .beta)
        #expect([QuantapVersionBump.release, .update, .build].map(\.rawValue) == [0, 1, 2])
        #expect(Set(QuantapMaturity.allCases.map(\.rawValue)) == ["alpha", "beta", "gold"])
    }

    @Test func bumpStopsAtTheComponentCeiling() {
        let max = QuantapVersion.componentMax
        let atRevision = QuantapVersion(major: 0, minor: 1, revision: max, built: nil)
        #expect(atRevision.bumped(.build) == nil)
        #expect(atRevision.bumped(.update)?.revision == Int32(max))
        #expect(atRevision.bumped(.release)?.major == 1)
        #expect(atRevision.bumped(.release)?.revision == Int32(max))
        let atMinor = QuantapVersion(major: 0, minor: max, revision: 1, built: nil)
        #expect(atMinor.bumped(.update) == nil)
        #expect(atMinor.bumped(.build)?.revision == 2)
        #expect(atMinor.bumped(.build)?.minor == Int32(max))
        #expect(atMinor.bumped(.release)?.major == 1)
        #expect(atMinor.bumped(.release)?.revision == 1)
        let atMajor = QuantapVersion(major: max, minor: 1, revision: 1, built: nil)
        #expect(atMajor.bumped(.release) == nil)
        #expect(atMajor.bumped(.update)?.major == Int32(max))
        #expect(atMajor.bumped(.update)?.revision == 1)
        #expect(atMajor.bumped(.build)?.major == Int32(max))
        let below = QuantapVersion(major: max - 1, minor: max - 1, revision: max - 1, built: stamped)
        #expect(below.bumped(.release)?.revision == Int32(max - 1))
        #expect(below.bumped(.update)?.revision == Int32(max - 1))
        #expect(below.bumped(.build)?.revision == Int32(max))
    }

    @Test func versionFileRoundTripPreservesCommentsAndMarketingLines() throws {
        let text = try xcconfig()
        let parsed = try #require(parseVersionFile(text))
        #expect(parsed.major == 0)
        #expect(parsed.minor == 3)
        #expect(parsed.revision > 0)
        #expect(parsed.built == nil)
        #expect(parsed.maturity == .beta)
        let updated = try #require(applyingVersionFile(.update, to: text))
        #expect(updated.contains("The app build increments this."))
        #expect(updated.contains("MARKETING_VERSION = $(QUANTAP_MAJOR).$(QUANTAP_MINOR).$(QUANTAP_REVISION)"))
        #expect(updated.contains("CURRENT_PROJECT_VERSION = $(QUANTAP_REVISION)"))
        #expect(parseVersionFile(updated)?.shortVersion == "\(parsed.major).\(parsed.minor + 1).\(parsed.revision)")
        #expect(updated.components(separatedBy: "QUANTAP_MINOR = ").count - 1 == 1)
    }

    @Test func versionFileRejectsABadAssignment() {
        let base = "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\nQUANTAP_MATURITY = alpha\n"
        #expect(parseVersionFile(base + "QUANTAP_MAJOR = 2\n") == nil)
        #expect(parseVersionFile("QUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n") == nil)
        #expect(parseVersionFile("QUANTAP_MAJOR = 01\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n") == nil)
        #expect(parseVersionFile("QUANTAP_MAJOR=0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n") == nil)
        #expect(parseVersionFile("QUANTAP_MAJOR = 0 \nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n") == nil)
        #expect(applyingVersionFile(.build, to: "nope") == nil)
        let capped = "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 999999999\nQUANTAP_MATURITY = alpha\n"
        #expect(parseVersionFile("QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n") == nil)
        #expect(parseVersionFile(base + "QUANTAP_MATURITY = beta\n") == nil)
        #expect(parseVersionFile("QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\nQUANTAP_MATURITY = rc\n") == nil)
        #expect(settingVersionFile(.gold, in: "nope") == nil)
        #expect(applyingVersionFile(.build, to: capped) == nil)
        #expect(parseVersionFile(capped)?.revision == 999_999_999)
    }

    @Test func logLineAndChromeCoverReadableAndUnreadable() {
        #expect(QuantapVersionLog.amount == .quiet)
        #expect(QuantapVersionLog.line(sample) == "Quantap 0.1.1 α · \(stamped)")
        #expect(QuantapVersionLog.line(QuantapVersion(major: 0, minor: 1, revision: 1, built: nil)) == "Quantap 0.1.1 α")
        #expect(QuantapVersionLog.line(nil) == "Quantap version unreadable")
    }

    @Test func aboutVersionLineShowsMarketingAndCommit() {
        #expect(QuantapAbout.versionLine(sample) == "Version 0.1.1 α")
        #expect(!(QuantapAbout.versionLine(sample).contains("(\(sample.buildNumber))")))

        let stampedCommit = QuantapVersion(major: 0, minor: 1, revision: 1, built: stamped, gitCommit: "abc1234")
        #expect(QuantapAbout.versionLine(stampedCommit) == "Version 0.1.1 α (abc1234)")
        #expect(!(QuantapAbout.versionLine(stampedCommit).contains(stamped)))

        let unknownCommit = QuantapVersion(major: 0, minor: 1, revision: 1, built: stamped, gitCommit: QuantapVersion.unknownCommitToken)
        #expect(QuantapAbout.versionLine(unknownCommit) == "Version 0.1.1 α")

        let bare = QuantapVersion(major: 0, minor: 1, revision: 1, built: nil)
        #expect(QuantapAbout.versionLine(bare) == "Version 0.1.1 α")
        #expect(QuantapAbout.versionLine(nil) == "Version unreadable")

        for maturity in QuantapMaturity.allCases {
            let version = QuantapVersion(major: 0, minor: 1, revision: 102, built: stamped, gitCommit: "deadbeef", maturity: maturity)
            #expect(QuantapAbout.versionLine(version) == "Version 0.1.102 \(maturity.mark) (deadbeef)")
            #expect(!(QuantapAbout.versionLine(version).contains("(102)")))
            #expect(!(maturity.expectation.isEmpty))
            #expect(version.markedVersion == "0.1.102 \(maturity.mark)")
            #expect(version.aboutBuildLine == "deadbeef")
            #expect(version.gitTag == "v0.1.102")
        }
    }

    @Test func aboutContentIsQuietAndHonest() {
        let readable = QuantapAbout.content(sample)
        #expect(readable.name == "Quantap")
        #expect(readable.versionLine == "Version 0.1.1 α")
        #expect(readable.unreadableNote == nil)
        assertAboutContent(readable)

        let missing = QuantapAbout.content(nil)
        #expect(missing.versionLine == "Version unreadable")
        #expect(missing.unreadableNote == QuantapAbout.unreadableNote)
        assertAboutContent(missing)
    }

    @Test func aboutBuyMeACoffeeUsesTheExistingPageAndBundledButton() {
        #expect(QuantapAbout.buyMeACoffeeURL.absoluteString == "https://buymeacoffee.com/cpm.code")
        #expect(QuantapAbout.content(sample).fundingURL == QuantapAbout.buyMeACoffeeURL)
        #expect(QuantapAbout.content(sample).fundingLabel == QuantapAbout.buyMeACoffeeLinkLabel)
        let asset = repoFile("Quantap/Assets.xcassets/\(QuantapAbout.buyMeACoffeeImageName).imageset/Contents.json")
        #expect(FileManager.default.fileExists(atPath: asset.path), "official BMC button must be bundled")
    }

    @Test func aboutWindowIsNotTheStandardPanelAndNotADashboard() {
        #expect(QuantapAbout.content(sample).copyrightParagraph.contains("cpm-code"))
        #expect(!(MusicInsightWindow.isDashboard(
            title: QuantapAbout.aboutWindowTitle,
            identifier: QuantapAbout.aboutWindowIdentifier
        )), "closing About must never quit the app")
    }
}

/// QuantapVersion is a C struct without Equatable; compare its fields.
private func versionKey(_ version: QuantapVersion?) -> String? {
    version.map { "\($0.major).\($0.minor).\($0.revision)|\($0.built ?? "-")|\($0.gitCommit ?? "-")|\($0.maturity)" }
}

/// Test-only wrappers around the version-file C bridges.
func parseVersionFile(_ text: String) -> QuantapVersion? {
    var version = QuantapVersion()
    return text.withCString { quantap_version_file_parse($0, &version) } != 0 ? version : nil
}

func settingVersionFile(_ maturity: QuantapMaturity, in text: String) -> String? {
    let cap = text.utf8.count + 64
    var buf = [CChar](repeating: 0, count: cap)
    let ok = text.withCString { quantap_version_file_setting($0, maturity.policyCode, &buf, Int32(cap)) }
    return ok != 0 ? QuantapCString.decode(buf) : nil
}

func applyingVersionFile(_ kind: QuantapVersionBump, to text: String) -> String? {
    let cap = text.utf8.count + 64
    var buf = [CChar](repeating: 0, count: cap)
    let ok = text.withCString { quantap_version_file_applying($0, kind.rawValue, &buf, Int32(cap)) }
    return ok != 0 ? QuantapCString.decode(buf) : nil
}
