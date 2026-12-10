import AppKit
import Foundation

struct LiveScrollGate {
    static var scrollIdleDelay: TimeInterval {
        HostWait.seconds(.liveScrollIdle)
    }

    static var liveIdleTimeout: TimeInterval {
        HostWait.seconds(.liveScrollWatchdog)
    }

    static var trackChangeFreezeSeconds: TimeInterval {
        HostWait.seconds(.liveScrollTrackChange)
    }

    private(set) var isFrozen = false
    private(set) var pausesPaint = false
    private(set) var needsIdleWatchdog = false

    private var pointerDown = false
    private var controlDown = false
    private var scrollerDrag = false
    private var wheelTracking = false
    private var liveSession = false
    private var menuTracking = false
    private var trackChange = false
    private var programmaticDepth = 0
    private var lastLiveActivity: TimeInterval = 0

    enum Pointer: Equatable, CaseIterable {
        case textOrChrome
        case scroller
        case control
    }

    enum Event: Equatable {
        case beginProgrammatic
        case endProgrammatic
        case pointerDown(Pointer)
        case pointerUp
        case pointerAbandoned
        case wheelBegan
        case wheelEnded
        case liveWillStart
        case liveDidScroll
        case liveDidEnd
        case menuBegan
        case menuEnded
        case trackChangeBegan
        case trackChangeEnded
        case watchdog
        case resign
    }

    mutating func handle(_ event: Event, now: TimeInterval) {
        switch event {
        case .beginProgrammatic:
            programmaticDepth += 1
        case .endProgrammatic:
            programmaticDepth = max(0, programmaticDepth - 1)
        case .pointerDown(let kind):
            switch kind {
            case .control:
                controlDown = true
            case .scroller:
                scrollerDrag = true
                lastLiveActivity = now
            case .textOrChrome:
                pointerDown = true
            }
        case .pointerUp, .pointerAbandoned:
            pointerDown = false
            controlDown = false
            scrollerDrag = false
        case .wheelBegan:
            guard programmaticDepth == 0 else { break }
            wheelTracking = true
            lastLiveActivity = now
        case .wheelEnded:
            wheelTracking = false
            lastLiveActivity = now
        case .liveWillStart:
            guard mayOpenLiveSession() else { break }
            liveSession = true
            lastLiveActivity = now
        case .liveDidScroll:
            guard liveSession else { break }
            lastLiveActivity = now
        case .liveDidEnd:
            liveSession = false
            wheelTracking = false
            scrollerDrag = false
        case .menuBegan:
            menuTracking = true
        case .menuEnded:
            menuTracking = false
        case .trackChangeBegan:
            trackChange = true
            lastLiveActivity = now
        case .trackChangeEnded:
            trackChange = false
        case .watchdog:
            if pointerDown { break }
            if now - lastLiveActivity < Self.liveIdleTimeout { break }
            liveSession = false
            wheelTracking = false
            scrollerDrag = false
        case .resign:
            pointerDown = false
            controlDown = false
            scrollerDrag = false
            wheelTracking = false
            liveSession = false
            menuTracking = false
            trackChange = false
        }
        isFrozen = pointerDown || scrollerDrag || wheelTracking || liveSession
            || menuTracking || trackChange
        pausesPaint = isFrozen || controlDown
        needsIdleWatchdog = isFrozen
    }

    private func mayOpenLiveSession() -> Bool {
        scrollerDrag || wheelTracking
    }
}

@MainActor
enum LiveScrollHit {
    static func pointerKind(_ event: NSEvent) -> LiveScrollGate.Pointer {
        guard let content = event.window?.contentView else { return .textOrChrome }
        let point = content.convert(event.locationInWindow, from: nil)
        guard let hit = content.hitTest(point) else { return .textOrChrome }
        return pointerKind(hit)
    }

    static func pointerKind(_ view: NSView) -> LiveScrollGate.Pointer {
        if isScroller(view) { return .scroller }
        if isControl(view) { return .control }
        return .textOrChrome
    }

    static func isInteractiveControl(_ event: NSEvent) -> Bool {
        pointerKind(event) == .control
    }

    static func isInteractiveControl(_ view: NSView) -> Bool {
        pointerKind(view) == .control
    }

    static func isTextSelection(_ event: NSEvent) -> Bool {
        guard let content = event.window?.contentView else { return false }
        let point = content.convert(event.locationInWindow, from: nil)
        guard let hit = content.hitTest(point) else { return false }
        return isTextSelection(hit)
    }

    static func isTextSelection(_ view: NSView) -> Bool {
        var current: NSView? = view
        while let node = current {
            if node is NSTextView { return true }
            if node is NSTextField { return true }
            switch node.accessibilityRole() {
            case .staticText, .textArea, .textField:
                return true
            default:
                break
            }
            if node is NSScroller { return false }
            current = node.superview
        }
        return false
    }

    static func isScroller(_ view: NSView) -> Bool {
        var current: NSView? = view
        while let node = current {
            if node is NSScroller { return true }
            current = node.superview
        }
        return false
    }

    private static func isControl(_ view: NSView) -> Bool {
        var current: NSView? = view
        while let node = current {
            if node is NSTextView { return false }
            if let field = node as? NSTextField, field.isSelectable || field.isEditable {
                return false
            }
            if node is NSScroller { break }
            if node is NSControl, !(node is NSTextField) { return true }
            if isControlRole(node) { return true }
            current = node.superview
        }
        return false
    }

    private static func isControlRole(_ view: NSView) -> Bool {
        switch view.accessibilityRole() {
        case .button, .checkBox, .radioButton, .popUpButton, .slider, .incrementor, .tabGroup, .comboBox, .disclosureTriangle: true
        default: false
        }
    }
}
