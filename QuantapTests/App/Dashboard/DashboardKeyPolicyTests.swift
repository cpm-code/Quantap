import AppKit
@testable import Quantap
import SwiftUI
import XCTest

@MainActor
final class DashboardKeyPolicyTests: XCTestCase {
    func testBareShortcutDropsOutWhileTypingOrDisabled() {
        XCTAssertEqual(BareKeyEquivalent.shortcut("i", typing: false), KeyboardShortcut("i", modifiers: []))
        XCTAssertNil(BareKeyEquivalent.shortcut("i", typing: true))
        XCTAssertEqual(
            BareKeyEquivalent.shortcut(.downArrow, enabled: true, typing: false),
            KeyboardShortcut(.downArrow, modifiers: [])
        )
        XCTAssertNil(BareKeyEquivalent.shortcut(.downArrow, enabled: false, typing: false))
        XCTAssertNil(BareKeyEquivalent.shortcut(.downArrow, enabled: false, typing: true))
        XCTAssertNil(BareKeyEquivalent.shortcut(.upArrow, enabled: true, typing: true))
    }

    func testBareShortcutNeverCarriesModifiers() {
        for key: KeyEquivalent in ["i", "p", .downArrow, .upArrow] {
            let shortcut = BareKeyEquivalent.shortcut(key, typing: false)
            XCTAssertEqual(shortcut?.modifiers, [], "\(key)")
        }
    }

    func testVolumeArrowKeyWindowClassifyCoversEveryCase() {
        XCTAssertEqual(Set(VolumeArrowKeyWindow.allCases).count, 5)
        let cases: [(String, String?, Bool, VolumeArrowKeyWindow, String)] = [
            ("Quantap", "dashboard", true, .dashboard, ""),
            ("Quantap", nil, true, .dashboard, ""),
            (QuantapSetupWindow.title, QuantapSetupWindow.id, true, .setup, ""),
            (QuantapSetupWindow.title, nil, true, .setup, "Setup title alone is enough while Live chain / First Listen is open"),
            (MusicInsightWindow.title, MusicInsightWindow.id, true, .notes, ""),
            (MusicInsightWindow.title, nil, true, .notes, ""),
            ("", nil, false, .menuBar, "menu-bar extra panel is borderless"),
            ("About Quantap", nil, true, .other, ""),
            ("Quantap", MusicInsightWindow.id, true, .notes, "Notes id wins over a stale dashboard title"),
            ("Quantap", QuantapSetupWindow.id, true, .setup, "Setup id wins over a stale dashboard title"),
        ]
        for (title, id, titled, want, msg) in cases {
            XCTAssertEqual(VolumeArrowKeyWindow.classify(title: title, identifier: id, titled: titled), want, msg)
        }
    }

    func testVolumeArrowKeyGateBindsInForegroundExceptNotes() {
        for window in VolumeArrowKeyWindow.allCases {
            XCTAssertFalse(VolumeArrowKeyGate.binds(showsDAC: false, window: window), "\(window): no Local DAC → no volume arrows")
        }
        for window in VolumeArrowKeyWindow.allCases where window != .notes {
            XCTAssertTrue(VolumeArrowKeyGate.binds(showsDAC: true, window: window), "\(window)")
        }
        XCTAssertFalse(VolumeArrowKeyGate.binds(showsDAC: true, window: .notes), "Notes keeps ↑/↓ for moving the caret")
    }

    func testVolumeNudgeCapLouderBlockedUsesScalarNotRoundedPercent() {
        XCTAssertEqual(VolumeNudgeCap.atCapSlop, 0.0005, accuracy: 1e-12)
        XCTAssertFalse(VolumeNudgeCap.louderBlocked(scalar: 0))
        XCTAssertFalse(VolumeNudgeCap.louderBlocked(scalar: 0.394), "39.4% still has room under the default 40% cap")
        XCTAssertFalse(
            VolumeNudgeCap.louderBlocked(scalar: 0.794, safetyPercent: 80),
            "79.4% still has room under an 80% cap; rounded percent 79 must not be the gate"
        )
        XCTAssertFalse(VolumeNudgeCap.louderBlocked(scalar: HALDeviceVolume.safetyScalar - VolumeNudgeCap.atCapSlop - 0.0001))
        XCTAssertTrue(VolumeNudgeCap.louderBlocked(scalar: HALDeviceVolume.safetyScalar - VolumeNudgeCap.atCapSlop))
        XCTAssertTrue(VolumeNudgeCap.louderBlocked(scalar: 0.4))
        XCTAssertTrue(VolumeNudgeCap.louderBlocked(scalar: 0.8))
        XCTAssertTrue(VolumeNudgeCap.louderBlocked(scalar: 0.81))
        XCTAssertTrue(VolumeNudgeCap.louderBlocked(scalar: 1))
        XCTAssertTrue(VolumeNudgeCap.louderBlocked(scalar: .nan))
        XCTAssertTrue(VolumeNudgeCap.louderBlocked(scalar: .infinity))
        XCTAssertFalse(VolumeNudgeCap.louderBlocked(scalar: 0.5, safetyPercent: 100))
        XCTAssertTrue(VolumeNudgeCap.louderBlocked(scalar: 1, safetyPercent: 100))
    }

    func testVolumeNudgeCapClampedNextNeverExceedsSafetyWhenCapped() {
        let usbRange: ClosedRange<Float> = -64...0
        let rawOvershoot = HALDeviceVolume.nudgedScalar(0.799, steps: 1, range: usbRange)
        XCTAssertGreaterThan(rawOvershoot, 0.8, "0.1 dB from 79.9% on a −64…0 chip crosses 80% before the cap")
        let capped80 = VolumeNudgeCap.clampedNext(current: 0.799, steps: 1, range: usbRange, safetyPercent: 80)
        XCTAssertEqual(capped80, 0.8, accuracy: 0.0001)

        let capped = VolumeNudgeCap.clampedNext(current: 0.394, steps: 1, range: nil)
        XCTAssertEqual(capped, HALDeviceVolume.safetyScalar, accuracy: 0.0001)

        let atHundred = VolumeNudgeCap.clampedNext(current: 0.799, steps: 1, range: usbRange, safetyPercent: 100)
        XCTAssertEqual(atHundred, rawOvershoot, accuracy: 1e-12)
        XCTAssertGreaterThan(atHundred, 0.8)

        XCTAssertEqual(
            VolumeNudgeCap.clampedNext(
                current: 0.40,
                steps: 1,
                range: nil
            ),
            0.40,
            accuracy: 0.0001,
            "already at cap is a no-op"
        )
        XCTAssertEqual(
            VolumeNudgeCap.clampedNext(
                current: 0.80,
                steps: 1,
                range: nil,
                safetyPercent: 80
            ),
            0.80,
            accuracy: 0.0001,
            "already at an 80% cap is a no-op"
        )
        XCTAssertEqual(
            VolumeNudgeCap.clampedNext(
                current: 0.90,
                steps: 1,
                range: nil
            ),
            0.90,
            accuracy: 0.0001,
            "blocked louder must not snap a 90% hold down to 80%"
        )
        XCTAssertEqual(
            VolumeNudgeCap.clampedNext(
                current: 0.90,
                steps: -1,
                range: nil
            ),
            0.89,
            accuracy: 0.0001,
            "quieter from above the cap must not jump to 80%"
        )
        XCTAssertEqual(VolumeNudgeCap.clampedNext(current: 0.80, steps: 1, range: nil, safetyPercent: 100), 0.81, accuracy: 0.0001)
        XCTAssertEqual(VolumeNudgeCap.clampedNext(current: 0, steps: -1, range: nil), 0, accuracy: 0.0001)
        XCTAssertEqual(VolumeNudgeCap.clampedNext(current: 1, steps: 1, range: nil), 1, accuracy: 0.0001)
        XCTAssertEqual(VolumeNudgeCap.clampedNext(current: .nan, steps: 1, range: nil), HALDeviceVolume.safetyScalar, accuracy: 0.0001)
        XCTAssertEqual(VolumeNudgeCap.clampedNext(current: 0.50, steps: 0, range: nil), 0.50, accuracy: 0.0001)
    }

    func testNudgeOutputVolumeStopsAtTheSelectedCapIncludingOneHundred() {
        let session = StreamSession(preview: .streaming)
        session.volume.hardwareVolumeRange = -64...0
        // One 0.1 dB step on −64…0. 0.399 snaps onto the 40% grid point, so the
        // step that can pass the cap starts just above that.
        let belowCap = 0.399375
        session.volume.outputVolume = belowCap
        session.volume.nudgeOutputVolume(1)
        XCTAssertEqual(session.volume.outputVolume, HALDeviceVolume.safetyScalar, accuracy: 0.0001)

        session.volume.outputVolume = HALDeviceVolume.safetyScalar
        session.volume.nudgeOutputVolume(1)
        XCTAssertEqual(session.volume.outputVolume, HALDeviceVolume.safetyScalar, accuracy: 0.0001)

        session.volume.setOutputVolumeSafetyPercent(100)
        session.volume.outputVolume = belowCap
        session.volume.nudgeOutputVolume(1)
        XCTAssertGreaterThan(session.volume.outputVolume, HALDeviceVolume.safetyScalar)

        session.volume.setOutputVolume(0.90)
        session.volume.setOutputVolumeSafetyPercent(40)
        XCTAssertEqual(session.volume.outputVolume, HALDeviceVolume.safetyScalar, accuracy: 0.0001)

        session.volume.setOutputVolumeSafetyPercent(100)
        session.volume.setOutputVolume(1)
        session.volume.nudgeOutputVolume(1)
        XCTAssertEqual(session.volume.outputVolume, 1, accuracy: 0.0001)

        session.volume.setOutputVolume(0.90)
        let beforeQuiet = session.volume.outputVolume
        session.volume.nudgeOutputVolume(-1)
        let afterQuiet = session.volume.outputVolume
        XCTAssertLessThan(afterQuiet, beforeQuiet)
        XCTAssertGreaterThan(afterQuiet, HALDeviceVolume.safetyScalar)

        session.volume.nudgeOutputVolume(0)
        XCTAssertEqual(session.volume.outputVolume, afterQuiet, accuracy: 1e-12)
    }
}

extension DashboardKeyPolicyTests {
    func testVolumeArrowShortcutDropsForNotesAndTypingEvenWhenDACShows() {
        XCTAssertNil(
            BareKeyEquivalent.shortcut(
                .downArrow,
                enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .notes),
                typing: false
            )
        )
        XCTAssertNil(
            BareKeyEquivalent.shortcut(
                .upArrow,
                enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .dashboard),
                typing: true
            ),
            "preset / Hz / Discogs fields still win"
        )
        XCTAssertEqual(
            BareKeyEquivalent.shortcut(
                .downArrow,
                enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .setup),
                typing: false
            ),
            KeyboardShortcut(.downArrow, modifiers: [])
        )
        XCTAssertEqual(
            BareKeyEquivalent.shortcut(
                .upArrow,
                enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .menuBar),
                typing: false
            ),
            KeyboardShortcut(.upArrow, modifiers: [])
        )
        XCTAssertEqual(
            BareKeyEquivalent.shortcut(
                .downArrow,
                enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .other),
                typing: false
            ),
            KeyboardShortcut(.downArrow, modifiers: []),
            "unclassified key windows still bind while Quantap is in front"
        )
    }
}

@MainActor
extension DashboardKeyPolicyTests {
    func testVolumeArrowKeyFocusTracksWindowAndResets() {
        let focus = VolumeArrowKeyFocus()
        XCTAssertEqual(focus.window, .other)
        focus.refresh(keyWindow: nil)
        XCTAssertEqual(focus.window, .other, "no key window classifies as other")
        XCTAssertTrue(VolumeArrowKeyGate.binds(showsDAC: true, window: .other), "other still binds while Quantap is in front")
        focus.reset()
        XCTAssertEqual(focus.window, .other)
        VolumeArrowKeyFocus.shared.reset()
        XCTAssertEqual(VolumeArrowKeyFocus.shared.window, .other)
        XCTAssertTrue(VolumeArrowKeyFocus.shared === VolumeArrowKeyFocus.shared)

        let setup = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: true
        )
        setup.title = QuantapSetupWindow.title
        setup.identifier = NSUserInterfaceItemIdentifier(QuantapSetupWindow.id)
        focus.refresh(keyWindow: setup)
        XCTAssertEqual(focus.window, .setup)
        XCTAssertEqual(VolumeArrowKeyWindow.classify(keyWindow: setup), .setup)
        XCTAssertEqual(VolumeArrowKeyWindow.classify(keyWindow: nil), .other)

        let notes = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: true
        )
        notes.title = MusicInsightWindow.title
        notes.identifier = NSUserInterfaceItemIdentifier(MusicInsightWindow.id)
        focus.refresh(keyWindow: notes)
        XCTAssertEqual(focus.window, .notes)
        XCTAssertFalse(
            VolumeArrowKeyGate.binds(showsDAC: true, window: focus.window),
            "Notes key window must not steal selection arrows for volume"
        )

        let panel = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.borderless],
            backing: .buffered,
            defer: true
        )
        focus.refresh(keyWindow: panel)
        XCTAssertEqual(focus.window, .menuBar)
        XCTAssertTrue(VolumeArrowKeyGate.binds(showsDAC: true, window: focus.window))

        focus.install()
        focus.install()
        XCTAssertTrue(focus.installed)
        XCTAssertEqual(focus.window, VolumeArrowKeyWindow.classify(keyWindow: NSApp.keyWindow))
        NotificationCenter.default.post(name: NSMenu.didBeginTrackingNotification, object: nil)
        XCTAssertTrue(focus.menuTracking)
        focus.uninstall()
        XCTAssertFalse(focus.installed)
        XCTAssertFalse(focus.menuTracking)
        NotificationCenter.default.post(name: NSMenu.didBeginTrackingNotification, object: nil)
        XCTAssertFalse(focus.menuTracking, "uninstalled focus detaches menu-tracking observers")
        focus.uninstall()
    }

    func testFillBarNSViewSkipsIdenticalSteadyStateFrames() {
        var laneCalls = 0
        let steady = [FillBarLane(
            fill: 1, peak: 1, showWait: false,
            fillColor: FillBarMesh.teal, waitColor: .init(0, 0, 0, 0), marker: FillBarMesh.ink
        )]
        let view = FillBarNSView(frame: NSRect(x: 0, y: 0, width: 120, height: 8))
        view.lanes = { _ in
            laneCalls += 1
            return steady
        }
        view.paintFrame()
        view.paintFrame()
        XCTAssertEqual(laneCalls, 2)
        view.layout()
        XCTAssertEqual(view.bounds.size, CGSize(width: 120, height: 8))
        view.frame = NSRect(x: 0, y: 0, width: 160, height: 8)
        view.layout()
        view.paintFrame()
        XCTAssertEqual(laneCalls, 3)

        let vuHost = MetalLayerHostView(frame: NSRect(x: 0, y: 0, width: 100, height: 20))
        XCTAssertTrue(vuHost.syncDrawableSize(scale: 2))
        XCTAssertFalse(vuHost.syncDrawableSize(scale: 2))
        vuHost.frame = NSRect(x: 0, y: 0, width: 140, height: 20)
        XCTAssertTrue(vuHost.syncDrawableSize(scale: 2))

        let specHost = MetalLayerHostView(frame: NSRect(x: 0, y: 0, width: 200, height: 80))
        XCTAssertTrue(specHost.syncDrawableSize(scale: 2))
        XCTAssertFalse(specHost.syncDrawableSize(scale: 2))

        let hopMeter = LiveHopMeterNSView(frame: NSRect(x: 0, y: 0, width: 120, height: 48))
        hopMeter.column.needsDisplay = false
        hopMeter.hop = .tap
        XCTAssertFalse(hopMeter.column.needsDisplay, "identical hop assignment skips redundant needsDisplay")
        hopMeter.hop = .dac
        XCTAssertEqual(hopMeter.column.chrome.title, LiveMeterHop.dac.title)
        let plainRep = FillBarRepresentable(lanes: { steady })
        let smoothRep = FillBarRepresentable(smoothedLanes: { _ in steady })
        XCTAssertEqual(plainRep.smoothedLanes(view.syncSmooth), steady)
        XCTAssertEqual(smoothRep.smoothedLanes(view.syncSmooth), steady)
        let s0 = view.syncSmooth.push(0.25, now: 10.0)
        let s1 = view.syncSmooth.push(0.25, now: 10.016)
        XCTAssertEqual(s0, 0.25, accuracy: 1e-6)
        XCTAssertEqual(s1, 0.25, accuracy: 1e-6)
    }

    func testVolumeArrowKeyGateStepHandlesForegroundArrows() {
        func step(
            key: UInt16 = VolumeArrowKeyGate.downKeyCode,
            flags: NSEvent.ModifierFlags = .function,
            typing: Bool = false,
            showsDAC: Bool = true,
            window: VolumeArrowKeyWindow = .other,
            menuTracking: Bool = false,
            stepperFocused: Bool = false
        ) -> Int? {
            VolumeArrowKeyGate.step(
                keyCode: key,
                flags: flags,
                typing: typing,
                showsDAC: showsDAC,
                window: window,
                menuTracking: menuTracking,
                stepperFocused: stepperFocused
            )
        }
        XCTAssertEqual(step(), -1)
        XCTAssertEqual(step(key: VolumeArrowKeyGate.upKeyCode), 1)
        XCTAssertEqual(step(window: .dashboard), -1)
        XCTAssertEqual(step(window: .setup), -1)
        XCTAssertEqual(step(window: .menuBar), -1)
        XCTAssertNil(step(window: .notes))
        XCTAssertNil(step(showsDAC: false))
        XCTAssertNil(step(typing: true))
        XCTAssertNil(step(menuTracking: true))
        XCTAssertNil(step(stepperFocused: true), "focused Setup stepper keeps ↓")
        XCTAssertNil(step(key: VolumeArrowKeyGate.upKeyCode, stepperFocused: true), "focused Setup stepper keeps ↑")
        XCTAssertNil(step(key: 123), "left arrow is not volume")
        XCTAssertNil(step(flags: .command))
        XCTAssertNil(step(flags: .shift))
        XCTAssertNil(step(flags: .option))
        XCTAssertNil(step(flags: .control))
        XCTAssertEqual(step(flags: [.function, .numericPad]), -1)
        XCTAssertEqual(step(flags: []), -1)
    }

    func testTextEntryFocusTracksEveryFieldAndResets() {
        let focus = TextEntryFocus()
        XCTAssertFalse(focus.isTyping)

        focus.set("a", focused: true)
        XCTAssertTrue(focus.isTyping)
        focus.set("b", focused: true)
        XCTAssertEqual(focus.fields, ["a", "b"])

        focus.set("a", focused: false)
        XCTAssertTrue(focus.isTyping, "second field still typing")
        focus.set("a", focused: false)
        XCTAssertEqual(focus.fields, ["b"], "double blur is idempotent")

        focus.set("b", focused: false)
        XCTAssertFalse(focus.isTyping)

        focus.set("c", focused: true)
        focus.set("d", focused: true)
        focus.reset()
        XCTAssertFalse(focus.isTyping)
        XCTAssertTrue(focus.fields.isEmpty)
    }

    func testTextEntryFocusSharedIsOneInstance() {
        XCTAssertTrue(TextEntryFocus.shared === TextEntryFocus.shared)
        TextEntryFocus.shared.reset()
        XCTAssertFalse(TextEntryFocus.shared.isTyping)
    }

    func testFocusScrollAllowsTabAndAssistiveOnly() {
        let tab = DashboardFocusScroll.tabKeyCode
        XCTAssertEqual(tab, 48, "kVK_Tab")

        XCTAssertTrue(DashboardFocusScroll.allows(eventType: .keyDown, keyCode: tab, assistiveClient: false))
        XCTAssertFalse(DashboardFocusScroll.allows(eventType: .keyDown, keyCode: 49, assistiveClient: false), "space toggles the disclosure")
        XCTAssertFalse(DashboardFocusScroll.allows(eventType: .keyDown, keyCode: 126, assistiveClient: false), "↑ is volume")
        XCTAssertFalse(DashboardFocusScroll.allows(eventType: .keyDown, keyCode: nil, assistiveClient: false))
        XCTAssertFalse(DashboardFocusScroll.allows(eventType: .keyUp, keyCode: tab, assistiveClient: false))
        XCTAssertFalse(DashboardFocusScroll.allows(eventType: .leftMouseUp, keyCode: nil, assistiveClient: false), "disclosure click")
        XCTAssertFalse(DashboardFocusScroll.allows(eventType: .scrollWheel, keyCode: nil, assistiveClient: false))
        XCTAssertFalse(DashboardFocusScroll.allows(eventType: nil, keyCode: nil, assistiveClient: false), "layout pass, no event")

        XCTAssertTrue(DashboardFocusScroll.allows(eventType: nil, keyCode: nil, assistiveClient: true))
        XCTAssertTrue(DashboardFocusScroll.allows(eventType: .leftMouseUp, keyCode: nil, assistiveClient: true))
    }

    func testWindowCountsAsOpenOnlyForTitledClosableVisibleOrMiniaturized() {
        typealias W = QuantapWindowClose.Window
        XCTAssertTrue(QuantapWindowClose.countsAsOpen(W(isVisible: true, isMiniaturized: false, titled: true, closable: true)))
        XCTAssertTrue(
            QuantapWindowClose.countsAsOpen(W(isVisible: false, isMiniaturized: true, titled: true, closable: true)),
            "dashboard in the Dock is still open"
        )
        XCTAssertFalse(QuantapWindowClose.countsAsOpen(W(isVisible: false, isMiniaturized: false, titled: true, closable: true)), "ordered out")
        XCTAssertFalse(QuantapWindowClose.countsAsOpen(W(isVisible: true, isMiniaturized: false, titled: false, closable: true)), "menu-bar panel / hover card")
        XCTAssertFalse(QuantapWindowClose.countsAsOpen(W(isVisible: true, isMiniaturized: false, titled: true, closable: false)), "sheet")
        XCTAssertFalse(QuantapWindowClose.countsAsOpen(W(isVisible: true, isMiniaturized: true, titled: false, closable: false)))
    }

    func testShouldTerminateOnlyWhenNoDashboardWindowRemains() {
        typealias W = QuantapWindowClose.Window
        let dashboard = W(isVisible: true, isMiniaturized: false, titled: true, closable: true)
        let minimized = W(isVisible: false, isMiniaturized: true, titled: true, closable: true)
        let panel = W(isVisible: true, isMiniaturized: false, titled: false, closable: false)
        let sheet = W(isVisible: true, isMiniaturized: false, titled: true, closable: false)

        let track = W(isVisible: true, isMiniaturized: false, titled: true, closable: true, isDashboard: false)
        XCTAssertFalse(QuantapWindowClose.countsAsOpen(track), "track details stays up without holding the tap")
        XCTAssertTrue(QuantapWindowClose.shouldTerminate(closingDashboard: true, remaining: []))
        XCTAssertTrue(QuantapWindowClose.shouldTerminate(closingDashboard: true, remaining: [panel, sheet]))
        XCTAssertTrue(QuantapWindowClose.shouldTerminate(closingDashboard: true, remaining: [track]))
        XCTAssertFalse(QuantapWindowClose.shouldTerminate(closingDashboard: true, remaining: [dashboard]))
        XCTAssertFalse(
            QuantapWindowClose.shouldTerminate(closingDashboard: true, remaining: [panel, minimized]),
            "closing a sheet while the dashboard is miniaturized must not quit"
        )
        XCTAssertFalse(QuantapWindowClose.shouldTerminate(closingDashboard: false, remaining: []), "hover card / menu-bar panel closing is not a window close")
        XCTAssertFalse(QuantapWindowClose.shouldTerminate(closingDashboard: false, remaining: [dashboard]))
        XCTAssertFalse(QuantapWindowClose.shouldTerminate(closingDashboard: false, remaining: [track]))
    }

    func testWindowSnapshotReadsStyleMaskAndMiniaturized() {
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: true
        )
        let snap = QuantapWindowClose.snapshot(window)
        XCTAssertTrue(snap.titled)
        XCTAssertTrue(snap.closable)
        XCTAssertFalse(snap.isVisible)
        XCTAssertFalse(snap.isMiniaturized)
        XCTAssertFalse(snap.isDashboard, "a titled window is the dashboard only when it is Quantap")
        window.title = "Quantap"
        XCTAssertTrue(QuantapWindowClose.snapshot(window).isDashboard)
        window.title = MusicInsightWindow.title
        window.identifier = NSUserInterfaceItemIdentifier(MusicInsightWindow.id)
        XCTAssertFalse(QuantapWindowClose.snapshot(window).isDashboard)
        window.identifier = NSUserInterfaceItemIdentifier("dashboard")
        XCTAssertTrue(QuantapWindowClose.snapshot(window).isDashboard)

        let borderless = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.borderless],
            backing: .buffered,
            defer: true
        )
        let bare = QuantapWindowClose.snapshot(borderless)
        XCTAssertFalse(bare.titled)
        XCTAssertFalse(bare.closable)
        XCTAssertFalse(QuantapWindowClose.countsAsOpen(bare))

        let other = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: true
        )
        let remaining = QuantapWindowClose.remainingSnapshots(
            windows: [window, borderless, other],
            excluding: ObjectIdentifier(window)
        )
        XCTAssertEqual(remaining, [bare, QuantapWindowClose.snapshot(other)])
        XCTAssertEqual(
            QuantapWindowClose.remainingSnapshots(windows: [window], excluding: ObjectIdentifier(window)),
            [],
            "the closer is gone even if NSApp.windows still lists it"
        )
    }

    func testPanelMoveTitlesCoverEveryCase() {
        let expected: [DashboardPanelMove: String] = [
            .up: "Move Up",
            .down: "Move Down",
            .top: "Move to Top",
            .bottom: "Move to Bottom",
        ]
        XCTAssertEqual(Set(expected.keys), Set(DashboardPanelMove.allCases))
        for move in DashboardPanelMove.allCases {
            XCTAssertEqual(move.title, expected[move], "\(move)")
        }
        XCTAssertEqual(Set(DashboardPanelMove.allCases.map(\.title)).count, DashboardPanelMove.allCases.count, "titles are distinct")
    }

    func testAvailableMovesFollowCanMoveAtEdgesAndMiddle() {
        let order = DashboardPanelOrder.defaultOrder
        func reorder(_ order: [DashboardPanelID]) -> DashboardPanelReorder {
            DashboardPanelReorder(
                canMove: { id, action in DashboardPanelOrder.canMove(order, id: id, action: action) },
                move: { _, _ in },
                reset: {}
            )
        }
        let first = order[0]
        let last = order[order.count - 1]
        let middle = order[1]

        XCTAssertEqual(reorder(order).availableMoves(first), [.down, .bottom])
        XCTAssertEqual(reorder(order).availableMoves(last), [.up, .top])
        XCTAssertEqual(reorder(order).availableMoves(middle), DashboardPanelMove.allCases)
        XCTAssertEqual(reorder(order).availableMoves(.abCompare), [], "nested DSP section never moves")

        let single = DashboardPanelReorder(canMove: { _, _ in false }, move: { _, _ in }, reset: {})
        XCTAssertEqual(single.availableMoves(first), [])
    }

    func testUnknownDACDontWarnNormalAndOutliers() {
        XCTAssertTrue(UnknownDACUSBWarning.shouldRemember(uid: "usb-x", dontWarnAgain: true, allowed: true))
        XCTAssertFalse(
            UnknownDACUSBWarning.shouldRemember(uid: "usb-x", dontWarnAgain: false, allowed: true),
            "Use USB alone warns next time"
        )
        XCTAssertFalse(
            UnknownDACUSBWarning.shouldRemember(uid: "usb-x", dontWarnAgain: true, allowed: false),
            "greyed box on the first pick cannot remember"
        )
        XCTAssertFalse(UnknownDACUSBWarning.shouldRemember(uid: "", dontWarnAgain: true, allowed: true), "no HAL UID to remember")
        XCTAssertFalse(UnknownDACUSBWarning.shouldRemember(uid: "", dontWarnAgain: false, allowed: false))
        XCTAssertFalse(UnknownDACUSBWarning.dontWarnAgainDefault, "box starts unticked")

        XCTAssertFalse(UnknownDACUSBWarning.canDontWarnAgain(uid: "usb-x", ackedUIDs: []), "first pick")
        XCTAssertTrue(UnknownDACUSBWarning.canDontWarnAgain(uid: "usb-x", ackedUIDs: ["usb-x"]), "cancelled once already counts")
        XCTAssertFalse(UnknownDACUSBWarning.canDontWarnAgain(uid: "usb-x", ackedUIDs: ["usb-y"]))
        XCTAssertFalse(UnknownDACUSBWarning.canDontWarnAgain(uid: "", ackedUIDs: [""]), "no UID never unlocks")

        let first = UnknownDACSwitchPrompt(id: 7, name: "UA2", willQuietStart: true, canDontWarnAgain: false)
        let second = UnknownDACSwitchPrompt(id: 7, name: "UA2", willQuietStart: false, canDontWarnAgain: true)
        XCTAssertNotEqual(first, second)
        XCTAssertEqual(first.id, 7)
        XCTAssertFalse(first.canDontWarnAgain)
        XCTAssertTrue(second.canDontWarnAgain)

        let labelRows: [(String, String)] = [
            ("ADI-2 DAC", "Don't warn again for ADI-2 DAC"),
            ("  Topping  ", "Don't warn again for Topping"),
            ("", "Don't warn again for this DAC"),
            (" \n", "Don't warn again for this DAC"),
        ]
        for (name, want) in labelRows {
            XCTAssertEqual(UnknownDACUSBWarning.dontWarnAgainLabel(deviceName: name), want, name)
        }
    }

    func testCaptureChromeMatchTitles() throws {
        let expected: [CaptureChrome.Match: String] = [
            .match: "Match",
            .src: "Resampled",
            .mismatch: "Mismatch",
        ]
        XCTAssertEqual(Set(expected.keys), Set(CaptureChrome.Match.allCases))
        for match in CaptureChrome.Match.allCases {
            XCTAssertEqual(match.badge, try XCTUnwrap(expected[match]), "\(match)")
        }
        XCTAssertEqual(CaptureChrome.Match.badges, ["Match", "Resampled", "Mismatch"])
    }
}
