import AppKit
import Foundation
import Synchronization

/// Thread-safe, `nonisolated deinit`-safe teardown bag for `@MainActor` controllers and models.
final nonisolated class DeinitTeardownBag: Sendable {
    private struct ObserverEntry: Sendable {
        let center: NotificationCenter
        let token: UncheckedSendableBox<NSObjectProtocol>
    }

    private struct State: Sendable {
        var tasks: [String: Task<Void, Never>] = [:]
        var workItems: [String: UncheckedSendableBox<DispatchWorkItem>] = [:]
        var timers: [String: UncheckedSendableBox<Timer>] = [:]
        var observers: [ObserverEntry] = []
        var keyedObserverKeys: Set<String> = []
        var eventMonitors: [String: UncheckedSendableBox<Any?>] = [:]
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

    @MainActor
    func replaceDetachedTask<T: Sendable>(
        forKey key: String,
        priority: TaskPriority = .userInitiated,
        work: @escaping @Sendable () -> T,
        onCancelled: (@MainActor (T) -> Void)? = nil,
        onComplete: @escaping @MainActor (T) -> Void
    ) {
        let task = Task { @MainActor in
            let value = await runDetachedCancellable(priority: priority, work)
            if Task.isCancelled {
                onCancelled?(value)
                return
            }
            onComplete(value)
        }
        replaceTask(task, forKey: key)
    }

    @MainActor
    func replaceDetachedThrowingTask<T: Sendable>(
        forKey key: String,
        priority: TaskPriority = .userInitiated,
        work: @escaping @Sendable () throws -> T,
        onComplete: @escaping @MainActor (Swift.Result<T, Error>) -> Void
    ) {
        let task = Task { @MainActor in
            let result: Swift.Result<T, Error>
            do {
                result = try await .success(runDetachedCancellableThrowing(priority: priority, work))
            } catch {
                result = .failure(error)
            }
            guard !Task.isCancelled else { return }
            onComplete(result)
        }
        replaceTask(task, forKey: key)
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
            current.workItems[key] = item.map { UncheckedSendableBox($0) }
            guard cancelPrevious, let old else { return nil }
            return { old.value.cancel() }
        }
        cancel?()
    }

    func setTimer(_ timer: Timer?, forKey key: String, invalidatePrevious: Bool = true) {
        let invalidate = state.withLock { current -> (@Sendable () -> Void)? in
            let old = current.timers[key]
            current.timers[key] = timer.map { UncheckedSendableBox($0) }
            guard invalidatePrevious, let old, old.value !== timer else { return nil }
            return { Self.invalidateTimerOnMain(old) }
        }
        invalidate?()
    }

    var hasObservers: Bool {
        state.withLock { !$0.observers.isEmpty || !$0.keyedObserverKeys.isEmpty }
    }

    func addObserver(_ token: NSObjectProtocol, center: NotificationCenter = .default) {
        let boxedToken = UncheckedSendableBox(token)
        state.withLock {
            $0.observers.append(ObserverEntry(center: center, token: boxedToken))
        }
    }

    func replaceObservers(forKey key: String, _ entries: [(token: NSObjectProtocol, center: NotificationCenter)]) {
        let boxed = entries.map { ObserverEntry(center: $0.center, token: UncheckedSendableBox($0.token)) }
        state.withLock {
            if boxed.isEmpty {
                $0.keyedObserverKeys.remove(key)
            } else {
                $0.keyedObserverKeys.insert(key)
            }
        }
        setCustomTeardown(forKey: key, runPrevious: true) {
            for entry in boxed {
                entry.center.removeObserver(entry.token.value)
            }
        }
    }

    func setEventMonitor(_ monitor: Any?, forKey key: String = "default") {
        let nextMonitor = UncheckedSendableBox<Any?>(monitor)
        let previous = state.withLock { current -> UncheckedSendableBox<Any?> in
            let old = current.eventMonitors[key] ?? UncheckedSendableBox(nil)
            current.eventMonitors[key] = nextMonitor
            return old
        }
        if let previous = previous.value {
            Self.removeEventMonitorOnMain(UncheckedSendableBox(previous))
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
            item.value.cancel()
        }
        for timer in detached.timers.values {
            Self.invalidateTimerOnMain(timer)
        }
        for entry in detached.observers {
            entry.center.removeObserver(entry.token.value)
        }
        for monitor in detached.eventMonitors.values {
            if let monitor = monitor.value {
                Self.removeEventMonitorOnMain(UncheckedSendableBox(monitor))
            }
        }
        for key in detached.customOrder {
            detached.customHooks[key]?()
        }
    }

    private static func runOnMain(_ action: @escaping @Sendable () -> Void) {
        if Thread.isMainThread {
            action()
        } else {
            DispatchQueue.main.async(execute: action)
        }
    }

    private static func invalidateTimerOnMain(_ timer: UncheckedSendableBox<Timer>) {
        runOnMain { timer.value.invalidate() }
    }

    private static func removeEventMonitorOnMain(_ monitor: UncheckedSendableBox<Any>) {
        runOnMain { NSEvent.removeMonitor(monitor.value) }
    }
}

@MainActor
final class LatestTask {
    struct Token: Sendable {
        fileprivate let generation: UInt64
    }

    private weak var bag: DeinitTeardownBag?
    private let key: String
    private var generation: UInt64 = 0

    init(bag: DeinitTeardownBag, key: String) {
        self.bag = bag
        self.key = key
    }

    var isRunning: Bool {
        bag?.task(forKey: key) != nil
    }

    func isCurrent(_ token: Token) -> Bool {
        !Task.isCancelled && generation == token.generation
    }

    @discardableResult
    func run(
        priority: TaskPriority? = nil,
        _ operation: @escaping @MainActor (Token) async -> Void
    ) -> Task<Void, Never> {
        generation &+= 1
        let token = Token(generation: generation)
        let task = Task(priority: priority) { @MainActor [weak self] in
            await operation(token)
            guard let self, generation == token.generation else { return }
            bag?.storeTask(nil, forKey: key)
        }
        bag?.replaceTask(task, forKey: key)
        return task
    }

    func cancel() {
        generation &+= 1
        bag?.cancelTask(forKey: key)
    }

    func join() async {
        guard let task = bag?.task(forKey: key) else { return }
        await task.value
    }
}

/// Selector-based `@MainActor` observer for main-thread notifications; callers must remove via `center.removeObserver(_:)`.
@MainActor
final class MainNotificationObserver: NSObject {
    private let handler: (Notification) -> Void

    init(
        name: Notification.Name,
        object: Any? = nil,
        center: NotificationCenter = .default,
        handler: @escaping (Notification) -> Void
    ) {
        self.handler = handler
        super.init()
        center.addObserver(self, selector: #selector(handle(_:)), name: name, object: object)
    }

    @objc private func handle(_ note: Notification) {
        dispatchPrecondition(condition: .onQueue(.main))
        handler(note)
    }
}

/// Selector-based `@MainActor` timer target; avoids `Timer` closure `assumeIsolated` boilerplate.
@MainActor
final class MainTimerTarget: NSObject {
    private let handler: () -> Void

    init(_ handler: @escaping () -> Void) {
        self.handler = handler
        super.init()
    }

    @objc func fire(_: Timer) {
        handler()
    }
}
