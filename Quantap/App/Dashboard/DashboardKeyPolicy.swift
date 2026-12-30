import AppKit
import Observation
import os
import SwiftUI

@MainActor
@Observable
final class TextEntryFocus {
    static let shared = TextEntryFocus()

    private(set) var fields: Set<String> = []
    private(set) var appKitTextEditing = false
    private(set) var hasActiveSheet = false
    @ObservationIgnored private var installed = false
    @ObservationIgnored private var observedWindowID: ObjectIdentifier?
    @ObservationIgnored private let teardownBag = DeinitTeardownBag()

    static func isAppKitTextEditing(in window: NSWindow?) -> Bool {
        window?.firstResponder is NSTextView
    }

    static func hasActiveSheet(in window: NSWindow?) -> Bool {
        window?.attachedSheet != nil || window?.sheetParent != nil
    }

    func install() {
        guard !installed else {
            observeFirstResponder(in: NSApp?.keyWindow)
            refreshAppKitTextEditing()
            refreshHasActiveSheet()
            return
        }
        installed = true
        observe(NSText.didBeginEditingNotification) { [weak self] _ in
            self?.appKitTextEditing = true
        }
        observe(NSText.didEndEditingNotification) { [weak self] endedID in
            guard let self else { return }
            let currentID = (NSApp?.keyWindow?.firstResponder as? NSTextView).map(ObjectIdentifier.init)
            let next = currentID != nil && currentID != endedID
            if appKitTextEditing != next {
                appKitTextEditing = next
            }
        }
        observe(NSWindow.willBeginSheetNotification) { [weak self] windowID in
            guard let self else { return }
            if let keyWindow = NSApp?.keyWindow, ObjectIdentifier(keyWindow) == windowID {
                if !hasActiveSheet { hasActiveSheet = true }
            } else {
                refreshHasActiveSheet()
            }
        }
        observe(NSWindow.didEndSheetNotification) { [weak self] _ in
            self?.refreshHasActiveSheet()
        }
        observe(NSWindow.didBecomeKeyNotification) { [weak self] windowID in
            let target = NSApp?.windows.first { ObjectIdentifier($0) == windowID } ?? NSApp?.keyWindow
            self?.observeFirstResponder(in: target)
            self?.refreshAppKitTextEditing(in: target)
            self?.refreshHasActiveSheet(in: target)
        }
        observe(NSWindow.didResignKeyNotification) { [weak self] _ in
            let keyWindow = NSApp?.keyWindow
            self?.observeFirstResponder(in: keyWindow)
            self?.refreshAppKitTextEditing(in: keyWindow)
            self?.refreshHasActiveSheet(in: keyWindow)
        }
        observe(NSApplication.didBecomeActiveNotification) { [weak self] _ in
            let keyWindow = NSApp?.keyWindow
            self?.observeFirstResponder(in: keyWindow)
            self?.refreshAppKitTextEditing(in: keyWindow)
            self?.refreshHasActiveSheet(in: keyWindow)
        }
        let keyWindow = NSApp?.keyWindow
        observeFirstResponder(in: keyWindow)
        refreshAppKitTextEditing(in: keyWindow)
        refreshHasActiveSheet(in: keyWindow)
    }

    func uninstall() {
        guard installed else { return }
        installed = false
        observedWindowID = nil
        teardownBag.tearDown()
        appKitTextEditing = false
        hasActiveSheet = false
    }

    func refreshAppKitTextEditing(in window: NSWindow? = NSApp?.keyWindow) {
        let next = Self.isAppKitTextEditing(in: window)
        if appKitTextEditing != next {
            appKitTextEditing = next
        }
    }

    func refreshHasActiveSheet(in window: NSWindow? = NSApp?.keyWindow) {
        let next = Self.hasActiveSheet(in: window)
        if hasActiveSheet != next {
            hasActiveSheet = next
        }
    }

    func isTyping(in keyWindow: NSWindow?) -> Bool {
        // Read appKitTextEditing unconditionally so SwiftUI registers @Observable tracking.
        let editing = appKitTextEditing
        return !fields.isEmpty || editing || Self.isAppKitTextEditing(in: keyWindow)
    }

    var isTyping: Bool {
        isTyping(in: NSApp?.keyWindow)
    }

    func set(_ field: String, focused: Bool) {
        if focused {
            fields.insert(field)
        } else {
            fields.remove(field)
        }
    }

    func reset() {
        fields.removeAll()
        appKitTextEditing = false
        hasActiveSheet = false
    }

    private func observeFirstResponder(in window: NSWindow?) {
        let nextID = window.map(ObjectIdentifier.init)
        guard nextID != observedWindowID else { return }
        observedWindowID = nextID
        guard let window else {
            teardownBag.setCustomTeardown(forKey: "firstResponderKVO", nil)
            return
        }
        let observation = UncheckedSendableBox(
            window.observe(\.firstResponder, options: [.initial, .new]) { [weak self] observed, _ in
                MainActor.assumeIsolated {
                    self?.refreshAppKitTextEditing(in: observed)
                }
            }
        )
        teardownBag.setCustomTeardown(forKey: "firstResponderKVO") {
            observation.value.invalidate()
        }
    }

    private func observe(_ name: Notification.Name, handler: @escaping @MainActor (ObjectIdentifier?) -> Void) {
        let observer = MainNotificationObserver(name: name) { note in
            let objectID = (note.object as AnyObject?).map(ObjectIdentifier.init)
            handler(objectID)
        }
        teardownBag.addObserver(observer)
    }
}

enum BareKeyEquivalent {
    static func shortcut(_ key: KeyEquivalent, enabled: Bool = true, typing: Bool) -> KeyboardShortcut? {
        guard enabled, !typing else { return nil }
        return KeyboardShortcut(key, modifiers: [])
    }
}

enum VolumeArrowKeyWindow: Equatable, Sendable, CaseIterable {
    case dashboard
    case setup
    case menuBar
    case notes
    case library
    case other

    static func classify(title: String, identifier: String?, titled: Bool) -> Self {
        if identifier == MusicInsightWindow.id || title == MusicInsightWindow.title { return .notes }
        if identifier == LocalLibraryWindow.id || title == LocalLibraryWindow.title { return .library }
        if identifier == QuantapSetupWindow.id || title == QuantapSetupWindow.title { return .setup }
        if MusicInsightWindow.isDashboard(title: title, identifier: identifier) { return .dashboard }
        return titled ? .other : .menuBar
    }

    @MainActor
    static func classify(keyWindow: NSWindow?) -> Self {
        guard let keyWindow else { return .other }
        return classify(title: keyWindow.title, identifier: keyWindow.identifier?.rawValue, titled: keyWindow.styleMask.contains(.titled))
    }
}

enum VolumeArrowKeyGate {
    static let downKeyCode: UInt16 = 125
    static let upKeyCode: UInt16 = 126

    static func binds(
        showsDAC: Bool,
        window: VolumeArrowKeyWindow,
        hasAttachedSheet: Bool = false,
        textInputActive: Bool = false
    ) -> Bool {
        showsDAC && window != .notes && window != .library && !hasAttachedSheet && !textInputActive
    }

    static func binds(
        showsDAC: Bool,
        showsRemote: Bool,
        remoteLoaded: Bool,
        diagnosticHold: Bool,
        window: VolumeArrowKeyWindow,
        hasAttachedSheet: Bool = false,
        textInputActive: Bool = false
    ) -> Bool {
        BitExactChrome.volumeNudgeEnabled(
            showsDAC: showsDAC,
            showsRemote: showsRemote,
            remoteLoaded: remoteLoaded,
            diagnosticHold: diagnosticHold
        ) && window != .notes && window != .library && !hasAttachedSheet && !textInputActive
    }
}

enum VolumeNudgeCap {
    static var atCapSlop: Double {
        quantap_volume_at_cap_slop()
    }

    static func louderBlocked(scalar: Double, safetyPercent: Int = HALDeviceVolume.safetyPercent) -> Bool {
        quantap_volume_louder_blocked(scalar, Int32(clamping: safetyPercent)) != 0
    }

    static func clampedNext(
        current: Double,
        steps: Int,
        range: ClosedRange<Float>?,
        safetyPercent: Int = HALDeviceVolume.safetyPercent,
        resolution: Float = HALDeviceVolume.defaultDecibelResolution
    ) -> Double {
        quantap_volume_nudge_capped_scalar(
            current,
            Int32(clamping: steps),
            range != nil ? 1 : 0,
            range?.lowerBound ?? 0,
            range?.upperBound ?? 0,
            Int32(clamping: safetyPercent),
            resolution
        )
    }
}

@MainActor
@Observable
final class VolumeArrowKeyFocus {
    static let shared = VolumeArrowKeyFocus()

    private(set) var window: VolumeArrowKeyWindow = .other
    private(set) var menuTracking = false
    private var stepperFields: Set<String> = []
    private(set) var installed = false
    @ObservationIgnored private let teardownBag = DeinitTeardownBag()
    var handleArrow: ((UInt16, NSEvent.ModifierFlags) -> Bool)?

    var stepperFocused: Bool {
        !stepperFields.isEmpty
    }

    func setStepper(_ field: String, focused: Bool) {
        if focused { stepperFields.insert(field) } else { stepperFields.remove(field) }
    }

    func refresh() {
        refresh(keyWindow: NSApp.keyWindow)
    }

    func refresh(keyWindow: NSWindow?) {
        window = VolumeArrowKeyWindow.classify(keyWindow: keyWindow)
    }

    func reset() {
        window = .other
        menuTracking = false
        stepperFields.removeAll()
    }

    func install() {
        guard !installed else { refresh(); return }
        installed = true
        observe(NSWindow.didBecomeKeyNotification)
        observe(NSWindow.didResignKeyNotification)
        observe(NSApplication.didBecomeActiveNotification)
        observe(NSMenu.didBeginTrackingNotification, menuTracking: true)
        observe(NSMenu.didEndTrackingNotification, menuTracking: false)
        let monitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
            let consume = self?.handleArrow?(event.keyCode, event.modifierFlags) == true
            return consume ? nil : event
        }
        teardownBag.setEventMonitor(monitor, forKey: "keyDown")
        refresh()
    }

    func uninstall() {
        guard installed else { return }
        installed = false
        teardownBag.tearDown()
        reset()
    }

    private func observe(_ name: Notification.Name, menuTracking: Bool? = nil) {
        let observer = MainNotificationObserver(name: name) { [weak self] _ in
            guard let self else { return }
            if let menuTracking { self.menuTracking = menuTracking } else { refresh() }
        }
        teardownBag.addObserver(observer)
    }
}

struct TextEntryFocusGate: ViewModifier {
    var field: String
    var onFocusChange: ((Bool) -> Void)?
    @FocusState private var focused: Bool

    func body(content: Content) -> some View {
        content
            .focused($focused)
            .onChange(of: focused) { _, now in
                TextEntryFocus.shared.set(field, focused: now)
                onFocusChange?(now)
            }
            .onDisappear {
                TextEntryFocus.shared.set(field, focused: false)
            }
    }
}

struct TextEntryPresentedGate: ViewModifier {
    var field: String
    var isPresented: Bool

    func body(content: Content) -> some View {
        content
            .onChange(of: isPresented, initial: true) { _, now in
                TextEntryFocus.shared.set(field, focused: now)
            }
            .onDisappear {
                TextEntryFocus.shared.set(field, focused: false)
            }
    }
}

extension View {
    func textEntryFocusGate(_ field: String, onFocusChange: ((Bool) -> Void)? = nil) -> some View {
        modifier(TextEntryFocusGate(field: field, onFocusChange: onFocusChange))
    }

    func textEntryPresentedGate(_ field: String, isPresented: Bool) -> some View {
        modifier(TextEntryPresentedGate(field: field, isPresented: isPresented))
    }

    func stepperFocusGate(_ field: String) -> some View {
        modifier(StepperFocusGate(field: field))
    }
}

struct StepperFocusGate: ViewModifier {
    var field: String
    @FocusState private var focused: Bool

    func body(content: Content) -> some View {
        content
            .focused($focused)
            .onChange(of: focused) { _, now in
                VolumeArrowKeyFocus.shared.setStepper(field, focused: now)
            }
            .onDisappear {
                VolumeArrowKeyFocus.shared.setStepper(field, focused: false)
            }
    }
}

enum DashboardFocusScroll {
    static let tabKeyCode: UInt16 = 48

    static func allows(eventType: NSEvent.EventType?, keyCode: UInt16?, assistiveClient: Bool) -> Bool {
        if assistiveClient { return true }
        guard eventType == .keyDown else { return false }
        return keyCode == tabKeyCode
    }

    @MainActor
    static var allowsCurrent: Bool {
        let event = NSApp.currentEvent
        return allows(
            eventType: event?.type,
            keyCode: event?.type == .keyDown ? event?.keyCode : nil,
            assistiveClient: NSWorkspace.shared.isVoiceOverEnabled
        )
    }
}

enum QuantapWindowClose {
    struct Window: Equatable, Sendable {
        var isVisible: Bool
        var isMiniaturized: Bool
        var titled: Bool
        var closable: Bool
        var isDashboard: Bool = true
    }

    static func countsAsOpen(_ window: Window) -> Bool {
        window.isDashboard && window.titled && window.closable && (window.isVisible || window.isMiniaturized)
    }

    static func shouldTerminate(closingDashboard: Bool, remaining: [Window]) -> Bool {
        closingDashboard && !remaining.contains(where: countsAsOpen)
    }

    @MainActor
    static func snapshot(_ window: NSWindow) -> Window {
        Window(
            isVisible: window.isVisible,
            isMiniaturized: window.isMiniaturized,
            titled: window.styleMask.contains(.titled),
            closable: window.styleMask.contains(.closable),
            isDashboard: MusicInsightWindow.isDashboard(title: window.title, identifier: window.identifier?.rawValue)
        )
    }

    @MainActor
    static func remainingSnapshots(windows: [NSWindow], excluding: ObjectIdentifier) -> [Window] {
        windows.filter { ObjectIdentifier($0) != excluding }.map(snapshot)
    }

    @MainActor
    static func scheduleTerminateIfLastDashboard(closing: NSWindow) {
        guard snapshot(closing).isDashboard else { return }
        let remaining = remainingSnapshots(windows: NSApp.windows, excluding: ObjectIdentifier(closing))
        if shouldTerminate(closingDashboard: true, remaining: remaining) { NSApp.terminate(nil) }
    }
}

struct FirstRunFacts: Equatable, Sendable {
    var hasLoopbackDriver: Bool
    var systemOutputIsLoopback: Bool
    var mic: CaptureRecordPermission
    var musicRunning: Bool
    var tccMinted: Bool
    var tapInstalled: Bool
    var canStart: Bool
    var isStreaming: Bool
    var usesProcessTap: Bool
    var isPreview: Bool
    var usesLocalDAC: Bool = true
    var usesLocalRenderer: Bool = false
    var remoteMode: Bool = false
}

enum FirstRunChrome {
    static func shows(_: FirstRunChromeSurface, facts _: FirstRunFacts, dismissed _: Bool) -> Bool {
        false
    }
}

struct VolumeArrowNudge: Equatable, Sendable {
    var steps: Int
    var coarse: Bool
}

extension VolumeArrowKeyGate {
    static func nudge(
        keyCode: UInt16,
        flags: NSEvent.ModifierFlags,
        typing: Bool,
        showsDAC: Bool,
        window: VolumeArrowKeyWindow,
        menuTracking: Bool,
        stepperFocused: Bool = false,
        showsRemote: Bool = false,
        remoteLoaded: Bool = true,
        diagnosticHold: Bool = false,
        hasAttachedSheet: Bool = false,
        textInputActive: Bool = false
    ) -> VolumeArrowNudge? {
        let extras = flags.intersection(.deviceIndependentFlagsMask)
            .subtracting([.function, .numericPad])
        let coarse = extras == .shift
        guard !menuTracking, !stepperFocused, extras.isEmpty || coarse, !typing, binds(
            showsDAC: showsDAC,
            showsRemote: showsRemote,
            remoteLoaded: remoteLoaded,
            diagnosticHold: diagnosticHold,
            window: window,
            hasAttachedSheet: hasAttachedSheet,
            textInputActive: textInputActive
        ) else { return nil }
        switch keyCode {
        case downKeyCode: return VolumeArrowNudge(steps: -1, coarse: coarse)
        case upKeyCode: return VolumeArrowNudge(steps: 1, coarse: coarse)
        default: return nil
        }
    }

    static func step(
        keyCode: UInt16,
        flags: NSEvent.ModifierFlags,
        typing: Bool,
        showsDAC: Bool,
        window: VolumeArrowKeyWindow,
        menuTracking: Bool,
        stepperFocused: Bool = false,
        showsRemote: Bool = false,
        remoteLoaded: Bool = true,
        diagnosticHold: Bool = false,
        hasAttachedSheet: Bool = false,
        textInputActive: Bool = false
    ) -> Int? {
        guard let result = nudge(
            keyCode: keyCode,
            flags: flags,
            typing: typing,
            showsDAC: showsDAC,
            window: window,
            menuTracking: menuTracking,
            stepperFocused: stepperFocused,
            showsRemote: showsRemote,
            remoteLoaded: remoteLoaded,
            diagnosticHold: diagnosticHold,
            hasAttachedSheet: hasAttachedSheet,
            textInputActive: textInputActive
        ), !result.coarse else { return nil }
        return result.steps
    }
}

extension VolumeArrowKeyFocus {
    func bind(_ session: StreamSession) {
        handleArrow = { [weak self, weak session] keyCode, flags in
            guard let self, let session else { return false }
            let keyWindow = NSApp?.keyWindow
            let window = window
            let hasSheet = TextEntryFocus.hasActiveSheet(in: keyWindow)
            let textFirstResponder = TextEntryFocus.isAppKitTextEditing(in: keyWindow)
            guard let nudge = VolumeArrowKeyGate.nudge(
                keyCode: keyCode,
                flags: flags,
                typing: TextEntryFocus.shared.isTyping(in: keyWindow),
                showsDAC: session.showsDAC && !session.volume.isDoPSoftwareVolumeLocked,
                window: window,
                menuTracking: menuTracking,
                stepperFocused: stepperFocused,
                showsRemote: session.showsRemoteRendererVolume,
                remoteLoaded: session.volume.remoteRendererVolumeLoaded,
                diagnosticHold: session.diagnostics.bitExactDiagnosticActive,
                hasAttachedSheet: hasSheet,
                textInputActive: textFirstResponder
            ) else { return false }
            session.volume.nudgeOutputVolume(nudge.steps, coarse: nudge.coarse)
            return true
        }
    }
}
