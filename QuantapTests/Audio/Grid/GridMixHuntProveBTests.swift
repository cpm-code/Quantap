@testable import Quantap
import XCTest

extension GridMixHuntTests {
    func testProvenLockMustNotRehuntOnPoisonSeed() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 96_000, packHz: 96_000, musicIO: 1, absorb: 1, confirm24: Int32(gridFull))
        let startNs: UInt64 = 40_000_000_000
        var d = QuantapGridHuntDecision()
        for i in 1...8 {
            sensors.cadenceSeq = UInt64(i)
            sensors.nowNs = startNs + UInt64(i) * 50_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "proven play window \(i) must not seed≠lock rehunt")
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait))
            XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))
        }
        XCTAssertEqual(
            GridSession.playingMode(
                silent: false, musicIO: true
            ),
            .proven
        )
        // Every CaseIterable mode is classified.
        for mode in GridPlayingMode.allCases {
            XCTAssertEqual(GridPlayingMode(rawValue: mode.rawValue), mode)
        }
        XCTAssertEqual(GridSession.playingMode(silent: true, musicIO: true), .pauseHold)
        XCTAssertEqual(
            GridSession.playingMode(
                silent: false, musicIO: false
            ),
            .pauseHold
        )
        XCTAssertEqual(
            GridSession.playingMode(
                silent: false, musicIO: true
            ),
            .proven,
            "mod+confirm0 stays proven"
        )
    }

    /// Trusted seed + high-m waits until
    /// step-off strict bad after cadence settle + Off grace (Play needs slidingOn).
    func testTrustedSeedHighMessColdSteps() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        fx.arm(candidateHz: 96_000, packHz: 192_000, startNs: 1_000_000_000)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = 96_000
        sensors.modified24 = 1
        sensors.messyRate = 0.25
        sensors.meanBest = 0.25
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = 96_000
        let bar = Int(quantap_grid_hunt_sliding_off_dwell_windows(96_000))
        XCTAssertEqual(bar, 3)
        var d = QuantapGridHuntDecision()
        for i in 1...cadenceSettleWindows {
            sensors.cadenceSeq = UInt64(i)
            sensors.nowNs = 2_000_000_000 + UInt64(i) * 200_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "high-m alone must not step hunt \(i)")
            XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionStep), "modified streak no longer steps hunt")
            XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionPlay), "must not Play without slidingOn")
        }
        var seq = armHuntSettled(hunt, candidateHz: 96_000, startNs: 2_000_000_000, startSeq: UInt64(bar + 1), measuredHz: 96_000)
        seq = burnHuntingOffGrace(
            hunt,
            candidateHz: 96_000,
            startNs: 2_000_000_000,
            startSeq: seq,
            measuredHz: 96_000
        )
        sensors.slidingOff = 1
        sensors.slidingOn = 0
        sensors.cadenceSeq = seq
        quantapFillOffPin(&sensors)
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "off unit-dyadic steps")
        XCTAssertEqual(d.apply, 1)
        XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionPlay), "must not Play without slidingOn")

        // Empty-DB + high-m: unit-dyadic off after Cadence (never forever-wait).
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: 10_000_000_000)
        sensors.slidingOff = 0
        sensors.slidingOn = 0
        let emptyStartNs: UInt64 = 11_000_000_000
        sensors.measuredHz = StreamFormat.cdRate
        sensors.packHz = StreamFormat.cdRate
        sensors.modified24 = 1
        sensors.messyRate = 0.26
        var emptySeq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: emptyStartNs)
        emptySeq = burnHuntingOffGrace(
            hunt,
            candidateHz: StreamFormat.cdRate,
            startNs: emptyStartNs,
            startSeq: emptySeq
        )
        sensors.slidingOff = 1
        sensors.cadenceSeq = emptySeq
        sensors.nowNs = emptyStartNs
        quantapFillOffPin(&sensors)
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "off unit-dyadic steps")
        XCTAssertEqual(d.apply, 1)
        XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionPlay), "empty-DB must not lock without slidingOn")
    }

    /// slidingOn+depth mayPlay despite pack lag;
    /// step-off strict bad steps (not modified streak).
    func testEmptyDBSlidingOnMayLockDespitePackLag() {
        let bar44 = GridMixHunt.slidingOffDwellWindows(candidateHz: StreamFormat.cdRate)
        XCTAssertEqual(bar44, 2)

        let alive96 = TapCadenceSnapshot(measuredHz: 96_000, lost: false)
        XCTAssertTrue(
            GridMixHunt.mayPlay(
                candidateHz: 96_000,
                cadence: alive96,
                slidingOn: true,
                silent: false,
                gridMayAbsorb: true,
                depthFoldedBits: 24
            ),
            "slidingOn + depth locks despite pack lag"
        )
        XCTAssertFalse(
            GridMixHunt.mayPlay(
                candidateHz: 96_000,
                cadence: alive96,
                slidingOn: false,
                silent: false,
                gridMayAbsorb: true,
                depthFoldedBits: 24
            ),
            "slidingOff must not lock"
        )
        let matchNeed = GridMixHunt.packMatchLockConfirmNeeded(candidateHz: 96_000)
        XCTAssertEqual(
            matchNeed,
            Int(quantap_grid_ioproc_count(96_000, Int32(quantapIOProcDialHuntWait))),
            "96k pack-match allowance is the hunt-wait dial"
        )
        XCTAssertEqual(
            GridMixHunt.packMatchLockConfirmNeeded(candidateHz: StreamFormat.cdRate),
            Int(quantap_grid_ioproc_count(StreamFormat.cdRate, Int32(quantapIOProcDialHuntWait))),
            "44.1 pack-match allowance is its own family dial"
        )

        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: 20_000_000_000)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = StreamFormat.cdRate
        sensors.modified24 = 1
        sensors.messyRate = 0.26
        sensors.meanBest = 0.15
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.cdRate
        sensors.nowNs = 20_500_000_000
        sensors.cadenceSeq = 1
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "modified24 does not hunt")
        XCTAssertEqual(d.apply, 0)
        XCTAssertEqual(d.shouldReject, 0)
    }

    func testUserOverrideDuringHuntPolicy() {
        XCTAssertTrue(GridSession.shouldCancelForUserOverride(state: .hunting))
        XCTAssertTrue(GridSession.shouldCancelForUserOverride(state: .held))
        XCTAssertFalse(GridSession.shouldCancelForUserOverride(state: .idle))
        XCTAssertFalse(GridSession.shouldCancelForUserOverride(state: .playing))
        XCTAssertTrue(GridSession.mayDriveHunt(followsMusic: true))
        XCTAssertFalse(GridSession.mayDriveHunt(followsMusic: false))
    }

    func testHeldStateWalkExhaustOnly() {
        XCTAssertEqual(GridSession.holdCause(state: .held), .waitExpired)
        // Walk exhaust: every rate tried → no next candidate → Held.
        XCTAssertNil(GridMixHunt.nextCandidate(after: 192_000, tried: GridSession.huntRates))
    }

    func testHuntNeverHoldsFromElapsedTimeAlone() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let staleStart: UInt64 = 1_000_000_000
        let nowNs = staleStart + UInt64(400.0 * 1_000_000_000)
        fx.arm(candidateHz: 96_000, startNs: staleStart, armCadenceSeq: 1, candidateBits: 24)
        _ = armHuntSettled(hunt, candidateHz: 96_000, startNs: nowNs)
        let sensors = QuantapGridHuntSensors.fixture(measuredHz: 96_000, packHz: 96_000, musicIO: 1, absorb: 1, nowNs: nowNs, cadenceSeq: 100)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionHeld), "no whole-hunt timer — elapsed time alone must not Hold")
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "after Cadence, empty confirm waits")
    }
}

extension GridMixHuntTests {
    func testProveWallSecondsAtMixAnd192() {
        for hz in GridSession.huntRates {
            let need = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialHuntWait)))
            let window = Double(quantap_grid_depth_window_frames(hz)) / hz
            XCTAssertEqual(GridMixHunt.cadenceWindowSeconds(candidateHz: hz), window, accuracy: 1e-9, "cadence window @\(hz)")
            XCTAssertEqual(GridMixHunt.packMatchLockConfirmNeeded(candidateHz: hz), need, "confirm need @\(hz)")
            XCTAssertEqual(
                GridMixHunt.proveWallSeconds(candidateHz: hz, packHz: hz),
                window * Double(need),
                accuracy: 1e-9,
                "prove wall pack-match @\(hz)"
            )
        }
        let lagNeed = Int(quantap_grid_ioproc_count(192_000, Int32(quantapIOProcDialHuntWait)))
        let w192 = Double(quantap_grid_depth_window_frames(192_000)) / 192_000.0
        XCTAssertEqual(
            GridMixHunt.proveWallSeconds(candidateHz: 192_000, packHz: 96_000),
            w192 * Double(lagNeed),
            accuracy: 1e-9,
            "prove wall pack-lag @192"
        )
        XCTAssertEqual(quantap_tap_hunt_hz_keeping_unset_until_match(176_400, 176_400, 192_000), 0, "Money 192: no behind tapN stamp")
        XCTAssertEqual(
            quantap_tap_hunt_hz_keeping_unset_until_match(176_400, 176_400, 96_000),
            0,
            "down 176.4→96: no ahead tapN stamp"
        )
        XCTAssertEqual(
            quantap_tap_hunt_hz_keeping_unset_until_match(192_000, 192_000, 96_000),
            0,
            "parked 192→96: no ahead tapN stamp"
        )
        // Already matched tapN must also refuse behind (44.1→176.4 / Money class).
        XCTAssertEqual(
            quantap_tap_hunt_hz_keeping_unset_until_match(StreamFormat.cdRate, StreamFormat.cdRate, 176_400),
            0,
            "behind phys at 176.4 candidate stays unset"
        )
        XCTAssertEqual(quantap_tap_hunt_hz_keeping_unset_until_match(176_400, 176_400, 176_400), 176_400, "match at 176.4 stamps")
        // Leave-lock Step on rate hop remains C++ Off→Step while locked (existing suites).
    }

    func testCadenceReady96kNoWindowWithC24ZeroMustNotStep() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 41_000_000_000
        fx.arm(candidateHz: 96_000, startNs: startNs)
        let tightCad = 95_973.0
        _ = advanceCadenceTightWindows(hunt, candidateHz: 96_000, count: cadenceSettleWindows, startNs: startNs, measuredHz: tightCad)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        var seq = UInt64(cadenceSettleWindows)
        seq = burnHuntingOffGrace(
            hunt,
            candidateHz: 96_000,
            startNs: startNs,
            startSeq: seq,
            measuredHz: tightCad
        )
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: tightCad, packHz: 96_000, musicIO: 1, absorb: 1, slidingOff: 1, packBits: 24, nowNs: startNs + 600_000_000, cadenceSeq: seq)
        quantapFillOffPin(&sensors)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "off unit-dyadic steps")
        XCTAssertEqual(d.shouldReject, 1)
        XCTAssertEqual(d.mayPlay, 0)
    }

    func testPostCadenceSettleBlocksMayLockUntilMet() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 44_000_000_000
        fx.arm(candidateHz: 96_000, startNs: startNs, candidateBits: 24)
        let seq = armHuntSettled(hunt, candidateHz: 96_000, startNs: startNs)
        var sensors = QuantapGridHuntSensors()
        sensors.tapPeak = 1
        sensors.measuredHz = 96_000
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = 96_000
        sensors.packBits = 24
        sensors.candidateBits = 24
        sensors.depthConsidered = 100
        sensors.depthMaterialStrays = 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + 100_000_000
        var d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.mayPlay, 0, "settled without bit-perfect must not mayPlay")
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "confirm still building after Cadence waits")
        XCTAssertEqual(d.apply, 0)
        _ = quantap_grid_hunt_take_apply(hunt)
        fx.arm(candidateHz: 96_000, startNs: startNs, candidateBits: 24)
        let playSeq = armHuntSettled(hunt, candidateHz: 96_000, startNs: startNs)
        sensors.slidingOn = 1
        sensors.slidingOff = 0
        sensors.depthFoldedBits = 24
        sensors.confirm24 = Int32(gridFull)
        quantapFillCleanLock(&sensors, hz: 96_000)
        sensors.cadenceSeq = playSeq
        sensors.nowNs = startNs + 200_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.mayPlay, 1, "bit-perfect after Cadence plays")
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay))
        XCTAssertEqual(d.bits, 24, "bit-perfect 24 must lock 24-bit")
    }

    func testConfirm24PlaysAfterSettleWithoutFoldedDepth() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 62_000_000_000
        fx.arm(candidateHz: 192_000, packHz: StreamFormat.dvdRate, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_014, packHz: 192_000, musicIO: 1, absorb: 1, slidingOn: 1, confirm24: 1)
        sensors.cadenceSeq = armHuntSettled(
            hunt,
            candidateHz: 192_000,
            startNs: startNs,
            measuredHz: 192_014
        )
        quantapFillCleanLock(&sensors, hz: 192_000)
        sensors.nowNs = startNs + 582_000_000
        XCTAssertEqual(quantap_grid_hunt_play_windows(24), 1, "24 classifier is one dense clean window")
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay), "c24=1 after Cadence Plays — the 24 fold is positive evidence")
        XCTAssertEqual(d.bits, 24)
        XCTAssertEqual(d.mayPlay, 1)
        XCTAssertEqual(d.apply, 1)
    }

    /// 16 needs two pad-only windows; 24 is positive evidence and needs one.
    func testPlayBarIsOneWindowFor24AndTwoFor16() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 199_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs, candidateBits: 16)
        var seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, tapHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOn: 1, confirm16: 1, packBits: 16, candidateBits: 16, depthFoldedBits: 16, tapPeak: 1)
        quantapFillCleanLock(&sensors, hz: StreamFormat.cdRate)
        let need = Int(quantap_grid_ioproc_count(StreamFormat.cdRate, Int32(quantapIOProcDialClean)))
        sensors.ioprocFrames = Int32(quantapTapIOProcFrames)
        for n in 1..<need {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 40_000_000
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "clean 16 short \(n)")
            XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionStep), "clean never Steps")
        }
        seq += 1
        sensors.cadenceSeq = seq
        let play = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(play.action, Int32(quantapGridHuntActionPlay), "cleanNeed IOProcs lock 16")
        XCTAssertEqual(play.bits, 16)
        XCTAssertEqual(play.apply, 1)
    }
}
