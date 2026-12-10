import AppKit
import Foundation
import Synchronization

/// NSEvent monitor tokens are untyped `Any`.
private struct EventMonitorToken: @unchecked Sendable {
    let monitor: Any?

    init(_ monitor: Any?) {
        self.monitor = monitor
    }
}

/// Thread-safe, `nonisolated deinit`-safe teardown bag for `@MainActor` controllers and models.
final nonisolated class DeinitTeardownBag: Sendable {
    private struct ObserverEntry: Sendable {
        let center: NotificationCenter
        nonisolated(unsafe) let token: NSObjectProtocol
    }

    private struct State: Sendable {
        var tasks: [String: Task<Void, Never>] = [:]
        nonisolated(unsafe) var workItems: [String: DispatchWorkItem] = [:]
        nonisolated(unsafe) var timers: [String: Timer] = [:]
        var observers: [ObserverEntry] = []
        var eventMonitors: [String: EventMonitorToken] = [:]
        var customOrder: [String] = []
        var customHooks: [String: @Sendable () -> Void] = [:]
    }

    private let state = Mutex(State())

    init() {}

    deinit {
        tearDown()
    }

    func task(forKey key: String) -> Task<Void, Never>? {
        state.withLock { $0.tasks[key] }
    }

    /// Stores `task` without cancelling any prior task in `key` (for `@MainActor` property mirrors).
    func storeTask(_ task: Task<Void, Never>?, forKey key: String) {
        state.withLock { $0.tasks[key] = task }
    }

    /// Replaces `key` with `task` and cancels any previous task outside the lock.
    func replaceTask(_ task: Task<Void, Never>?, forKey key: String) {
        let previous = state.withLock { current -> Task<Void, Never>? in
            let old = current.tasks[key]
            current.tasks[key] = task
            return old
        }
        previous?.cancel()
    }

    func cancelTask(forKey key: String) {
        replaceTask(nil, forKey: key)
    }

    func cancelAllTasks() {
        let detached = state.withLock { current -> [Task<Void, Never>] in
            let values = Array(current.tasks.values)
            current.tasks.removeAll()
            return values
        }
        for task in detached {
            task.cancel()
        }
    }

    func replaceWorkItem(_ item: DispatchWorkItem?, forKey key: String, cancelPrevious: Bool = true) {
        let cancel = state.withLock { current -> (@Sendable () -> Void)? in
            let old = current.workItems[key]
            current.workItems[key] = item
            guard cancelPrevious, let old else { return nil }
            nonisolated(unsafe) let boxed = old
            return { boxed.cancel() }
        }
        cancel?()
    }

    func setTimer(_ timer: Timer?, forKey key: String, invalidatePrevious: Bool = true) {
        let invalidate = state.withLock { current -> (@Sendable () -> Void)? in
            let old = current.timers[key]
            current.timers[key] = timer
            guard invalidatePrevious, let old, old !== timer else { return nil }
            nonisolated(unsafe) let boxed = old
            return { Self.invalidateTimerOnMain(boxed) }
        }
        invalidate?()
    }

    var hasObservers: Bool {
        state.withLock { !$0.observers.isEmpty }
    }

    func addObserver(_ token: NSObjectProtocol, center: NotificationCenter = .default) {
        nonisolated(unsafe) let boxedToken = token
        state.withLock {
            $0.observers.append(ObserverEntry(center: center, token: boxedToken))
        }
    }

    func setEventMonitor(_ monitor: Any?, forKey key: String = "default") {
        nonisolated(unsafe) let nextMonitor = monitor
        let previous = state.withLock { current -> EventMonitorToken in
            let old = current.eventMonitors[key] ?? EventMonitorToken(nil)
            current.eventMonitors[key] = EventMonitorToken(nextMonitor)
            return old
        }
        if let previous = previous.monitor {
            Self.removeEventMonitorOnMain(previous)
        }
    }

    func hasCustomTeardown(forKey key: String) -> Bool {
        state.withLock { $0.customHooks[key] != nil }
    }

    func setCustomTeardown(
        forKey key: String,
        runPrevious: Bool = true,
        _ action: (@Sendable () -> Void)?
    ) {
        let previous = state.withLock { current -> (@Sendable () -> Void)? in
            let old = current.customHooks[key]
            if let action {
                if old == nil {
                    current.customOrder.append(key)
                }
                current.customHooks[key] = action
            } else {
                current.customHooks.removeValue(forKey: key)
                current.customOrder.removeAll { $0 == key }
            }
            return old
        }
        if runPrevious {
            previous?()
        }
    }

    func tearDown() {
        let detached = state.withLock { current -> State in
            defer { current = State() }
            return current
        }
        for task in detached.tasks.values {
            task.cancel()
        }
        for item in detached.workItems.values {
            item.cancel()
        }
        for timer in detached.timers.values {
            Self.invalidateTimerOnMain(timer)
        }
        for entry in detached.observers {
            entry.center.removeObserver(entry.token)
        }
        for monitor in detached.eventMonitors.values {
            if let monitor = monitor.monitor {
                Self.removeEventMonitorOnMain(monitor)
            }
        }
        for key in detached.customOrder {
            detached.customHooks[key]?()
        }
    }

    private static func invalidateTimerOnMain(_ timer: Timer) {
        if Thread.isMainThread {
            timer.invalidate()
        } else {
            nonisolated(unsafe) let boxed = timer
            DispatchQueue.main.async {
                boxed.invalidate()
            }
        }
    }

    private static func removeEventMonitorOnMain(_ monitor: Any) {
        if Thread.isMainThread {
            NSEvent.removeMonitor(monitor)
        } else {
            nonisolated(unsafe) let boxed = monitor
            DispatchQueue.main.async {
                NSEvent.removeMonitor(boxed)
            }
        }
    }
}
