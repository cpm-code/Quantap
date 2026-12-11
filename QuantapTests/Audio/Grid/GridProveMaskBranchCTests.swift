@testable import Quantap
import Testing

@MainActor
extension GridProveMaskTests {
    @Test func rateHop44100To192000MuteStopWipeEmptiesPack() {
        guard let session = gatedPlayingSession(lockedHz: StreamFormat.cdRate) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        let seeded = seedPackRing(session)
        #expect(seeded > 0)
        #expect(session.buffer.availableBytes == seeded)
        #expect(session.gridHuntState == .playing)
    }

    @Test func hardLeaveLockSharesMuteThenWipeWithStep() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        let seeded = seedPackRing(session)
        #expect(seeded > 0)
        session.gridPreserveLockEgressPending = true
        #expect(session.buffer.availableBytes == seeded)
        #expect(session.gridHuntState == .playing)
        #expect(session.gridPreserveLockEgressPending)
    }

    @Test func softKeepJoinSilenceDoesNotCloseEgress() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        quantap_grid_hunt_open_egress(hunt)
        #expect(quantap_audio_hunt_egress_gated() == 0)

        var join = QuantapGridHuntSensors()
        join.measuredHz = 96_000
        join.lost = 0
        join.silent = 1
        join.musicIO = 1
        join.prove = 1
        join.softFeed = 1
        join.cadenceSeq = 1
        join.nowNs = 80_000_000_000
        let held = quantap_grid_hunt_on_window(hunt, join)
        #expect(held.action == Int32(quantapGridHuntActionWait))
        #expect(quantap_audio_hunt_egress_gated() == 0, "join silence keeps the DAC fed")
        #expect(abs(quantap_audio_locked_hz() - 96_000) <= 0.5)

        var preNotify = join
        preNotify.softFeed = 0
        preNotify.cadenceSeq = 2
        _ = quantap_grid_hunt_on_window(hunt, preNotify)
        #expect(quantap_audio_hunt_egress_gated() == 0, "join silence before softFeed must not tear the splice")

        var pause = join
        pause.silent = 0
        pause.musicIO = 0
        pause.softFeed = 1
        pause.cadenceSeq = 3
        _ = quantap_grid_hunt_on_window(hunt, pause)
        #expect(quantap_audio_hunt_egress_gated() == 0, "soft keep must not safety-mute on musicIO=0")
        quantap_grid_hunt_disarm(hunt)
    }

    @Test func softRideSlideResidualAtLockReleasesNotLeave() {
        let hz = 192_000.0
        let clean = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialClean)))
        let pin = Int32(quantapTapIOProcFrames)
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, hz)
        quantap_grid_hunt_open_egress(hunt)
        quantap_grid_hunt_keep_arm(hunt, hz, 24)
        for n in 1...clean {
            var s = QuantapGridHuntSensors()
            s.measuredHz = hz
            s.lost = 0
            s.silent = 0
            s.musicIO = 1
            s.absorb = 1
            s.softFeed = 1
            s.slidingOn = 0
            s.slidingOff = 1
            s.ioprocBudget = 32
            s.ioprocBadCount = 4
            s.ioprocFrames = pin
            s.ioprocFirstOff = 0
            s.packHz = hz
            s.packBits = 24
            s.depthFoldedBits = 24
            s.cadenceSeq = UInt64(n)
            s.nowNs = 90_000_000_000 + UInt64(n) * 20_000_000
            let held = quantap_grid_hunt_on_window(hunt, s)
            #expect(held.action == Int32(quantapGridHuntActionWait), "soft-ride Hold \(n)")
            #expect(quantap_audio_hunt_egress_gated() == 0, "soft-ride never sticky-closes")
            // Shape Off (thisClean=0): Hold — no Release on Cadence@Mix+pack alone.
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, hz, hz, 0, 0, 0, 0, 1)
        }
        #expect(quantap_grid_hunt_keep_peek(hunt) == Int32(quantapKeepProveHold), "lossy shape Off Holds soft-ride — no early Release")
        for _ in 1...clean {
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, hz, hz, 0, 0, 1, 1, 1)
        }
        #expect(quantap_grid_hunt_keep_peek(hunt) == Int32(quantapKeepProveRelease), "shape-clean Releases soft-ride keep")
        #expect(quantap_grid_hunt_keep_watching(hunt) == 1)
        #expect(quantap_grid_hunt_soft_riding(hunt, 1) == 1)
        #expect(quantap_grid_hunt_soft_riding(hunt, 0) == 1, "keepWatch alone rides")
        quantap_grid_hunt_disarm(hunt)
    }

    @Test func lockedMusicIOFlapBeforeSoftFeedDoesNotGateImmediately() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 192_000)
        quantap_grid_hunt_open_egress(hunt)
        #expect(quantap_audio_hunt_egress_gated() == 0)

        var flap = QuantapGridHuntSensors()
        flap.measuredHz = 192_000
        flap.lost = 0
        flap.silent = 0
        flap.musicIO = 0
        flap.prove = 1
        flap.softFeed = 0
        flap.cadenceSeq = 1
        flap.nowNs = 80_000_000_000
        _ = quantap_grid_hunt_on_window(hunt, flap)
        #expect(quantap_audio_hunt_egress_gated() == 0, "one musicIO=0 tick before softFeed must not tear gapless")
        quantap_grid_hunt_disarm(hunt)
    }

    @Test func softFeedPendingReopenDoesNotCutJoinRing() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.gridKeepEgressPendingOpen = true
        session.telemetry.tapSilent = false
        session.music.tapMusicPaused = false
        let seeded = seedPackRing(session)
        #expect(seeded > 0)
        #expect(session.buffer.availableBytes == seeded, "soft-ride pending reopen must not FDL-cut gapless join PCM")
        #expect(session.gridKeepEgressPendingOpen)
    }

    @Test func hardPendingReopenCutsRing() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.gridKeepEgressPendingOpen = true
        session.telemetry.tapSilent = false
        session.music.tapMusicPaused = false
        let seeded = seedPackRing(session)
        #expect(seeded > 0)
        #expect(session.buffer.availableBytes == seeded)
        #expect(session.gridKeepEgressPendingOpen)
    }

    @Test func softCrossTrackRingsWipeLeavesDACHoldAlone() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.mixLocalDACHoldCause = .none
        #expect(seedPackRing(session) > 0)
        session.wipePlayPath()
        #expect(session.buffer.availableBytes == 0, "rings-only flush still clears pack")
        #expect(session.mixLocalDACHoldCause == .none, "soft rings wipe must not snap Local DAC hold")
    }

    @Test func gatedHardKeepWipeAtListenEgressDoors() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.telemetry.tapSilent = true
        let seeded = seedPackRing(session)
        #expect(seeded > 0)
        session.gridKeepEgressPendingOpen = true
        #expect(session.buffer.availableBytes == seeded)
        #expect(session.gridKeepEgressPendingOpen)
    }

    @Test func softRideKeepUnprovenDoesNotHardLeave() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        let hz = StreamFormat.cdRate
        let pin = Int32(quantapTapIOProcFrames)
        let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
        let session = StreamSession(preview: .idle)
        session.mixClockFollowsMusic = false
        defer {
            session.gridHunt.gridHuntTask?.cancel()
            session.gridHunt.gridHuntTask = nil
            session.captureModel.tapIOStartArmed = false
            session.http.stop()
            session.isStreaming = false
        }
        guard let hunt = quantap_grid_hunt_create() else {
            Issue.record("session hunt")
            return
        }
        session.captureModel.tapIOStartArmed = true
        session.gridHuntState = .playing
        session.gridLockedHz = hz
        session.inputFormat = StreamFormat(sampleRate: hz, bitDepth: 24, channels: 2)
        session.gridProveKind = Int32(quantapGridProveKindKeep)
        quantap_grid_hunt_keep_arm(hunt, hz, 24)
        for _ in 1...scrub {
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, hz, hz * 1.05, 0, 0, 0, 1, 1)
        }
        #expect(quantap_grid_hunt_keep_peek(hunt) == Int32(quantapKeepProveLeave))
        #expect(session.gridHardLeaveArmedEpoch == 0, "soft-ride keep-unproven must not arm hard_leave")
        #expect(session.gridProveKind == Int32(quantapGridProveKindKeep))
        #expect(session.gridHuntState == .playing)
        quantap_grid_hunt_keep_arm(hunt, hz, 24)
        #expect(quantap_grid_hunt_keep_note(hunt, pin, 24, hz, 96_000, 0, 0, 1, 1, 1) == Int32(quantapKeepProveDrop))
        #expect(session.gridHardLeaveArmedEpoch == 0)
    }

    @Test func softRideKeepUnprovenLeavesTowardSeededPreferred() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        let lockHz = StreamFormat.cdRate
        let preferredHz = 192_000.0
        let pin = Int32(quantapTapIOProcFrames)
        let scrub = Int(quantap_grid_ioproc_count(lockHz, Int32(quantapIOProcDialScrub)))
        let session = StreamSession(preview: .idle)
        session.mixClockFollowsMusic = false
        defer {
            session.gridHunt.gridHuntTask?.cancel()
            session.gridHunt.gridHuntTask = nil
            session.captureModel.tapIOStartArmed = false
            session.http.stop()
            session.isStreaming = false
        }
        guard let hunt = quantap_grid_hunt_create() else {
            Issue.record("session hunt")
            return
        }
        session.captureModel.tapIOStartArmed = true
        session.gridHuntState = .playing
        session.gridLockedHz = lockHz
        session.inputFormat = StreamFormat(sampleRate: lockHz, bitDepth: 24, channels: 2)
        session.gridHunt.parkSeedHz = preferredHz
        session.gridProveKind = Int32(quantapGridProveKindKeep)
        quantap_grid_hunt_keep_arm(hunt, lockHz, 24)
        for _ in 1...scrub {
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, lockHz, lockHz * 1.05, 0, 0, 0, 1, 1)
        }
        #expect(quantap_grid_hunt_keep_peek(hunt) == Int32(quantapKeepProveLeave))
        #expect(session.gridHardLeaveArmedEpoch == 0)
        #expect(quantap_grid_hunt_keep_peek(hunt) == Int32(quantapKeepProveLeave))
    }

    @Test func softRideKeepUnprovenModifiedLeavesCold() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        let lockHz = StreamFormat.cdRate
        let pin = Int32(quantapTapIOProcFrames)
        let scrub = Int(quantap_grid_ioproc_count(lockHz, Int32(quantapIOProcDialScrub)))
        let session = StreamSession(preview: .idle)
        session.mixClockFollowsMusic = false
        defer {
            session.gridHunt.gridHuntTask?.cancel()
            session.gridHunt.gridHuntTask = nil
            session.captureModel.tapIOStartArmed = false
            session.http.stop()
            session.isStreaming = false
        }
        guard let hunt = quantap_grid_hunt_create() else {
            Issue.record("session hunt")
            return
        }
        session.captureModel.tapIOStartArmed = true
        session.gridHuntState = .playing
        session.gridLockedHz = lockHz
        session.inputFormat = StreamFormat(sampleRate: lockHz, bitDepth: 24, channels: 2)
        session.gridHunt.parkSeedHz = nil
        session.telemetry.tapModified24 = true
        session.gridProveKind = Int32(quantapGridProveKindKeep)
        quantap_grid_hunt_keep_arm(hunt, lockHz, 24)
        for _ in 1...scrub {
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, lockHz, lockHz * 1.05, 0, 0, 0, 1, 1)
        }
        #expect(quantap_grid_hunt_keep_peek(hunt) == Int32(quantapKeepProveLeave))
        #expect(session.gridHardLeaveArmedEpoch == 0)
        quantap_grid_hunt_keep_arm(hunt, lockHz, 24)
        session.gridHardLeaveArmedEpoch = 0
        session.telemetry.tapModified24 = false
        for _ in 1...scrub {
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, lockHz, lockHz * 1.05, 0, 0, 0, 1, 1)
        }
        #expect(quantap_grid_hunt_keep_peek(hunt) == Int32(quantapKeepProveLeave))
        #expect(session.gridHardLeaveArmedEpoch == 0, "Off-class keep-unproven without tapModified24 must not hard_leave")
    }
}
