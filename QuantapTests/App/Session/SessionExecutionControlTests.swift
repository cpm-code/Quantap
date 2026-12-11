import AppKit
@testable import Quantap
import Testing

/// Step-machine segments on the C++ control loop: manual pump and the threaded nudge.
@MainActor
final class SessionExecutionControlTests {
    private func beginApplyWake() -> SessionExecutionRun {
        let run = SessionExecutionRun()
        var plan = QuantapGridHuntApplyWakePlan()
        plan.count = 1
        plan.ops.0 = Int32(quantapGridHuntApplyWakeOpTickProveRelease)
        #expect(run.begin(kind: Int32(quantapSessionExecutionPlanGridHuntApplyWake), plan: plan))
        return run
    }

    @Test func manualControlStepsThroughPumpAndSnapshot() async {
        let control = SessionExecutionControl(manual: true)
        let run = beginApplyWake()
        let first = await control.step(run)
        #expect(first == Int32(quantapSessionExecRunFinished))
        #expect(run.shared.pointee.pipeModeEffect.pendingStep == -1)
        let snapshot = control.loop.snapshot()
        #expect(snapshot.sessionExecutionSteps == 1)
        #expect(snapshot.lastSessionExecutionStatus == Int32(quantapSessionExecRunFinished))
        #expect(control.loop.takeCompletion() == nil)
    }

    @Test func refusedStepStaysOffTheHandle() async {
        let control = SessionExecutionControl(manual: true)
        let run = beginApplyWake()
        var filled = 0
        while control.loop.postStep(run, token: UInt64(filled + 1)) {
            filled += 1
            if filled > 600 { break }
        }
        #expect(filled == 512)
        let status = await control.step(run)
        #expect(status == Int32(quantapControlWaitRefused))
        #expect(control.loop.snapshot().sessionExecutionSteps == 0)
    }

    @Test func threadedControlResumesFromMainNudge() async {
        let control = SessionExecutionControl(manual: false)
        let run = beginApplyWake()
        let first = await control.step(run)
        #expect(first == Int32(quantapSessionExecRunFinished))
        #expect(control.loop.snapshot().sessionExecutionSteps == 1)
    }

    @Test func sharedControlIsManualUnderXCTest() {
        #expect(SessionExecutionControl.shared.isManual)
    }

    @Test func mixClockRequestRunsOnManualPump() async {
        let control = SessionExecutionControl(manual: true)
        let result = await control.mixClockRequest(
            rate: StreamFormat.dvdRate,
            authority: Int32(quantapMixAuthorityNone),
            huntEpoch: 0,
            path: Int32(quantapMixPathDisplayTimer)
        )
        #expect(!(result.didSet))
        #expect(control.loop.snapshot().mixClockDidSet == 0)
    }

    @Test func virtualManualWaitStepsTheClockToTheDeadline() async {
        let control = SessionExecutionControl(manual: true, virtualClock: true)
        let start = control.loop.snapshot().nowNs
        let result = await control.wait(timeout: 90_000_000_000)
        #expect(result == .timedOut)
        #expect(control.loop.snapshot().nowNs &- start >= 90_000_000_000)
        #expect(control.loop.snapshot().waitsPending == 0)
    }

    @Test func virtualManualPollReadyAfterSteps() async {
        let control = SessionExecutionControl(manual: true, virtualClock: true)
        let polls = WaitPollCounter(readyOn: 4)
        let result = await control.wait(timeout: 1_000_000_000, every: 50_000_000) { polls.poll() }
        #expect(result == .ready)
        #expect(polls.count == 4)
    }

    @Test func loopStepsWaitByPumpAndAdvance() {
        let loop = SessionExecutionControlLoop(manual: true, virtualClock: true)
        #expect(loop.postWait(SessionExecutionControlWaitBox(nil), period: 0, timeout: 20, token: 3))
        _ = loop.pump()
        #expect(loop.takeCompletion() == nil)
        #expect(loop.advance(nanoseconds: 20))
        _ = loop.pump()
        let done = loop.takeCompletion()
        #expect(done?.token == 3)
        #expect(done?.status == Int32(quantapControlWaitTimedOut))
    }

    @Test func threadedWaitPollsOffMainUntilReady() async {
        let control = SessionExecutionControl(manual: false)
        let polls = WaitPollCounter(readyOn: 3)
        let result = await control.wait(timeout: 5_000_000_000, every: 1_000_000) { polls.poll() }
        #expect(result == .ready)
        #expect(!(polls.sawMain))
    }

    @Test func threadedWaitEndsOnTaskCancel() async {
        let control = SessionExecutionControl(manual: false)
        let task = Task { @MainActor in await control.wait(timeout: 60_000_000_000) }
        try? await Task.sleep(nanoseconds: 10_000_000)
        task.cancel()
        let result = await task.value
        #expect(result == .cancelled)
        #expect(control.loop.snapshot().waitsPending == 0)
    }

    @Test func manualSleepStopsWhenAlreadyCancelled() async {
        let control = SessionExecutionControl(manual: true)
        let task = Task { @MainActor in
            withUnsafeCurrentTask { $0?.cancel() }
            return await control.sleep(nanoseconds: 60_000_000_000)
        }
        let step = await task.value
        #expect(step == .stop)
    }

    @Test func cancelledWaitSleepsOnLoopTimerAndStopsOnCancel() async {
        let start = DispatchTime.now().uptimeNanoseconds
        let step = await CancelledWait.sleep(nanoseconds: 20_000_000)
        #expect(step == .proceed)
        #expect(DispatchTime.now().uptimeNanoseconds &- start >= 20_000_000)
        let task = Task.detached { await CancelledWait.sleep(nanoseconds: 60_000_000_000) }
        try? await Task.sleep(nanoseconds: 10_000_000)
        task.cancel()
        let cancelled = await task.value
        #expect(cancelled == .stop)
    }

    @Test func awaitDACTicketReadyForZeroTicket() async {
        let control = SessionExecutionControl(manual: true)
        let result = await control.awaitDACTicket(0)
        #expect(result == .ready)
    }

    @Test
    nonisolated func captureHALWorkerRunsInPostOrderOffMain() async {
        let order = WaitPollCounter(readyOn: .max)
        #expect(!(CaptureHALWorker.isCurrent))
        for _ in 0..<3 {
            CaptureHALWorker.async { _ = order.poll() }
        }
        let seen = await withCheckedContinuation { continuation in
            CaptureHALWorker.async {
                continuation.resume(returning: (order.count, CaptureHALWorker.isCurrent, Thread.isMainThread))
            }
        }
        #expect(seen.0 == 3)
        #expect(seen.1)
        #expect(!(seen.2))
        #expect(!(order.sawMain))
    }

    @Test func hostPipeSessionRegistryUnregistersOnStreamSessionDeinit() {
        var deadToken: UInt = 0
        do {
            let ephemeral = StreamSession(preview: .idle)
            deadToken = ephemeral.hostPipeToken
            #expect(deadToken != 0)
            #expect(CBridgeTokenRegistry.lookup(deadToken, as: StreamSession.self) === ephemeral)
        }
        #expect(CBridgeTokenRegistry.lookup(deadToken, as: StreamSession.self) == nil, "deinitialized StreamSession must unregister its HostPipe token so trailing C++ callbacks safely no-op")
    }

    @Test func ephemeralPreviewSessionDeinitPreservesOuterPlayPath() {
        let outer = StreamSession(preview: .idle)
        _ = outer.makeSessionExecutionPlayBindings()
        #expect(quantap_play_path_is_published() == 1)
        do {
            let ephemeral = StreamSession(preview: .idle)
            #expect(ephemeral.isPreview)
        }
        #expect(quantap_play_path_is_published() == 1, "ephemeral preview StreamSession deinit must not wipe outer published play path")
        var snap = QuantapSessionExecutionPlayBindings()
        #expect(quantap_play_path_copy(&snap) == 1)
        #expect(snap.hostSession == outer.hostPipeCommitCtx())
        #expect(snap.engineCtx == outer.hostPipeCommitCtx())
        outer.clearPlayPath()
        #expect(quantap_play_path_is_published() == 0)
    }

    @Test func infoHoverAndLiveScrollStopAreIdempotent() {
        let controller = InfoHoverController()
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 120, height: 40),
            styleMask: [.borderless],
            backing: .buffered,
            defer: true
        )
        let hostView = NSView(frame: NSRect(x: 0, y: 0, width: 80, height: 24))
        window.contentView?.addSubview(hostView)
        controller.schedule(title: "Tip", text: "First hover", from: hostView)
        controller.schedule(title: "Tip", text: "Second hover", from: hostView)
        controller.stop()
        controller.stop()
        #expect(!(controller.isVisible))

        LiveScroll.start()
        LiveScroll.pauseForTrackChange()
        #expect(LiveScroll.isActive)
        LiveScroll.stop()
        #expect(!(LiveScroll.isActive))
        #expect(LiveScroll.allowsPaint)
        LiveScroll.stop()
        LiveScroll.start()
    }

    @Test
    nonisolated func mixHALSelectLoopbackHonorsAllowOnceAndZeroDevice() {
        var ids = QuantapMixHALEngineIds()
        var zeroOut = QuantapMixHALHijackResult()
        #expect(quantap_control_mix_hal_select_loopback(nil, 0, &ids, &zeroOut) == 1)
        #expect(zeroOut.kind == Int32(quantapMixHALHijackMissing))
        #expect(zeroOut.skippedAfterAllow == 0)

        ids.tapBoundOrMinted = 1
        var mintedOut = QuantapMixHALHijackResult()
        #expect(quantap_control_mix_hal_select_loopback(nil, 77, &ids, &mintedOut) == 0)
        #expect(mintedOut.skippedAfterAllow == 1)
        #expect(mintedOut.loopback == 0)

        ids = QuantapMixHALEngineIds()
        ids.tapIOStartArmed = 1
        var armedOut = QuantapMixHALHijackResult()
        #expect(quantap_control_mix_hal_select_loopback(nil, 77, &ids, &armedOut) == 0)
        #expect(armedOut.skippedAfterAllow == 1)
        #expect(armedOut.loopback == 0)
    }
}

/// Counts polls from any thread; ready from the `readyOn`th poll.
private final class WaitPollCounter: @unchecked Sendable {
    private let lock = NSLock()
    private var polls = 0
    private var main = false
    private let readyOn: Int

    init(readyOn: Int) {
        self.readyOn = readyOn
    }

    var count: Int {
        lock.withLock { polls }
    }

    var sawMain: Bool {
        lock.withLock { main }
    }

    func poll() -> Bool {
        lock.withLock {
            polls += 1
            main = main || Thread.isMainThread
            return polls >= readyOn
        }
    }
}
