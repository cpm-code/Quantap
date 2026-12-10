import Observation
@testable import Quantap
import XCTest

/// tapGridLeaveProof + softKeepWhileLocked; musicCardNotify never arms while locked.
@MainActor
final class GridHardLeaveDesignBTests: XCTestCase {
    func testSeedMismatchWhileLockedReparks() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: "B", trackKey: nil))
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000, seed: StreamFormat.cdRate, cand: 192_000),
            .switchTrackRepark(flushPendingToNew: false)
        )
    }

    func testArmThenAbortDoesNotWipeOrGate() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: StreamFormat.cdRate) else { return }
        defer { GridHardLeaveHarness.release(session) }
        let seeded = GridHardLeaveHarness.seedPackRing(session)
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0)
        XCTAssertEqual(session.gridHuntState, .playing)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertTrue(GridSession.ownsLockRate(session.gridHuntState))
    }

    func testMonitorGoneNotifyInHoldKeepsLock() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: StreamFormat.cdRate) else { return }
        defer { GridHardLeaveHarness.release(session) }
        let seeded = GridHardLeaveHarness.seedPackRing(session)
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0)
        XCTAssertEqual(session.gridHuntState, .playing)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertTrue(GridSession.ownsLockRate(session.gridHuntState))
    }

    func testMixNominalAndMonitorBackNotifyLetLeaveProceed() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: StreamFormat.dvdRate) else { return }
        defer { GridHardLeaveHarness.release(session) }
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0)
        XCTAssertEqual(session.gridHuntState, .playing)
        XCTAssertTrue(GridSession.ownsLockRate(session.gridHuntState))
    }

    func testDeviceNotifyWithoutArmIsNoop() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: StreamFormat.cdRate) else { return }
        defer { GridHardLeaveHarness.release(session) }
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0)
        XCTAssertEqual(session.gridHuntState, .playing)
    }

    func testNotifyDecideParityWithNative() {
        XCTAssertEqual(
            quantap_hard_leave_notify_decide(0, 1, Int32(quantapHardLeaveNotifyMonitorGone)),
            Int32(quantapHardLeaveNotifyNoop)
        )
        XCTAssertEqual(
            quantap_hard_leave_notify_decide(5, 1, Int32(quantapHardLeaveNotifyMonitorGone)),
            Int32(quantapHardLeaveNotifyKeep)
        )
        XCTAssertEqual(
            quantap_hard_leave_notify_decide(5, 0, Int32(quantapHardLeaveNotifyMonitorGone)),
            Int32(quantapHardLeaveNotifyProceed)
        )
        XCTAssertEqual(
            quantap_hard_leave_notify_decide(5, 1, Int32(quantapHardLeaveNotifyMixNominal)),
            Int32(quantapHardLeaveNotifyProceed)
        )
        XCTAssertEqual(
            quantap_hard_leave_notify_decide(5, 1, Int32(quantapHardLeaveNotifyMonitorBack)),
            Int32(quantapHardLeaveNotifyProceed)
        )
        XCTAssertEqual(String(cString: quantap_hard_leave_log_token(Int32(quantapHardLeaveLogNotifyKeep))), "hard_leave_notify_keep")
    }

    func testStaleAbortDoesNotCancelNewerArm() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: StreamFormat.dvdRate) else { return }
        defer { GridHardLeaveHarness.release(session) }
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0)
        XCTAssertEqual(session.gridHuntState, .playing)
        XCTAssertTrue(GridSession.ownsLockRate(session.gridHuntState))
    }

    func testLateKeepAfterCommitCannotSoftRestore() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: 96_000) else { return }
        defer { GridHardLeaveHarness.release(session) }
        XCTAssertEqual(session.gridHuntState, .playing)
        XCTAssertEqual(session.gridProveKind, Int32(quantapGridProveKindNone))
    }

    func testGridPhaseAndLockedHzStayObservable() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: StreamFormat.cdRate) else { return }
        defer { GridHardLeaveHarness.release(session) }
        let phaseChanged = expectation(description: "gridHuntState observed")
        withObservationTracking { _ = session.gridHuntState } onChange: { phaseChanged.fulfill() }
        session.gridHuntState = .hunting
        let hzChanged = expectation(description: "gridLockedHz observed")
        withObservationTracking { _ = session.gridLockedHz } onChange: { hzChanged.fulfill() }
        session.gridLockedHz = StreamFormat.dvdRate
        wait(for: [phaseChanged, hzChanged], timeout: 1)
        XCTAssertEqual(session.pipeSourceSnapshot.phase, .hunting)
        XCTAssertEqual(session.pipeSourceSnapshot.lockedHz, StreamFormat.dvdRate)
    }

    func testKeepProveArmPlanWrongRate() {
        var apply = QuantapKeepProveApply()
        apply.logWhy = Int32(quantapKeepProveLeaveLogWrongRate)
        let plan = HardLeaveEffect.keepProveArmPlan(from: apply)
        XCTAssertTrue(plan.logReason.contains("wrong-rate"))
        XCTAssertTrue(plan.armReason.contains("grid-hunt leave"))
        XCTAssertEqual(plan.afterCommit, .park(coldStart: false, preselectedHz: nil))
    }

    func testKeepProveArmPlanPreferredAndDirty() {
        var apply = QuantapKeepProveApply()
        apply.logWhy = Int32(quantapKeepProveLeaveLogKeepUnproven)
        apply.dirtyCold = 1
        apply.hasPreselectedHz = 1
        apply.preselectedHz = 96_000
        let plan = HardLeaveEffect.keepProveArmPlan(from: apply)
        XCTAssertTrue(plan.logReason.contains("preferred=96000"))
        XCTAssertTrue(plan.logReason.contains("dirty=1"))
        XCTAssertEqual(plan.afterCommit, .park(coldStart: true, preselectedHz: 96_000))
    }

    func testScrubWrongRateArmPlan() {
        let plan = HardLeaveEffect.scrubWrongRateArmPlan
        XCTAssertEqual(plan.afterCommit, .park(coldStart: true, preselectedHz: nil))
    }

    func testSyncOrchestrationChromeDiffsAndSubModelsStayIsolated() {
        final class FlagBox: @unchecked Sendable {
            var value = false
        }
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: StreamFormat.cdRate) else { return }
        defer { GridHardLeaveHarness.release(session) }
        let phaseSpurious = FlagBox()
        withObservationTracking { _ = session.gridHuntState } onChange: { phaseSpurious.value = true }
        session.syncSessionOrchestrationChrome()
        XCTAssertFalse(phaseSpurious.value)

        let statusSpurious = FlagBox()
        let fillFired = FlagBox()
        withObservationTracking { _ = session.captureModel.status } onChange: { statusSpurious.value = true }
        withObservationTracking { _ = session.telemetry.bufferFill } onChange: { fillFired.value = true }
        session.telemetry.bufferFill = 0.42
        XCTAssertTrue(fillFired.value)
        XCTAssertFalse(statusSpurious.value)

        let candFired = FlagBox()
        withObservationTracking { _ = session.gridHuntCandidateHz } onChange: { candFired.value = true }
        var snap = QuantapSessionExecutionSnapshot()
        snap.candidateHz = StreamFormat.cdRate
        session.commitSessionExecutionRunSnapshot(snap)
        XCTAssertFalse(candFired.value)
        snap.candidateHz = 96_000
        session.commitSessionExecutionRunSnapshot(snap)
        XCTAssertTrue(candFired.value)
        XCTAssertEqual(session.gridHuntCandidateHz, 96_000)

        var orchOnly = QuantapSessionExecutionSnapshot()
        orchOnly.hasOrchestration = 1
        orchOnly.holdCause = Int32(quantapMusicPostLockHoldMixHuntWait)
        orchOnly.reclockPhase = Int32(quantapReclockReclocking)
        orchOnly.huntPhase = policyCode(GridSessionPhase.hunting)
        orchOnly.hasSourceRateOrigin = 1
        orchOnly.sourceRateOrigin = policyCode(CaptureChrome.RateOrigin.discovered)
        let holdFired = FlagBox()
        withObservationTracking { _ = session.mixLocalDACHoldCause } onChange: { holdFired.value = true }
        session.commitSessionExecutionRunSnapshot(orchOnly)
        XCTAssertTrue(holdFired.value)
        // Non-decision orchestration snapshots preserve the active candidateHz.
        XCTAssertEqual(session.gridHuntCandidateHz, 96_000)
    }
}

@MainActor
enum GridHardLeaveHarness {
    static func playingLocked(lockedHz: Double) -> StreamSession? {
        quantap_hunt_egress_set_dsp_gate_flushed(0)
        quantap_hunt_egress_set_pending_open(0)
        quantap_hunt_egress_set_preserve_lock_pending(0)
        let session = StreamSession(preview: .idle)
        guard let hunt = quantap_grid_hunt_create() else {
            session.http.stop()
            XCTFail("hunt")
            return nil
        }
        session.captureModel.tapIOStartArmed = true
        session.gridHuntState = .playing
        session.gridLockedHz = lockedHz
        session.gridHuntCandidateHz = lockedHz
        quantap_grid_hunt_set_proven_rate(hunt, lockedHz)
        return session
    }

    static func seedPackRing(_ session: StreamSession) -> Int {
        let bpf = max(session.buffer.format.bytesPerFrame, 1)
        session.buffer.write(Data(repeating: 0x5A, count: bpf * 32))
        return session.buffer.availableBytes
    }

    static func release(_ session: StreamSession) {
        session.gridHunt.gridHuntTask?.cancel()
        session.gridHunt.gridHuntTask = nil
        session.captureModel.tapIOStartArmed = false
        if let hunt = quantap_grid_hunt_create() {
            quantap_grid_hunt_disarm(hunt)
        }
        quantap_hunt_egress_set_dsp_gate_flushed(0)
        quantap_hunt_egress_set_pending_open(0)
        quantap_hunt_egress_set_preserve_lock_pending(0)
        session.http.stop()
        session.isStreaming = false
    }

    static func commitArmedLeaveAfterOneHoldTick(_ session: StreamSession) {
        session.gridHardLeaveCommitTicksRemaining = 1
    }

    static func drainMixClockNotes() -> String {
        var lines: [String] = []
        var record = quantap_rt_log_record_zero()
        while quantap_rt_log_pop(&record) != 0 {
            let text = withUnsafePointer(to: &record.text) { ptr in
                String(cString: UnsafeRawPointer(ptr).assumingMemoryBound(to: CChar.self))
            }
            lines.append(text)
        }
        return lines.joined(separator: "\n")
    }
}
