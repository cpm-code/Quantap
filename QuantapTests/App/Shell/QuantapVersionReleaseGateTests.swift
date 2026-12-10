import AppKit
import os
@testable import Quantap
import SwiftUI
import XCTest

extension QuantapVersionTests {
    func testReleaseBuildRefusesThisBranchAndDoesNotPublish() throws {
        try withTemporaryBranch { _ in
            try assertReleaseBuildRefusesWithoutPublish()
        }
        let held = run(
            script: "scripts/build-release.sh",
            args: ["--print-dest", "0.1.1"],
            environment: ["QUANTAP_HOLD_REVISION": "YES"]
        )
        XCTAssertEqual(held.status, 0, "printing a path does not build")
    }

    func testAdHocAppCheckRejectsIdentityAndPersonalPaths() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapAdHoc-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        let clean = try signedStub(in: root, name: "Clean")
        let ok = run(script: "scripts/check-release-app.sh", args: [clean.path])
        XCTAssertEqual(ok.status, 0, ok.err)

        let dirty = try signedStub(in: root, name: "Dirty", files: ["Contents/Resources/note.txt": "/Users/someone/src"])
        let personal = run(script: "scripts/check-release-app.sh", args: [dirty.path])
        XCTAssertNotEqual(personal.status, 0)
        XCTAssertTrue(personal.err.contains("personal path"))

        let profile = try signedStub(in: root, name: "Profile")
        FileManager.default.createFile(atPath: profile.appendingPathComponent("Contents/embedded.provisionprofile").path, contents: Data())
        let provisioned = run(script: "scripts/check-release-app.sh", args: [profile.path])
        XCTAssertNotEqual(provisioned.status, 0)
        XCTAssertTrue(provisioned.err.contains("provisioning profile"))

        let team = try signedStub(in: root, name: "Team", entitlements: teamEntitlements)
        let teamed = run(script: "scripts/check-release-app.sh", args: [team.path])
        XCTAssertNotEqual(teamed.status, 0, teamed.err)

        let missing = run(script: "scripts/check-release-app.sh", args: [root.appendingPathComponent("missing.app").path])
        XCTAssertNotEqual(missing.status, 0)
        let unsigned = root.appendingPathComponent("Unsigned.app")
        try FileManager.default.createDirectory(at: unsigned.appendingPathComponent("Contents/MacOS"), withIntermediateDirectories: true)
        let unsignedCheck = run(script: "scripts/check-release-app.sh", args: [unsigned.path])
        XCTAssertNotEqual(unsignedCheck.status, 0)

        let folders = try signedStub(in: root, name: "Folders", files: ["Contents/Resources/note.txt": "/private/var/folders/xx"])
        let folded = run(script: "scripts/check-release-app.sh", args: [folders.path])
        XCTAssertNotEqual(folded.status, 0)
        XCTAssertTrue(folded.err.contains("personal path"))

        let home = try signedStub(in: root, name: "Home", files: ["Contents/Resources/note.txt": FileManager.default.homeDirectoryForCurrentUser.path])
        let homed = run(script: "scripts/check-release-app.sh", args: [home.path])
        XCTAssertNotEqual(homed.status, 0)
        XCTAssertTrue(homed.err.contains("personal path"))

        let debug = try signedStub(in: root, name: "Debug", entitlements: debuggerEntitlements)
        let debugged = run(script: "scripts/check-release-app.sh", args: [debug.path])
        XCTAssertNotEqual(debugged.status, 0)
        XCTAssertTrue(debugged.err.contains("debugger"))

        let noArgs = run(script: "scripts/check-release-app.sh", args: [])
        XCTAssertNotEqual(noArgs.status, 0)
    }

    func testReleaseDiskImageIsTheAppAndApplicationsLink() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapDMG-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        let app = try signedStub(in: root, name: "Quantap")
        let image = root.appendingPathComponent("Quantap-0.1.1.dmg")
        let fastDmg = ["QUANTAP_DMG_ZLIB_LEVEL": "1"]
        let appIcon = try compiledAppIcon()

        let branded = try signedStub(in: root, name: "QuantapBranded")
        let resources = branded.appendingPathComponent("Contents/Resources", isDirectory: true)
        try FileManager.default.createDirectory(at: resources, withIntermediateDirectories: true)
        try FileManager.default.copyItem(at: appIcon, to: resources.appendingPathComponent("AppIcon.icns"))
        let resign = Process()
        resign.executableURL = URL(fileURLWithPath: "/usr/bin/codesign")
        resign.arguments = ["--force", "--sign", "-", branded.path]
        try resign.run()
        resign.waitUntilExit()
        XCTAssertEqual(resign.terminationStatus, 0)
        let brandedImage = root.appendingPathComponent("Quantap-branded.dmg")

        let dirtyApp = try signedStub(in: root, name: "QuantapDirty", files: ["Contents/Resources/note.txt": "/Users/someone/src"])
        let dirtyImage = root.appendingPathComponent("dirty.dmg")

        struct DMGOutcomes {
            var made = (status: Int32(1), out: "", err: "")
            var brandedMade = (status: Int32(1), out: "", err: "")
            var rejected = (status: Int32(0), out: "", err: "")
        }
        let outcomesLock = OSAllocatedUnfairLock(initialState: DMGOutcomes())
        let group = DispatchGroup()
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let result = self.run(script: "scripts/make-release-dmg.sh", args: [app.path, image.path], environment: fastDmg)
            outcomesLock.withLock { $0.made = result }
            group.leave()
        }
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let result = self.run(script: "scripts/make-release-dmg.sh", args: [branded.path, brandedImage.path], environment: fastDmg)
            outcomesLock.withLock { $0.brandedMade = result }
            group.leave()
        }
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let result = self.run(script: "scripts/make-release-dmg.sh", args: [dirtyApp.path, dirtyImage.path], environment: fastDmg)
            outcomesLock.withLock { $0.rejected = result }
            group.leave()
        }
        // Layout negatives overlap the two official make-release-dmg roundtrips.
        try assertDiskImageLayout(in: root, app: app, appIcon: appIcon)
        group.wait()

        let outcomes = outcomesLock.withLock { $0 }
        let made = outcomes.made
        let brandedMade = outcomes.brandedMade
        let rejected = outcomes.rejected

        XCTAssertEqual(made.status, 0, made.err)
        XCTAssertTrue(FileManager.default.fileExists(atPath: image.path))
        // make-release-dmg.sh already ran check-release-dmg.sh (layout, icon, flag).
        let bytes = try Data(contentsOf: image)
        let text = String(decoding: bytes, as: UTF8.self)
        XCTAssertFalse(text.contains("/Users/"))
        XCTAssertFalse(text.contains("/private/var/folders/"))
        XCTAssertFalse(text.contains(FileManager.default.homeDirectoryForCurrentUser.path))

        XCTAssertEqual(brandedMade.status, 0, brandedMade.err)
        try assertVolumeIconIsBadgedDisk(brandedImage, appIcon: appIcon)

        XCTAssertNotEqual(rejected.status, 0)
        XCTAssertTrue(rejected.err.contains("personal path"))
        XCTAssertFalse(FileManager.default.fileExists(atPath: dirtyImage.path))

        let exists = run(script: "scripts/make-release-dmg.sh", args: [app.path, image.path])
        XCTAssertNotEqual(exists.status, 0)
        XCTAssertTrue(exists.err.contains("already exists"))
        let usage = run(script: "scripts/make-release-dmg.sh", args: [])
        XCTAssertNotEqual(usage.status, 0)
        let missingImage = run(script: "scripts/check-release-dmg.sh", args: [root.appendingPathComponent("missing.dmg").path])
        XCTAssertNotEqual(missingImage.status, 0)
        let noImage = run(script: "scripts/check-release-dmg.sh", args: [])
        XCTAssertNotEqual(noImage.status, 0)

        var leaked = bytes
        leaked.append(contentsOf: Data("/Users/someone".utf8))
        let leakedURL = root.appendingPathComponent("leaked.dmg")
        try leaked.write(to: leakedURL)
        let leakedCheck = run(script: "scripts/check-release-dmg.sh", args: [leakedURL.path])
        XCTAssertNotEqual(leakedCheck.status, 0)
        XCTAssertTrue(leakedCheck.err.contains("personal path"))
    }

    func testReleaseGitReadyRefusesExtraArgs() {
        let usage = run(script: "scripts/release-git-ready.sh", args: ["nope"])
        XCTAssertNotEqual(usage.status, 0)
        XCTAssertTrue(usage.err.contains("usage:"), usage.err)
    }

    func assertAboutContent(
        _ content: QuantapAbout.Content,
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        XCTAssertTrue(content.copyrightParagraph.hasPrefix(QuantapAbout.copyrightLine), file: file, line: line)
        XCTAssertTrue(content.copyrightParagraph.contains("2026 cpm-code"), file: file, line: line)
        XCTAssertTrue(content.copyrightParagraph.contains(QuantapAbout.opraCreditLine), file: file, line: line)
        XCTAssertTrue(content.copyrightParagraph.contains("GNU General Public License v3"), file: file, line: line)
        XCTAssertEqual(
            content.acknowledgements.map(\.title),
            [QuantapAbout.licenseLinkLabel, QuantapAbout.opraLinkLabel],
            file: file,
            line: line
        )
        for link in content.acknowledgements {
            XCTAssertNotEqual(link.url.scheme?.lowercased(), "quantap", file: file, line: line)
        }
        XCTAssertEqual(
            content.acknowledgements.map(\.url),
            [QuantapAbout.licenseCreditsLinkURL(), QuantapAbout.opraRepoURL],
            file: file,
            line: line
        )
        XCTAssertEqual(content.fundingURL, QuantapAbout.buyMeACoffeeURL, file: file, line: line)
    }

    func xcconfig() throws -> String {
        try String(contentsOf: repoFile("Quantap/Version.xcconfig"), encoding: .utf8)
    }

    func repoFile(_ relative: String) -> URL {
        TestSourceLayout.repoRoot()
            .appendingPathComponent(relative)
    }

    func plist(_ url: URL) throws -> [String: Any] {
        let data = try Data(contentsOf: url)
        let object = try PropertyListSerialization.propertyList(from: data, format: nil)
        return try XCTUnwrap(object as? [String: Any])
    }

    func assertStampBumpsACopy() throws {
        let plistURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapStamp-\(UUID().uuidString).plist")
        let configURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapStamp-\(UUID().uuidString).xcconfig")
        try stampPlist().write(to: plistURL, atomically: true, encoding: .utf8)
        try "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 4\nQUANTAP_MATURITY = beta\n".write(to: configURL, atomically: true, encoding: .utf8)
        let result = run(script: "scripts/stamp-build-date.sh", args: [plistURL.path, configURL.path])
        XCTAssertEqual(result.status, 0, result.err)
        let info = try plist(plistURL)
        XCTAssertEqual(info["CFBundleShortVersionString"] as? String, "0.1.5")
        XCTAssertEqual(info["CFBundleVersion"] as? String, "5")
        XCTAssertEqual(info["QuantapBuildDate"] as? String, result.out.trimmingCharacters(in: .whitespacesAndNewlines))
        XCTAssertEqual(info["QuantapMaturity"] as? String, "beta")
        XCTAssertEqual(
            info["QuantapGitCommit"] as? String,
            runGit(["rev-parse", "--short", "HEAD"]).out.trimmingCharacters(in: .whitespacesAndNewlines)
        )
        XCTAssertEqual(try String(contentsOf: configURL, encoding: .utf8), "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 5\nQUANTAP_MATURITY = beta\n")
    }

    func assertHoldSkipsTheBump() throws {
        let plistURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapHold-\(UUID().uuidString).plist")
        let configURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapHold-\(UUID().uuidString).xcconfig")
        let original = "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 4\nQUANTAP_MATURITY = gold\n"
        try stampPlist().write(to: plistURL, atomically: true, encoding: .utf8)
        try original.write(to: configURL, atomically: true, encoding: .utf8)
        let result = run(
            script: "scripts/stamp-build-date.sh",
            args: [plistURL.path, configURL.path],
            environment: ["QUANTAP_HOLD_REVISION": "YES"]
        )
        XCTAssertEqual(result.status, 0, result.err)
        let info = try plist(plistURL)
        XCTAssertEqual(info["CFBundleShortVersionString"] as? String, "0.1.4")
        XCTAssertEqual(info["CFBundleVersion"] as? String, "4")
        XCTAssertEqual(info["QuantapMaturity"] as? String, "gold")
        XCTAssertNotNil(QuantapVersion.parseBuilt(info["QuantapBuildDate"] as? String ?? ""))
        XCTAssertEqual(try String(contentsOf: configURL, encoding: .utf8), original)
    }

    func assertStampRefusesAFullCounter() throws {
        let plistURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapFull-\(UUID().uuidString).plist")
        let configURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapFull-\(UUID().uuidString).xcconfig")
        let originalPlist = stampPlist()
        let originalConfig = "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 999999999\nQUANTAP_MATURITY = alpha\n"
        try originalPlist.write(to: plistURL, atomically: true, encoding: .utf8)
        try originalConfig.write(to: configURL, atomically: true, encoding: .utf8)
        let result = run(script: "scripts/stamp-build-date.sh", args: [plistURL.path, configURL.path])
        XCTAssertEqual(result.status, 3, result.err)
        XCTAssertEqual(try String(contentsOf: plistURL, encoding: .utf8), originalPlist)
        XCTAssertEqual(try String(contentsOf: configURL, encoding: .utf8), originalConfig)
        let absent = configURL.deletingLastPathComponent().appendingPathComponent("missing-\(UUID().uuidString).xcconfig")
        let missingConfig = run(script: "scripts/stamp-build-date.sh", args: [plistURL.path, absent.path])
        XCTAssertNotEqual(missingConfig.status, 0)
        XCTAssertEqual(try String(contentsOf: plistURL, encoding: .utf8), originalPlist)
    }

    func testPrivacyPreflightRejectsSensitivePathsTrailersAndTeamIDsBeforePublish() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent(
            "QuantapPrivacyPreflight-\(UUID().uuidString)",
            isDirectory: true
        )
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        func checkDraft(_ name: String, _ text: String) throws -> (status: Int32, out: String, err: String) {
            let file = dir.appendingPathComponent("\(name).md")
            try text.write(to: file, atomically: true, encoding: .utf8)
            return runExecutable(
                URL(fileURLWithPath: "/usr/bin/python3"),
                args: [repoFile("scripts/check-privacy-preflight.py").path, "--text-file", file.path]
            )
        }

        let clean = try checkDraft(
            "clean",
            "## Summary\n\nVerified on local Mac `./scripts/test.sh` under `~/path/to/Quantap`.\n"
        )
        XCTAssertEqual(clean.status, 0, clean.err)

        for (label, dirtyText) in [
            ("users-path", "Checked out at /Users/" + "alice/Quantap\n"),
            ("volumes-path", "Mounted at /Volumes/" + "WorkDrive/Quantap\n"),
            ("var-folders", "Temp at /private/var/folders/" + "ab/cd1234\n"),
            ("team-id", "DEVELOPMENT_TEAM = " + "ABCDE12345\n"),
            ("co-author", "Fix bug\n\nCo-authored-by: Bot <bot@example.com>\n"),
            ("signed-off", "Fix bug\n\nSigned-off-by: Someone <s@example.com>\n"),
            ("made-with", "Fix bug\n\nMade-with: Cursor\n"),
        ] {
            let rejected = try checkDraft(label, dirtyText)
            XCTAssertNotEqual(rejected.status, 0, "expected \(label) to be rejected")
        }
    }
}
