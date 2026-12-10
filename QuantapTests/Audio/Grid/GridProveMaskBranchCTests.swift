@testable import Quantap
import XCTest

@MainActor
extension GridProveMaskTests {
    func testRateHop44100To192000MuteStopWipeEmptiesPack() {
        guard let session = gatedPlayingSession(lockedHz: StreamFormat.cdRate) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertEqual(session.gridHuntState, .playing)
    }

    func testHardLeaveLockSharesMuteThenWipeWithStep() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        session.gridPreserveLockEgressPending = true
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertEqual(session.gridHuntState, .playing)
        XCTAssertTrue(session.gridPreserveLockEgressPending)
    }

    func testSoftKeepJoinSilenceDoesNotCloseEgress() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0)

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
        XCTAssertEqual(held.action, Int32(quantapGridHuntActionWait))
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "join silence keeps the DAC fed")
        XCTAssertEqual(quantap_audio_locked_hz(), 96_000, accuracy: 0.5)

        var preNotify = join
        preNotify.softFeed = 0
        preNotify.cadenceSeq = 2
        _ = quantap_grid_hunt_on_window(hunt, preNotify)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "join silence before softFeed must not tear the splice")

        var pause = join
        pause.silent = 0
        pause.musicIO = 0
        pause.softFeed = 1
        pause.cadenceSeq = 3
        _ = quantap_grid_hunt_on_window(hunt, pause)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "soft keep must not safety-mute on musicIO=0")
        quantap_grid_hunt_disarm(hunt)
    }

    func testSoftRideSlideResidualAtLockReleasesNotLeave() {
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
            XCTAssertEqual(held.action, Int32(quantapGridHuntActionWait), "soft-ride Hold \(n)")
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "soft-ride never sticky-closes")
            // Shape Off (thisClean=0): Hold — no Release on Cadence@Mix+pack alone.
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, hz, hz, 0, 0, 0, 0, 1)
        }
        XCTAssertEqual(
            quantap_grid_hunt_keep_peek(hunt),
            Int32(quantapKeepProveHold),
            "lossy shape Off Holds soft-ride — no early Release"
        )
        for _ in 1...clean {
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, hz, hz, 0, 0, 1, 1, 1)
        }
        XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveRelease), "shape-clean Releases soft-ride keep")
        XCTAssertEqual(quantap_grid_hunt_keep_watching(hunt), 1)
        XCTAssertEqual(quantap_grid_hunt_soft_riding(hunt, 1), 1)
        XCTAssertEqual(quantap_grid_hunt_soft_riding(hunt, 0), 1, "keepWatch alone rides")
        quantap_grid_hunt_disarm(hunt)
    }

    func testLockedMusicIOFlapBeforeSoftFeedDoesNotGateImmediately() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 192_000)
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0)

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
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "one musicIO=0 tick before softFeed must not tear gapless")
        quantap_grid_hunt_disarm(hunt)
    }

    func testSoftFeedPendingReopenDoesNotCutJoinRing() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.gridKeepEgressPendingOpen = true
        session.telemetry.tapSilent = false
        session.music.tapMusicPaused = false
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded, "soft-ride pending reopen must not FDL-cut gapless join PCM")
        XCTAssertTrue(session.gridKeepEgressPendingOpen)
    }

    func testHardPendingReopenCutsRing() {
        guard let session = gatedPlayingSession(lockedHz: 192_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.gridKeepEgressPendingOpen = true
        session.telemetry.tapSilent = false
        session.music.tapMusicPaused = false
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertTrue(session.gridKeepEgressPendingOpen)
    }

    func testSoftCrossTrackRingsWipeLeavesDACHoldAlone() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.dsp.isUpsamplingEnabled = true
        session.mixLocalDACHoldCause = .none
        XCTAssertGreaterThan(seedPackRing(session), 0)
        session.wipePlayPath()
        XCTAssertEqual(session.buffer.availableBytes, 0, "rings-only flush still clears pack")
        XCTAssertEqual(session.mixLocalDACHoldCause, .none, "soft rings wipe must not snap Local DAC hold")
    }

    func testGatedHardKeepWipeAtListenEgressDoors() {
        guard let session = gatedPlayingSession(lockedHz: 96_000) else { return }
        defer { releaseHuntSession(session) }
        session.telemetry.tapSilent = true
        let seeded = seedPackRing(session)
        XCTAssertGreaterThan(seeded, 0)
        session.gridKeepEgressPendingOpen = true
        XCTAssertEqual(session.buffer.availableBytes, seeded)
        XCTAssertTrue(session.gridKeepEgressPendingOpen)
    }

    func testSoftRideKeepUnprovenDoesNotHardLeave() {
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
            return XCTFail("session hunt")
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
        XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveLeave))
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0, "soft-ride keep-unproven must not arm hard_leave")
        XCTAssertEqual(session.gridProveKind, Int32(quantapGridProveKindKeep))
        XCTAssertEqual(session.gridHuntState, .playing)
        quantap_grid_hunt_keep_arm(hunt, hz, 24)
        XCTAssertEqual(quantap_grid_hunt_keep_note(hunt, pin, 24, hz, 96_000, 0, 0, 1, 1, 1), Int32(quantapKeepProveDrop))
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0)
    }

    func testSoftRideKeepUnprovenLeavesTowardSeededPreferred() {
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
            return XCTFail("session hunt")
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
        XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveLeave))
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0)
        XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveLeave))
    }

    func testSoftRideKeepUnprovenModifiedLeavesCold() {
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
            return XCTFail("session hunt")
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
        XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveLeave))
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0)
        quantap_grid_hunt_keep_arm(hunt, lockHz, 24)
        session.gridHardLeaveArmedEpoch = 0
        session.telemetry.tapModified24 = false
        for _ in 1...scrub {
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, lockHz, lockHz * 1.05, 0, 0, 0, 1, 1)
        }
        XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveLeave))
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0, "Off-class keep-unproven without tapModified24 must not hard_leave")
    }
}
