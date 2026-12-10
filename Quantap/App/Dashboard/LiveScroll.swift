import AppKit
import Foundation

@MainActor
enum LiveScroll {
    nonisolated static let didChange = Notification.Name("QuantapLiveScrollDidChange")
    private(set) static var isActive = false
    static var onTrackChangeEnded: (() -> Void)?
    static var allowsLayout: Bool {
        !isActive
    }

    static var allowsPaint: Bool {
        !paintPaused
    }

    private static var paintPaused = false
    private static var started = false
    private static var eventMonitor: Any?
    private static var endTask: Task<Void, Never>?
    private static var watchdogTask: Task<Void, Never>?
    private static var gate = LiveScrollGate()
    private static let runtime = Runtime()

    static func start() {
        guard !started else { return }
        started = true
        runtime.install()
        eventMonitor = NSEvent.addLocalMonitorForEvents(
            matching: [.leftMouseDown, .leftMouseDragged, .leftMouseUp, .rightMouseDown, .rightMouseUp, .scrollWheel]
        ) { event in
            MainActor.assumeIsolated {
                switch event.type {
                case .leftMouseDown, .rightMouseDown:
                    apply(.pointerDown(LiveScrollHit.pointerKind(event)))
                case .leftMouseDragged:
                    if LiveScrollHit.isTextSelection(event) {
                        apply(.pointerDown(.textOrChrome))
                    }
                case .leftMouseUp, .rightMouseUp:
                    apply(.pointerUp)
                case .scrollWheel:
                    handleScrollWheel(event)
                default:
                    break
                }
            }
            return event
        }
    }

    static func stop() {
        if let monitor = eventMonitor {
            NSEvent.removeMonitor(monitor)
            eventMonitor = nil
        }
        if started {
            NotificationCenter.default.removeObserver(runtime)
            started = false
        }
        endTask?.cancel()
        endTask = nil
        watchdogTask?.cancel()
        watchdogTask = nil
        trackChangeEndTask?.cancel()
        trackChangeEndTask = nil
        gate = LiveScrollGate()
        let changed = isActive || paintPaused
        isActive = false
        paintPaused = false
        if changed {
            NotificationCenter.default.post(name: didChange, object: nil)
        }
    }

    static func pauseForTrackChange() {
        apply(.trackChangeBegan)
        scheduleTrackChangeEnd()
    }

    static func handleScrollWheel(_ event: NSEvent) {
        let phase = event.phase
        let momentum = event.momentumPhase
        let discrete = phase.isEmpty && momentum.isEmpty
        let moving = phase.contains(.began) || phase.contains(.changed)
            || momentum.contains(.began) || momentum.contains(.changed)
        let finished = (phase.contains(.ended) || phase.contains(.cancelled)
            || momentum.contains(.ended) || momentum.contains(.cancelled))
            && !moving
        if discrete || moving {
            apply(.wheelBegan)
        }
        if discrete || finished {
            apply(.wheelEnded)
        }
    }

    fileprivate static func apply(_ event: LiveScrollGate.Event) {
        let now = ProcessInfo.processInfo.systemUptime
        if event == .watchdog, NSEvent.pressedMouseButtons & 1 == 0 {
            gate.handle(.pointerAbandoned, now: now)
        }
        gate.handle(event, now: now)
        syncFromGate(now: now)
    }

    private static func syncFromGate(now: TimeInterval) {
        let paintChanged = paintPaused != gate.pausesPaint
        paintPaused = gate.pausesPaint
        if gate.isFrozen {
            endTask?.cancel()
            endTask = nil
            if !isActive {
                isActive = true
                NotificationCenter.default.post(name: didChange, object: nil)
            } else if paintChanged {
                NotificationCenter.default.post(name: didChange, object: nil)
            }
            if gate.needsIdleWatchdog {
                scheduleWatchdog()
            } else {
                watchdogTask?.cancel()
                watchdogTask = nil
            }
            return
        }
        if paintChanged {
            NotificationCenter.default.post(name: didChange, object: nil)
        }
        watchdogTask?.cancel()
        watchdogTask = nil
        guard isActive else { return }
        scheduleScrollIdle()
    }

    private static func scheduleWatchdog() {
        armWait(&watchdogTask, timeoutNs: HostWait.nanoseconds(.liveScrollWatchdog)) {
            apply(.watchdog)
        }
    }

    private static var trackChangeEndTask: Task<Void, Never>?

    private static func finishIdleIfQuiet() {
        guard !gate.isFrozen, isActive else { return }
        endTask?.cancel()
        endTask = nil
        isActive = false
        onTrackChangeEnded?()
        NotificationCenter.default.post(name: didChange, object: nil)
    }

    private static func scheduleScrollIdle() {
        armWait(&endTask, timeoutNs: HostWait.nanoseconds(.liveScrollIdle)) {
            finishIdleIfQuiet()
        }
    }

    private static func scheduleTrackChangeEnd() {
        armWait(&trackChangeEndTask, timeoutNs: HostWait.nanoseconds(.liveScrollTrackChange)) {
            apply(.trackChangeEnded)
            finishIdleIfQuiet()
        }
    }

    private static func armWait(
        _ slot: inout Task<Void, Never>?,
        timeoutNs: UInt64,
        work: @escaping @MainActor () -> Void
    ) {
        slot?.cancel()
        slot = Task { @MainActor in
            let result = await SessionExecutionControl.active.wait(timeout: timeoutNs)
            if result == .cancelled { return }
            work()
        }
    }

    final class Runtime: NSObject {
        func install() {
            let nc = NotificationCenter.default
            nc.addObserver(self, selector: #selector(liveWillStart), name: NSScrollView.willStartLiveScrollNotification, object: nil)
            nc.addObserver(self, selector: #selector(liveDidScroll), name: NSScrollView.didLiveScrollNotification, object: nil)
            nc.addObserver(self, selector: #selector(liveDidEnd), name: NSScrollView.didEndLiveScrollNotification, object: nil)
            nc.addObserver(self, selector: #selector(resign), name: NSApplication.didResignActiveNotification, object: nil)
            nc.addObserver(self, selector: #selector(pointerAbandoned), name: NSWindow.didResignKeyNotification, object: nil)
            nc.addObserver(self, selector: #selector(pointerAbandoned), name: NSWindow.willBeginSheetNotification, object: nil)
            nc.addObserver(self, selector: #selector(menuBegan), name: NSMenu.didBeginTrackingNotification, object: nil)
            nc.addObserver(self, selector: #selector(menuEnded), name: NSMenu.didEndTrackingNotification, object: nil)
        }

        @objc private func menuBegan(_: Notification) {
            MainActor.assumeIsolated { LiveScroll.apply(.menuBegan) }
        }

        @objc private func menuEnded(_: Notification) {
            MainActor.assumeIsolated { LiveScroll.apply(.menuEnded) }
        }

        @objc private func liveWillStart(_: Notification) {
            MainActor.assumeIsolated { LiveScroll.apply(.liveWillStart) }
        }

        @objc private func liveDidScroll(_: Notification) {
            MainActor.assumeIsolated { LiveScroll.apply(.liveDidScroll) }
        }

        @objc private func liveDidEnd(_: Notification) {
            MainActor.assumeIsolated { LiveScroll.apply(.liveDidEnd) }
        }

        @objc private func resign(_: Notification) {
            MainActor.assumeIsolated { LiveScroll.apply(.resign) }
        }

        @objc private func pointerAbandoned(_: Notification) {
            MainActor.assumeIsolated { LiveScroll.apply(.pointerAbandoned) }
        }
    }
}
