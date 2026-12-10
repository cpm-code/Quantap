@testable import Quantap
import XCTest

extension GridMixHuntTests {
    func testStalePreviousMixTapNativeResetsSettle() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 95_000_000_000
        // 48k already rejected; candidate is 44.1.
        let tried48 = quantap_grid_hunt_mask_insert(0, StreamFormat.dvdRate)
        fx.arm(candidateHz: StreamFormat.cdRate, packHz: StreamFormat.dvdRate, triedMask: tried48, startNs: startNs, candidateBits: 24)
        var seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        // stale previous Mix ASBD
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.dvdRate, tapHz: StreamFormat.dvdRate, musicIO: 1, absorb: 1, slidingOff: 1, modified24: 1, nowNs: startNs + 40_000_000)
        seq += 1
        sensors.cadenceSeq = seq
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1, "stale tapNative must not reset settle (#655 Mix measure)")
        XCTAssertNotEqual(d.why, Int32(quantapGridHuntWhyWrongHz), "stale tried tapNative is not a jump")
    }

    /// After Mix hop Swift clears tapHuntNativeHz (unset=match). Cadence at
    /// candidate + unset tapNative must settle and Off→Step despite pack lag.
    func testUnsetTapNativeAllowsSettleAndOffStepDespitePackLag() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 96_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, packHz: StreamFormat.dvdRate, startNs: startNs, candidateBits: 24)
        var seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        seq = burnHuntingOffGrace(
            hunt,
            candidateHz: StreamFormat.cdRate,
            startNs: startNs,
            startSeq: seq
        )
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
        let procs = Int(quantap_hunt_preroll_samples(StreamFormat.cdRate)) / Int(quantapTapIOProcFrames)
        // pack still catching up; tapHz cleared on Mix hop
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.dvdRate, tapHz: 0, musicIO: 1, absorb: 1, slidingOff: 1, modified24: 1, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(quantapGridHuntCadenceWindowSamples), ioprocFirstOff: bad.first)
        var d = QuantapGridHuntDecision()
        for _ in 1...(procs + 2) {
            seq += 1
            sensors.cadenceSeq = seq
            d = quantap_grid_hunt_on_window(hunt, sensors)
            if d.action == Int32(quantapGridHuntActionStep) {
                break
            }
        }
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "unset tapNative + pack lag must still Off→Step after Cadence")
        XCTAssertEqual(d.apply, 1)
        XCTAssertGreaterThan(d.nextHz, 0)
    }

    func testOffIoprocPreRollStepsWhenPackMatches() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 92_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs)
        var seq = armHuntSettled(hunt, candidateHz: 192_000, startNs: startNs)
        seq = burnHuntingOffGrace(
            hunt, candidateHz: 192_000, startNs: startNs, startSeq: seq
        )
        let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
        let procs = Int(quantap_hunt_preroll_samples(192_000)) / Int(quantapTapIOProcFrames)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_000, packHz: 192_000, musicIO: 1, absorb: 1, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(quantapGridHuntCadenceWindowSamples), ioprocFirstOff: bad.first)
        _ = procs
        sensors.cadenceSeq = seq
        let stepped = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(stepped.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(stepped.apply, 1, "hunting Off after grace Steps when pack matches")
        XCTAssertEqual(stepped.shouldReject, 1)
    }

    /// Play still locks when pack matches and depth folds after Cadence.
    func testPlayAfterPackMatchesStillWorks() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 93_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs)
        var seq = armHuntSettled(hunt, candidateHz: 192_000, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_000, packHz: 192_000, tapHz: 192_000, musicIO: 1, absorb: 1, slidingOn: 1, confirm24: Int32(gridFull), depthFoldedBits: 24, tapPeak: 1)
        quantapFillCleanLock(&sensors, hz: 192_000)
        sensors.nowNs = startNs
        seq += 1
        sensors.cadenceSeq = seq
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay))
        XCTAssertEqual(d.apply, 1)
        XCTAssertEqual(d.bits, 24)
        XCTAssertEqual(d.packHz, 192_000, accuracy: 0.5)
    }

    func testLockedPauseSlideModAtLockMustNotSlidingOffRehunt() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOff: 1, modified24: 1)
        let startNs: UInt64 = 25_000_000_000
        sensors.nowNs = startNs
        sensors.cadenceSeq = 1
        XCTAssertFalse(GridSession.isPauseOrSilent(silent: false, musicIO: true), "mod+slide=off with musicIO is not pause-class")
        let d = feedLockedSlidingOffDwell(hunt, sensors: &sensors, lockedHz: StreamFormat.cdRate, startSeq: 1)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "sustained mod+slide=off at lock must Step")
        XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))
    }

    func testHuntEgressStaysSilentUntilOpenAfterProven() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        // Reset process-wide gate leftover from prior tests.
        quantap_grid_hunt_disarm(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "disarm sticky-closes")
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: 1, armCadenceSeq: 1, candidateBits: 24)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "arm closes egress")
        XCTAssertEqual(quantap_audio_locked_hz(), 0, accuracy: 0.1)
        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)
        XCTAssertEqual(quantap_audio_locked_hz(), StreamFormat.cdRate, accuracy: 0.1)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "proven publishes lock but must not open DAC before post-lock unmute")
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "open_egress opens DAC gate")
        quantap_grid_hunt_silence_egress(hunt)
        XCTAssertEqual(quantap_audio_locked_hz(), StreamFormat.cdRate, accuracy: 0.1, "silence keeps lock Hz for reopen")
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "silence closes gate")
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "open_egress reopens while lock Hz published")
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0)
        // Duplicate Play must not re-call set_proven while open (would sticky-close mid-play).
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "re-proven after open must re-close")
        quantap_grid_hunt_disarm(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "disarm sticky-closes")
    }
}

extension GridMixHuntTests {
    func testDisarmStickyClosesEgressGate() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_disarm(hunt)
        fx.arm(candidateHz: 96_000, startNs: 1, armCadenceSeq: 1, candidateBits: 24)
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "open")
        quantap_grid_hunt_disarm(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "disarm sticky-closes (source hold)")
        quantap_grid_hunt_silence_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "silence after sticky disarm stays closed")
    }

    func testLockedFirstOffDoesNotGateUntilSourceCommit() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_disarm(hunt)
        let locked = StreamFormat.cdRate
        let pin = Int(quantapTapIOProcFrames)
        quantap_grid_hunt_set_proven_rate(hunt, locked)
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "playing: gate open")
        let startNs: UInt64 = 40_000_000_000
        var seq = quantapArmHuntSettled(hunt, candidateHz: locked, startNs: startNs)
        let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
        let window = Int(quantap_grid_depth_window_frames(locked))
        let need = (window + Int(max(0, bad.first)) + pin - 1) / pin
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: locked, packHz: locked, tapHz: locked, musicIO: 1, absorb: 1, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(pin), ioprocFirstOff: bad.first)
        seq += 1
        sensors.cadenceSeq = seq
        let first = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(first.apply, 0, "first locked Off is not leave-lock")
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "raw Off must not gate DAC")
        sensors.ioprocBadCount = 0
        sensors.ioprocFirstOff = -1
        sensors.slidingOff = 0
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + 20_000_000
        _ = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "clean: still open")
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFirstOff = bad.first
        var stepped = QuantapGridHuntDecision()
        for n in 1...need {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 30_000_000
            stepped = quantap_grid_hunt_on_window(hunt, sensors)
            if n < need {
                XCTAssertEqual(stepped.apply, 0, "IOProc \(n) inside the Source window")
                XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "Off \(n): no gate before commit")
            }
        }
        XCTAssertEqual(stepped.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(stepped.apply, 1)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "committed leave-lock gates DAC")
        quantap_grid_hunt_disarm(hunt)
    }
}
