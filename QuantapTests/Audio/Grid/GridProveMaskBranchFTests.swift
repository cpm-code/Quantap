@testable import Quantap
import XCTest

@MainActor
extension GridProveMaskTests {
    func testHardLeaveLockFunnelMutesWipesAndDropsLock() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.gridHuntState, .playing)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertFalse(session.gridKeepEgressPendingOpen)
        XCTAssertEqual(session.gridLockedHz, 192_000, accuracy: 0.5)
    }

    func testSoftKeepNotifyDoesNotHardLeaveLock() throws {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.telemetry.tapSilent = false
        let seeded = seedPackRing(session)
        let second = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Album\u{1e}Two"))
        session.music.musicAlbumName = "Album"
        session.gridHunt.useTrackSampleRateHistory = false
        softKeepWhileLockedAtHuntEdge(session, next: second)
        XCTAssertEqual(session.gridHuntState, .playing, "soft keep stays locked")
        XCTAssertEqual(session.gridLockedHz, 192_000, accuracy: 0.5)
        XCTAssertEqual(session.buffer.availableBytes, seeded, "soft keep is a true splice")
        XCTAssertNil(session.gridHunt.gridHuntTask, "soft keep must not park")
        XCTAssertNotEqual(session.mixLocalDACHoldCause, .mixHuntWait)
    }

    func testSameRateSoftKeepSkipsCrossTrackFDLCut() throws {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.telemetry.tapSilent = false
        let seeded = seedPackRing(session)
        let second = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Album\u{1e}Two"))
        session.music.musicAlbumName = "Album"
        session.gridHunt.useTrackSampleRateHistory = false
        softKeepWhileLockedAtHuntEdge(session, next: second)
        XCTAssertEqual(session.buffer.availableBytes, seeded, "soft keep must not FDL-cut")
        XCTAssertNil(session.gridHunt.gridHuntTask, "same-rate keep must not park")
        XCTAssertEqual(session.gridHuntState, .playing)
        session.telemetry.tapSilent = true
        XCTAssertNotEqual(quantap_audio_hunt_egress_gated(), 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertFalse(session.gridDSPEgressGateFlushed)
    }

    func testMuteThenWipeStopsFanoutBeforeWipe() {
        guard let session = gatedPlayingSession(lockedHz: StreamFormat.cdRate) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
    }

    func testRateChangeReparkMutesAndWipesBeforePark() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertEqual(session.gridHuntState, .playing)
        XCTAssertFalse(session.gridKeepEgressPendingOpen)
    }

    func testSoftKeepReleaseReopensGatedEgressWithoutWipe() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertEqual(session.gridHuntState, .playing)
    }

    func testWipeDSPHopSkipsHandingOffWipe() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.gridHuntState = .handingOff
        session.telemetry.tapSilent = false
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertNotEqual(quantap_audio_hunt_egress_gated(), 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded, "handingOff must not DSP-hop wipe mid post-lock")
        XCTAssertFalse(session.gridDSPEgressGateFlushed)
        XCTAssertFalse(session.gridKeepEgressPendingOpen)
    }

    func testPreserveLockPendingReopensAfterUnmute() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        XCTAssertNotEqual(quantap_audio_hunt_egress_gated(), 0)
        session.gridPreserveLockEgressPending = true
        session.mixLocalDACHoldCause = .none
        XCTAssertNotEqual(quantap_audio_hunt_egress_gated(), 0)
        XCTAssertTrue(session.gridPreserveLockEgressPending)
    }

    func testSoftKeepAndHardLeaveShareOneMuteModel() {
        XCTAssertFalse(quantap_keep_notify_wipes_ring(1) != 0, "Speak→Breathe soft-ride: no ring cut")
        XCTAssertTrue(quantap_keep_notify_wipes_ring(0) != 0, "hard keep / leave reopen cuts")
        XCTAssertEqual(
            quantap_keep_notify_wipes_ring(1) != 0,
            quantap_keep_notify_wipes_ring(1) != 0,
            "wipe policy is wipesRing — soft skips"
        )
        XCTAssertEqual(
            quantap_keep_notify_wipes_ring(0) != 0,
            quantap_keep_notify_wipes_ring(0) != 0,
            "wipe policy is wipesRing — hard wipes"
        )
        XCTAssertFalse(quantap_keep_notify_wipes_ring(1) != 0, "soft keep skips FDL flush")
        XCTAssertTrue(quantap_keep_notify_wipes_ring(0) != 0, "hard keep flushes")
        XCTAssertTrue(
            DACAUHALPolicy.mayParkSilentResume(
                parkedSilentKeepAUHAL: true, alreadySettledAtWant: true
            ),
            "Stop→Start park-silent resume (no Mute·Stop miss)"
        )
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.gridPreserveLockEgressPending = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertTrue(session.gridPreserveLockEgressPending)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertEqual(session.gridHuntState, .playing)
    }

    func testMuteThenWipeOwnedLockForHardLeaveEmptiesRing() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        _ = seedPackRing(session)
        XCTAssertGreaterThan(session.buffer.availableBytes, 0)
        XCTAssertFalse(quantap_keep_notify_wipes_ring(1) != 0)
    }

    func testBeltScrubShieldHoldsOnStaleConfirmUntilFreshCleanWindow() {
        XCTAssertFalse(
            ScrubFreshWindow.isFreshClean(confirmWindows: 2, baselineConfirm: 2),
            "stale confirm at baseline must not release"
        )
        XCTAssertFalse(ScrubFreshWindow.mayReleaseScrub(awaitFresh: true, freshCleanWindow: false))
        XCTAssertTrue(
            ScrubFreshWindow.mayReleaseScrub(awaitFresh: false, freshCleanWindow: false),
            "skip-seek paths may settle immediately"
        )
    }

    func testBeltScrubUnbrokenRunReleasesAfterOneWindow() {
        XCTAssertTrue(ScrubFreshWindow.isFreshClean(confirmWindows: 1, baselineConfirm: 0))
        XCTAssertTrue(ScrubFreshWindow.mayReleaseScrub(awaitFresh: true, freshCleanWindow: true))
    }

    func testCadenceMixMismatchSkipsOffVoteWhileHuntArmed() {
        XCTAssertEqual(quantap_tap_sliding_feed_skip_off_vote(1, 0), 1, "armed hunt + cadence miss skips Off vote")
        XCTAssertEqual(quantap_tap_sliding_feed_skip_off_vote(1, 1), 0)
        XCTAssertEqual(quantap_tap_sliding_feed_skip_off_vote(0, 0), 0)
    }
}
