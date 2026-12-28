import AppKit
import SwiftUI

/// One Quantap process. A second copy would mint another TAP / hog the DAC.
enum QuantapSoleInstance {
    static func otherCopies(
        bundleID: String? = Bundle.main.bundleIdentifier,
        selfPID: pid_t = ProcessInfo.processInfo.processIdentifier
    ) -> [NSRunningApplication] {
        guard let bundleID, !bundleID.isEmpty else { return [] }
        return NSRunningApplication.runningApplications(withBundleIdentifier: bundleID)
            .filter { $0.processIdentifier != selfPID && !$0.isTerminated }
    }

    /// Activate the live copy and abort before `StreamSession` hijacks HAL.
    static func abortIfDuplicate() {
        guard ProcessInfo.processInfo.environment["XCODE_RUNNING_FOR_PREVIEWS"] != "1" else { return }
        // TEST_HOST is Quantap.app; skip duplicate-instance activation/exit during XCTest.
        guard !QuantapLog.isRunningUnderXCTest, let existing = otherCopies().first else { return }
        QuantapLog.write(.quiet, .app, .info, "app already-running pid=\(existing.processIdentifier); activating it")
        existing.unhide()
        _ = existing.activate(options: .activateAllWindows)
        Darwin.exit(EXIT_SUCCESS)
    }
}

/// AppKit UI. Default isolation is `nonisolated` so `NSWindow` / `StreamSession`
/// are not visible here unless this type is marked.
@MainActor
final class AppDelegate: NSObject, NSApplicationDelegate {
    weak var session: StreamSession?
    private var fencedHostingWindows = Set<ObjectIdentifier>()

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool {
        // Unit-test host must stay alive after SwiftUI tears down windows.
        !QuantapLog.isRunningUnderXCTest
    }

    func applicationWillFinishLaunching(_ notification: Notification) {
        // Keep TEST_HOST off the Dock / Activation when Xcode or CLI runs tests.
        guard QuantapLog.isRunningUnderXCTest else { return }
        NSApp.setActivationPolicy(.prohibited)
    }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        session?.output.restoreRoutingOnQuit()
        return .terminateNow
    }

    func applicationWillTerminate(_ notification: Notification) {
        NotificationCenter.default.removeObserver(self)
        NSWorkspace.shared.notificationCenter.removeObserver(self)
        MenuBarStatusController.shared.teardown()
        session?.output.restoreRoutingOnQuit()
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        if QuantapLog.isRunningUnderXCTest {
            NSApp.windows.forEach { $0.orderOut(nil) }
            NSApp.hide(nil)
            return
        }
        ProcessInfo.processInfo.disableSuddenTermination()
        let versionLine = QuantapVersionLog.line(QuantapVersion.current())
        QuantapLog.write(QuantapVersionLog.amount, .app, .info, versionLine)
        QuantapLog.fieldTrace(versionLine, amount: QuantapVersionLog.amount)
        LiveScroll.start()
        TextEntryFocus.shared.install()
        VolumeArrowKeyFocus.shared.install()
        let activeSession = session ?? StreamSession.hosted
        session = activeSession
        AppSettingsStore.shared.onShowTestOutputDisabled = { [weak activeSession] in
            guard let activeSession else { return }
            AppSettingsStore.enforceTestOutputVisibility(showTestOutput: false, session: activeSession)
        }
        MenuBarStatusController.shared.install(session: activeSession)
        let nc = NotificationCenter.default
        nc.addObserver(self, selector: #selector(windowWillClose(_:)), name: NSWindow.willCloseNotification, object: nil)
        nc.addObserver(self, selector: #selector(fenceHostingSizing(_:)), name: NSWindow.didBecomeMainNotification, object: nil)
        nc.addObserver(self, selector: #selector(fenceHostingSizing(_:)), name: NSWindow.didResizeNotification, object: nil)
        NSWorkspace.shared.notificationCenter.addObserver(
            self,
            selector: #selector(systemDidWake(_:)),
            name: NSWorkspace.didWakeNotification,
            object: nil
        )
    }

    @objc private func systemDidWake(_: Notification) {
        session?.handleSystemDidWake()
    }

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        if let session {
            VolumeArrowKeyFocus.shared.bind(session)
        }
        if let dashboard = NSApp.windows.first(where: {
            MusicInsightWindow.isDashboard(title: $0.title, identifier: $0.identifier?.rawValue)
        }) {
            if dashboard.isMiniaturized {
                dashboard.deminiaturize(nil)
            }
            dashboard.makeKeyAndOrderFront(nil)
            return false
        }
        return true
    }

    /// One-shot per window after `contentMinSize` is published; leaving sizing active remeasures on every constraint pass and skips HAL IO.
    @objc private func fenceHostingSizing(_ note: Notification) {
        guard let window = note.object as? NSWindow else { return }
        let id = ObjectIdentifier(window)
        guard !fencedHostingWindows.contains(id) else { return }
        let kept = window.contentMinSize
        guard kept.width >= 1, kept.height >= 1, let content = window.contentView, HostingMinSizeFence.apply(in: content) else { return }
        window.contentMinSize = kept
        fencedHostingWindows.insert(id)
    }

    func application(_ application: NSApplication, open urls: [URL]) {
        guard urls.contains(where: { QuantapAbout.isLicenseActionURL($0) }) else { return }
        Task { @MainActor in
            QuantapAbout.openLicense()
        }
    }

    @objc private func windowWillClose(_ note: Notification) {
        guard let closing = note.object as? NSWindow else { return }
        fencedHostingWindows.remove(ObjectIdentifier(closing))
        QuantapWindowClose.scheduleTerminateIfLastDashboard(closing: closing)
    }
}
