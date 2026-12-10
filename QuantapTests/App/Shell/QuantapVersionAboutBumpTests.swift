import AppKit
import os
@testable import Quantap
import SwiftUI
import XCTest

extension QuantapVersionTests {
    @MainActor
    func testAboutCopyrightUnderVersionAtIconBottom() throws {
        let host = NSHostingView(rootView: QuantapAboutView(content: QuantapAbout.content(sample)))
        let window = NSWindow(
            contentRect: NSRect(origin: .zero, size: host.fittingSize),
            styleMask: [.borderless], backing: .buffered, defer: false
        )
        window.isReleasedWhenClosed = false
        window.contentView = host
        host.layoutSubtreeIfNeeded()
        let rep = try XCTUnwrap(host.bitmapImageRepForCachingDisplay(in: host.bounds))
        host.cacheDisplay(in: host.bounds, to: rep)
        window.close()
        let scale = CGFloat(rep.pixelsWide) / host.bounds.width
        func inked(_ x: CGFloat, _ y: CGFloat) -> Bool {
            (rep.colorAt(x: Int(x * scale), y: Int(y * scale))?.alphaComponent ?? 0) > 0.2
        }
        // Points, top-left origin; padding is 6 top and 28 leading.
        let iconLeft: CGFloat = 28
        let versionLeftExpected = iconLeft + QuantapAboutView.iconSide + QuantapAboutView.columnGap
        let iconBottom = 6 + QuantapAboutView.iconSide

        // Version line sits in the right column under the name.
        let versionXs = stride(from: versionLeftExpected - 4, to: versionLeftExpected + 160, by: 0.5)
        let versionYs = stride(from: 40.0, through: 90.0, by: 0.5)
        let versionLeft = try XCTUnwrap(
            versionYs.compactMap { y in versionXs.first { inked($0, y) } }.min(),
            "version line ink"
        )

        let copyXs = stride(from: iconLeft - 6, to: host.bounds.width - 20, by: 0.5)
        let copyYs = stride(from: iconBottom - 4, to: host.bounds.height, by: 0.5)
        let copyInkRows = copyYs.filter { y in copyXs.contains { inked($0, y) } }
        let firstCopyRow = try XCTUnwrap(copyInkRows.first, "copyright must appear near the icon bottom")
        XCTAssertEqual(firstCopyRow, iconBottom, accuracy: 4.0,
                       "copyright top sits on the icon bottom line (not gapped under the icon)")
        let copyrightLeft = try XCTUnwrap(
            copyInkRows.compactMap { y in copyXs.first { inked($0, y) } }.min(),
            "copyright ink"
        )
        XCTAssertEqual(copyrightLeft, versionLeft, accuracy: 2.0, "copyright.minX == version.minX")
        // Not left-flush under the icon (5c3f44d0).
        XCTAssertGreaterThan(copyrightLeft, iconLeft + QuantapAboutView.iconSide * 0.5,
                             "copyright is not left-aligned under the icon")
    }

    func testAboutLicenseBundlePathAndOpenTarget() throws {
        let emptyDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("QuantapLicense-empty-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: emptyDir, withIntermediateDirectories: true)
        let emptyBundle = try XCTUnwrap(Bundle(url: emptyDir))
        XCTAssertNil(QuantapAbout.bundledLicenseURL(bundle: emptyBundle))
        XCTAssertEqual(QuantapAbout.licenseOpenTarget(bundle: emptyBundle), .web(QuantapAbout.licenseFallbackURL))

        let licensedDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("QuantapLicense-present-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: licensedDir, withIntermediateDirectories: true)
        let licenseFile = licensedDir.appendingPathComponent("LICENSE")
        try "GPL\n".write(to: licenseFile, atomically: true, encoding: .utf8)
        let licensedBundle = try XCTUnwrap(Bundle(url: licensedDir))
        XCTAssertEqual(QuantapAbout.bundledLicenseURL(bundle: licensedBundle), licenseFile)
        XCTAssertEqual(QuantapAbout.licenseOpenTarget(bundle: licensedBundle), .bundledTextEdit(licenseFile))

        XCTAssertEqual(QuantapAbout.licenseCreditsLinkURL(bundle: emptyBundle), QuantapAbout.licenseFallbackURL)
        XCTAssertEqual(QuantapAbout.licenseCreditsLinkURL(bundle: licensedBundle), licenseFile)

        XCTAssertEqual(QuantapAbout.acknowledgements(bundle: licensedBundle).map(\.url), [licenseFile, QuantapAbout.opraRepoURL])
        XCTAssertEqual(
            QuantapAbout.acknowledgements(bundle: emptyBundle).map(\.url),
            [QuantapAbout.licenseFallbackURL, QuantapAbout.opraRepoURL]
        )
    }

    func testBumpScriptMatchesTheSwiftRules() throws {
        let kinds: [(String, QuantapVersionBump)] = [("release", .release), ("update", .update), ("build", .build)]
        let seeds = [
            "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\nQUANTAP_MATURITY = alpha\n",
            "QUANTAP_MAJOR = 1\nQUANTAP_MINOR = 0\nQUANTAP_REVISION = 4\nQUANTAP_MATURITY = beta\n",
            "QUANTAP_MAJOR = 3\nQUANTAP_MINOR = 8\nQUANTAP_REVISION = 20\nQUANTAP_MATURITY = gold\n// keep\n",
        ]
        for seed in seeds {
            for (kind, bump) in kinds {
                let expected = try XCTUnwrap(applyingVersionFile(bump, to: seed))
                let url = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapVersion-\(kind)-\(UUID().uuidString).xcconfig")
                try seed.write(to: url, atomically: true, encoding: .utf8)
                let result = run(script: "scripts/bump-version.sh", args: [kind, url.path])
                XCTAssertEqual(result.status, 0, "\(kind) \(result.err)")
                let written = try String(contentsOf: url, encoding: .utf8)
                XCTAssertEqual(written, expected, kind)
                let parsed = try XCTUnwrap(parseVersionFile(written))
                XCTAssertEqual(result.out.trimmingCharacters(in: .whitespacesAndNewlines), parsed.markedVersion)
            }
        }
        let seed = seeds[0]
        for maturity in QuantapMaturity.allCases {
            let expected = try XCTUnwrap(settingVersionFile(maturity, in: seed))
            let url = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapMaturity-\(maturity.rawValue)-\(UUID().uuidString).xcconfig")
            try seed.write(to: url, atomically: true, encoding: .utf8)
            let result = run(script: "scripts/bump-version.sh", args: [maturity.rawValue, url.path])
            XCTAssertEqual(result.status, 0, result.err)
            XCTAssertEqual(try String(contentsOf: url, encoding: .utf8), expected)
            XCTAssertEqual(result.out.trimmingCharacters(in: .whitespacesAndNewlines), "0.1.1 \(maturity.mark)")
            XCTAssertTrue(expected.contains("QUANTAP_REVISION = 1"))
        }
    }

    func testBumpScriptLeavesTheFileAloneOnFailure() throws {
        let original = "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 999999999\nQUANTAP_MATURITY = alpha\n"
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapVersion-fail-\(UUID().uuidString).xcconfig")
        try original.write(to: url, atomically: true, encoding: .utf8)
        let overflow = run(script: "scripts/bump-version.sh", args: ["build", url.path])
        XCTAssertEqual(overflow.status, 3)
        XCTAssertEqual(try String(contentsOf: url, encoding: .utf8), original)
        let bad = run(script: "scripts/bump-version.sh", args: ["ship", url.path])
        XCTAssertEqual(bad.status, 1)
        XCTAssertEqual(try String(contentsOf: url, encoding: .utf8), original)
        let missing = run(script: "scripts/bump-version.sh", args: ["build", url.deletingLastPathComponent().appendingPathComponent("nope-\(UUID().uuidString).xcconfig").path])
        XCTAssertEqual(missing.status, 2)
        let usage = run(script: "scripts/bump-version.sh", args: [])
        XCTAssertEqual(usage.status, 1)
        let zero = "QUANTAP_MAJOR = 01\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\nQUANTAP_MATURITY = alpha\n"
        try zero.write(to: url, atomically: true, encoding: .utf8)
        let leading = run(script: "scripts/bump-version.sh", args: ["build", url.path])
        XCTAssertEqual(leading.status, 2)
        XCTAssertEqual(try String(contentsOf: url, encoding: .utf8), zero)
    }

    func testStampScriptWritesAParseableDate() throws {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapInfo-\(UUID().uuidString).plist")
        let seed = """
        <?xml version="1.0" encoding="UTF-8"?>
        <!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
        <plist version="1.0"><dict>
        <key>QuantapBuildDate</key><string>unstamped</string>
        <key>CFBundleShortVersionString</key><string>0.1.1</string>
        <key>CFBundleVersion</key><string>1</string>
        </dict></plist>
        """
        try seed.write(to: url, atomically: true, encoding: .utf8)
        let stampedRun = run(script: "scripts/stamp-build-date.sh", args: [url.path])
        XCTAssertEqual(stampedRun.status, 0, stampedRun.err)
        let stamp = stampedRun.out.trimmingCharacters(in: .whitespacesAndNewlines)
        XCTAssertEqual(QuantapVersion.parseBuilt(stamp), stamp)
        let info = try plist(url)
        XCTAssertEqual(info["QuantapBuildDate"] as? String, stamp)
        XCTAssertEqual(info["CFBundleVersion"] as? String, "1")
        let commit = try XCTUnwrap(info["QuantapGitCommit"] as? String)
        XCTAssertFalse(commit.isEmpty)
        XCTAssertNotEqual(commit, QuantapVersion.unknownCommitToken)
        XCTAssertEqual(commit, runGit(["rev-parse", "--short", "HEAD"]).out.trimmingCharacters(in: .whitespacesAndNewlines))
        let again = run(script: "scripts/stamp-build-date.sh", args: [url.path])
        XCTAssertEqual(again.status, 0)
        let replaced = try XCTUnwrap(try plist(url)["QuantapBuildDate"] as? String)
        XCTAssertNotNil(QuantapVersion.parseBuilt(replaced))

        let bareURL = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapInfo-bare-\(UUID().uuidString).plist")
        let bare = """
        <?xml version="1.0" encoding="UTF-8"?>
        <!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
        <plist version="1.0"><dict>
        <key>CFBundleVersion</key><string>1</string>
        </dict></plist>
        """
        try bare.write(to: bareURL, atomically: true, encoding: .utf8)
        let added = run(script: "scripts/stamp-build-date.sh", args: [bareURL.path])
        XCTAssertEqual(added.status, 0, added.err)
        let addedStamp = try XCTUnwrap(try plist(bareURL)["QuantapBuildDate"] as? String)
        XCTAssertEqual(QuantapVersion.parseBuilt(addedStamp), addedStamp)
        let missing = run(script: "scripts/stamp-build-date.sh", args: [])
        XCTAssertNotEqual(missing.status, 0)
        try assertStampBumpsACopy()
        try assertHoldSkipsTheBump()
        try assertStampRefusesAFullCounter()
        let absent = run(script: "scripts/stamp-build-date.sh", args: [bareURL.deletingLastPathComponent().appendingPathComponent("missing-\(UUID().uuidString).plist").path])
        XCTAssertNotEqual(absent.status, 0)
    }

    func testReleaseBuildDestIsTheVersionedAppAndDiskImage() {
        let printed = run(script: "scripts/build-release.sh", args: ["--print-dest", "0.1.1"])
        XCTAssertEqual(printed.status, 0, printed.err)
        XCTAssertEqual(printed.out, "build/Quantap/0.1.1/Quantap.app\nbuild/Quantap/0.1.1/Quantap-0.1.1.dmg\n")
        for bad in ["", "0.1", "v0.1.1", "01.1.1", "0.01.1", "0.1.01", "1000000000.0.0", "0.1.1.2026-09-24T09:14:05Z"] {
            let rejected = run(script: "scripts/build-release.sh", args: ["--print-dest", bad])
            XCTAssertNotEqual(rejected.status, 0, bad)
        }
        let zero = run(script: "scripts/build-release.sh", args: ["--print-dest", "0.0.0"])
        XCTAssertEqual(zero.status, 0, zero.err)
        let extra = run(script: "scripts/build-release.sh", args: ["--nope"])
        XCTAssertNotEqual(extra.status, 0)
        let missing = run(script: "scripts/build-release.sh", args: ["--print-dest"])
        XCTAssertNotEqual(missing.status, 0)
    }

    func testReleaseHelperResolvesBesideTheScript() {
        let scripts = repoFile("scripts")
        let fromScripts = runBash(currentDirectory: scripts, arguments: ["./build-release.sh", "--print-helper"])
        XCTAssertEqual(fromScripts.status, 0, fromScripts.err)
        let helper = scripts.appendingPathComponent("make-release-dmg.sh")
            .resolvingSymlinksInPath()
            .path
        // Process cwd / bash `pwd` may print `/private/tmp` while `#filePath`
        // still shows `/tmp` — compare resolved paths.
        let printed = (fromScripts.out as NSString)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        XCTAssertEqual(URL(fileURLWithPath: printed).resolvingSymlinksInPath().path, helper)
        XCTAssertTrue(FileManager.default.isExecutableFile(atPath: helper))
        let extra = runBash(currentDirectory: scripts, arguments: ["./build-release.sh", "--print-helper", "extra"])
        XCTAssertNotEqual(extra.status, 0, extra.err)
        let absolute = run(script: "scripts/build-release.sh", args: ["--print-helper"])
        XCTAssertEqual(absolute.status, 0, absolute.err)
        let absolutePrinted = (absolute.out as NSString)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        XCTAssertEqual(URL(fileURLWithPath: absolutePrinted).resolvingSymlinksInPath().path, helper)
    }

    func testReleaseBuildRefusesNonMainBranchWithoutArchive() throws {
        try withTemporaryBranch { branch in
            XCTAssertNotEqual(branch, "main")
            let before = try tags()
            let result = run(script: "scripts/build-release.sh", args: [])
            XCTAssertNotEqual(result.status, 0)
            XCTAssertTrue(result.err.contains("main"), result.err)
            XCTAssertFalse(result.err.contains("xcodebuild"))
            XCTAssertFalse(result.out.contains("Tagged"))
            XCTAssertFalse(result.out.contains("GitHub Release was created"))
            XCTAssertEqual(try tags(), before)
        }
    }

    func testTemporaryBranchRestoresOriginalBranchAfterReleaseRefusal() throws {
        let original = currentGitBranch()
        let temp = "quantap-test-restore-\(UUID().uuidString)"
        try withTemporaryBranch(named: temp) { branch in
            XCTAssertEqual(branch, temp)
            XCTAssertNotEqual(currentGitBranch(), original)
            try assertReleaseBuildRefusesWithoutPublish()
        }
        XCTAssertEqual(currentGitBranch(), original)
        XCTAssertNotEqual(runGit(["branch", "--list", temp]).out.trimmingCharacters(in: .whitespacesAndNewlines), temp)
    }

    func testRunExecutableDrainsStdoutAndStderrLargerThanKernelPipeBuffer() {
        let result = runExecutable(
            URL(fileURLWithPath: "/usr/bin/python3"),
            args: [
                "-c",
                "import sys; sys.stdout.write('o' * 131072); sys.stderr.write('e' * 131072)",
            ]
        )
        XCTAssertEqual(result.status, 0)
        XCTAssertEqual(result.out.utf8.count, 131_072)
        XCTAssertEqual(result.err.utf8.count, 131_072)
    }
}

extension QuantapVersionTests {
    func assertDiskImageLayout(in root: URL, app: URL, appIcon: URL) throws {
        let fm = FileManager.default
        let work = root.appendingPathComponent("layout", isDirectory: true)
        try fm.createDirectory(at: work, withIntermediateDirectories: true)
        let stage = work.appendingPathComponent("base-stage", isDirectory: true)
        try fm.createDirectory(at: stage, withIntermediateDirectories: true)
        try fm.copyItem(at: app, to: stage.appendingPathComponent("Quantap.app"))
        try fm.createSymbolicLink(
            at: stage.appendingPathComponent("Applications"),
            withDestinationURL: URL(fileURLWithPath: "/Applications")
        )
        let base = work.appendingPathComponent("base.dmg")
        try makeDiskImage(src: stage, dest: base, volume: "Quantap")
        try makeDiskImage(src: stage, dest: work.appendingPathComponent("wrong-volume.dmg"), volume: "Other")

        let planted = try signedStub(in: root, name: "Planted", files: ["Contents/Resources/note.txt": "/Users/someone/src"])
        let team = try signedStub(in: root, name: "TeamImage", entitlements: teamEntitlements)

        struct LayoutCheck: Sendable {
            let name: String
            let needle: String
            var prebuilt = false
            var mutate: (@Sendable (URL) throws -> Void)?
        }
        @Sendable func replaceApp(_ mount: URL, with stub: URL) throws {
            let dest = mount.appendingPathComponent("Quantap.app")
            try FileManager.default.removeItem(at: dest)
            try FileManager.default.copyItem(at: stub, to: dest)
        }
        let checks = [
            LayoutCheck(name: "wrong-volume", needle: "volume is not Quantap", prebuilt: true),
            LayoutCheck(name: "missing-app", needle: "missing Quantap.app") { mount in
                try FileManager.default.removeItem(at: mount.appendingPathComponent("Quantap.app"))
            },
            LayoutCheck(name: "bad-link", needle: "Applications link") { mount in
                let link = mount.appendingPathComponent("Applications")
                try FileManager.default.removeItem(at: link)
                try FileManager.default.createSymbolicLink(at: link, withDestinationURL: URL(fileURLWithPath: "/tmp"))
            },
            LayoutCheck(name: "extra", needle: "extra files") { mount in
                try "notes".write(to: mount.appendingPathComponent("ReadMe.txt"), atomically: true, encoding: .utf8)
            },
            LayoutCheck(name: "planted", needle: "personal path") { try replaceApp($0, with: planted) },
            LayoutCheck(name: "team", needle: "team") { try replaceApp($0, with: team) },
            LayoutCheck(name: "bare", needle: "missing the volume icon", mutate: nil),
            LayoutCheck(name: "junk-icon", needle: "volume icon is not an icns") { mount in
                try Data("not-an-icon".utf8).write(to: mount.appendingPathComponent(".VolumeIcon.icns"))
            },
            LayoutCheck(name: "no-flag", needle: "custom icon flag") { mount in
                try FileManager.default.copyItem(at: appIcon, to: mount.appendingPathComponent(".VolumeIcon.icns"))
            },
        ]

        let failuresLock = OSAllocatedUnfairLock<[String]>(initialState: [])
        let slots = DispatchSemaphore(value: 3)
        DispatchQueue.concurrentPerform(iterations: checks.count) { index in
            slots.wait()
            defer { slots.signal() }
            let check = checks[index]
            do {
                let image = work.appendingPathComponent("\(check.name).dmg")
                if !check.prebuilt {
                    if let mutate = check.mutate {
                        try self.mutateWritableCopy(of: base, dest: image, mutate)
                    } else {
                        try FileManager.default.copyItem(at: base, to: image)
                    }
                }
                let result = self.run(script: "scripts/check-release-dmg.sh", args: [image.path])
                if result.status == 0 || !result.err.contains(check.needle) {
                    let msg = "\(check.name) status=\(result.status) err=\(result.err) out=\(result.out)"
                    failuresLock.withLock { $0.append(msg) }
                }
            } catch {
                let msg = "\(check.name) \(error)"
                failuresLock.withLock { $0.append(msg) }
            }
        }
        let failures = failuresLock.withLock { $0 }
        XCTAssertTrue(failures.isEmpty, failures.joined(separator: "\n"))
    }

    private struct LayoutCheckError: Error, CustomStringConvertible {
        let description: String
    }

    func compiledAppIcon() throws -> URL {
        let icons = repoFile("Quantap/Assets.xcassets/AppIcon.appiconset")
        let work = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapIconset-\(UUID().uuidString)", isDirectory: true)
        let iconset = work.appendingPathComponent("AppIcon.iconset", isDirectory: true)
        try FileManager.default.createDirectory(at: iconset, withIntermediateDirectories: true)
        for name in try FileManager.default.contentsOfDirectory(atPath: icons.path) where name.hasPrefix("icon_") && name.hasSuffix(".png") {
            try FileManager.default.copyItem(at: icons.appendingPathComponent(name), to: iconset.appendingPathComponent(name))
        }
        let icns = work.appendingPathComponent("AppIcon.icns")
        let result = runExecutable(URL(fileURLWithPath: "/usr/bin/iconutil"), args: ["-c", "icns", iconset.path, "-o", icns.path])
        XCTAssertEqual(result.status, 0, result.err)
        return icns
    }

    func assertVolumeIconIsBadgedDisk(_ image: URL, appIcon: URL) throws {
        try withMountedDiskImage(image, readOnly: true) { mount in
            let volumeIcon = try Data(contentsOf: mount.appendingPathComponent(".VolumeIcon.icns"))
            let plainApp = try Data(contentsOf: appIcon)
            XCTAssertNotEqual(volumeIcon, plainApp, "volume icon must not be a wholesale AppIcon copy")
            XCTAssertGreaterThan(volumeIcon.count, 10_000)
        }
    }

    /// UDRW so negative layout checks can copy one fixture and mutate it
    /// in place. `check-release-dmg.sh` still attaches and inspects the
    /// copy; the official `make-release-dmg.sh` path stays UDZO.
    /// `hdiutil create` sometimes fails with "Resource busy" while other
    /// images in this test are being made or mounted, so retry a few times.
    func makeDiskImage(src: URL, dest: URL, volume: String) throws {
        let args = ["create", "-volname", volume, "-srcfolder", src.path, "-ov", "-format", "UDRW", dest.path]
        var result = (status: Int32(1), out: "", err: "")
        for _ in 1...5 {
            result = runExecutable(URL(fileURLWithPath: "/usr/bin/hdiutil"), args: args)
            if result.status == 0 { break }
            Thread.sleep(forTimeInterval: 0.5)
        }
        XCTAssertEqual(result.status, 0, result.err)
    }

    func mutateWritableCopy(of base: URL, dest: URL, _ body: (URL) throws -> Void) throws {
        try FileManager.default.copyItem(at: base, to: dest)
        try withMountedDiskImage(dest, readOnly: false, body)
    }

    func withMountedDiskImage(_ image: URL, readOnly: Bool, _ body: (URL) throws -> Void) throws {
        let mount = FileManager.default.temporaryDirectory.appendingPathComponent(
            "QuantapMount-\(UUID().uuidString)",
            isDirectory: true
        )
        try FileManager.default.createDirectory(at: mount, withIntermediateDirectories: true)
        defer {
            let hdiutil = URL(fileURLWithPath: "/usr/bin/hdiutil")
            var detached = false
            for _ in 1...5 where !detached {
                detached = runExecutable(hdiutil, args: ["detach", mount.path]).status == 0
                if !detached { Thread.sleep(forTimeInterval: 0.2) }
            }
            if !detached {
                _ = runExecutable(hdiutil, args: ["detach", "-force", mount.path])
            }
            try? FileManager.default.removeItem(at: mount)
        }
        var args = ["attach", "-nobrowse", "-noverify", "-noautoopen", "-mountpoint", mount.path]
        if readOnly {
            args.append("-readonly")
        }
        args.append(image.path)
        var result = (status: Int32(1), out: "", err: "")
        for _ in 1...5 {
            result = runExecutable(URL(fileURLWithPath: "/usr/bin/hdiutil"), args: args)
            if result.status == 0 { break }
            Thread.sleep(forTimeInterval: 0.2)
        }
        guard result.status == 0 else {
            throw LayoutCheckError(description: "attach failed: \(result.err)")
        }
        try body(mount)
    }

    func notesRepo() throws -> URL {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapNotes-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        try notesGit(root, ["init"])
        try notesGit(root, ["config", "user.email", "quantap-test@example.com"])
        try notesGit(root, ["config", "user.name", "Quantap Test"])
        return root
    }

    func writeNotesVersion(_ root: URL, major: Int, minor: Int, revision: Int, maturity: String = "alpha") throws {
        let dir = root.appendingPathComponent("Quantap", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        try "QUANTAP_MAJOR = \(major)\nQUANTAP_MINOR = \(minor)\nQUANTAP_REVISION = \(revision)\nQUANTAP_MATURITY = \(maturity)\n".write(
            to: dir.appendingPathComponent("Version.xcconfig"),
            atomically: true,
            encoding: .utf8
        )
    }

    func notesCommit(_ root: URL, _ subject: String) throws {
        try notesGit(root, ["commit", "--allow-empty", "-m", subject])
    }

    func notesTag(_ root: URL, _ name: String) throws {
        try notesGit(root, ["tag", name])
    }

    func notesText(_ root: URL, _ version: String) throws -> String {
        let url = root.appendingPathComponent("build/Quantap/\(version)/notes.md")
        return try String(contentsOf: url, encoding: .utf8).trimmingCharacters(in: .whitespacesAndNewlines)
    }

    func notesGit(_ root: URL, _ args: [String]) throws {
        let result = runExecutable(URL(fileURLWithPath: "/usr/bin/git"), args: args, cwd: root)
        XCTAssertEqual(result.status, 0, result.err)
    }

    func tags() throws -> [String] {
        let result = runGit(["tag"])
        XCTAssertEqual(result.status, 0, result.err)
        return result.out.split(separator: "\n").map(String.init).sorted()
    }

    func stampPlist() -> String {
        Self.stubPlistHead
            + "<key>QuantapBuildDate</key><string>unstamped</string>"
            + "<key>QuantapGitCommit</key><string>unknown</string>"
            + "<key>CFBundleShortVersionString</key><string>0.1.1</string>"
            + "<key>CFBundleVersion</key><string>1</string>"
            + Self.stubPlistTail
    }

    private final class PipeDataBox: @unchecked Sendable {
        var data = Data()
    }

    func runExecutable(
        _ executable: URL,
        args: [String],
        cwd: URL? = nil,
        env: [String: String]? = nil
    ) -> (status: Int32, out: String, err: String) {
        let process = Process()
        process.executableURL = executable
        process.arguments = args
        process.currentDirectoryURL = cwd
        if let env, !env.isEmpty {
            var merged = ProcessInfo.processInfo.environment
            env.forEach { merged[$0.key] = $0.value }
            process.environment = merged
        }
        let out = Pipe(), err = Pipe()
        process.standardOutput = out
        process.standardError = err
        do { try process.run() } catch { return (1, "", String(describing: error)) }
        let errRead = err.fileHandleForReading
        let errBox = PipeDataBox()
        let errGroup = DispatchGroup()
        errGroup.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            errBox.data = errRead.readDataToEndOfFile()
            errGroup.leave()
        }
        let outData = out.fileHandleForReading.readDataToEndOfFile()
        errGroup.wait()
        process.waitUntilExit()
        let stdout = String(data: outData, encoding: .utf8) ?? ""
        let stderr = String(data: errBox.data, encoding: .utf8) ?? ""
        return (process.terminationStatus, stdout, stderr)
    }

    func runGit(_ arguments: [String]) -> (status: Int32, out: String, err: String) {
        runExecutable(URL(fileURLWithPath: "/usr/bin/git"), args: arguments, cwd: repoFile("."))
    }

    func currentGitBranch() -> String {
        runGit(["rev-parse", "--abbrev-ref", "HEAD"]).out.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    func withTemporaryBranch(
        named name: String? = nil,
        _ body: (String) throws -> Void
    ) rethrows {
        let branchName = name ?? "quantap-test-release-refuse-\(UUID().uuidString)"
        let original = currentGitBranch()
        let detachedHead = original == "HEAD"
            ? runGit(["rev-parse", "HEAD"]).out.trimmingCharacters(in: .whitespacesAndNewlines)
            : nil
        var created = false
        defer {
            if currentGitBranch() != original {
                if let detachedHead {
                    _ = runGit(["checkout", "-q", "--detach", detachedHead])
                } else {
                    _ = runGit(["symbolic-ref", "HEAD", "refs/heads/\(original)"])
                }
            }
            if created {
                _ = runGit(["branch", "-D", branchName])
            }
        }
        let create = runGit(["branch", branchName, "HEAD"])
        XCTAssertEqual(create.status, 0, create.err)
        created = true
        let switchHead = runGit(["symbolic-ref", "HEAD", "refs/heads/\(branchName)"])
        XCTAssertEqual(switchHead.status, 0, switchHead.err)
        XCTAssertEqual(currentGitBranch(), branchName)
        try body(branchName)
    }

    func assertReleaseBuildRefusesWithoutPublish() throws {
        let before = try tags()
        let result = run(script: "scripts/build-release.sh", args: [])
        XCTAssertNotEqual(result.status, 0)
        XCTAssertTrue(result.err.contains("main"), result.err)
        XCTAssertFalse(result.out.contains("Tagged"))
        XCTAssertFalse(result.out.contains("GitHub Release was created"))
        XCTAssertEqual(try tags(), before)
    }

    func runBash(currentDirectory: URL, arguments: [String]) -> (status: Int32, out: String, err: String) {
        runExecutable(URL(fileURLWithPath: "/bin/bash"), args: arguments, cwd: currentDirectory)
    }

    func run(script: String, args: [String], environment: [String: String] = [:]) -> (status: Int32, out: String, err: String) {
        runExecutable(repoFile(script), args: args, env: environment.isEmpty ? nil : environment)
    }

    private static let stubPlistHead =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?><!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\"><plist version=\"1.0\"><dict>"
    private static let stubPlistTail = "</dict></plist>"
    var debuggerEntitlements: String {
        Self.stubPlistHead + "<key>com.apple.security.get-task-allow</key><true/>" + Self.stubPlistTail
    }

    var teamEntitlements: String {
        Self.stubPlistHead + "<key>com.apple.developer.team-identifier</key><string>ABCDE12345</string>" + Self.stubPlistTail
    }

    private static let stubBinaryLock = NSLock()
    private static let cachedStubMachO = OSAllocatedUnfairLock<Data?>(initialState: nil)

    private func stubMachOBytes() throws -> Data {
        if let cached = Self.cachedStubMachO.withLock({ $0 }) { return cached }
        Self.stubBinaryLock.lock()
        defer { Self.stubBinaryLock.unlock() }
        if let cached = Self.cachedStubMachO.withLock({ $0 }) { return cached }
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapStubBin-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        let src = dir.appendingPathComponent("stub.c")
        let bin = dir.appendingPathComponent("stub")
        try "int main() { return 0; }\n".write(to: src, atomically: true, encoding: .utf8)
        XCTAssertEqual(runExecutable(URL(fileURLWithPath: "/usr/bin/clang"), args: ["-g0", "-o", bin.path, src.path]).status, 0)
        XCTAssertEqual(runExecutable(URL(fileURLWithPath: "/usr/bin/strip"), args: ["-S", "-x", bin.path]).status, 0)
        let bytes = try Data(contentsOf: bin)
        Self.cachedStubMachO.withLock { $0 = bytes }
        return bytes
    }

    func signedStub(
        in root: URL,
        name: String,
        entitlements: String? = nil,
        files: [String: String] = [:]
    ) throws -> URL {
        let app = root.appendingPathComponent("\(name).app")
        let macOS = app.appendingPathComponent("Contents/MacOS")
        try FileManager.default.createDirectory(at: macOS, withIntermediateDirectories: true)
        let info = Self.stubPlistHead
            + "<key>CFBundleExecutable</key><string>\(name)</string>"
            + "<key>CFBundleIdentifier</key><string>com.quantap.stub</string>"
            + "<key>CFBundleName</key><string>Quantap</string>"
            + "<key>CFBundlePackageType</key><string>APPL</string>"
            + Self.stubPlistTail
        try info.write(to: app.appendingPathComponent("Contents/Info.plist"), atomically: true, encoding: .utf8)
        for (relative, text) in files {
            let url = app.appendingPathComponent(relative)
            try FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            try text.write(to: url, atomically: true, encoding: .utf8)
        }
        let binURL = macOS.appendingPathComponent(name)
        try stubMachOBytes().write(to: binURL, options: .atomic)
        try FileManager.default.setAttributes([.posixPermissions: 0o755], ofItemAtPath: binURL.path)
        var args = ["--force", "--sign", "-"]
        var entitlementFile: URL?
        if let entitlements {
            entitlementFile = root.appendingPathComponent("\(name).entitlements")
            try entitlements.write(to: entitlementFile!, atomically: true, encoding: .utf8)
            args += ["--entitlements", entitlementFile!.path]
        }
        args.append(app.path)
        XCTAssertEqual(runExecutable(URL(fileURLWithPath: "/usr/bin/codesign"), args: args).status, 0)
        return app
    }
}
