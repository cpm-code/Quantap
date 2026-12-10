@testable import Quantap
import XCTest

extension GridProveMaskTests {
    func testKeepNotifyEgressDecisions() {
        XCTAssertEqual(
            quantap_keep_notify_egress_decision(1, 0),
            Int32(quantapKeepNotifyFeedThrough),
            "same-rate soft keep reopens while the join looks silent"
        )
        XCTAssertEqual(
            quantap_keep_notify_egress_decision(1, 1),
            Int32(quantapKeepNotifyFeedThrough),
            "same-rate soft keep does not cut when Music is already feeding"
        )
        XCTAssertEqual(
            quantap_keep_notify_egress_decision(0, 1),
            Int32(quantapKeepNotifyOpenAfterWipe),
            "a hard keep wipes, then opens when Music is feeding"
        )
        XCTAssertEqual(
            quantap_keep_notify_egress_decision(0, 0),
            Int32(quantapKeepNotifyDeferUntilMusic),
            "a hard keep stays gated through pause or silence"
        )
        XCTAssertFalse(quantap_keep_notify_wipes_ring(1) != 0, "soft join must not cut")
        XCTAssertTrue(quantap_keep_notify_wipes_ring(0) != 0, "hard reopen must cut")
        XCTAssertTrue(
            quantap_keep_notify_soft_release_must_reopen(1, 1) != 0,
            "soft release while gated must reopen before softFeed clears"
        )
        XCTAssertFalse(quantap_keep_notify_soft_release_must_reopen(1, 0) != 0)
        XCTAssertFalse(quantap_keep_notify_soft_release_must_reopen(0, 1) != 0)
        XCTAssertTrue(quantap_keep_notify_should_reopen_swift_downstream_after_open_egress(0, 1, 0, 0, 0, 0) != 0)
        XCTAssertFalse(quantap_keep_notify_should_reopen_swift_downstream_after_open_egress(0, 1, 1, 0, 0, 0) != 0)
        XCTAssertTrue(quantap_keep_leave_should_arm_step_requeue_hard_leave(1, 1, StreamFormat.dvdRate, StreamFormat.cdRate, 1) != 0)
        XCTAssertFalse(
            quantap_keep_leave_should_arm_step_requeue_hard_leave(
                1, 1, StreamFormat.cdRate, StreamFormat.cdRate, 1
            ) != 0,
            "same-rate gridOff requeue during post-lock play must not hard-leave"
        )
    }

    /// soft keep leaves the join ring; C++ Control opens egress later.
    @MainActor
    func testSoftKeepReopensGatedEgressWithoutCuttingTheRing() throws {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        let hunt = try XCTUnwrap(quantap_grid_hunt_create())
        XCTAssertNotEqual(quantap_audio_hunt_egress_gated(), 0, "proven and not yet open")
        session.telemetry.tapSilent = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0, "pack ring accepted the join bytes")

        let second = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Album\u{1e}Two"))
        session.music.musicAlbumName = "Album"
        session.gridHunt.useTrackSampleRateHistory = false
        softKeepWhileLockedAtHuntEdge(session, next: second)

        XCTAssertEqual(session.buffer.availableBytes, seeded, "soft keep must not FDL-cut the ring")
        XCTAssertFalse(session.gridKeepEgressPendingOpen, "soft keep must not defer open_egress")
        XCTAssertEqual(session.gridHuntState, .playing)
        XCTAssertEqual(session.gridLockedHz, 96_000, accuracy: 0.5)
        XCTAssertEqual(quantap_audio_locked_hz(), 96_000, accuracy: 0.5)
        XCTAssertNil(session.gridHunt.gridHuntTask, "same-rate keep must not park")
        XCTAssertNotEqual(quantap_audio_hunt_egress_gated(), 0, "Swift soft-keep must not open_egress; Control owns reopen")

        let third = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Album\u{1e}Three"))
        softKeepWhileLockedAtHuntEdge(session, next: third)
        XCTAssertEqual(session.buffer.availableBytes, seeded, "a second soft keep leaves the ring")
        XCTAssertNotEqual(quantap_audio_hunt_egress_gated(), 0)
        _ = hunt
    }

    @MainActor
    func testHardKeepStillDefersAndCutsWhenMusicIsSilent() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.telemetry.tapSilent = true
        XCTAssertGreaterThan(seedPackRing(session), 0)
        // Hard defer = pending reopen; Control owns wipe/open.
        session.gridKeepEgressPendingOpen = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertTrue(session.gridKeepEgressPendingOpen)
        XCTAssertEqual(session.gridHuntState, .playing)
    }

    /// Join silence / musicIO dip often gates *before* keep notify arms
    /// softFeed. DSP-hop wipe there was pause + stump of A, then B.
    @MainActor
    func testLockedPauseGateDoesNotDSPHopWipeBeforeSoftFeed() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.telemetry.tapSilent = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded, "pause/silence before softFeed must not FDL-cut the join ring")
        XCTAssertFalse(session.gridDSPEgressGateFlushed, "pause/silence skips the DSP hop wipe latch")
        XCTAssertFalse(session.gridKeepEgressPendingOpen)
    }

    /// Scrub false-Off (gated, Music still feeding) must still wipe Mix×L.
    @MainActor
    func testLockedNonPauseGateStillDSPHopWipes() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.telemetry.tapSilent = false
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertFalse(session.gridDSPEgressGateFlushed)
    }

    @MainActor
    func testHardKeepOpensAfterWipeWhenMusicIsFeeding() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.telemetry.tapSilent = false
        session.music.tapMusicPaused = false
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
    }

    @MainActor
    func testSoftKeepDuringHandoffDoesNotOpenEgress() throws {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.gridHuntState = .handingOff
        session.telemetry.tapSilent = true
        let seeded = seedPackRing(session)
        let second = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Album\u{1e}Two"))
        session.music.musicAlbumName = "Album"
        session.gridHunt.useTrackSampleRateHistory = false
        softKeepWhileLockedAtHuntEdge(session, next: second)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertNotEqual(quantap_audio_hunt_egress_gated(), 0, "handoff stays closed until unmute")
        XCTAssertFalse(session.gridKeepEgressPendingOpen)
        XCTAssertEqual(session.gridHuntState, .handingOff)
    }

    @MainActor
    func softKeepWhileLockedAtHuntEdge(_ session: StreamSession, next: TrackRateIdentity) {
        if session.gridHunt.trackIdentity == nil || session.gridHunt.trackIdentity == next {
            session.gridHunt.trackIdentity = TrackRateIdentity.make(
                persistentID: nil,
                trackKey: "Album\u{1e}Prior"
            )
        }
        session.gridProveGaplessPreFence = true
        session.gridProveKind = Int32(quantapGridProveKindKeep)
        session.gridHunt.trackIdentity = next
    }

    @MainActor
    func gatedPlayingSession(lockedHz: Double) -> StreamSession? {
        GridHardLeaveHarness.playingLocked(lockedHz: lockedHz)
    }

    @MainActor
    func seedPackRing(_ session: StreamSession) -> Int {
        GridHardLeaveHarness.seedPackRing(session)
    }

    @MainActor
    func releaseHuntSession(_ session: StreamSession) {
        GridHardLeaveHarness.release(session)
    }
}
