import Foundation
import Synchronization

@MainActor
final class SessionExecutionControl {
    /// `nonisolated` because the underlying C loop API is thread-safe for off-main callers.
    nonisolated static let sharedLoop = SessionExecutionControlLoop(manual: QuantapLog.isRunningUnderXCTest)
    static let shared = SessionExecutionControl(loop: sharedLoop, manual: QuantapLog.isRunningUnderXCTest)

    nonisolated static let activeLoopOverride = Mutex<SessionExecutionControlLoop?>(nil)
    static var activeOverride: SessionExecutionControl?

    nonisolated static var activeLoop: SessionExecutionControlLoop {
        activeLoopOverride.withLock { $0 } ?? sharedLoop
    }

    static var active: SessionExecutionControl {
        activeOverride ?? shared
    }

    let loop: SessionExecutionControlLoop
    let isManual: Bool
    private let notifyToken: UInt
    var nextToken: UInt64 = 0
    private var waiting: [UInt64: CheckedContinuation<QuantapControlCompletion, Never>] = [:]
    var finished: [UInt64: QuantapControlCompletion] = [:]
    var onMainNudge: (@MainActor () -> Void)?

    convenience init(manual: Bool, virtualClock: Bool = false) {
        self.init(loop: SessionExecutionControlLoop(manual: manual, virtualClock: virtualClock), manual: manual)
    }

    init(loop: SessionExecutionControlLoop, manual: Bool) {
        isManual = manual
        self.loop = loop
        notifyToken = manual ? 0 : CBridgeTokenRegistry.allocate()
        if notifyToken != 0 {
            CBridgeTokenRegistry.bind(notifyToken, to: self)
            loop.setMainNotify(SessionExecutionControlNotify.main, owner: CBridgeTokenRegistry.rawContext(notifyToken))
        }
    }

    deinit {
        if notifyToken != 0 {
            CBridgeTokenRegistry.unregister(notifyToken)
        }
    }

    func step(_ run: SessionExecutionRun) async -> Int32 {
        for _ in 0..<8 {
            let outcome = await postedStep(run)
            if !outcome.refused {
                return outcome.status
            }
            await Task.yield()
        }
        return Int32(quantapControlWaitRefused)
    }

    enum WaitResult: Equatable, Sendable {
        case ready
        case timedOut
        case cancelled
    }

    func waitPipeModeSource(onToken: ((UInt64) -> Void)? = nil) async -> WaitResult {
        if Task.isCancelled { return .cancelled }
        nextToken &+= 1
        let token = nextToken
        onToken?(token)
        let done: QuantapControlCompletion = if isManual {
            await manualPostedWait(token: token) { loop.postPipeModeSourceWait(token: $0) }
        } else {
            await threadedPostedWait(token: token) { loop.postPipeModeSourceWait(token: $0) }
        }
        switch done.status {
        case Int32(quantapControlWaitReady): return .ready
        case Int32(quantapControlWaitCancelled): return .cancelled
        case Int32(quantapControlWaitRefused):
            assertionFailure("SessionExecutionControl: control-loop wait table full")
            return .timedOut
        default: return .timedOut
        }
    }

    /// `period == 0` disables polling and waits until `timeout` or `signalWait`.
    func wait(
        timeout: UInt64,
        every period: UInt64 = 0,
        until poll: (@Sendable () -> Bool)? = nil,
        onToken: ((UInt64) -> Void)? = nil
    ) async -> WaitResult {
        if Task.isCancelled { return .cancelled }
        nextToken &+= 1
        let token = nextToken
        onToken?(token)
        let box = SessionExecutionControlWaitBox(poll)
        let done: QuantapControlCompletion = if isManual {
            await manualWait(box, period: period, timeout: timeout, token: token)
        } else {
            await threadedWait(box, period: period, timeout: timeout, token: token)
        }
        switch done.status {
        case Int32(quantapControlWaitReady): return .ready
        case Int32(quantapControlWaitCancelled): return .cancelled
        case Int32(quantapControlWaitRefused):
            assertionFailure("SessionExecutionControl: control-loop wait table full")
            return await Self.callerWait(timeout: timeout, every: period, until: poll)
        default: return .timedOut
        }
    }

    func sleep(nanoseconds: UInt64) async -> CancelledWait.Step {
        await wait(timeout: nanoseconds) == .cancelled ? .stop : .proceed
    }

    func awaitDACTicket(_ ticket: UInt64, timeout: UInt64 = 5_000_000_000) async -> WaitResult {
        guard ticket != 0 else { return .ready }
        let loopBits = loop.controlLoopRef.map { UInt(bitPattern: $0) } ?? 0
        return await wait(timeout: timeout, every: 500_000) {
            guard let loopRef = OpaquePointer(bitPattern: loopBits) else { return false }
            return DACControlSnapshotDoor.ticketDone(ticket, loop: loopRef)
        }
    }

    private func threadedPostedWait(
        token: UInt64,
        post: (UInt64) -> Bool
    ) async -> QuantapControlCompletion {
        let loop = loop
        return await withTaskCancellationHandler {
            await withCheckedContinuation { continuation in
                waiting[token] = continuation
                guard post(token) else {
                    waiting[token] = nil
                    continuation.resume(returning: Self.completion(status: Int32(quantapControlWaitRefused)))
                    return
                }
                if Task.isCancelled { _ = loop.cancelWait(token: token) }
            }
        } onCancel: {
            _ = loop.cancelWait(token: token)
        }
    }

    private static func manualAdvanceNs() -> UInt64 {
        quantap_control_manual_advance_ns()
    }

    private static func manualIdleSleepNs() -> UInt64 {
        quantap_control_manual_idle_sleep_ns()
    }

    private func manualPostedWait(
        token: UInt64,
        post: (UInt64) -> Bool
    ) async -> QuantapControlCompletion {
        guard post(token) else {
            return Self.completion(status: Int32(quantapControlWaitRefused))
        }
        var cancelPosted = false
        while true {
            _ = loop.pump()
            drainCompletions()
            if let done = finished.removeValue(forKey: token) { return done }
            if Task.isCancelled {
                if !cancelPosted { cancelPosted = loop.cancelWait(token: token) }
                await Task.yield()
                continue
            }
            if loop.advance(nanoseconds: Self.manualAdvanceNs()) {
                await Task.yield()
            } else {
                // Manual loop has no thread to wake us; idle until the next pump.
                try? await Task.sleep(nanoseconds: Self.manualIdleSleepNs())
            }
        }
    }

    private func threadedWait(
        _ box: SessionExecutionControlWaitBox,
        period: UInt64,
        timeout: UInt64,
        token: UInt64
    ) async -> QuantapControlCompletion {
        let loop = loop
        return await withTaskCancellationHandler {
            await withCheckedContinuation { continuation in
                waiting[token] = continuation
                guard loop.postWait(box, period: period, timeout: timeout, token: token) else {
                    waiting[token] = nil
                    continuation.resume(returning: Self.completion(status: Int32(quantapControlWaitRefused)))
                    return
                }
                // Re-cancel if Task cancellation raced ahead of postWait.
                if Task.isCancelled { _ = loop.cancelWait(token: token) }
            }
        } onCancel: {
            _ = loop.cancelWait(token: token)
        }
    }

    private func manualWait(
        _ box: SessionExecutionControlWaitBox,
        period: UInt64,
        timeout: UInt64,
        token: UInt64
    ) async -> QuantapControlCompletion {
        guard loop.postWait(box, period: period, timeout: timeout, token: token) else {
            return Self.completion(status: Int32(quantapControlWaitRefused))
        }
        let stepNs = period == 0 ? timeout : min(period, timeout)
        var cancelPosted = false
        while true {
            _ = loop.pump()
            drainCompletions()
            if let done = finished.removeValue(forKey: token) { return done }
            if Task.isCancelled {
                if !cancelPosted { cancelPosted = loop.cancelWait(token: token) }
                await Task.yield()
                continue
            }
            if loop.advance(nanoseconds: stepNs) {
                await Task.yield()
            } else {
                // Manual loop has no thread to wake us; idle until the next pump.
                try? await Task.sleep(nanoseconds: quantap_control_manual_sleep_ns(stepNs))
            }
        }
    }

    private static func callerWait(
        timeout: UInt64,
        every period: UInt64,
        until poll: (@Sendable () -> Bool)?
    ) async -> WaitResult {
        let start = DispatchTime.now().uptimeNanoseconds
        while true {
            if let poll, poll() { return .ready }
            let elapsed = DispatchTime.now().uptimeNanoseconds &- start
            if elapsed >= timeout { return .timedOut }
            let step = min(period == 0 ? timeout : period, timeout - elapsed)
            if await CancelledWait.sleep(nanoseconds: step) == .stop { return .cancelled }
        }
    }

    static func completion(status: Int32) -> QuantapControlCompletion {
        var out = QuantapControlCompletion()
        out.status = status
        return out
    }

    /// Retries live in `step`. A refused post stays off Main; a posted step with no
    /// completion still runs the handle here.
    private func postedStep(_ run: SessionExecutionRun) async -> (status: Int32, refused: Bool) {
        nextToken &+= 1
        let token = nextToken
        if isManual {
            guard loop.postStep(run, token: token) else {
                return (Int32(quantapControlWaitRefused), true)
            }
            _ = loop.pump()
            drainCompletions()
            if let done = finished.removeValue(forKey: token) {
                return (done.status, false)
            }
            return (run.step(), false)
        }
        let done: QuantapControlCompletion = await withCheckedContinuation { continuation in
            waiting[token] = continuation
            if !loop.postStep(run, token: token) {
                waiting[token] = nil
                continuation.resume(returning: Self.completion(status: Int32(quantapControlWaitRefused)))
            }
        }
        let refused = done.status == Int32(quantapControlWaitRefused)
        return (done.status, refused)
    }

    func perform(
        post: (UInt64) -> Bool,
        fallback: () -> QuantapControlCompletion
    ) async -> QuantapControlCompletion {
        nextToken &+= 1
        let token = nextToken
        if isManual {
            guard post(token) else { return fallback() }
            _ = loop.pump()
            drainCompletions()
            return finished.removeValue(forKey: token) ?? fallback()
        }
        return await withCheckedContinuation { continuation in
            waiting[token] = continuation
            if !post(token) {
                waiting[token] = nil
                continuation.resume(returning: fallback())
            }
        }
    }

    func drainCompletions() {
        while let done = loop.takeCompletion() {
            if let continuation = waiting.removeValue(forKey: done.token) {
                continuation.resume(returning: done)
            } else {
                finished[done.token] = done
            }
        }
    }
}

/// Token-registered at post time and released via `CBridgeTokenRegistry.releaseCallback`.
final class SessionExecutionControlRunBox: Sendable {
    let body: @Sendable () -> Int32

    init(_ body: @escaping @Sendable () -> Int32) {
        self.body = body
    }

    static let trampoline: @convention(c) (UnsafeMutableRawPointer?) -> Int32 = { ctx in
        CBridgeTokenRegistry.lookup(ctx, as: SessionExecutionControlRunBox.self)?.body() ?? 0
    }
}

/// Token-registered at post time, borrowed per poll, and released once via `CBridgeTokenRegistry.releaseCallback`.
final class SessionExecutionControlWaitBox: Sendable {
    let poll: (@Sendable () -> Bool)?

    init(_ poll: (@Sendable () -> Bool)?) {
        self.poll = poll
    }

    static let pollTrampoline: @convention(c) (UnsafeMutableRawPointer?) -> Int32 = { ctx in
        guard let box = CBridgeTokenRegistry.lookup(ctx, as: SessionExecutionControlWaitBox.self) else {
            return 0
        }
        return box.poll?() == true ? 1 : 0
    }
}

/// Runs on Main from the dispatch queue; the loop thread only enqueues it.
enum SessionExecutionControlNotify {
    static let main: @convention(c) (UnsafeMutableRawPointer?) -> Void = { ctx in
        let token = ctx.map { UInt(bitPattern: $0) } ?? 0
        MainActor.assumeIsolated {
            guard let owner = CBridgeTokenRegistry.lookup(token, as: SessionExecutionControl.self) else {
                return
            }
            owner.drainCompletions()
            owner.onMainNudge?()
        }
    }
}
