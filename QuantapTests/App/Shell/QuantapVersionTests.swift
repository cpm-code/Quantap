import AppKit
@testable import Quantap
import SwiftUI
import XCTest

final class QuantapVersionTests: XCTestCase, @unchecked Sendable {
    let stamped = "2026-09-24T09:14:05+0800"
    let sample = QuantapVersion(major: 0, minor: 1, revision: 1, built: "2026-09-24T09:14:05+0800")

    func testAppleFieldsAreThreeIntegersAndTheBuildCounter() {
        XCTAssertEqual(sample.shortVersion, "0.1.1")
        XCTAssertEqual(sample.buildNumber, "1")
        XCTAssertEqual(sample.maturity, .alpha)
        XCTAssertEqual(sample.markedVersion, "0.1.1 α")
        XCTAssertEqual(sample.display, "0.1.1 α · \(stamped)")
        XCTAssertEqual(sample.shortVersion.split(separator: ".").count, 3)
        XCTAssertFalse(sample.shortVersion.contains(stamped))
        XCTAssertFalse(sample.buildNumber.contains(":"))
        XCTAssertFalse(sample.buildNumber.contains("T"))
        XCTAssertEqual(sample.gitTag, "v0.1.1")
        XCTAssertFalse(sample.gitTag.contains("+"))
        XCTAssertFalse(sample.gitTag.contains(stamped))
        XCTAssertFalse(sample.gitTag.contains("α"))
        XCTAssertFalse(sample.shortVersion.contains("α"))
        XCTAssertFalse(sample.semver.contains("α"))
        XCTAssertEqual(sample.semver, "0.1.1+20260924T091405.p0800")
        XCTAssertEqual(sample.aboutBuildLine, "")
        XCTAssertFalse(sample.aboutBuildLine.contains(stamped))
        XCTAssertFalse(sample.aboutBuildLine.contains(sample.buildNumber))
        XCTAssertEqual(QuantapVersion.aboutCommitLine("abc1234"), "abc1234")
        XCTAssertEqual(QuantapVersion.aboutCommitLine(nil), "")
        XCTAssertEqual(QuantapVersion.aboutCommitLine(""), "")
        XCTAssertEqual(QuantapVersion.aboutCommitLine(QuantapVersion.unknownCommitToken), "")
    }

    func testDisplayWithoutADateIsTheThreeIntegers() {
        let bare = QuantapVersion(major: 0, minor: 0, revision: 0, built: nil)
        XCTAssertEqual(bare.display, "0.0.0 α")
        XCTAssertEqual(bare.markedVersion, "0.0.0 α")
        XCTAssertEqual(bare.semver, "0.0.0")
        XCTAssertEqual(bare.aboutBuildLine, "")
        XCTAssertEqual(bare.gitTag, "v0.0.0")
        XCTAssertNil(QuantapVersion.semverMetadata(from: "unstamped"))
    }

    func testSemverMetadataEncodesTheOffsetSign() {
        XCTAssertEqual(QuantapVersion.semverMetadata(from: "2024-02-29T00:00:00Z"), "20240229T000000.Z")
        XCTAssertEqual(QuantapVersion.semverMetadata(from: "2026-01-01T23:59:59-0530"), "20260101T235959.m0530")
        XCTAssertNil(QuantapVersion.semverMetadata(from: "nope"))
        XCTAssertNil(QuantapVersion.semverMetadata(from: ""))
    }

    func testParseAcceptsAMatchingBuildAndOptionalDate() {
        let info: [String: Any] = [
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": "1",
            "QuantapBuildDate": stamped,
            "QuantapMaturity": "alpha",
        ]
        XCTAssertEqual(versionKey(QuantapVersion.decode(info)), versionKey(sample))
        var withCommit = info
        withCommit["QuantapGitCommit"] = "abc1234"
        XCTAssertEqual(
            versionKey(QuantapVersion.decode(withCommit)),
            versionKey(QuantapVersion(major: 0, minor: 1, revision: 1, built: stamped, gitCommit: "abc1234"))
        )
        var unknownCommit = info
        unknownCommit["QuantapGitCommit"] = QuantapVersion.unknownCommitToken
        XCTAssertEqual(QuantapVersion.decode(unknownCommit)?.gitCommit, QuantapVersion.unknownCommitToken)
        XCTAssertEqual(QuantapVersion.decode(unknownCommit)?.aboutBuildLine, "")
        var unstamped = info
        unstamped["QuantapBuildDate"] = QuantapVersion.unstampedToken
        XCTAssertEqual(QuantapVersion.decode(unstamped)?.built, nil)
        var missing = info
        missing.removeValue(forKey: "QuantapBuildDate")
        XCTAssertEqual(QuantapVersion.decode(missing)?.built, nil)
        XCTAssertEqual(
            QuantapVersion.parse(short: "2.0.9", build: "9", built: "2024-02-29T00:00:00Z", maturity: "beta")?.gitTag,
            "v2.0.9"
        )
    }

    func testParseRejectsShapeAndRangeErrors() {
        let badShorts = [
            "", "0.1", "0.1.1.2", "0.1.1 ", " 0.1.1", "0..1", ".1.1", "0.1.",
            "01.1.1", "0.01.1", "0.1.01", "0.1.1a", "v0.1.1", "0.1.-1",
            "0.1.1000000000", "1000000000.0.0", "０.1.1",
        ]
        for short in badShorts {
            XCTAssertNil(QuantapVersion.parse(short: short, build: "1", built: nil, maturity: "alpha"), short)
        }
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "2", built: nil, maturity: "alpha"))
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "01", built: nil, maturity: "alpha"))
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "1.0", built: nil, maturity: "alpha"))
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "", built: nil, maturity: "alpha"))
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "1", built: "yesterday", maturity: "alpha"))
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "1", built: "", maturity: "alpha"))
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "1", built: " ", maturity: "alpha"))
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "1", built: nil, maturity: "rc"))
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "1", built: nil, maturity: "Alpha"))
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "1", built: nil, maturity: "α"))
        XCTAssertNil(QuantapVersion.parse(short: "0.1.1", build: "1", built: nil, maturity: ""))
        XCTAssertEqual(QuantapVersion.component("0"), 0)
        XCTAssertEqual(QuantapVersion.component("999999999"), 999_999_999)
        XCTAssertNil(QuantapVersion.component("1000000000"))
        XCTAssertNil(QuantapVersion.component(""))
        XCTAssertNil(QuantapVersion.component("00"))
        XCTAssertNil(QuantapVersion.component("-1"))
        XCTAssertNil(QuantapVersion.component("+1"))
        XCTAssertNil(QuantapVersion.component("1 "))
        XCTAssertNil(QuantapVersion.component("1.0"))
    }

    func testDecodeRejectsMissingOrMistypedKeys() {
        XCTAssertNil(QuantapVersion.decode(nil))
        XCTAssertNil(QuantapVersion.decode([:]))
        XCTAssertNil(QuantapVersion.decode(["CFBundleShortVersionString": "0.1.1"]))
        XCTAssertNil(QuantapVersion.decode(["CFBundleVersion": "1"]))
        XCTAssertNil(QuantapVersion.decode([
            "CFBundleShortVersionString": 1,
            "CFBundleVersion": "1",
        ]))
        XCTAssertNil(QuantapVersion.decode([
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": 1,
        ]))
        XCTAssertNil(QuantapVersion.decode([
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": "1",
            "QuantapBuildDate": 2_026,
        ]))
        XCTAssertNil(QuantapVersion.decode([
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": "1",
            "QuantapMaturity": 1,
        ]))
        XCTAssertNil(QuantapVersion.decode([
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": "1",
            "QuantapMaturity": "nope",
        ]))
        XCTAssertNil(QuantapVersion.decode([
            "CFBundleShortVersionString": "0.1.1",
            "CFBundleVersion": "1",
            "QuantapMaturity": "alpha",
            "QuantapGitCommit": 7,
        ]))
    }

    func testBuiltStampAcceptsRealInstantsAndRejectsTheRest() {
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
            XCTAssertEqual(QuantapVersion.parseBuilt(stamp), stamp, stamp)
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
            XCTAssertNil(QuantapVersion.parseBuilt(stamp), stamp)
        }
    }

    func testBuildBumpsRevisionAndReleaseOrUpdateLeaveIt() {
        let dated = sample
        for kind in [QuantapVersionBump.release, .update, .build] {
            XCTAssertNil(dated.bumped(kind)?.built, "\(kind)")
        }
        XCTAssertEqual(versionKey(dated.bumped(.release)), versionKey(QuantapVersion(major: 1, minor: 0, revision: 1, built: nil)))
        XCTAssertEqual(versionKey(dated.bumped(.update)), versionKey(QuantapVersion(major: 0, minor: 2, revision: 1, built: nil)))
        XCTAssertEqual(versionKey(dated.bumped(.build)), versionKey(QuantapVersion(major: 0, minor: 1, revision: 2, built: nil)))
        let alreadyZero = QuantapVersion(major: 1, minor: 0, revision: 4, built: stamped)
        XCTAssertEqual(alreadyZero.bumped(.release)?.minor, 0)
        XCTAssertEqual(alreadyZero.bumped(.release)?.major, 2)
        XCTAssertEqual(alreadyZero.bumped(.release)?.revision, 4)
        XCTAssertEqual(alreadyZero.bumped(.update)?.revision, 4)
        XCTAssertEqual(alreadyZero.bumped(.build)?.revision, 5)
        XCTAssertEqual(alreadyZero.bumped(.build)?.maturity, .alpha)
        let beta = QuantapVersion(major: 0, minor: 1, revision: 1, built: stamped, maturity: .beta)
        XCTAssertEqual(beta.bumped(.release)?.maturity, .beta)
        XCTAssertEqual(beta.bumped(.update)?.maturity, .beta)
        XCTAssertEqual(beta.bumped(.build)?.maturity, .beta)
        XCTAssertEqual([QuantapVersionBump.release, .update, .build].map(\.rawValue), [0, 1, 2])
        XCTAssertEqual(Set(QuantapMaturity.allCases.map(\.rawValue)), ["alpha", "beta", "gold"])
    }

    func testBumpStopsAtTheComponentCeiling() {
        let max = QuantapVersion.componentMax
        let atRevision = QuantapVersion(major: 0, minor: 1, revision: max, built: nil)
        XCTAssertNil(atRevision.bumped(.build))
        XCTAssertEqual(atRevision.bumped(.update)?.revision, Int32(max))
        XCTAssertEqual(atRevision.bumped(.release)?.major, 1)
        XCTAssertEqual(atRevision.bumped(.release)?.revision, Int32(max))
        let atMinor = QuantapVersion(major: 0, minor: max, revision: 1, built: nil)
        XCTAssertNil(atMinor.bumped(.update))
        XCTAssertEqual(atMinor.bumped(.build)?.revision, 2)
        XCTAssertEqual(atMinor.bumped(.build)?.minor, Int32(max))
        XCTAssertEqual(atMinor.bumped(.release)?.major, 1)
        XCTAssertEqual(atMinor.bumped(.release)?.revision, 1)
        let atMajor = QuantapVersion(major: max, minor: 1, revision: 1, built: nil)
        XCTAssertNil(atMajor.bumped(.release))
        XCTAssertEqual(atMajor.bumped(.update)?.major, Int32(max))
        XCTAssertEqual(atMajor.bumped(.update)?.revision, 1)
        XCTAssertEqual(atMajor.bumped(.build)?.major, Int32(max))
        let below = QuantapVersion(major: max - 1, minor: max - 1, revision: max - 1, built: stamped)
        XCTAssertEqual(below.bumped(.release)?.revision, Int32(max - 1))
        XCTAssertEqual(below.bumped(.update)?.revision, Int32(max - 1))
        XCTAssertEqual(below.bumped(.build)?.revision, Int32(max))
    }

    func testVersionFileRoundTripPreservesCommentsAndMarketingLines() throws {
        let text = try xcconfig()
        let parsed = try XCTUnwrap(parseVersionFile(text))
        XCTAssertEqual(parsed.major, 0)
        XCTAssertEqual(parsed.minor, 1)
        XCTAssertGreaterThan(parsed.revision, 0)
        XCTAssertNil(parsed.built)
        XCTAssertEqual(parsed.maturity, .alpha)
        let updated = try XCTUnwrap(applyingVersionFile(.update, to: text))
        XCTAssertTrue(updated.contains("The app build increments this."))
        XCTAssertTrue(updated.contains("MARKETING_VERSION = $(QUANTAP_MAJOR).$(QUANTAP_MINOR).$(QUANTAP_REVISION)"))
        XCTAssertTrue(updated.contains("CURRENT_PROJECT_VERSION = $(QUANTAP_REVISION)"))
        XCTAssertEqual(parseVersionFile(updated)?.shortVersion, "\(parsed.major).\(parsed.minor + 1).\(parsed.revision)")
        XCTAssertEqual(updated.components(separatedBy: "QUANTAP_MINOR = ").count - 1, 1)
    }

    func testVersionFileRejectsABadAssignment() {
        let base = "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\nQUANTAP_MATURITY = alpha\n"
        XCTAssertNil(parseVersionFile(base + "QUANTAP_MAJOR = 2\n"))
        XCTAssertNil(parseVersionFile("QUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n"))
        XCTAssertNil(parseVersionFile("QUANTAP_MAJOR = 01\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n"))
        XCTAssertNil(parseVersionFile("QUANTAP_MAJOR=0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n"))
        XCTAssertNil(parseVersionFile("QUANTAP_MAJOR = 0 \nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n"))
        XCTAssertNil(applyingVersionFile(.build, to: "nope"))
        let capped = "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 999999999\nQUANTAP_MATURITY = alpha\n"
        XCTAssertNil(parseVersionFile("QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n"))
        XCTAssertNil(parseVersionFile(base + "QUANTAP_MATURITY = beta\n"))
        XCTAssertNil(parseVersionFile("QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\nQUANTAP_MATURITY = rc\n"))
        XCTAssertNil(settingVersionFile(.gold, in: "nope"))
        XCTAssertNil(applyingVersionFile(.build, to: capped))
        XCTAssertEqual(parseVersionFile(capped)?.revision, 999_999_999)
    }

    func testLogLineAndChromeCoverReadableAndUnreadable() {
        XCTAssertEqual(QuantapVersionLog.amount, .quiet)
        XCTAssertEqual(QuantapVersionLog.line(sample), "Quantap 0.1.1 α · \(stamped)")
        XCTAssertEqual(QuantapVersionLog.line(QuantapVersion(major: 0, minor: 1, revision: 1, built: nil)), "Quantap 0.1.1 α")
        XCTAssertEqual(QuantapVersionLog.line(nil), "Quantap version unreadable")
    }

    func testAboutVersionLineShowsMarketingAndCommit() {
        XCTAssertEqual(QuantapAbout.versionLine(sample), "Version 0.1.1 α")
        XCTAssertFalse(QuantapAbout.versionLine(sample).contains("(\(sample.buildNumber))"))

        let stampedCommit = QuantapVersion(major: 0, minor: 1, revision: 1, built: stamped, gitCommit: "abc1234")
        XCTAssertEqual(QuantapAbout.versionLine(stampedCommit), "Version 0.1.1 α (abc1234)")
        XCTAssertFalse(QuantapAbout.versionLine(stampedCommit).contains(stamped))

        let unknownCommit = QuantapVersion(major: 0, minor: 1, revision: 1, built: stamped, gitCommit: QuantapVersion.unknownCommitToken)
        XCTAssertEqual(QuantapAbout.versionLine(unknownCommit), "Version 0.1.1 α")

        let bare = QuantapVersion(major: 0, minor: 1, revision: 1, built: nil)
        XCTAssertEqual(QuantapAbout.versionLine(bare), "Version 0.1.1 α")
        XCTAssertEqual(QuantapAbout.versionLine(nil), "Version unreadable")

        for maturity in QuantapMaturity.allCases {
            let version = QuantapVersion(major: 0, minor: 1, revision: 102, built: stamped, gitCommit: "deadbeef", maturity: maturity)
            XCTAssertEqual(QuantapAbout.versionLine(version), "Version 0.1.102 \(maturity.mark) (deadbeef)")
            XCTAssertFalse(QuantapAbout.versionLine(version).contains("(102)"))
            XCTAssertFalse(maturity.expectation.isEmpty)
            XCTAssertEqual(version.markedVersion, "0.1.102 \(maturity.mark)")
            XCTAssertEqual(version.aboutBuildLine, "deadbeef")
            XCTAssertEqual(version.gitTag, "v0.1.102")
        }
    }

    func testAboutContentIsQuietAndHonest() {
        let readable = QuantapAbout.content(sample)
        XCTAssertEqual(readable.name, "Quantap")
        XCTAssertEqual(readable.versionLine, "Version 0.1.1 α")
        XCTAssertNil(readable.unreadableNote)
        assertAboutContent(readable)

        let missing = QuantapAbout.content(nil)
        XCTAssertEqual(missing.versionLine, "Version unreadable")
        XCTAssertEqual(missing.unreadableNote, QuantapAbout.unreadableNote)
        assertAboutContent(missing)
    }

    func testAboutBuyMeACoffeeUsesTheExistingPageAndBundledButton() {
        XCTAssertEqual(QuantapAbout.buyMeACoffeeURL.absoluteString, "https://buymeacoffee.com/cpm.code")
        XCTAssertEqual(QuantapAbout.content(sample).fundingURL, QuantapAbout.buyMeACoffeeURL)
        XCTAssertEqual(QuantapAbout.content(sample).fundingLabel, QuantapAbout.buyMeACoffeeLinkLabel)
        let asset = repoFile("Quantap/Assets.xcassets/\(QuantapAbout.buyMeACoffeeImageName).imageset/Contents.json")
        XCTAssertTrue(FileManager.default.fileExists(atPath: asset.path), "official BMC button must be bundled")
    }

    func testAboutWindowIsNotTheStandardPanelAndNotADashboard() {
        XCTAssertTrue(QuantapAbout.content(sample).copyrightParagraph.contains("cpm-code"))
        XCTAssertFalse(
            MusicInsightWindow.isDashboard(
                title: QuantapAbout.aboutWindowTitle,
                identifier: QuantapAbout.aboutWindowIdentifier
            ),
            "closing About must never quit the app"
        )
    }
}

/// QuantapVersion is a C struct without Equatable; compare its fields.
private func versionKey(_ version: QuantapVersion?) -> String? {
    version.map { "\($0.major).\($0.minor).\($0.revision)|\($0.built ?? "-")|\($0.gitCommit ?? "-")|\($0.maturity)" }
}

/// Test-only wrappers around the version-file C doors.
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
