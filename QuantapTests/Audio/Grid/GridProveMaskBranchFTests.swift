@testable import Quantap
import Testing

@MainActor
extension GridProveMaskTests {
    @Test func softKeepNotifyDoesNotHardLeaveLock() throws {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: 192_000) else { return }
        defer { GridHardLeaveHarness.release(session) }
        session.dsp.isUpsamplingEnabled = true
        session.telemetry.tapSilent = false
        let seeded = GridHardLeaveHarness.seedPackRing(session)
        let second = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Album\u{1e}Two"))
        session.music.musicAlbumName = "Album"
        session.gridHunt.useTrackSampleRateHistory = false
        softKeepWhileLockedAtHuntEdge(session, next: second)
        #expect(session.gridHuntState == .playing, "soft keep stays locked")
        #expect(abs((session.gridLockedHz) - 192_000) <= 0.5)
        #expect(session.buffer.availableBytes == seeded, "soft keep is a true splice")
        #expect(session.gridHunt.gridHuntTask == nil, "soft keep must not park")
        #expect(session.mixLocalDACHoldCause != .mixHuntWait)
    }

    @Test func sameRateSoftKeepSkipsCrossTrackFDLCut() throws {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: 192_000) else { return }
        defer { GridHardLeaveHarness.release(session) }
        session.dsp.isUpsamplingEnabled = true
        session.telemetry.tapSilent = false
        let seeded = GridHardLeaveHarness.seedPackRing(session)
        let second = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Album\u{1e}Two"))
        session.music.musicAlbumName = "Album"
        session.gridHunt.useTrackSampleRateHistory = false
        softKeepWhileLockedAtHuntEdge(session, next: second)
        #expect(session.buffer.availableBytes == seeded, "soft keep must not FDL-cut")
        #expect(session.gridHunt.gridHuntTask == nil, "same-rate keep must not park")
        #expect(session.gridHuntState == .playing)
        session.telemetry.tapSilent = true
        #expect(quantap_audio_hunt_egress_gated() != 0)
        #expect(session.buffer.availableBytes == seeded)
        #expect(!(session.gridDSPEgressGateFlushed))
    }

    @Test func wipeDSPHopSkipsHandingOffWipe() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: 192_000) else { return }
        defer { GridHardLeaveHarness.release(session) }
        session.dsp.isUpsamplingEnabled = true
        session.gridHuntState = .handingOff
        session.telemetry.tapSilent = false
        let seeded = GridHardLeaveHarness.seedPackRing(session)
        #expect(seeded > 0)
        #expect(quantap_audio_hunt_egress_gated() != 0)
        #expect(session.buffer.availableBytes == seeded, "handingOff must not DSP-hop wipe mid post-lock")
        #expect(!(session.gridDSPEgressGateFlushed))
        #expect(!(session.gridKeepEgressPendingOpen))
    }

    @Test func softKeepAndHardLeaveShareOneMuteModel() {
        #expect(!(quantap_keep_notify_wipes_ring(1) != 0), "Speak→Breathe soft-ride: no ring cut")
        #expect(quantap_keep_notify_wipes_ring(0) != 0, "hard keep / leave reopen cuts")
        #expect(!(quantap_keep_notify_wipes_ring(1) != 0), "soft keep skips FDL flush")
        #expect(quantap_keep_notify_wipes_ring(0) != 0, "hard keep flushes")
        #expect(DACAUHALPolicy.mayParkSilentResume(
            parkedSilentKeepAUHAL: true, alreadySettledAtWant: true
        ), "Stop→Start park-silent resume (no Mute·Stop miss)")
    }

    @Test func beltScrubShieldHoldsOnStaleConfirmUntilFreshCleanWindow() {
        #expect(!(ScrubFreshWindow.isFreshClean(confirmWindows: 2, baselineConfirm: 2)), "stale confirm at baseline must not release")
        #expect(!(ScrubFreshWindow.mayReleaseScrub(awaitFresh: true, freshCleanWindow: false)))
        #expect(ScrubFreshWindow.mayReleaseScrub(awaitFresh: false, freshCleanWindow: false), "skip-seek paths may settle immediately")
    }

    @Test func beltScrubUnbrokenRunReleasesAfterOneWindow() {
        #expect(ScrubFreshWindow.isFreshClean(confirmWindows: 1, baselineConfirm: 0))
        #expect(ScrubFreshWindow.mayReleaseScrub(awaitFresh: true, freshCleanWindow: true))
    }

    @Test func cadenceMixMismatchSkipsOffVoteWhileHuntArmed() {
        #expect(quantap_tap_sliding_feed_skip_off_vote(1, 0) == 1, "armed hunt + cadence miss skips Off vote")
        #expect(quantap_tap_sliding_feed_skip_off_vote(1, 1) == 0)
        #expect(quantap_tap_sliding_feed_skip_off_vote(0, 0) == 0)
    }
}
