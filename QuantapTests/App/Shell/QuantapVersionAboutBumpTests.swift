import AppKit
import os
@testable import Quantap
import SwiftUI
import Testing

extension QuantapVersionTests {
    @MainActor
    @Test func aboutCopyrightUnderVersionAtIconBottom() throws {
        let host = NSHostingView(rootView: QuantapAboutView(content: QuantapAbout.content(sample)))
        let window = NSWindow(
            contentRect: NSRect(origin: .zero, size: host.fittingSize),
            styleMask: [.borderless], backing: .buffered, defer: false
        )
        window.isReleasedWhenClosed = false
        window.contentView = host
        host.layoutSubtreeIfNeeded()
        let rep = try #require(host.bitmapImageRepForCachingDisplay(in: host.bounds))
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
        let versionLeft = try #require(
            versionYs.compactMap { y in versionXs.first { inked($0, y) } }.min(),
            "version line ink"
        )

        let copyXs = stride(from: iconLeft - 6, to: host.bounds.width - 20, by: 0.5)
        let copyYs = stride(from: iconBottom - 4, to: host.bounds.height, by: 0.5)
        let copyInkRows = copyYs.filter { y in copyXs.contains { inked($0, y) } }
        let firstCopyRow = try #require(copyInkRows.first, "copyright must appear near the icon bottom")
        #expect(abs(firstCopyRow - iconBottom) <= 4.0, "copyright top sits on the icon bottom line (not gapped under the icon)")
        let copyrightLeft = try #require(
            copyInkRows.compactMap { y in copyXs.first { inked($0, y) } }.min(),
            "copyright ink"
        )
        #expect(abs(copyrightLeft - versionLeft) <= 2.0, "copyright.minX == version.minX")
        // Not left-flush under the icon (5c3f44d0).
        #expect(copyrightLeft > iconLeft + QuantapAboutView.iconSide * 0.5, "copyright is not left-aligned under the icon")
    }

    @Test func aboutLicenseBundlePathAndOpenTarget() throws {
        let emptyDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("QuantapLicense-empty-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: emptyDir, withIntermediateDirectories: true)
        let emptyBundle = try #require(Bundle(url: emptyDir))
        #expect(QuantapAbout.bundledLicenseURL(bundle: emptyBundle) == nil)
        #expect(QuantapAbout.licenseOpenTarget(bundle: emptyBundle) == .web(QuantapAbout.licenseFallbackURL))

        let licensedDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("QuantapLicense-present-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: licensedDir, withIntermediateDirectories: true)
        let licenseFile = licensedDir.appendingPathComponent("LICENSE")
        try "GPL\n".write(to: licenseFile, atomically: true, encoding: .utf8)
        let licensedBundle = try #require(Bundle(url: licensedDir))
        #expect(QuantapAbout.bundledLicenseURL(bundle: licensedBundle) == licenseFile)
        #expect(QuantapAbout.licenseOpenTarget(bundle: licensedBundle) == .bundledTextEdit(licenseFile))

        #expect(QuantapAbout.licenseCreditsLinkURL(bundle: emptyBundle) == QuantapAbout.licenseFallbackURL)
        #expect(QuantapAbout.licenseCreditsLinkURL(bundle: licensedBundle) == licenseFile)

        #expect(QuantapAbout.acknowledgements(bundle: licensedBundle).map(\.url) == [licenseFile, QuantapAbout.opraRepoURL, QuantapAbout.autoEQRepoURL, QuantapAbout.drFlacRepoURL])
        #expect(QuantapAbout.acknowledgements(bundle: emptyBundle).map(\.url) == [QuantapAbout.licenseFallbackURL, QuantapAbout.opraRepoURL, QuantapAbout.autoEQRepoURL, QuantapAbout.drFlacRepoURL])
    }

    @Test func bumpScriptMatchesTheSwiftRules() throws {
        let kinds: [(String, QuantapVersionBump)] = [("release", .release), ("update", .update), ("build", .build)]
        let seeds = [
            "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\nQUANTAP_MATURITY = alpha\n",
            "QUANTAP_MAJOR = 1\nQUANTAP_MINOR = 0\nQUANTAP_REVISION = 4\nQUANTAP_MATURITY = beta\n",
            "QUANTAP_MAJOR = 3\nQUANTAP_MINOR = 8\nQUANTAP_REVISION = 20\nQUANTAP_MATURITY = gold\n// keep\n",
        ]
        for seed in seeds {
            for (kind, bump) in kinds {
                let expected = try #require(applyingVersionFile(bump, to: seed))
                let url = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapVersion-\(kind)-\(UUID().uuidString).xcconfig")
                try seed.write(to: url, atomically: true, encoding: .utf8)
                let result = run(script: "scripts/bump-version.sh", args: [kind, url.path])
                #expect(result.status == 0, "\(kind) \(result.err)")
                let written = try String(contentsOf: url, encoding: .utf8)
                #expect(written == expected, "\(kind)")
                let parsed = try #require(parseVersionFile(written))
                #expect(result.out.trimmingCharacters(in: .whitespacesAndNewlines) == parsed.markedVersion)
            }
        }
        let seed = seeds[0]
        for maturity in QuantapMaturity.allCases {
            let expected = try #require(settingVersionFile(maturity, in: seed))
            let url = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapMaturity-\(maturity.rawValue)-\(UUID().uuidString).xcconfig")
            try seed.write(to: url, atomically: true, encoding: .utf8)
            let result = run(script: "scripts/bump-version.sh", args: [maturity.rawValue, url.path])
            #expect(result.status == 0, "\(result.err)")
            #expect(try String(contentsOf: url, encoding: .utf8) == expected)
            #expect(result.out.trimmingCharacters(in: .whitespacesAndNewlines) == "0.1.1 \(maturity.mark)")
            #expect(expected.contains("QUANTAP_REVISION = 1"))
        }
    }

    @Test func bumpScriptLeavesTheFileAloneOnFailure() throws {
        let original = "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 999999999\nQUANTAP_MATURITY = alpha\n"
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("QuantapVersion-fail-\(UUID().uuidString).xcconfig")
        try original.write(to: url, atomically: true, encoding: .utf8)
        let overflow = run(script: "scripts/bump-version.sh", args: ["build", url.path])
        #expect(overflow.status == 3)
        #expect(try String(contentsOf: url, encoding: .utf8) == original)
        let bad = run(script: "scripts/bump-version.sh", args: ["ship", url.path])
        #expect(bad.status == 1)
        #expect(try String(contentsOf: url, encoding: .utf8) == original)
        let missing = run(script: "scripts/bump-version.sh", args: ["build", url.deletingLastPathComponent().appendingPathComponent("nope-\(UUID().uuidString).xcconfig").path])
        #expect(missing.status == 2)
        let usage = run(script: "scripts/bump-version.sh", args: [])
        #expect(usage.status == 1)
        let zero = "QUANTAP_MAJOR = 01\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\nQUANTAP_MATURITY = alpha\n"
        try zero.write(to: url, atomically: true, encoding: .utf8)
        let leading = run(script: "scripts/bump-version.sh", args: ["build", url.path])
        #expect(leading.status == 2)
        #expect(try String(contentsOf: url, encoding: .utf8) == zero)
    }

    @Test func stampScriptWritesAParseableDate() throws {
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
        #expect(stampedRun.status == 0, "\(stampedRun.err)")
        let stamp = stampedRun.out.trimmingCharacters(in: .whitespacesAndNewlines)
        #expect(QuantapVersion.parseBuilt(stamp) == stamp)
        let info = try plist(url)
        #expect(info["QuantapBuildDate"] as? String == stamp)
        #expect(info["CFBundleVersion"] as? String == "1")
        let commit = try #require(info["QuantapGitCommit"] as? String)
        #expect(!(commit.isEmpty))
        #expect(commit != QuantapVersion.unknownCommitToken)
        #expect(commit == runGit(["rev-parse", "--short", "HEAD"]).out.trimmingCharacters(in: .whitespacesAndNewlines))
        let again = run(script: "scripts/stamp-build-date.sh", args: [url.path])
        #expect(again.status == 0)
        let replaced = try #require(try plist(url)["QuantapBuildDate"] as? String)
        #expect(QuantapVersion.parseBuilt(replaced) != nil)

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
        #expect(added.status == 0, "\(added.err)")
        let addedStamp = try #require(try plist(bareURL)["QuantapBuildDate"] as? String)
        #expect(QuantapVersion.parseBuilt(addedStamp) == addedStamp)
        let missing = run(script: "scripts/stamp-build-date.sh", args: [])
        #expect(missing.status != 0)
        try assertStampBumpsACopy()
        try assertHoldSkipsTheBump()
        try assertStampRefusesAFullCounter()
        let absent = run(script: "scripts/stamp-build-date.sh", args: [bareURL.deletingLastPathComponent().appendingPathComponent("missing-\(UUID().uuidString).plist").path])
        #expect(absent.status != 0)
    }

    @Test func releaseBuildDestIsTheVersionedAppAndDiskImage() {
        let printed = run(script: "scripts/build-release.sh", args: ["--print-dest", "0.1.1"])
        #expect(printed.status == 0, "\(printed.err)")
        #expect(printed.out == "build/Quantap/0.1.1/Quantap.app\nbuild/Quantap/0.1.1/Quantap-0.1.1.dmg\n")
        for bad in ["", "0.1", "v0.1.1", "01.1.1", "0.01.1", "0.1.01", "1000000000.0.0", "0.1.1.2026-09-24T09:14:05Z"] {
            let rejected = run(script: "scripts/build-release.sh", args: ["--print-dest", bad])
            #expect(rejected.status != 0, "\(bad)")
        }
        let zero = run(script: "scripts/build-release.sh", args: ["--print-dest", "0.0.0"])
        #expect(zero.status == 0, "\(zero.err)")
        let extra = run(script: "scripts/build-release.sh", args: ["--nope"])
        #expect(extra.status != 0)
        let missing = run(script: "scripts/build-release.sh", args: ["--print-dest"])
        #expect(missing.status != 0)
    }

    @Test func releaseHelperResolvesBesideTheScript() {
        let scripts = repoFile("scripts")
        let fromScripts = runBash(currentDirectory: scripts, arguments: ["./build-release.sh", "--print-helper"])
        #expect(fromScripts.status == 0, "\(fromScripts.err)")
        let helper = scripts.appendingPathComponent("make-release-dmg.sh")
            .resolvingSymlinksInPath()
            .path
        // Process cwd / bash `pwd` may print `/private/tmp` while `#filePath`
        // still shows `/tmp` — compare resolved paths.
        let printed = (fromScripts.out as NSString)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        #expect(URL(fileURLWithPath: printed).resolvingSymlinksInPath().path == helper)
        #expect(FileManager.default.isExecutableFile(atPath: helper))
        let extra = runBash(currentDirectory: scripts, arguments: ["./build-release.sh", "--print-helper", "extra"])
        #expect(extra.status != 0, "\(extra.err)")
        let absolute = run(script: "scripts/build-release.sh", args: ["--print-helper"])
        #expect(absolute.status == 0, "\(absolute.err)")
        let absolutePrinted = (absolute.out as NSString)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        #expect(URL(fileURLWithPath: absolutePrinted).resolvingSymlinksInPath().path == helper)
    }

    @Test func releaseBuildRefusesNonMainBranchWithoutArchive() throws {
        try withTemporaryBranch { branch in
            #expect(branch != "main")
            let before = try tags()
            let result = run(script: "scripts/build-release.sh", args: [])
            #expect(result.status != 0)
            #expect(result.err.contains("main"), "\(result.err)")
            #expect(!(result.err.contains("xcodebuild")))
            #expect(!(result.out.contains("Tagged")))
            #expect(!(result.out.contains("GitHub Release was created")))
            #expect(try tags() == before)
        }
    }

    @Test func temporaryBranchRestoresOriginalBranchAfterReleaseRefusal() throws {
        let original = currentGitBranch()
        let temp = "quantap-test-restore-\(UUID().uuidString)"
        try withTemporaryBranch(named: temp) { branch in
            #expect(branch == temp)
            #expect(currentGitBranch() != original)
            try assertReleaseBuildRefusesWithoutPublish()
        }
        #expect(currentGitBranch() == original)
        #expect(runGit(["branch", "--list", temp]).out.trimmingCharacters(in: .whitespacesAndNewlines) != temp)
    }

    @Test func runExecutableDrainsStdoutAndStderrLargerThanKernelPipeBuffer() {
        let result = runExecutable(
            URL(fileURLWithPath: "/usr/bin/python3"),
            args: [
                "-c",
                "import sys; sys.stdout.write('o' * 131072); sys.stderr.write('e' * 131072)",
            ]
        )
        #expect(result.status == 0)
        #expect(result.out.utf8.count == 131_072)
        #expect(result.err.utf8.count == 131_072)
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
        #expect(failures.isEmpty, "\(failures.joined(separator: "\n"))")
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
        #expect(result.status == 0, "\(result.err)")
        return icns
    }

    func assertVolumeIconIsBadgedDisk(_ image: URL, appIcon: URL) throws {
        try withMountedDiskImage(image, readOnly: true) { mount in
            let volumeIcon = try Data(contentsOf: mount.appendingPathComponent(".VolumeIcon.icns"))
            let plainApp = try Data(contentsOf: appIcon)
            #expect(volumeIcon != plainApp, "volume icon must not be a wholesale AppIcon copy")
            #expect(volumeIcon.count > 10_000)
        }
    }

    private static let supportsDiskutilImage: Bool = {
        let proc = Process()
        proc.executableURL = URL(fileURLWithPath: "/usr/sbin/diskutil")
        proc.arguments = ["help", "image"]
        proc.standardOutput = FileHandle.nullDevice
        proc.standardError = FileHandle.nullDevice
        do {
            try proc.run()
            proc.waitUntilExit()
            return proc.terminationStatus == 0
        } catch {
            return false
        }
    }()

    func makeDiskImage(src: URL, dest: URL, volume: String) throws {
        let exe = URL(fileURLWithPath: Self.supportsDiskutilImage ? "/usr/sbin/diskutil" : "/usr/bin/hdiutil")
        let args = Self.supportsDiskutilImage
            ? ["image", "create", "from", "--format", "RAW", "--volumeName", volume, src.path, dest.path]
            : ["create", "-volname", volume, "-srcfolder", src.path, "-ov", "-format", "UDRW", dest.path]
        var result = (status: Int32(1), out: "", err: "")
        for _ in 1...5 {
            try? FileManager.default.removeItem(at: dest)
            result = runExecutable(exe, args: args)
            if result.status == 0 { break }
            Thread.sleep(forTimeInterval: 0.5)
        }
        #expect(result.status == 0, "\(result.err)")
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
        let exe = URL(fileURLWithPath: Self.supportsDiskutilImage ? "/usr/sbin/diskutil" : "/usr/bin/hdiutil")
        defer {
            var detached = false
            let detachArgs = Self.supportsDiskutilImage ? ["eject", mount.path] : ["detach", mount.path]
            let forceArgs = Self.supportsDiskutilImage ? ["eject", "force", mount.path] : ["detach", "-force", mount.path]
            for _ in 1...5 where !detached {
                detached = runExecutable(exe, args: detachArgs).status == 0
                if !detached { Thread.sleep(forTimeInterval: 0.2) }
            }
            if !detached {
                _ = runExecutable(exe, args: forceArgs)
            }
            try? FileManager.default.removeItem(at: mount)
        }
        var args = Self.supportsDiskutilImage
            ? ["image", "attach", "--nobrowse", "--mountPoint", mount.path]
            : ["attach", "-nobrowse", "-noverify", "-noautoopen", "-mountpoint", mount.path]
        if readOnly {
            args.append(Self.supportsDiskutilImage ? "--readOnly" : "-readonly")
        }
        args.append(image.path)
        var result = (status: Int32(1), out: "", err: "")
        for _ in 1...5 {
            result = runExecutable(exe, args: args)
            if result.status == 0 { break }
            Thread.sleep(forTimeInterval: 0.2)
        }
        guard result.status == 0 else {
            throw LayoutCheckError(description: "attach failed: \(result.err)")
        }
        try body(mount)
    }

    func tags() throws -> [String] {
        let result = runGit(["tag"])
        #expect(result.status == 0, "\(result.err)")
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
        #expect(create.status == 0, "\(create.err)")
        created = true
        let switchHead = runGit(["symbolic-ref", "HEAD", "refs/heads/\(branchName)"])
        #expect(switchHead.status == 0, "\(switchHead.err)")
        #expect(currentGitBranch() == branchName)
        try body(branchName)
    }

    func assertReleaseBuildRefusesWithoutPublish() throws {
        let before = try tags()
        let result = run(script: "scripts/build-release.sh", args: [])
        #expect(result.status != 0)
        #expect(result.err.contains("main"), "\(result.err)")
        #expect(!(result.out.contains("Tagged")))
        #expect(!(result.out.contains("GitHub Release was created")))
        #expect(try tags() == before)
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
        #expect(runExecutable(URL(fileURLWithPath: "/usr/bin/clang"), args: ["-g0", "-o", bin.path, src.path]).status == 0)
        #expect(runExecutable(URL(fileURLWithPath: "/usr/bin/strip"), args: ["-S", "-x", bin.path]).status == 0)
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
        #expect(runExecutable(URL(fileURLWithPath: "/usr/bin/codesign"), args: args).status == 0)
        return app
    }
}
