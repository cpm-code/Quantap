import AppKit
import os
@testable import Quantap
import SwiftUI
import Testing

extension QuantapVersionTests {
    @Test func releaseBuildRefusesThisBranchAndDoesNotPublish() throws {
        try withTemporaryBranch { _ in
            try assertReleaseBuildRefusesWithoutPublish()
        }
        let held = run(
            script: "scripts/build-release.sh",
            args: ["--print-dest", "0.1.1"],
            environment: ["QUANTAP_HOLD_REVISION": "YES"]
        )
        #expect(held.status == 0, "printing a path does not build")
    }

    @Test func adHocAppCheckRejectsIdentityAndPersonalPaths() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapAdHoc-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        let clean = try signedStub(in: root, name: "Clean")
        let ok = run(script: "scripts/check-release-app.sh", args: [clean.path])
        #expect(ok.status == 0, "\(ok.err)")

        let dirty = try signedStub(in: root, name: "Dirty", files: ["Contents/Resources/note.txt": "/Users/someone/src"])
        let personal = run(script: "scripts/check-release-app.sh", args: [dirty.path])
        #expect(personal.status != 0)
        #expect(personal.err.contains("personal path"))

        let profile = try signedStub(in: root, name: "Profile")
        FileManager.default.createFile(atPath: profile.appendingPathComponent("Contents/embedded.provisionprofile").path, contents: Data())
        let provisioned = run(script: "scripts/check-release-app.sh", args: [profile.path])
        #expect(provisioned.status != 0)
        #expect(provisioned.err.contains("provisioning profile"))

        let team = try signedStub(in: root, name: "Team", entitlements: teamEntitlements)
        let teamed = run(script: "scripts/check-release-app.sh", args: [team.path])
        #expect(teamed.status != 0, "\(teamed.err)")

        let missing = run(script: "scripts/check-release-app.sh", args: [root.appendingPathComponent("missing.app").path])
        #expect(missing.status != 0)
        let unsigned = root.appendingPathComponent("Unsigned.app")
        try FileManager.default.createDirectory(at: unsigned.appendingPathComponent("Contents/MacOS"), withIntermediateDirectories: true)
        let unsignedCheck = run(script: "scripts/check-release-app.sh", args: [unsigned.path])
        #expect(unsignedCheck.status != 0)

        let folders = try signedStub(in: root, name: "Folders", files: ["Contents/Resources/note.txt": "/private/var/folders/xx"])
        let folded = run(script: "scripts/check-release-app.sh", args: [folders.path])
        #expect(folded.status != 0)
        #expect(folded.err.contains("personal path"))

        let home = try signedStub(in: root, name: "Home", files: ["Contents/Resources/note.txt": FileManager.default.homeDirectoryForCurrentUser.path])
        let homed = run(script: "scripts/check-release-app.sh", args: [home.path])
        #expect(homed.status != 0)
        #expect(homed.err.contains("personal path"))

        let debug = try signedStub(in: root, name: "Debug", entitlements: debuggerEntitlements)
        let debugged = run(script: "scripts/check-release-app.sh", args: [debug.path])
        #expect(debugged.status != 0)
        #expect(debugged.err.contains("debugger"))

        let noArgs = run(script: "scripts/check-release-app.sh", args: [])
        #expect(noArgs.status != 0)
    }

    @Test func releaseDiskImageIsTheAppAndApplicationsLink() throws {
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
        #expect(resign.terminationStatus == 0)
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

        #expect(made.status == 0, "\(made.err)")
        #expect(FileManager.default.fileExists(atPath: image.path))
        // make-release-dmg.sh already ran check-release-dmg.sh (layout, icon, flag).
        let bytes = try Data(contentsOf: image)
        let text = String(decoding: bytes, as: UTF8.self)
        #expect(!(text.contains("/Users/")))
        #expect(!(text.contains("/private/var/folders/")))
        #expect(!(text.contains(FileManager.default.homeDirectoryForCurrentUser.path)))

        #expect(brandedMade.status == 0, "\(brandedMade.err)")
        try assertVolumeIconIsBadgedDisk(brandedImage, appIcon: appIcon)

        #expect(rejected.status != 0)
        #expect(rejected.err.contains("personal path"))
        #expect(!(FileManager.default.fileExists(atPath: dirtyImage.path)))

        let exists = run(script: "scripts/make-release-dmg.sh", args: [app.path, image.path])
        #expect(exists.status != 0)
        #expect(exists.err.contains("already exists"))
        let usage = run(script: "scripts/make-release-dmg.sh", args: [])
        #expect(usage.status != 0)
        let missingImage = run(script: "scripts/check-release-dmg.sh", args: [root.appendingPathComponent("missing.dmg").path])
        #expect(missingImage.status != 0)
        let noImage = run(script: "scripts/check-release-dmg.sh", args: [])
        #expect(noImage.status != 0)

        var leaked = bytes
        leaked.append(contentsOf: Data("/Users/someone".utf8))
        let leakedURL = root.appendingPathComponent("leaked.dmg")
        try leaked.write(to: leakedURL)
        let leakedCheck = run(script: "scripts/check-release-dmg.sh", args: [leakedURL.path])
        #expect(leakedCheck.status != 0)
        #expect(leakedCheck.err.contains("personal path"))
    }

    @Test func releaseGitReadyRefusesExtraArgs() {
        let usage = run(script: "scripts/release-git-ready.sh", args: ["nope"])
        #expect(usage.status != 0)
        #expect(usage.err.contains("usage:"), "\(usage.err)")
    }

    func assertAboutContent(
        _ content: QuantapAbout.Content,
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        #expect(content.copyrightParagraph.hasPrefix(QuantapAbout.copyrightLine), sourceLocation: sourceLocation)
        #expect(content.copyrightParagraph.contains("2026 cpm-code"), sourceLocation: sourceLocation)
        #expect(content.copyrightParagraph.contains(QuantapAbout.opraCreditLine), sourceLocation: sourceLocation)
        #expect(content.copyrightParagraph.contains(QuantapAbout.autoEQCreditLine), sourceLocation: sourceLocation)
        #expect(content.copyrightParagraph.contains(QuantapAbout.drFlacCreditLine), sourceLocation: sourceLocation)
        #expect(content.copyrightParagraph.contains("GNU General Public License v3"), sourceLocation: sourceLocation)
        #expect(content.acknowledgements.map(\.title) == [QuantapAbout.licenseLinkLabel, QuantapAbout.opraLinkLabel, QuantapAbout.autoEQLinkLabel, QuantapAbout.drFlacLinkLabel], sourceLocation: sourceLocation)
        for link in content.acknowledgements {
            #expect(link.url.scheme?.lowercased() != "quantap", sourceLocation: sourceLocation)
        }
        #expect(content.acknowledgements.map(\.url) == [QuantapAbout.licenseCreditsLinkURL(), QuantapAbout.opraRepoURL, QuantapAbout.autoEQRepoURL, QuantapAbout.drFlacRepoURL], sourceLocation: sourceLocation)
        #expect(content.fundingURL == QuantapAbout.buyMeACoffeeURL, sourceLocation: sourceLocation)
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
        return try #require(object as? [String: Any])
    }

    func assertStampBumpsACopy() throws {
        let plistURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapStamp-\(UUID().uuidString).plist")
        let configURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapStamp-\(UUID().uuidString).xcconfig")
        try stampPlist().write(to: plistURL, atomically: true, encoding: .utf8)
        try "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 4\nQUANTAP_MATURITY = beta\n".write(to: configURL, atomically: true, encoding: .utf8)
        let result = run(script: "scripts/stamp-build-date.sh", args: [plistURL.path, configURL.path])
        #expect(result.status == 0, "\(result.err)")
        let info = try plist(plistURL)
        #expect(info["CFBundleShortVersionString"] as? String == "0.1.5")
        #expect(info["CFBundleVersion"] as? String == "5")
        #expect(info["QuantapBuildDate"] as? String == result.out.trimmingCharacters(in: .whitespacesAndNewlines))
        #expect(info["QuantapMaturity"] as? String == "beta")
        #expect(info["QuantapGitCommit"] as? String == runGit(["rev-parse", "--short", "HEAD"]).out.trimmingCharacters(in: .whitespacesAndNewlines))
        #expect(try String(contentsOf: configURL, encoding: .utf8) == "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 5\nQUANTAP_MATURITY = beta\n")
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
        #expect(result.status == 0, "\(result.err)")
        let info = try plist(plistURL)
        #expect(info["CFBundleShortVersionString"] as? String == "0.1.4")
        #expect(info["CFBundleVersion"] as? String == "4")
        #expect(info["QuantapMaturity"] as? String == "gold")
        #expect(QuantapVersion.parseBuilt(info["QuantapBuildDate"] as? String ?? "") != nil)
        #expect(try String(contentsOf: configURL, encoding: .utf8) == original)
    }

    func assertStampRefusesAFullCounter() throws {
        let plistURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapFull-\(UUID().uuidString).plist")
        let configURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapFull-\(UUID().uuidString).xcconfig")
        let originalPlist = stampPlist()
        let originalConfig = "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 999999999\nQUANTAP_MATURITY = alpha\n"
        try originalPlist.write(to: plistURL, atomically: true, encoding: .utf8)
        try originalConfig.write(to: configURL, atomically: true, encoding: .utf8)
        let result = run(script: "scripts/stamp-build-date.sh", args: [plistURL.path, configURL.path])
        #expect(result.status == 3, "\(result.err)")
        #expect(try String(contentsOf: plistURL, encoding: .utf8) == originalPlist)
        #expect(try String(contentsOf: configURL, encoding: .utf8) == originalConfig)
        let absent = configURL.deletingLastPathComponent().appendingPathComponent("missing-\(UUID().uuidString).xcconfig")
        let missingConfig = run(script: "scripts/stamp-build-date.sh", args: [plistURL.path, absent.path])
        #expect(missingConfig.status != 0)
        #expect(try String(contentsOf: plistURL, encoding: .utf8) == originalPlist)
    }

    @Test func privacyPreflightRejectsSensitivePathsTrailersAndTeamIDsBeforePublish() throws {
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
        #expect(clean.status == 0, "\(clean.err)")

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
            #expect(rejected.status != 0, "expected \(label) to be rejected")
        }
    }
}
