import AppKit
@testable import Quantap
import XCTest

/// Step-machine segments on the C++ control loop: manual pump and the threaded nudge.
@MainActor
final class SessionExecutionControlTests: XCTestCase {
    private func beginApplyWake() -> SessionExecutionRun {
        let run = SessionExecutionRun()
        var plan = QuantapGridHuntApplyWakePlan()
        plan.count = 1
        plan.ops.0 = Int32(quantapGridHuntApplyWakeOpTickProveRelease)
        XCTAssertTrue(run.begin(kind: Int32(quantapSessionExecutionPlanGridHuntApplyWake), plan: plan))
        return run
    }

    func testManualControlStepsThroughPumpAndSnapshot() async {
        let control = SessionExecutionControl(manual: true)
        let run = beginApplyWake()
        let first = await control.step(run)
        XCTAssertEqual(first, Int32(quantapSessionExecRunFinished))
        XCTAssertEqual(run.shared.pointee.pipeModeEffect.pendingStep, -1)
        let snapshot = control.loop.snapshot()
        XCTAssertEqual(snapshot.sessionExecutionSteps, 1)
        XCTAssertEqual(snapshot.lastSessionExecutionStatus, Int32(quantapSessionExecRunFinished))
        XCTAssertNil(control.loop.takeCompletion())
    }

    func testRefusedStepStaysOffTheHandle() async {
        let control = SessionExecutionControl(manual: true)
        let run = beginApplyWake()
        var filled = 0
        while control.loop.postStep(run, token: UInt64(filled + 1)) {
            filled += 1
            if filled > 600 { break }
        }
        XCTAssertEqual(filled, 512)
        let status = await control.step(run)
        XCTAssertEqual(status, Int32(quantapControlWaitRefused))
        XCTAssertEqual(control.loop.snapshot().sessionExecutionSteps, 0)
    }

    func testThreadedControlResumesFromMainNudge() async {
        let control = SessionExecutionControl(manual: false)
        let run = beginApplyWake()
        let first = await control.step(run)
        XCTAssertEqual(first, Int32(quantapSessionExecRunFinished))
        XCTAssertEqual(control.loop.snapshot().sessionExecutionSteps, 1)
    }

    func testSharedControlIsManualUnderXCTest() {
        XCTAssertTrue(SessionExecutionControl.shared.isManual)
    }

    func testMixClockRequestRunsOnManualPump() async {
        let control = SessionExecutionControl(manual: true)
        let result = await control.mixClockRequest(
            rate: StreamFormat.dvdRate,
            authority: Int32(quantapMixAuthorityNone),
            huntEpoch: 0,
            path: Int32(quantapMixPathDisplayTimer)
        )
        XCTAssertFalse(result.didSet)
        XCTAssertEqual(control.loop.snapshot().mixClockDidSet, 0)
    }

    func testVirtualManualWaitStepsTheClockToTheDeadline() async {
        let control = SessionExecutionControl(manual: true, virtualClock: true)
        let start = control.loop.snapshot().nowNs
        let result = await control.wait(timeout: 90_000_000_000)
        XCTAssertEqual(result, .timedOut)
        XCTAssertGreaterThanOrEqual(control.loop.snapshot().nowNs &- start, 90_000_000_000)
        XCTAssertEqual(control.loop.snapshot().waitsPending, 0)
    }

    func testVirtualManualPollReadyAfterSteps() async {
        let control = SessionExecutionControl(manual: true, virtualClock: true)
        let polls = WaitPollCounter(readyOn: 4)
        let result = await control.wait(timeout: 1_000_000_000, every: 50_000_000) { polls.poll() }
        XCTAssertEqual(result, .ready)
        XCTAssertEqual(polls.count, 4)
    }

    func testLoopStepsWaitByPumpAndAdvance() {
        let loop = SessionExecutionControlLoop(manual: true, virtualClock: true)
        XCTAssertTrue(loop.postWait(SessionExecutionControlWaitBox(nil), period: 0, timeout: 20, token: 3))
        _ = loop.pump()
        XCTAssertNil(loop.takeCompletion())
        XCTAssertTrue(loop.advance(nanoseconds: 20))
        _ = loop.pump()
        let done = loop.takeCompletion()
        XCTAssertEqual(done?.token, 3)
        XCTAssertEqual(done?.status, Int32(quantapControlWaitTimedOut))
    }

    func testThreadedWaitPollsOffMainUntilReady() async {
        let control = SessionExecutionControl(manual: false)
        let polls = WaitPollCounter(readyOn: 3)
        let result = await control.wait(timeout: 5_000_000_000, every: 1_000_000) { polls.poll() }
        XCTAssertEqual(result, .ready)
        XCTAssertFalse(polls.sawMain)
    }

    func testThreadedWaitEndsOnTaskCancel() async {
        let control = SessionExecutionControl(manual: false)
        let task = Task { @MainActor in await control.wait(timeout: 60_000_000_000) }
        try? await Task.sleep(nanoseconds: 10_000_000)
        task.cancel()
        let result = await task.value
        XCTAssertEqual(result, .cancelled)
        XCTAssertEqual(control.loop.snapshot().waitsPending, 0)
    }

    func testManualSleepStopsWhenAlreadyCancelled() async {
        let control = SessionExecutionControl(manual: true)
        let task = Task { @MainActor in
            withUnsafeCurrentTask { $0?.cancel() }
            return await control.sleep(nanoseconds: 60_000_000_000)
        }
        let step = await task.value
        XCTAssertEqual(step, .stop)
    }

    func testCancelledWaitSleepsOnLoopTimerAndStopsOnCancel() async {
        let start = DispatchTime.now().uptimeNanoseconds
        let step = await CancelledWait.sleep(nanoseconds: 20_000_000)
        XCTAssertEqual(step, .proceed)
        XCTAssertGreaterThanOrEqual(DispatchTime.now().uptimeNanoseconds &- start, 20_000_000)
        let task = Task.detached { await CancelledWait.sleep(nanoseconds: 60_000_000_000) }
        try? await Task.sleep(nanoseconds: 10_000_000)
        task.cancel()
        let cancelled = await task.value
        XCTAssertEqual(cancelled, .stop)
    }

    func testAwaitDACTicketReadyForZeroTicket() async {
        let control = SessionExecutionControl(manual: true)
        let result = await control.awaitDACTicket(0)
        XCTAssertEqual(result, .ready)
    }

    nonisolated func testCaptureHALWorkerRunsInPostOrderOffMain() async {
        let order = WaitPollCounter(readyOn: .max)
        XCTAssertFalse(CaptureHALWorker.isCurrent)
        for _ in 0..<3 {
            CaptureHALWorker.async { _ = order.poll() }
        }
        let seen = await withCheckedContinuation { continuation in
            CaptureHALWorker.async {
                continuation.resume(returning: (order.count, CaptureHALWorker.isCurrent, Thread.isMainThread))
            }
        }
        XCTAssertEqual(seen.0, 3)
        XCTAssertTrue(seen.1)
        XCTAssertFalse(seen.2)
        XCTAssertFalse(order.sawMain)
    }

    func testHostPipeSessionRegistryUnregistersOnStreamSessionDeinit() {
        var deadToken: UInt = 0
        do {
            let ephemeral = StreamSession(preview: .idle)
            deadToken = ephemeral.hostPipeToken
            XCTAssertNotEqual(deadToken, 0)
            XCTAssertTrue(CBridgeTokenRegistry.lookup(deadToken, as: StreamSession.self) === ephemeral)
        }
        XCTAssertNil(
            CBridgeTokenRegistry.lookup(deadToken, as: StreamSession.self),
            "deinitialized StreamSession must unregister its HostPipe token so trailing C++ callbacks safely no-op"
        )
    }

    func testEphemeralPreviewSessionDeinitPreservesOuterPlayPath() {
        let outer = StreamSession(preview: .idle)
        _ = outer.makeSessionExecutionPlayBindings()
        XCTAssertEqual(quantap_play_path_is_published(), 1)
        do {
            let ephemeral = StreamSession(preview: .idle)
            XCTAssertTrue(ephemeral.isPreview)
        }
        XCTAssertEqual(
            quantap_play_path_is_published(),
            1,
            "ephemeral preview StreamSession deinit must not wipe outer published play path"
        )
        var snap = QuantapSessionExecutionPlayBindings()
        XCTAssertEqual(quantap_play_path_copy(&snap), 1)
        XCTAssertEqual(snap.hostSession, outer.hostPipeCommitCtx())
        XCTAssertEqual(snap.engineCtx, outer.hostPipeCommitCtx())
        outer.clearPlayPath()
        XCTAssertEqual(quantap_play_path_is_published(), 0)
    }

    func testInfoHoverAndLiveScrollStopAreIdempotent() {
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
        XCTAssertFalse(controller.isVisible)

        LiveScroll.start()
        LiveScroll.pauseForTrackChange()
        XCTAssertTrue(LiveScroll.isActive)
        LiveScroll.stop()
        XCTAssertFalse(LiveScroll.isActive)
        XCTAssertTrue(LiveScroll.allowsPaint)
        LiveScroll.stop()
        LiveScroll.start()
    }

    nonisolated func testMixHALSelectLoopbackHonorsAllowOnceAndZeroDevice() {
        var ids = QuantapMixHALEngineIds()
        var zeroOut = QuantapMixHALHijackResult()
        XCTAssertEqual(quantap_control_mix_hal_select_loopback(nil, 0, &ids, &zeroOut), 1)
        XCTAssertEqual(zeroOut.kind, Int32(quantapMixHALHijackMissing))
        XCTAssertEqual(zeroOut.skippedAfterAllow, 0)

        ids.tapBoundOrMinted = 1
        var mintedOut = QuantapMixHALHijackResult()
        XCTAssertEqual(quantap_control_mix_hal_select_loopback(nil, 77, &ids, &mintedOut), 0)
        XCTAssertEqual(mintedOut.skippedAfterAllow, 1)
        XCTAssertEqual(mintedOut.loopback, 0)

        ids = QuantapMixHALEngineIds()
        ids.tapIOStartArmed = 1
        var armedOut = QuantapMixHALHijackResult()
        XCTAssertEqual(quantap_control_mix_hal_select_loopback(nil, 77, &ids, &armedOut), 0)
        XCTAssertEqual(armedOut.skippedAfterAllow, 1)
        XCTAssertEqual(armedOut.loopback, 0)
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
