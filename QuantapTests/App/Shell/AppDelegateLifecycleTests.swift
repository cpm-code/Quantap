import AppKit
@testable import Quantap
import Testing

@Suite("AppDelegate & Shell Lifecycle", .serialized)
@MainActor
final class AppDelegateLifecycleTests {
    @Test func appDelegateTerminateAndDoubleRestoreAreIdempotent() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let appDelegate = AppDelegate()
        appDelegate.session = session
        defer {
            MenuBarStatusController.shared.teardown()
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        try session.http.start(format: StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2))
        session.setIsStreaming(true)
        session.output.setMonitorLive(true)
        session.phase = .playing

        let reply = appDelegate.applicationShouldTerminate(NSApp)
        #expect(reply == .terminateNow)
        #expect(!(session.isStreaming))

        appDelegate.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
        #expect(!(session.isStreaming))
        #expect(!(session.output.monitorLive))

        session.output.restoreRoutingOnQuit()
        #expect(!(session.isStreaming))
    }

    @Test func appDelegateDidWakeNotificationClearsStreamingAndStopsLibrary() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let appDelegate = AppDelegate()
        appDelegate.session = session
        defer {
            NSWorkspace.shared.notificationCenter.removeObserver(appDelegate)
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        session.lan.setOutputModeState(.localDAC)
        session.lan.setLANMonitorEnabledState(true)
        session.setIsStreaming(true)
        session.output.setMonitorLive(true)
        session.phase = .playing

        session.handleSystemDidWake()
        #expect(!(session.isStreaming))
        #expect(!(session.output.monitorLive))
        #expect(session.phase == .monitoring)
        #expect(session.captureModel.status == OutputSinkChrome.sleepStoppedLine)
        #expect(!(session.localLibrary.isPlaying))

        // Calling through terminate also unregisters observers cleanly without throwing.
        appDelegate.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
        #expect(!(session.isStreaming))
    }

    @Test func menuBarStatusControllerInstallReinstallAndTeardownAreIdempotent() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            MenuBarStatusController.shared.teardown()
            session.http.stop()
        }

        MenuBarStatusController.shared.install(session: session)
        MenuBarStatusController.shared.install(session: session)
        MenuBarStatusController.shared.teardown()
        MenuBarStatusController.shared.teardown()
        #expect(!(session.isStreaming))
    }

    @Test func offscreenWindowCloseAndReopenDoNotCrash() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let appDelegate = AppDelegate()
        appDelegate.session = session
        defer {
            session.http.stop()
        }

        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 320, height: 240),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: false
        )
        window.isReleasedWhenClosed = false
        window.title = "Quantap Test Offscreen"
        window.orderOut(nil)
        NotificationCenter.default.post(name: NSWindow.willCloseNotification, object: window)
        let hasDashboard = NSApp.windows.contains {
            MusicInsightWindow.isDashboard(title: $0.title, identifier: $0.identifier?.rawValue)
        }
        let reopen = appDelegate.applicationShouldHandleReopen(NSApp, hasVisibleWindows: false)
        #expect(reopen == !hasDashboard)
        window.close()
    }
}
