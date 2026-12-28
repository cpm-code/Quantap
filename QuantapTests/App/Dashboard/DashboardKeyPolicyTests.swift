import AppKit
@testable import Quantap
import SwiftUI
import Testing

@MainActor
struct DashboardKeyPolicyTests {
    @Test func bareShortcutDropsOutWhileTypingOrDisabled() {
        #expect(BareKeyEquivalent.shortcut("i", typing: false) == KeyboardShortcut("i", modifiers: []))
        #expect(BareKeyEquivalent.shortcut("i", typing: true) == nil)
        #expect(BareKeyEquivalent.shortcut(.downArrow, enabled: true, typing: false) == KeyboardShortcut(.downArrow, modifiers: []))
        #expect(BareKeyEquivalent.shortcut(.downArrow, enabled: false, typing: false) == nil)
        #expect(BareKeyEquivalent.shortcut(.downArrow, enabled: false, typing: true) == nil)
        #expect(BareKeyEquivalent.shortcut(.upArrow, enabled: true, typing: true) == nil)
    }

    @Test func bareShortcutNeverCarriesModifiers() {
        for key: KeyEquivalent in ["i", "p", .downArrow, .upArrow] {
            let shortcut = BareKeyEquivalent.shortcut(key, typing: false)
            #expect(shortcut?.modifiers == [], "\(key)")
        }
    }

    @Test func volumeArrowKeyWindowClassifyCoversEveryCase() {
        #expect(Set(VolumeArrowKeyWindow.allCases).count == 6)
        let cases: [(String, String?, Bool, VolumeArrowKeyWindow, String)] = [
            ("Quantap", "dashboard", true, .dashboard, ""),
            ("Quantap", nil, true, .dashboard, ""),
            (QuantapSetupWindow.title, QuantapSetupWindow.id, true, .setup, ""),
            (QuantapSetupWindow.title, nil, true, .setup, "Setup title alone is enough while Live chain / First Listen is open"),
            (MusicInsightWindow.title, MusicInsightWindow.id, true, .notes, ""),
            (MusicInsightWindow.title, nil, true, .notes, ""),
            (LocalLibraryWindow.title, LocalLibraryWindow.id, true, .library, ""),
            (LocalLibraryWindow.title, nil, true, .library, "Library title alone classifies as library"),
            ("Quantap", LocalLibraryWindow.id, true, .library, "Library id wins over a stale dashboard title"),
            ("", nil, false, .menuBar, "menu-bar extra panel is borderless"),
            ("About Quantap", nil, true, .other, ""),
            ("Quantap", MusicInsightWindow.id, true, .notes, "Notes id wins over a stale dashboard title"),
            ("Quantap", QuantapSetupWindow.id, true, .setup, "Setup id wins over a stale dashboard title"),
        ]
        for (title, id, titled, want, msg) in cases {
            #expect(VolumeArrowKeyWindow.classify(title: title, identifier: id, titled: titled) == want, "\(msg)")
        }
    }

    @Test func volumeArrowKeyGateBindsInForegroundExceptNotesAndLibrary() {
        for window in VolumeArrowKeyWindow.allCases {
            #expect(!(VolumeArrowKeyGate.binds(showsDAC: false, window: window)), "\(window): no Local DAC → no volume arrows")
        }
        for window in VolumeArrowKeyWindow.allCases where window != .notes && window != .library {
            #expect(VolumeArrowKeyGate.binds(showsDAC: true, window: window), "\(window)")
            #expect(!(VolumeArrowKeyGate.binds(showsDAC: true, window: window, hasAttachedSheet: true)), "\(window): sheet blocks volume arrows")
            #expect(!(VolumeArrowKeyGate.binds(showsDAC: true, window: window, textInputActive: true)), "\(window): NSTextView blocks volume arrows")
        }
        #expect(!(VolumeArrowKeyGate.binds(showsDAC: true, window: .notes)), "Notes keeps ↑/↓ for moving the caret")
        #expect(!(VolumeArrowKeyGate.binds(showsDAC: true, window: .library)), "Library keeps ↑/↓ for list navigation")
    }

    @Test func volumeNudgeCapLouderBlockedUsesScalarNotRoundedPercent() {
        #expect(abs((VolumeNudgeCap.atCapSlop) - 0.0005) <= 1e-12)
        #expect(!(VolumeNudgeCap.louderBlocked(scalar: 0)))
        #expect(!(VolumeNudgeCap.louderBlocked(scalar: 0.394)), "39.4% still has room under the default 40% cap")
        #expect(!(VolumeNudgeCap.louderBlocked(scalar: 0.794, safetyPercent: 80)), "79.4% still has room under an 80% cap; rounded percent 79 must not be the gate")
        #expect(!(VolumeNudgeCap.louderBlocked(scalar: HALDeviceVolume.safetyScalar - VolumeNudgeCap.atCapSlop - 0.0001)))
        #expect(VolumeNudgeCap.louderBlocked(scalar: HALDeviceVolume.safetyScalar - VolumeNudgeCap.atCapSlop))
        #expect(VolumeNudgeCap.louderBlocked(scalar: 0.4))
        #expect(VolumeNudgeCap.louderBlocked(scalar: 0.8))
        #expect(VolumeNudgeCap.louderBlocked(scalar: 0.81))
        #expect(VolumeNudgeCap.louderBlocked(scalar: 1))
        #expect(VolumeNudgeCap.louderBlocked(scalar: .nan))
        #expect(VolumeNudgeCap.louderBlocked(scalar: .infinity))
        #expect(!(VolumeNudgeCap.louderBlocked(scalar: 0.5, safetyPercent: 100)))
        #expect(VolumeNudgeCap.louderBlocked(scalar: 1, safetyPercent: 100))
    }

    @Test func volumeNudgeCapClampedNextNeverExceedsSafetyWhenCapped() {
        let usbRange: ClosedRange<Float> = -64...0
        let rawOvershoot = HALDeviceVolume.nudgedScalar(0.799, steps: 1, range: usbRange)
        #expect(rawOvershoot > 0.8, "0.1 dB from 79.9% on a −64…0 chip crosses 80% before the cap")
        let capped80 = VolumeNudgeCap.clampedNext(current: 0.799, steps: 1, range: usbRange, safetyPercent: 80)
        #expect(abs(capped80 - 0.8) <= 0.0001)

        let capped = VolumeNudgeCap.clampedNext(current: 0.394, steps: 1, range: nil)
        #expect(abs(capped - (HALDeviceVolume.safetyScalar)) <= 0.0001)

        let atHundred = VolumeNudgeCap.clampedNext(current: 0.799, steps: 1, range: usbRange, safetyPercent: 100)
        #expect(abs(atHundred - rawOvershoot) <= 1e-12)
        #expect(atHundred > 0.8)

        #expect(abs((VolumeNudgeCap.clampedNext(
            current: 0.40,
            steps: 1,
            range: nil
        )) - 0.40) <= 0.0001, "already at cap is a no-op")
        #expect(abs((VolumeNudgeCap.clampedNext(
            current: 0.80,
            steps: 1,
            range: nil,
            safetyPercent: 80
        )) - 0.80) <= 0.0001, "already at an 80% cap is a no-op")
        #expect(abs((VolumeNudgeCap.clampedNext(
            current: 0.90,
            steps: 1,
            range: nil
        )) - 0.90) <= 0.0001, "blocked louder must not snap a 90% hold down to 80%")
        #expect(abs((VolumeNudgeCap.clampedNext(
            current: 0.90,
            steps: -1,
            range: nil
        )) - 0.89) <= 0.0001, "quieter from above the cap must not jump to 80%")
        #expect(abs((VolumeNudgeCap.clampedNext(current: 0.80, steps: 1, range: nil, safetyPercent: 100)) - 0.81) <= 0.0001)
        #expect(abs((VolumeNudgeCap.clampedNext(current: 0, steps: -1, range: nil)) - 0) <= 0.0001)
        #expect(abs((VolumeNudgeCap.clampedNext(current: 1, steps: 1, range: nil)) - 1) <= 0.0001)
        #expect(abs((VolumeNudgeCap.clampedNext(current: .nan, steps: 1, range: nil)) - (HALDeviceVolume.safetyScalar)) <= 0.0001)
        #expect(abs((VolumeNudgeCap.clampedNext(current: 0.50, steps: 0, range: nil)) - 0.50) <= 0.0001)
    }

    @Test func nudgeOutputVolumeStopsAtTheSelectedCapIncludingOneHundred() {
        let session = StreamSession(preview: .streaming)
        session.volume.hardwareVolumeRange = -64...0
        // One 0.1 dB step on −64…0. 0.399 snaps onto the 40% grid point, so the
        // step that can pass the cap starts just above that.
        let belowCap = 0.399375
        session.volume.outputVolume = belowCap
        session.volume.nudgeOutputVolume(1)
        #expect(abs((session.volume.outputVolume) - (HALDeviceVolume.safetyScalar)) <= 0.0001)

        session.volume.outputVolume = HALDeviceVolume.safetyScalar
        session.volume.nudgeOutputVolume(1)
        #expect(abs((session.volume.outputVolume) - (HALDeviceVolume.safetyScalar)) <= 0.0001)

        session.volume.setOutputVolumeSafetyPercent(100)
        session.volume.outputVolume = belowCap
        session.volume.nudgeOutputVolume(1)
        #expect(session.volume.outputVolume > HALDeviceVolume.safetyScalar)

        session.volume.setOutputVolume(0.90)
        session.volume.setOutputVolumeSafetyPercent(40)
        #expect(abs((session.volume.outputVolume) - (HALDeviceVolume.safetyScalar)) <= 0.0001)

        session.volume.setOutputVolumeSafetyPercent(100)
        session.volume.setOutputVolume(1)
        session.volume.nudgeOutputVolume(1)
        #expect(abs((session.volume.outputVolume) - 1) <= 0.0001)

        session.volume.setOutputVolume(0.90)
        let beforeQuiet = session.volume.outputVolume
        session.volume.nudgeOutputVolume(-1)
        let afterQuiet = session.volume.outputVolume
        #expect(afterQuiet < beforeQuiet)
        #expect(afterQuiet > HALDeviceVolume.safetyScalar)

        session.volume.nudgeOutputVolume(0)
        #expect(abs((session.volume.outputVolume) - afterQuiet) <= 1e-12)
    }
}

extension DashboardKeyPolicyTests {
    @Test func volumeArrowShortcutDropsForNotesAndTypingEvenWhenDACShows() {
        #expect(BareKeyEquivalent.shortcut(
            .downArrow,
            enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .notes),
            typing: false
        ) == nil)
        #expect(BareKeyEquivalent.shortcut(
            .downArrow,
            enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .library),
            typing: false
        ) == nil)
        #expect(BareKeyEquivalent.shortcut(
            .upArrow,
            enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .dashboard),
            typing: true
        ) == nil, "preset / Hz / Discogs fields still win")
        #expect(BareKeyEquivalent.shortcut(
            .downArrow,
            enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .setup),
            typing: false
        ) == KeyboardShortcut(.downArrow, modifiers: []))
        #expect(BareKeyEquivalent.shortcut(
            .upArrow,
            enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .menuBar),
            typing: false
        ) == KeyboardShortcut(.upArrow, modifiers: []))
        #expect(BareKeyEquivalent.shortcut(
            .downArrow,
            enabled: VolumeArrowKeyGate.binds(showsDAC: true, window: .other),
            typing: false
        ) == KeyboardShortcut(.downArrow, modifiers: []), "unclassified key windows still bind while Quantap is in front")
    }
}

@MainActor
extension DashboardKeyPolicyTests {
    @Test func volumeArrowKeyFocusTracksWindowAndResets() {
        let focus = VolumeArrowKeyFocus()
        #expect(focus.window == .other)
        focus.refresh(keyWindow: nil)
        #expect(focus.window == .other, "no key window classifies as other")
        #expect(VolumeArrowKeyGate.binds(showsDAC: true, window: .other), "other still binds while Quantap is in front")
        focus.reset()
        #expect(focus.window == .other)
        VolumeArrowKeyFocus.shared.reset()
        #expect(VolumeArrowKeyFocus.shared.window == .other)
        #expect(VolumeArrowKeyFocus.shared === VolumeArrowKeyFocus.shared)

        let setup = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: true
        )
        setup.title = QuantapSetupWindow.title
        setup.identifier = NSUserInterfaceItemIdentifier(QuantapSetupWindow.id)
        focus.refresh(keyWindow: setup)
        #expect(focus.window == .setup)
        #expect(VolumeArrowKeyWindow.classify(keyWindow: setup) == .setup)
        #expect(VolumeArrowKeyWindow.classify(keyWindow: nil) == .other)

        let notes = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: true
        )
        notes.title = MusicInsightWindow.title
        notes.identifier = NSUserInterfaceItemIdentifier(MusicInsightWindow.id)
        focus.refresh(keyWindow: notes)
        #expect(focus.window == .notes)
        #expect(!(VolumeArrowKeyGate.binds(showsDAC: true, window: focus.window)), "Notes key window must not steal selection arrows for volume")

        let library = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: true
        )
        library.title = LocalLibraryWindow.title
        library.identifier = NSUserInterfaceItemIdentifier(LocalLibraryWindow.id)
        focus.refresh(keyWindow: library)
        #expect(focus.window == .library)
        #expect(!(VolumeArrowKeyGate.binds(showsDAC: true, window: focus.window)), "Library key window must not steal navigation arrows for volume")

        let panel = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.borderless],
            backing: .buffered,
            defer: true
        )
        focus.refresh(keyWindow: panel)
        #expect(focus.window == .menuBar)
        #expect(VolumeArrowKeyGate.binds(showsDAC: true, window: focus.window))

        focus.install()
        focus.install()
        #expect(focus.installed)
        #expect(focus.window == VolumeArrowKeyWindow.classify(keyWindow: NSApp.keyWindow))
        NotificationCenter.default.post(name: NSMenu.didBeginTrackingNotification, object: nil)
        #expect(focus.menuTracking)
        focus.uninstall()
        #expect(!(focus.installed))
        #expect(!(focus.menuTracking))
        NotificationCenter.default.post(name: NSMenu.didBeginTrackingNotification, object: nil)
        #expect(!(focus.menuTracking), "uninstalled focus detaches menu-tracking observers")
        focus.uninstall()
    }

    @Test func fillBarNSViewSkipsIdenticalSteadyStateFrames() {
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
        #expect(laneCalls == 2)
        view.layout()
        #expect(view.bounds.size == CGSize(width: 120, height: 8))
        view.frame = NSRect(x: 0, y: 0, width: 160, height: 8)
        view.layout()
        view.paintFrame()
        #expect(laneCalls == 3)

        let vuHost = MetalLayerHostView(frame: NSRect(x: 0, y: 0, width: 100, height: 20))
        #expect(vuHost.syncDrawableSize(scale: 2))
        #expect(!(vuHost.syncDrawableSize(scale: 2)))
        vuHost.frame = NSRect(x: 0, y: 0, width: 140, height: 20)
        #expect(vuHost.syncDrawableSize(scale: 2))

        let specHost = MetalLayerHostView(frame: NSRect(x: 0, y: 0, width: 200, height: 80))
        #expect(specHost.syncDrawableSize(scale: 2))
        #expect(!(specHost.syncDrawableSize(scale: 2)))

        let hopMeter = LiveHopMeterNSView(frame: NSRect(x: 0, y: 0, width: 120, height: 48))
        hopMeter.column.needsDisplay = false
        hopMeter.hop = .tap
        #expect(!(hopMeter.column.needsDisplay), "identical hop assignment skips redundant needsDisplay")
        hopMeter.hop = .dac
        #expect(hopMeter.column.chrome.title == LiveMeterHop.dac.title)
        let plainRep = FillBarRepresentable(lanes: { steady })
        let smoothRep = FillBarRepresentable(smoothedLanes: { _ in steady })
        #expect(plainRep.smoothedLanes(view.syncSmooth) == steady)
        #expect(smoothRep.smoothedLanes(view.syncSmooth) == steady)
        let s0 = view.syncSmooth.push(0.25, now: 10.0)
        let s1 = view.syncSmooth.push(0.25, now: 10.016)
        #expect(abs(s0 - 0.25) <= 1e-6)
        #expect(abs(s1 - 0.25) <= 1e-6)
    }

    @Test func volumeArrowKeyGateStepHandlesForegroundArrows() {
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
        #expect(step() == -1)
        #expect(step(key: VolumeArrowKeyGate.upKeyCode) == 1)
        #expect(step(window: .dashboard) == -1)
        #expect(step(window: .setup) == -1)
        #expect(step(window: .menuBar) == -1)
        #expect(step(window: .notes) == nil)
        #expect(step(showsDAC: false) == nil)
        #expect(step(typing: true) == nil)
        #expect(step(menuTracking: true) == nil)
        #expect(step(stepperFocused: true) == nil, "focused Setup stepper keeps ↓")
        #expect(step(key: VolumeArrowKeyGate.upKeyCode, stepperFocused: true) == nil, "focused Setup stepper keeps ↑")
        #expect(step(key: 123) == nil, "left arrow is not volume")
        #expect(step(flags: .command) == nil)
        #expect(step(flags: .shift) == nil)
        #expect(step(flags: .option) == nil)
        #expect(step(flags: .control) == nil)
        #expect(step(flags: [.function, .numericPad]) == -1)
        #expect(step(flags: []) == -1)
    }

    @Test func volumeArrowKeyGateNudgeSupportsShiftForCoarseDecibelStep() {
        func nudge(
            key: UInt16 = VolumeArrowKeyGate.downKeyCode,
            flags: NSEvent.ModifierFlags = [],
            typing: Bool = false,
            showsDAC: Bool = true,
            window: VolumeArrowKeyWindow = .dashboard,
            menuTracking: Bool = false,
            stepperFocused: Bool = false
        ) -> VolumeArrowNudge? {
            VolumeArrowKeyGate.nudge(
                keyCode: key,
                flags: flags,
                typing: typing,
                showsDAC: showsDAC,
                window: window,
                menuTracking: menuTracking,
                stepperFocused: stepperFocused
            )
        }
        #expect(nudge() == VolumeArrowNudge(steps: -1, coarse: false))
        #expect(nudge(key: VolumeArrowKeyGate.upKeyCode) == VolumeArrowNudge(steps: 1, coarse: false))
        #expect(nudge(flags: .shift) == VolumeArrowNudge(steps: -1, coarse: true))
        #expect(nudge(key: VolumeArrowKeyGate.upKeyCode, flags: [.shift, .function, .numericPad]) == VolumeArrowNudge(steps: 1, coarse: true))
        #expect(nudge(flags: [.shift, .command]) == nil)
        #expect(nudge(flags: .shift, typing: true) == nil)
        #expect(nudge(flags: .shift, window: .notes) == nil)
        #expect(nudge(flags: .shift, menuTracking: true) == nil)
        #expect(nudge(flags: .shift, stepperFocused: true) == nil)
        #expect(nudge(flags: .shift, showsDAC: false) == nil)
    }

    @Test func nudgeOutputVolumeCoarseStepsByOneDecibelAndClampsAtCap() throws {
        let session = StreamSession(preview: .streaming)
        session.volume.hardwareVolumeRange = -64...0
        session.volume.hardwareVolumeStep = 0.1
        session.volume.setOutputVolumeSafetyPercent(100)
        session.volume.outputVolume = HALDeviceVolume.scalar(decibels: -20.0, range: -64...0)

        session.volume.nudgeOutputVolume(1, coarse: true)
        let upDb = HALDeviceVolume.decibels(scalar: session.volume.outputVolume, range: -64...0)
        #expect(abs(upDb - -19.0) <= 0.05)

        session.volume.nudgeOutputVolume(-1, coarse: true)
        let backDb = HALDeviceVolume.decibels(scalar: session.volume.outputVolume, range: -64...0)
        #expect(abs(backDb - -20.0) <= 0.05)

        session.volume.hardwareVolumeStep = 0.5
        session.volume.nudgeOutputVolume(1, coarse: true)
        let halfStepUpDb = HALDeviceVolume.decibels(scalar: session.volume.outputVolume, range: -64...0)
        #expect(abs(halfStepUpDb - -19.0) <= 0.05)

        session.volume.setOutputVolumeSafetyPercent(40)
        session.volume.outputVolume = HALDeviceVolume.safetyScalar - 0.005
        session.volume.nudgeOutputVolume(1, coarse: true)
        #expect(abs(session.volume.outputVolume - HALDeviceVolume.safetyScalar) <= 0.0001)

        session.lan.setOutputModeState(.remoteRenderer)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "LSX",
            location: #require(URL(string: "http://192.168.86.200:9000/DeviceDescription.xml")),
            controlURL: URL(string: "http://192.168.86.200:9000/AVTransport/ctrl"),
            connectionManagerURL: nil,
            renderingControlURL: URL(string: "http://192.168.86.200:9000/RenderingControl/ctrl"),
            kind: .remoteRenderer
        ))
        session.volume.remoteRendererVolumeLoaded = true
        session.volume.remoteRendererVolumePercent = 50
        session.volume.nudgeOutputVolume(1, coarse: true)
        #expect(session.volume.remoteRendererVolumePercent == 55)
        session.volume.nudgeOutputVolume(-1, coarse: true)
        #expect(session.volume.remoteRendererVolumePercent == 50)
    }

    @Test func textEntryFocusTracksEveryFieldAndResets() {
        let focus = TextEntryFocus()
        #expect(!(focus.isTyping))

        focus.set("a", focused: true)
        #expect(focus.isTyping)
        focus.set("b", focused: true)
        #expect(focus.fields == ["a", "b"])

        focus.set("a", focused: false)
        #expect(focus.isTyping, "second field still typing")
        focus.set("a", focused: false)
        #expect(focus.fields == ["b"], "double blur is idempotent")

        focus.set("b", focused: false)
        #expect(!(focus.isTyping))

        focus.set("c", focused: true)
        focus.set("d", focused: true)
        focus.reset()
        #expect(!(focus.isTyping))
        #expect(focus.fields.isEmpty)
    }

    @Test func textEntryFocusSharedIsOneInstance() {
        #expect(TextEntryFocus.shared === TextEntryFocus.shared)
        TextEntryFocus.shared.reset()
        #expect(!(TextEntryFocus.shared.isTyping))
    }

    @Test func textEntryFocusSuppressesBareKeysWhenNSTextViewIsFirstResponder() {
        let focus = TextEntryFocus()
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 240, height: 120),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: false
        )
        let textView = NSTextView(frame: NSRect(x: 0, y: 0, width: 200, height: 40))
        window.contentView?.addSubview(textView)
        #expect(!(TextEntryFocus.isAppKitTextEditing(in: window)))
        #expect(!(focus.isTyping(in: window)))
        #expect(window.makeFirstResponder(textView))
        #expect(TextEntryFocus.isAppKitTextEditing(in: window))
        #expect(focus.isTyping(in: window))
        #expect(BareKeyEquivalent.shortcut("i", typing: focus.isTyping(in: window)) == nil)
        #expect(BareKeyEquivalent.shortcut("p", typing: focus.isTyping(in: window)) == nil)
        #expect(VolumeArrowKeyGate.step(
            keyCode: VolumeArrowKeyGate.downKeyCode,
            flags: [],
            typing: focus.isTyping(in: window),
            showsDAC: true,
            window: .dashboard,
            menuTracking: false,
            textInputActive: TextEntryFocus.isAppKitTextEditing(in: window)
        ) == nil)
        #expect(VolumeArrowKeyGate.step(
            keyCode: VolumeArrowKeyGate.upKeyCode,
            flags: [],
            typing: false,
            showsDAC: true,
            window: .dashboard,
            menuTracking: false,
            hasAttachedSheet: true
        ) == nil)
        #expect(window.makeFirstResponder(nil))
        #expect(!(focus.isTyping(in: window)))
    }

    @Test func focusScrollAllowsTabAndAssistiveOnly() {
        let tab = DashboardFocusScroll.tabKeyCode
        #expect(tab == 48, "kVK_Tab")

        #expect(DashboardFocusScroll.allows(eventType: .keyDown, keyCode: tab, assistiveClient: false))
        #expect(!(DashboardFocusScroll.allows(eventType: .keyDown, keyCode: 49, assistiveClient: false)), "space toggles the disclosure")
        #expect(!(DashboardFocusScroll.allows(eventType: .keyDown, keyCode: 126, assistiveClient: false)), "↑ is volume")
        #expect(!(DashboardFocusScroll.allows(eventType: .keyDown, keyCode: nil, assistiveClient: false)))
        #expect(!(DashboardFocusScroll.allows(eventType: .keyUp, keyCode: tab, assistiveClient: false)))
        #expect(!(DashboardFocusScroll.allows(eventType: .leftMouseUp, keyCode: nil, assistiveClient: false)), "disclosure click")
        #expect(!(DashboardFocusScroll.allows(eventType: .scrollWheel, keyCode: nil, assistiveClient: false)))
        #expect(!(DashboardFocusScroll.allows(eventType: nil, keyCode: nil, assistiveClient: false)), "layout pass, no event")

        #expect(DashboardFocusScroll.allows(eventType: nil, keyCode: nil, assistiveClient: true))
        #expect(DashboardFocusScroll.allows(eventType: .leftMouseUp, keyCode: nil, assistiveClient: true))
    }

    @Test func windowCountsAsOpenOnlyForTitledClosableVisibleOrMiniaturized() {
        typealias W = QuantapWindowClose.Window
        #expect(QuantapWindowClose.countsAsOpen(W(isVisible: true, isMiniaturized: false, titled: true, closable: true)))
        #expect(QuantapWindowClose.countsAsOpen(W(isVisible: false, isMiniaturized: true, titled: true, closable: true)), "dashboard in the Dock is still open")
        #expect(!(QuantapWindowClose.countsAsOpen(W(isVisible: false, isMiniaturized: false, titled: true, closable: true))), "ordered out")
        #expect(!(QuantapWindowClose.countsAsOpen(W(isVisible: true, isMiniaturized: false, titled: false, closable: true))), "menu-bar panel / hover card")
        #expect(!(QuantapWindowClose.countsAsOpen(W(isVisible: true, isMiniaturized: false, titled: true, closable: false))), "sheet")
        #expect(!(QuantapWindowClose.countsAsOpen(W(isVisible: true, isMiniaturized: true, titled: false, closable: false))))
    }

    @Test func shouldTerminateOnlyWhenNoDashboardWindowRemains() {
        typealias W = QuantapWindowClose.Window
        let dashboard = W(isVisible: true, isMiniaturized: false, titled: true, closable: true)
        let minimized = W(isVisible: false, isMiniaturized: true, titled: true, closable: true)
        let panel = W(isVisible: true, isMiniaturized: false, titled: false, closable: false)
        let sheet = W(isVisible: true, isMiniaturized: false, titled: true, closable: false)

        let track = W(isVisible: true, isMiniaturized: false, titled: true, closable: true, isDashboard: false)
        #expect(!(QuantapWindowClose.countsAsOpen(track)), "track details stays up without holding the tap")
        #expect(QuantapWindowClose.shouldTerminate(closingDashboard: true, remaining: []))
        #expect(QuantapWindowClose.shouldTerminate(closingDashboard: true, remaining: [panel, sheet]))
        #expect(QuantapWindowClose.shouldTerminate(closingDashboard: true, remaining: [track]))
        #expect(!(QuantapWindowClose.shouldTerminate(closingDashboard: true, remaining: [dashboard])))
        #expect(!(QuantapWindowClose.shouldTerminate(closingDashboard: true, remaining: [panel, minimized])), "closing a sheet while the dashboard is miniaturized must not quit")
        #expect(!(QuantapWindowClose.shouldTerminate(closingDashboard: false, remaining: [])), "hover card / menu-bar panel closing is not a window close")
        #expect(!(QuantapWindowClose.shouldTerminate(closingDashboard: false, remaining: [dashboard])))
        #expect(!(QuantapWindowClose.shouldTerminate(closingDashboard: false, remaining: [track])))
    }

    @Test func windowSnapshotReadsStyleMaskAndMiniaturized() {
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: true
        )
        let snap = QuantapWindowClose.snapshot(window)
        #expect(snap.titled)
        #expect(snap.closable)
        #expect(!(snap.isVisible))
        #expect(!(snap.isMiniaturized))
        #expect(!(snap.isDashboard), "a titled window is the dashboard only when it is Quantap")
        window.title = "Quantap"
        #expect(QuantapWindowClose.snapshot(window).isDashboard)
        window.title = MusicInsightWindow.title
        window.identifier = NSUserInterfaceItemIdentifier(MusicInsightWindow.id)
        #expect(!(QuantapWindowClose.snapshot(window).isDashboard))
        window.identifier = NSUserInterfaceItemIdentifier("dashboard")
        #expect(QuantapWindowClose.snapshot(window).isDashboard)

        let borderless = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 200, height: 100),
            styleMask: [.borderless],
            backing: .buffered,
            defer: true
        )
        let bare = QuantapWindowClose.snapshot(borderless)
        #expect(!(bare.titled))
        #expect(!(bare.closable))
        #expect(!(QuantapWindowClose.countsAsOpen(bare)))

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
        #expect(remaining == [bare, QuantapWindowClose.snapshot(other)])
        #expect(QuantapWindowClose.remainingSnapshots(windows: [window], excluding: ObjectIdentifier(window)) == [], "the closer is gone even if NSApp.windows still lists it")
    }

    @Test func panelMoveTitlesCoverEveryCase() {
        let expected: [DashboardPanelMove: String] = [
            .up: "Move Up",
            .down: "Move Down",
            .top: "Move to Top",
            .bottom: "Move to Bottom",
        ]
        #expect(Set(expected.keys) == Set(DashboardPanelMove.allCases))
        for move in DashboardPanelMove.allCases {
            #expect(move.title == expected[move], "\(move)")
        }
        #expect(Set(DashboardPanelMove.allCases.map(\.title)).count == DashboardPanelMove.allCases.count, "titles are distinct")
    }

    @Test func availableMovesFollowCanMoveAtEdgesAndMiddle() {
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

        #expect(reorder(order).availableMoves(first) == [.down, .bottom])
        #expect(reorder(order).availableMoves(last) == [.up, .top])
        #expect(reorder(order).availableMoves(middle) == DashboardPanelMove.allCases)
        #expect(reorder(order).availableMoves(.abCompare) == [], "nested DSP section never moves")

        let single = DashboardPanelReorder(canMove: { _, _ in false }, move: { _, _ in }, reset: {})
        #expect(single.availableMoves(first) == [])
    }

    @Test func unknownDACDontWarnNormalAndOutliers() {
        #expect(UnknownDACUSBWarning.shouldRemember(uid: "usb-x", dontWarnAgain: true, allowed: true))
        #expect(!(UnknownDACUSBWarning.shouldRemember(uid: "usb-x", dontWarnAgain: false, allowed: true)), "Use USB alone warns next time")
        #expect(!(UnknownDACUSBWarning.shouldRemember(uid: "usb-x", dontWarnAgain: true, allowed: false)), "greyed box on the first pick cannot remember")
        #expect(!(UnknownDACUSBWarning.shouldRemember(uid: "", dontWarnAgain: true, allowed: true)), "no HAL UID to remember")
        #expect(!(UnknownDACUSBWarning.shouldRemember(uid: "", dontWarnAgain: false, allowed: false)))
        #expect(!(UnknownDACUSBWarning.dontWarnAgainDefault), "box starts unticked")

        #expect(!(UnknownDACUSBWarning.canDontWarnAgain(uid: "usb-x", ackedUIDs: [])), "first pick")
        #expect(UnknownDACUSBWarning.canDontWarnAgain(uid: "usb-x", ackedUIDs: ["usb-x"]), "cancelled once already counts")
        #expect(!(UnknownDACUSBWarning.canDontWarnAgain(uid: "usb-x", ackedUIDs: ["usb-y"])))
        #expect(!(UnknownDACUSBWarning.canDontWarnAgain(uid: "", ackedUIDs: [""])), "no UID never unlocks")

        let first = UnknownDACSwitchPrompt(id: 7, name: "UA2", willQuietStart: true, canDontWarnAgain: false)
        let second = UnknownDACSwitchPrompt(id: 7, name: "UA2", willQuietStart: false, canDontWarnAgain: true)
        #expect(first != second)
        #expect(first.id == 7)
        #expect(!(first.canDontWarnAgain))
        #expect(second.canDontWarnAgain)

        let labelRows: [(String, String)] = [
            ("ADI-2 DAC", "Don't warn again for ADI-2 DAC"),
            ("  Topping  ", "Don't warn again for Topping"),
            ("", "Don't warn again for this DAC"),
            (" \n", "Don't warn again for this DAC"),
            ("—", "Don't warn again for this DAC"),
            ("  —  ", "Don't warn again for this DAC"),
        ]
        for (name, want) in labelRows {
            #expect(UnknownDACUSBWarning.dontWarnAgainLabel(deviceName: name) == want, "\(name)")
        }
    }

    @Test func captureChromeMatchTitles() throws {
        let expected: [CaptureChrome.Match: String] = [
            .match: "Match",
            .src: "Resampled",
            .mismatch: "Mismatch",
        ]
        #expect(Set(expected.keys) == Set(CaptureChrome.Match.allCases))
        for match in CaptureChrome.Match.allCases {
            #expect(try match.badge == #require(expected[match]), "\(match)")
        }
        #expect(CaptureChrome.Match.badges == ["Match", "Resampled", "Mismatch"])
    }
}
