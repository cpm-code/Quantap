@testable import Quantap
import XCTest

extension GridMixHuntTests {
    func testHuntIgnoresStalePostLockProve() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 80_000_000_000
        fx.arm(candidateHz: StreamFormat.dvdRate, packHz: StreamFormat.cdRate, startNs: startNs, candidateBits: 24)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = StreamFormat.dvdRate
        sensors.musicIO = 1
        sensors.prove = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.dvdRate
        var d = QuantapGridHuntDecision()
        for i in 1...2 {
            sensors.cadenceSeq = UInt64(i)
            sensors.nowNs = startNs + UInt64(i) * 50_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "pre-lock prove window \(i)")
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "window \(i)")
        }
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1, "Cadence must advance while stale prove is armed")
        sensors.slidingOn = 1
        sensors.modified24 = 0
        sensors.depthFoldedBits = 24
        sensors.confirm24 = Int32(gridFull)
        quantapFillCleanLock(&sensors, hz: StreamFormat.dvdRate)
        sensors.cadenceSeq = 3
        sensors.nowNs = startNs + 300_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay))
        XCTAssertEqual(d.apply, 1, "stale prove must not block hunt play")
        XCTAssertEqual(d.bits, 24)
    }

    func testHuntPhasePauseDistinctFromLockedPause() {
        let huntPause = GridSession.step(.hunting, .pause)
        XCTAssertEqual(huntPause.phase, .hunting)
        XCTAssertEqual(huntPause.playingMode, .proven)
        XCTAssertFalse(huntPause.playingMode == .pauseHold)

        let lockedPause = GridSession.step(.playing, .pause)
        XCTAssertEqual(lockedPause.playingMode, .pauseHold)
    }

    func testLockedPauseAndUnpauseMustNotRehunt() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let lockNs: UInt64 = 5_000_000_000
        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, confirm16: Int32(gridFull), nowNs: lockNs, cadenceSeq: 1)
        var d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait))
        XCTAssertEqual(d.apply, 0)
        XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))

        sensors.musicIO = 0
        sensors.modified24 = 1
        sensors.confirm16 = 0
        sensors.confirm24 = 0
        for i in 1...6 {
            sensors.cadenceSeq = UInt64(i + 1)
            sensors.nowNs = lockNs + UInt64(i) * 200_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "pause window \(i)")
            XCTAssertEqual(d.apply, 0, "pause window \(i) must not rehunt")
            XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting), "pause \(i)")
        }

        sensors.musicIO = 1
        sensors.silent = 1
        for i in 1...4 {
            sensors.cadenceSeq = UInt64(10 + i)
            sensors.nowNs = lockNs + 2_000_000_000 + UInt64(i) * 200_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "silent window \(i) must not rehunt")
            XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))
        }

        sensors.silent = 0
        sensors.musicIO = 1
        sensors.modified24 = 1
        sensors.confirm16 = 0
        let unpauseNs = lockNs + 3_000_000_000
        for i in 1...5 {
            sensors.cadenceSeq = UInt64(20 + i)
            sensors.nowNs = unpauseNs + UInt64(i) * 100_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "unpause mod+confirm0 window \(i) must not rehunt while locked")
            XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))
        }

        sensors.measuredHz = StreamFormat.cdRate
        sensors.modified24 = 1
        sensors.confirm16 = 0
        sensors.messyRate = 0.25
        sensors.nowNs = unpauseNs + 600_000_000
        sensors.slidingOff = 1
        d = feedLockedSlidingOffDwell(
            hunt, sensors: &sensors, lockedHz: StreamFormat.cdRate, startSeq: 30
        )
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "sustained unit-dyadic off at pack≈lock must step")
        _ = quantap_grid_hunt_take_apply(hunt)
        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)

        sensors.measuredHz = 96_000
        sensors.modified24 = 1
        sensors.confirm16 = 0
        sensors.slidingOff = 0
        sensors.cadenceSeq = 51
        sensors.nowNs = unpauseNs + 750_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "measured away from lock Steps (#655)")
        XCTAssertEqual(d.nextHz, 96_000, accuracy: 0.5)
        _ = quantap_grid_hunt_take_apply(hunt)
        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)

        sensors.packHz = 96_000
        sensors.measuredHz = StreamFormat.cdRate
        sensors.slidingOff = 1
        sensors.nowNs = unpauseNs + 1_200_000_000
        d = feedLockedSlidingOffDwell(
            hunt, sensors: &sensors, lockedHz: StreamFormat.cdRate, startSeq: 69
        )
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1)
    }

    func testLockedSustainedGridDropMustRehunt() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = 96_000
        sensors.modified24 = 1
        sensors.messyRate = 0.25
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = 96_000
        let startNs: UInt64 = 10_000_000_000
        var d = QuantapGridHuntDecision()
        sensors.nowNs = startNs + 200_000_000
        d = feedLockedSlidingOffDwell(
            hunt, sensors: &sensors, lockedHz: 96_000, startSeq: 1
        )
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "sustained unit-dyadic off at pack≈lock must Step")
        XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))

        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        sensors.packHz = StreamFormat.cdRate
        sensors.nowNs = startNs + 2_000_000_000
        d = feedLockedSlidingOffDwell(
            hunt, sensors: &sensors, lockedHz: 96_000, startSeq: 20
        )
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "sustained pack≠lock unit-dyadic off must Step")
        XCTAssertEqual(d.apply, 1)

        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        sensors.measuredHz = StreamFormat.cdRate
        sensors.packHz = 96_000
        sensors.modified24 = 0
        sensors.confirm16 = Int32(gridFull)
        sensors.confirm24 = 0
        sensors.slidingOff = 0
        sensors.cadenceSeq = 101
        sensors.nowNs = startNs + 5_050_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "measured away from lock Steps (#655)")
        XCTAssertEqual(d.nextHz, StreamFormat.cdRate, accuracy: 0.5)
    }

    func testLockedSeedMismatchMustNotRehunt() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 192_000)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_000, packHz: 192_000, musicIO: 1, absorb: 1, confirm24: Int32(gridFull))
        let startNs: UInt64 = 30_000_000_000
        var d = QuantapGridHuntDecision()
        for i in 1...8 {
            sensors.cadenceSeq = UInt64(i)
            sensors.nowNs = startNs + UInt64(i) * 50_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "seed≠lock alone must not rehunt (\(i))")
            XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))
        }

        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)
        sensors.measuredHz = StreamFormat.cdRate
        sensors.packHz = StreamFormat.cdRate
        sensors.modified24 = 1
        sensors.confirm16 = 0
        sensors.confirm24 = 0
        sensors.messyRate = 0.25
        for i in 1...2 {
            sensors.cadenceSeq = UInt64(20 + i)
            sensors.nowNs = startNs + 2_000_000_000 + UInt64(i) * 50_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "matching seed pre-sustain \(i)")
            XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))
        }

        quantap_grid_hunt_set_proven_rate(hunt, 192_000)
        sensors.measuredHz = 192_000
        sensors.packHz = 192_000
        for i in 1...2 {
            sensors.cadenceSeq = UInt64(40 + i)
            sensors.nowNs = startNs + 4_000_000_000 + UInt64(i) * 50_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "no-seed pre-sustain \(i) must not rehunt")
        }
    }
}

extension GridMixHuntTests {
    func testCppListenVoteLockAndModifiedStep() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 1_000_000_000
        let armSeq: UInt64 = 11
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs, armCadenceSeq: armSeq)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, tapHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, nowNs: startNs + 421_000_000, cadenceSeq: 1, tapPeak: 1)
        var d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.mayPlay, 0, "pre-settle must not lock")
        XCTAssertEqual(d.apply, 0)
        let lockSeq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs + 842_000_000, startSeq: 2)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        sensors.slidingOff = 0
        sensors.slidingOn = 1
        sensors.depthFoldedBits = 16
        sensors.confirm16 = Int32(gridFull)
        sensors.confirm24 = 0
        sensors.modified24 = 0
        sensors.packHz = StreamFormat.cdRate
        sensors.tapHz = StreamFormat.cdRate
        quantapFillCleanLock(&sensors, hz: StreamFormat.cdRate)
        sensors.cadenceSeq = lockSeq
        sensors.nowNs = startNs + 842_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay))
        XCTAssertEqual(d.apply, 1)
        XCTAssertEqual(d.bits, 16)
        XCTAssertEqual(d.armCadenceSeq, armSeq)
        _ = quantap_grid_hunt_take_apply(hunt)

        let stepArmNs: UInt64 = startNs + 2_000_000_000
        let stepArmSeq: UInt64 = 40
        quantap_grid_hunt_arm(
            hunt,
            Int32(quantapGridHuntStateHunting),
            StreamFormat.dvdRate,
            StreamFormat.dvdRate,
            quantap_grid_hunt_mask_insert(0, StreamFormat.cdRate),
            stepArmNs,
            stepArmSeq,
            0
        )
        sensors.measuredHz = StreamFormat.dvdRate
        sensors.confirm16 = 0
        sensors.confirm24 = 0
        sensors.modified24 = 0
        sensors.packHz = StreamFormat.dvdRate
        sensors.tapHz = StreamFormat.dvdRate
        sensors.slidingOff = 0
        sensors.slidingOn = 0
        sensors.depthFoldedBits = 0
        sensors.depthConsidered = 0
        sensors.depthPadZeros = 0
        sensors.depthMaterialStrays = 0
        sensors.packBits = 0
        sensors.candidateBits = 0
        sensors.ioprocBudget = 0
        sensors.ioprocBadCount = 0
        sensors.ioprocFrames = 0
        sensors.ioprocFirstOff = -1
        sensors.cadenceSeq = 1
        sensors.nowNs = stepArmNs + 335_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "empty window 1")
        XCTAssertEqual(d.apply, 0, "empty window 1")
        XCTAssertEqual(d.stepWindowBudget, 0, "miss leash removed — probe budget stays 0")
        let emptySeq = armHuntSettled(hunt, candidateHz: StreamFormat.dvdRate, startNs: stepArmNs + 670_000_000, startSeq: 2)
        sensors.cadenceSeq = emptySeq
        sensors.nowNs = stepArmNs + 1_005_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "empty after Cadence waits")
        XCTAssertEqual(d.apply, 0, "empty after Cadence waits")
        XCTAssertEqual(d.armCadenceSeq, stepArmSeq)

        let earlyArmNs: UInt64 = stepArmNs + 5_000_000_000
        fx.arm(candidateHz: 96_000, packHz: StreamFormat.cdRate, startNs: earlyArmNs, armCadenceSeq: 70)
        XCTAssertEqual(quantap_grid_hunt_seen_cadence_gap(hunt), 0)
        sensors.measuredHz = 88_200
        sensors.lost = 0
        sensors.silent = 0
        sensors.confirm16 = 0
        sensors.confirm24 = 2
        sensors.modified24 = 0
        sensors.absorb = 1
        sensors.packHz = StreamFormat.cdRate
        sensors.cadenceSeq = 1
        sensors.nowNs = earlyArmNs + 200_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "wrongHz Steps to measured Cadence (#655)")
        XCTAssertEqual(d.apply, 1)
        XCTAssertEqual(d.nextHz, 88_200, accuracy: 0.5)
        XCTAssertEqual(d.mayPlay, 0)
        XCTAssertEqual(d.seenCadenceGap, 0)
        XCTAssertEqual(d.why, Int32(quantapGridHuntWhyWrongHz))
        XCTAssertEqual(d.aliveWindows, 0)

        sensors.lost = 1
        sensors.measuredHz = 0
        sensors.confirm16 = 0
        sensors.confirm24 = 0
        sensors.cadenceSeq = 2
        sensors.nowNs = earlyArmNs + 250_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_grid_hunt_seen_cadence_gap(hunt), 1)
        XCTAssertEqual(d.seenCadenceGap, 1)
        XCTAssertEqual(d.why, Int32(quantapGridHuntWhyNone), "cadence-lost wait omits skip why")

        sensors.lost = 0
        sensors.measuredHz = 88_200
        sensors.confirm24 = 2
        sensors.modified24 = 0
        sensors.absorb = 1
        sensors.cadenceSeq = 3
        sensors.nowNs = earlyArmNs + 400_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "post-gap wrongHz still waits")
        XCTAssertEqual(d.mayPlay, 0)
        XCTAssertEqual(d.why, Int32(quantapGridHuntWhyNone))
        XCTAssertEqual(d.aliveWindows, 0, "wrongHz must not burn alive")

        sensors.modified24 = 1
        sensors.confirm24 = 0
        sensors.cadenceSeq = 4
        sensors.nowNs = earlyArmNs + 450_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "wrongHz+mod waits")
        XCTAssertEqual(d.shouldReject, 0)
        XCTAssertEqual(d.why, Int32(quantapGridHuntWhyNone))

        let dwellArmNs: UInt64 = earlyArmNs + 5_000_000_000
        quantap_grid_hunt_arm(
            hunt,
            Int32(quantapGridHuntStateHunting),
            96_000,
            96_000,
            quantap_grid_hunt_mask_insert(0, StreamFormat.cdRate),
            dwellArmNs,
            80,
            0
        )
        sensors.measuredHz = 96_000
        sensors.lost = 0
        sensors.silent = 0
        sensors.slidingOff = 0
        sensors.slidingOn = 0
        sensors.modified24 = 1
        sensors.messyRate = 0.26
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = 96_000
        sensors.tapHz = 0
        sensors.cadenceSeq = 1
        sensors.nowNs = dwellArmNs + 200_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait))
        XCTAssertEqual(d.shouldReject, 0, "pre-settle must not step")
        var stepSeq = armHuntSettled(hunt, candidateHz: 96_000, startNs: dwellArmNs + 250_000_000, startSeq: 2)
        stepSeq = burnHuntingOffGrace(
            hunt,
            candidateHz: 96_000,
            startNs: dwellArmNs + 250_000_000,
            startSeq: stepSeq,
            noGapWait: true
        )
        sensors.slidingOff = 1
        sensors.slidingOn = 0
        sensors.cadenceSeq = stepSeq
        sensors.nowNs = dwellArmNs + 250_000_000
        quantapFillOffPin(&sensors)
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "off unit-dyadic steps")
        XCTAssertEqual(d.shouldReject, 1)
        _ = quantap_grid_hunt_take_apply(hunt)

        let lagArmNs: UInt64 = dwellArmNs + 2_000_000_000
        quantap_grid_hunt_arm(
            hunt,
            Int32(quantapGridHuntStateHunting),
            StreamFormat.cdRate,
            StreamFormat.cdRate,
            quantap_grid_hunt_mask_insert(0, 96_000),
            lagArmNs,
            81,
            0
        )
        sensors.measuredHz = 44_095
        sensors.slidingOff = 0
        sensors.slidingOn = 0
        sensors.modified24 = 0
        sensors.confirm24 = Int32(gridFull)
        sensors.depthConsidered = 100
        sensors.depthMaterialStrays = 1
        sensors.depthPadZeros = 0
        sensors.depthFoldedBits = 24
        sensors.packHz = StreamFormat.cdRate
        sensors.tapHz = StreamFormat.cdRate
        sensors.cadenceSeq = 1
        sensors.nowNs = lagArmNs + 40_000_000
        let lagSeq = armHuntSettled(
            hunt,
            candidateHz: StreamFormat.cdRate,
            startNs: lagArmNs + 40_000_000,
            startSeq: 1,
            measuredHz: 44_095
        )
        sensors.slidingOn = 1
        sensors.depthFoldedBits = 24
        quantapFillCleanLock(&sensors, hz: StreamFormat.cdRate)
        sensors.cadenceSeq = lagSeq
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay))
        XCTAssertTrue(d.mayPlay != 0)
        XCTAssertEqual(d.bits, 24)
        _ = quantap_grid_hunt_take_apply(hunt)

        XCTAssertEqual(
            quantap_grid_hunt_should_reject_after_alive(
                StreamFormat.dvdRate, 0, StreamFormat.dvdRate, 0, 1
            ),
            0,
            "at-candidate with absorb never rejects — step is slidingOff only"
        )
        XCTAssertEqual(
            quantap_grid_hunt_should_reject_after_alive(
                StreamFormat.dvdRate, 0, StreamFormat.dvdRate, 0, 0
            ),
            1,
            "Start-hog park rejects"
        )

        let missArmNs: UInt64 = lagArmNs + 2_000_000_000
        fx.arm(candidateHz: StreamFormat.dvdRate, startNs: missArmNs, armCadenceSeq: 90)
        sensors.measuredHz = StreamFormat.dvdRate
        sensors.slidingOff = 0
        sensors.slidingOn = 0
        sensors.modified24 = 0
        sensors.depthFoldedBits = 0
        sensors.packBits = 0
        sensors.candidateBits = 0
        sensors.ioprocBudget = 0
        sensors.ioprocBadCount = 0
        sensors.ioprocFrames = 0
        sensors.ioprocFirstOff = -1
        sensors.packHz = StreamFormat.dvdRate
        sensors.confirm16 = 0
        sensors.confirm24 = 0
        let missSeq = armHuntSettled(hunt, candidateHz: StreamFormat.dvdRate, startNs: missArmNs, startSeq: 1)
        sensors.cadenceSeq = missSeq
        sensors.nowNs = missArmNs + 335_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "empty after Cadence waits")
        XCTAssertEqual(d.apply, 0, "empty after Cadence waits")
    }
}
