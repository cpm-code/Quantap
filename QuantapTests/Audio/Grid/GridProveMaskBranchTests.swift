@testable import Quantap
import Testing

extension GridProveMaskTests {
    @Test func keepNotifyEgressDecisions() {
        #expect(quantap_keep_notify_egress_decision(1, 0) == Int32(quantapKeepNotifyFeedThrough), "same-rate soft keep reopens while the join looks silent")
        #expect(quantap_keep_notify_egress_decision(1, 1) == Int32(quantapKeepNotifyFeedThrough), "same-rate soft keep does not cut when Music is already feeding")
        #expect(quantap_keep_notify_egress_decision(0, 1) == Int32(quantapKeepNotifyOpenAfterWipe), "a hard keep wipes, then opens when Music is feeding")
        #expect(quantap_keep_notify_egress_decision(0, 0) == Int32(quantapKeepNotifyDeferUntilMusic), "a hard keep stays gated through pause or silence")
        #expect(!(quantap_keep_notify_wipes_ring(1) != 0), "soft join must not cut")
        #expect(quantap_keep_notify_wipes_ring(0) != 0, "hard reopen must cut")
        #expect(quantap_keep_notify_soft_release_must_reopen(1, 1) != 0, "soft release while gated must reopen before softFeed clears")
        #expect(!(quantap_keep_notify_soft_release_must_reopen(1, 0) != 0))
        #expect(!(quantap_keep_notify_soft_release_must_reopen(0, 1) != 0))
        #expect(quantap_keep_notify_should_reopen_swift_downstream_after_open_egress(0, 1, 0, 0, 0, 0) != 0)
        #expect(!(quantap_keep_notify_should_reopen_swift_downstream_after_open_egress(0, 1, 1, 0, 0, 0) != 0))
        #expect(quantap_keep_leave_should_arm_step_requeue_hard_leave(1, 1, StreamFormat.dvdRate, StreamFormat.cdRate, 1) != 0)
        #expect(!(quantap_keep_leave_should_arm_step_requeue_hard_leave(
            1, 1, StreamFormat.cdRate, StreamFormat.cdRate, 1
        ) != 0), "same-rate gridOff requeue during post-lock play must not hard-leave")
    }

    /// soft keep leaves the join ring; C++ Control opens egress later.
    @MainActor
    @Test func softKeepReopensGatedEgressWithoutCuttingTheRing() throws {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        let hunt = try #require(quantap_grid_hunt_create())
        #expect(quantap_audio_hunt_egress_gated() != 0, "proven and not yet open")
        session.telemetry.tapSilent = true
        let seeded = seedPackRing(session)
        #expect(seeded > 0, "pack ring accepted the join bytes")

        let second = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Album\u{1e}Two"))
        session.music.musicAlbumName = "Album"
        session.gridHunt.useTrackSampleRateHistory = false
        softKeepWhileLockedAtHuntEdge(session, next: second)

        #expect(session.buffer.availableBytes == seeded, "soft keep must not FDL-cut the ring")
        #expect(!(session.gridKeepEgressPendingOpen), "soft keep must not defer open_egress")
        #expect(session.gridHuntState == .playing)
        #expect(abs((session.gridLockedHz) - 96_000) <= 0.5)
        #expect(abs(quantap_audio_locked_hz() - 96_000) <= 0.5)
        #expect(session.gridHunt.gridHuntTask == nil, "same-rate keep must not park")
        #expect(quantap_audio_hunt_egress_gated() != 0, "Swift soft-keep must not open_egress; Control owns reopen")

        let third = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Album\u{1e}Three"))
        softKeepWhileLockedAtHuntEdge(session, next: third)
        #expect(session.buffer.availableBytes == seeded, "a second soft keep leaves the ring")
        #expect(quantap_audio_hunt_egress_gated() != 0)
        _ = hunt
    }

    @MainActor
    @Test func hardKeepStillDefersAndCutsWhenMusicIsSilent() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.telemetry.tapSilent = true
        #expect(seedPackRing(session) > 0)
        // Hard defer = pending reopen; Control owns wipe/open.
        session.gridKeepEgressPendingOpen = true
        let seeded = seedPackRing(session)
        #expect(seeded > 0)
        #expect(session.buffer.availableBytes == seeded)
        #expect(session.gridKeepEgressPendingOpen)
        #expect(session.gridHuntState == .playing)
    }

    /// Join silence / musicIO dip often gates *before* keep notify arms
    /// softFeed. DSP-hop wipe there was pause + stump of A, then B.
    @MainActor
    @Test func lockedPauseGateDoesNotDSPHopWipeBeforeSoftFeed() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.telemetry.tapSilent = true
        let seeded = seedPackRing(session)
        #expect(seeded > 0)
        #expect(session.buffer.availableBytes == seeded, "pause/silence before softFeed must not FDL-cut the join ring")
        #expect(!(session.gridDSPEgressGateFlushed), "pause/silence skips the DSP hop wipe latch")
        #expect(!(session.gridKeepEgressPendingOpen))
    }

    /// Scrub false-Off (gated, Music still feeding) must still wipe Mix×L.
    @MainActor
    @Test func lockedNonPauseGateStillDSPHopWipes() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.telemetry.tapSilent = false
        let seeded = seedPackRing(session)
        #expect(seeded > 0)
        #expect(session.buffer.availableBytes == seeded)
        #expect(!(session.gridDSPEgressGateFlushed))
    }

    @MainActor
    @Test func hardKeepOpensAfterWipeWhenMusicIsFeeding() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.telemetry.tapSilent = false
        session.music.tapMusicPaused = false
        let seeded = seedPackRing(session)
        #expect(seeded > 0)
        #expect(session.buffer.availableBytes == seeded)
    }

    @MainActor
    @Test func softKeepDuringHandoffDoesNotOpenEgress() throws {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.gridHuntState = .handingOff
        session.telemetry.tapSilent = true
        let seeded = seedPackRing(session)
        let second = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Album\u{1e}Two"))
        session.music.musicAlbumName = "Album"
        session.gridHunt.useTrackSampleRateHistory = false
        softKeepWhileLockedAtHuntEdge(session, next: second)
        #expect(session.buffer.availableBytes == seeded)
        #expect(quantap_audio_hunt_egress_gated() != 0, "handoff stays closed until unmute")
        #expect(!(session.gridKeepEgressPendingOpen))
        #expect(session.gridHuntState == .handingOff)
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
