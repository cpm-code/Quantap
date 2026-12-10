@testable import Quantap
import XCTest

extension GridMixHuntTests {
    func testLockedMusicPauseHardGatesEgress() {
        withGridHunt { hunt in
            let locked = StreamFormat.cdRate
            let startNs: UInt64 = 50_000_000_000
            var session = prepareLockedPlayingEgressOpen(hunt: hunt, open: LockedPlayingEgressOpen(hz: locked, startNs: startNs))
            let scrubNeed = Int(quantap_grid_ioproc_count(locked, Int32(quantapIOProcDialScrub)))
            XCTAssertGreaterThan(scrubNeed, 0)
            session.sensors.musicIO = 0
            session.sensors.silent = 0
            session.sensors.softFeed = 0
            _ = driveLockedWindows(hunt: hunt, session: &session, count: scrubNeed, startNs: startNs)
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "in-cadence dark tick is not a pause")
            session.sensors.silent = 1
            let flap = driveLockedWindows(hunt: hunt, session: &session, count: 1, startNs: startNs)
            XCTAssertEqual(flap.apply, 0, "pause waits — does not Step")
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "one silent tick must not sticky-close")
            _ = driveLockedWindows(hunt: hunt, session: &session, count: scrubNeed - 1, startNs: startNs)
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "metered silent pause sticky-gates DAC")
            session.sensors.musicIO = 1
            session.sensors.silent = 0
            _ = driveLockedWindows(hunt: hunt, session: &session, count: 1, startNs: startNs)
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "Music pause sticky — C++ must not auto-reopen on resume")
            quantap_grid_hunt_open_egress(hunt)
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "Swift open_egress clears Music-pause sticky gate")
            quantap_grid_hunt_set_proven_rate(hunt, locked)
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1)
            session.sensors.musicIO = 0
            _ = driveLockedWindows(hunt: hunt, session: &session, count: 1, startNs: startNs)
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "post-lock pause stays gated")
            session.sensors.musicIO = 1
            _ = driveLockedWindows(hunt: hunt, session: &session, count: 1, startNs: startNs)
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "post-lock resume must not reopen before open_egress")
            quantap_grid_hunt_disarm(hunt)
        }
    }

    func testLockedTrackGapSilenceStickyGatesEgress() {
        withGridHunt { hunt in
            let locked = 96_000.0
            let startNs: UInt64 = 60_000_000_000
            var session = prepareLockedPlayingEgressOpen(hunt: hunt, open: LockedPlayingEgressOpen(hz: locked, startNs: startNs))
            session.sensors.musicIO = 1
            session.sensors.silent = 1
            session.sensors.softFeed = 0
            let gap = driveLockedWindows(hunt: hunt, session: &session, count: 1, startNs: startNs)
            XCTAssertEqual(gap.apply, 0, "silence waits — does not Step")
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "locked track-gap silence must keep DAC fed (soft keep)")
            session.sensors.silent = 0
            _ = driveLockedWindows(hunt: hunt, session: &session, count: 1, startNs: startNs, nsStep: 60_000_000)
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "silence→audio stays open — no sticky reopen dance")
            quantap_grid_hunt_disarm(hunt)
        }
    }

    func testLockedLeaveLockOffStaysGatedWhenTapAway() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_disarm(hunt)
        let locked = 96_000.0
        let pin = Int(quantapTapIOProcFrames)
        quantap_grid_hunt_set_proven_rate(hunt, locked)
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0)
        let startNs: UInt64 = 70_000_000_000
        var seq = quantapArmHuntSettled(hunt, candidateHz: locked, startNs: startNs)
        let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
        // still at lock for first Off
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: locked, packHz: locked, tapHz: locked, musicIO: 1, absorb: 1, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(pin), ioprocFirstOff: bad.first)
        seq += 1
        sensors.cadenceSeq = seq
        let window = Int(quantap_grid_depth_window_frames(locked))
        let need = (window + Int(max(0, bad.first)) + pin - 1) / pin
        var first = QuantapGridHuntDecision()
        for n in 1...need {
            sensors.nowNs = startNs + UInt64(n) * 10_000_000
            first = quantap_grid_hunt_on_window(hunt, sensors)
            seq += 1
            sensors.cadenceSeq = seq
        }
        XCTAssertEqual(first.apply, 1, "Source-committed leave-lock")
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "commit hard-gates")
        sensors.tapHz = 192_000
        sensors.ioprocBadCount = 0
        sensors.ioprocFirstOff = -1
        sensors.slidingOff = 0
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + UInt64(need + 1) * 10_000_000
        _ = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "leave-lock clean blip must not reopen when tap native away")
        quantap_grid_hunt_disarm(hunt)
    }

    func testStickySilenceThenScrubFalseOffStaysGated() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_disarm(hunt)
        let locked = 96_000.0
        let pin = Int(quantapTapIOProcFrames)
        let scrubNeed = Int(quantap_grid_ioproc_count(locked, Int32(quantapIOProcDialScrub)))
        XCTAssertGreaterThan(scrubNeed, 0)
        quantap_grid_hunt_set_proven_rate(hunt, locked)
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0)
        let startNs: UInt64 = 80_000_000_000
        var seq = quantapArmHuntSettled(hunt, candidateHz: locked, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: locked, packHz: locked, tapHz: locked, silent: 1, absorb: 1, ioprocBudget: 32, ioprocFrames: Int32(pin), ioprocFirstOff: -1)
        for n in 1...scrubNeed {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 10_000_000
            _ = quantap_grid_hunt_on_window(hunt, sensors)
        }
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "metered silent pause sticky gates")
        sensors.musicIO = 1
        sensors.silent = 0
        let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFirstOff = bad.first
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + UInt64(scrubNeed + 1) * 10_000_000
        _ = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "Off keeps gate")
        sensors.ioprocBadCount = 0
        sensors.ioprocFirstOff = -1
        sensors.slidingOff = 0
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + UInt64(scrubNeed + 2) * 10_000_000
        _ = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "silent sticky + scrub false-Off must stay gated (no egressOpened)")
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "open_egress recovers")
        quantap_grid_hunt_disarm(hunt)
    }

    func testLockedSlidingOnDoesNotRepublishLock() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 30_000_000_000
        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)
        let seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = StreamFormat.cdRate
        sensors.slidingOn = 1
        sensors.confirm24 = Int32(gridFull)
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.cdRate
        sensors.depthConsidered = 100
        sensors.depthMaterialStrays = 1
        sensors.depthFoldedBits = 24
        sensors.nowNs = startNs + 500_000_000
        sensors.cadenceSeq = seq
        for i in 0..<4 {
            sensors.cadenceSeq = seq + UInt64(i)
            sensors.nowNs = startNs + 500_000_000 + UInt64(i) * 80_000_000
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "locked slidingOn window \(i) must not re-play")
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait))
            XCTAssertTrue(d.mayPlay != 0)
        }
    }

    func testLockedRehuntSuppressedWhilePostLockProve() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 192_000)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = 192_000
        sensors.modified24 = 1
        sensors.messyRate = 0.25
        sensors.musicIO = 1
        sensors.prove = 1
        sensors.absorb = 1
        sensors.packHz = 192_000
        let startNs: UInt64 = 60_000_000_000
        var d = QuantapGridHuntDecision()
        for i in 1...8 {
            sensors.cadenceSeq = UInt64(i)
            sensors.nowNs = startNs + UInt64(i) * 50_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "post-lock prove window \(i) must not rehunt")
            XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))
        }

        sensors.prove = 0
        sensors.modified24 = 0
        sensors.confirm24 = Int32(gridFull)
        sensors.cadenceSeq = 20
        sensors.nowNs = startNs + 500_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.apply, 0, "clean window after prove release must stay locked")

        sensors.modified24 = 1
        sensors.confirm16 = 0
        sensors.confirm24 = 0
        sensors.messyRate = 0.25
        sensors.slidingOff = 1
        sensors.nowNs = startNs + 600_000_000
        d = feedLockedSlidingOffDwell(
            hunt, sensors: &sensors, lockedHz: 192_000, startSeq: 20
        )
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "post-prove sustained unit-dyadic off at pack≈lock must step")
        _ = quantap_grid_hunt_take_apply(hunt)
        quantap_grid_hunt_set_proven_rate(hunt, 192_000)

        _ = armHuntSettled(hunt, candidateHz: 192_000, startNs: startNs + 900_000_000, startSeq: 50)
        sensors.measuredHz = 192_000
        sensors.packHz = StreamFormat.cdRate
        sensors.slidingOff = 1
        sensors.slidingOn = 0
        sensors.nowNs = startNs + 1_000_000_000
        d = feedLockedSlidingOffDwell(
            hunt, sensors: &sensors, lockedHz: 192_000, startSeq: 60
        )
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "sustained pack≠lock unit-dyadic off at cadence must step")
    }
}

extension GridMixHuntTests {
    func testLockedListenNeverHoldsFromElapsedTime() {
        withGridHunt { hunt in
            let staleStart: UInt64 = 1_000_000_000
            let nowNs = staleStart + UInt64(400.0 * 1_000_000_000)
            quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), 96_000, 96_000, 0, staleStart, 1, 24)
            quantap_grid_hunt_set_proven_rate(hunt, 96_000)
            _ = armHuntSettled(hunt, candidateHz: 96_000, startNs: nowNs)
            var sensors = huntingArmedSensors(measuredHz: 96_000, packHz: 96_000, packBits: 0, candidateBits: 0, tapHz: 96_000)
            sensors.nowNs = nowNs
            sensors.cadenceSeq = 100
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionHeld))
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait))
        }
    }

    func testRejectAfterAlive() {
        assertRejectAfterAliveRows([
            RejectAfterAliveRow(
                cadenceHz: StreamFormat.dvdRate, candidateHz: StreamFormat.dvdRate,
                silent: true, gridMayAbsorb: true, want: false,
                label: "silence waits — not a reject"
            ),
            RejectAfterAliveRow(
                cadenceHz: StreamFormat.dvdRate, candidateHz: StreamFormat.dvdRate,
                silent: false, gridMayAbsorb: false, want: true,
                label: "hog park rejects candidate"
            ),
            RejectAfterAliveRow(
                cadenceHz: StreamFormat.dvdRate, candidateHz: StreamFormat.dvdRate,
                silent: false, gridMayAbsorb: true, want: false,
                label: "at-candidate with absorb never rejects — step is slidingOff only"
            ),
            RejectAfterAliveRow(
                cadenceHz: 88_200, candidateHz: 96_000,
                silent: false, gridMayAbsorb: true, want: false,
                label: "wrongHz waits — not hog park reject"
            ),
            RejectAfterAliveRow(
                cadenceHz: 88_200, candidateHz: 96_000,
                silent: false, gridMayAbsorb: false, want: false,
                label: "wrongHz never rejects even when absorb=0"
            ),
            RejectAfterAliveRow(
                cadenceHz: 88_200, candidateHz: StreamFormat.cdRate,
                silent: false, gridMayAbsorb: false, want: false,
                label: "hog 48 vs file cand waits on wrongHz"
            ),
        ])
        let wrongHz = TapCadenceSnapshot(measuredHz: 88_200, lost: false)
        for cand in [StreamFormat.cdRate, 96_000.0, 192_000.0] {
            for absorb in [false, true] {
                XCTAssertFalse(
                    huntShouldRejectAfterAlive(
                        cadence: wrongHz,
                        candidateHz: cand,
                        silent: false,
                        gridMayAbsorb: absorb
                    ),
                    "wrongHz wait cand=\(cand) absorb=\(absorb)"
                )
            }
        }
    }

    func testSlidingOffDwellWindowsByCandidateRate() {
        XCTAssertEqual(GridMixHunt.cadenceWindowSamples, Int(quantapGridHuntPinFrames) * Int(quantapGridHuntCadenceHopsPerWindow))
        XCTAssertEqual(GridMixHunt.cadenceWindowSamples, 16_384, "192 pin")
        XCTAssertEqual(Int(quantap_sliding_grid_window_frames()), 16_384)
        XCTAssertEqual(GridMixHunt.cadenceWindowSamples(liveHz: 192_000), GridMixHunt.cadenceWindowSamples)
        XCTAssertEqual(Int(quantapDepthWindowFrames), GridMixHunt.cadenceWindowSamples)
        for hz in [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200.0, 96_000.0, 176_400.0, 192_000.0] {
            let q = Int(TapIOBuffer.readQuantum(liveHz: hz))
            XCTAssertEqual(GridMixHunt.cadenceWindowSamples(liveHz: hz), 8 * q, "\(hz)")
        }
        XCTAssertEqual(Int(quantapGridHuntSlidingOffDwellLow), 2)
        XCTAssertEqual(Int(quantapGridHuntSlidingOffDwellMid), 3)
        XCTAssertEqual(Int(quantapGridHuntSlidingOffDwellHigh), 4)

        let expected: [(Double, Int)] = [
            (StreamFormat.minRate, 2),
            (StreamFormat.cdRate, 2),
            (StreamFormat.dvdRate, 2),
            (88_200, 3),
            (96_000, 3),
            (176_400, 4),
            (192_000, 4),
            (64_000, 3),
            (7_999, 2),
        ]
        for (hz, want) in expected {
            XCTAssertEqual(GridMixHunt.slidingOffDwellWindows(candidateHz: hz), want, "dwell hz=\(hz)")
        }

        XCTAssertEqual(GridHuntRate.allCases.count, 6)
        for rate in GridHuntRate.allCases {
            let bar = GridMixHunt.slidingOffDwellWindows(candidateHz: rate.hz)
            let want = walkRateSlidingOffDwellBar(rate)
            XCTAssertEqual(bar, want, "walk \(rate) hz=\(rate.hz)")
            let cad = TapCadenceSnapshot(measuredHz: rate.hz, lost: false)
            XCTAssertFalse(
                huntShouldRejectAfterAlive(
                    cadence: cad,
                    candidateHz: rate.hz,
                    silent: false,
                    gridMayAbsorb: true
                ),
                "shouldRejectAfterAlive is hog park only — not dwell bar"
            )
        }
    }

    func testDyOnlyHuntStepContract() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 1_000_000_000
        fx.arm(candidateHz: StreamFormat.dvdRate, startNs: startNs, armCadenceSeq: 1)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = StreamFormat.dvdRate
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.dvdRate
        sensors.modified24 = 1
        sensors.messyRate = 0.31
        sensors.meanBest = 0.5

        let settleSeq = armHuntSettled(hunt, candidateHz: StreamFormat.dvdRate, startNs: startNs + 500_000_000, startSeq: 2)
        sensors.cadenceSeq = settleSeq
        sensors.nowNs = startNs + 500_000_000
        var d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "modified24 does not hunt")
        XCTAssertEqual(d.apply, 0, "16384-sample depth window does not hunt")
        XCTAssertEqual(d.shouldReject, 0)

        for messy in [Float(0.31), 0.26, 1.0] {
            sensors.messyRate = messy
            sensors.meanBest = messy
            sensors.slidingOff = 0
            sensors.modified24 = 1
            quantap_grid_hunt_arm(
                hunt,
                Int32(quantapGridHuntStateHunting),
                StreamFormat.dvdRate,
                StreamFormat.dvdRate,
                quantap_grid_hunt_mask_insert(0, StreamFormat.dvdRate),
                startNs + 2_000_000_000,
                settleSeq + 10,
                0
            )
            let seq = armHuntSettled(
                hunt,
                candidateHz: StreamFormat.dvdRate,
                startNs: startNs + 2_100_000_000,
                startSeq: settleSeq + 11
            )
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + 2_200_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "messy=\(messy) modified24 does not hunt")
        }

        fx.arm(candidateHz: 192_000, startNs: startNs + 3_000_000_000, armCadenceSeq: settleSeq + 20)
        sensors.measuredHz = 192_000
        sensors.packHz = 192_000
        sensors.absorb = 0
        sensors.modified24 = 1
        sensors.messyRate = 0.31
        sensors.meanBest = 0.5
        sensors.slidingOff = 1
        sensors.slidingOn = 0
        var hardSeq = armHuntSettled(hunt, candidateHz: 192_000, startNs: startNs + 3_100_000_000, startSeq: settleSeq + 21)
        hardSeq = burnHuntingOffGrace(
            hunt,
            candidateHz: 192_000,
            startNs: startNs + 3_100_000_000,
            startSeq: hardSeq
        )
        sensors.cadenceSeq = hardSeq
        sensors.nowNs = startNs + 3_200_000_000
        quantapFillOffPin(&sensors)
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "off unit-dyadic steps")
        XCTAssertEqual(d.apply, 1, "post-settle unit-dyadic off at the file rate steps")
    }

    func testLockedMayRehuntPackOnly() {
        XCTAssertTrue(GridSession.isPauseOrSilent(silent: true, musicIO: true))
        XCTAssertTrue(GridSession.isPauseOrSilent(silent: false, musicIO: false))
        XCTAssertFalse(GridSession.isPauseOrSilent(silent: false, musicIO: true))
        XCTAssertFalse(GridSession.mayOpenKeepEgress(musicIO: true, silent: true), "silent gap must defer open_egress")
        XCTAssertFalse(GridSession.mayOpenKeepEgress(musicIO: false, silent: false), "Music pause must defer open_egress")
        XCTAssertTrue(GridSession.mayOpenKeepEgress(musicIO: true, silent: false), "live Music may open_egress")
        XCTAssertFalse(huntShouldRehunt(state: .playing, packProvesWrong: false))
        XCTAssertTrue(huntShouldRehunt(state: .playing, packProvesWrong: true))
        XCTAssertFalse(huntShouldRehunt(state: .hunting, packProvesWrong: true), "rehunt only while playing")
    }

    func testRehuntForceColdStartParksWalkFirstNotLastLock() {
        defer {
            _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        }
        XCTAssertTrue(GridHuntOrder.apply(preset: .descending, custom: GridHuntOrder.productionRates))
        XCTAssertEqual(GridSession.huntRates, GridHuntOrderPreset.descending.fixedRates)
        XCTAssertEqual(GridSession.huntOrderFirstHz, 192_000)
        XCTAssertEqual(quantap_grid_hunt_cold_start_hz(), StreamFormat.cdRate, "sanitize default unchanged")
    }

    func testLockedRehuntRequiresMessyStrike() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 192_000)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_000, packHz: 192_000, musicIO: 1, absorb: 1, modified24: 1)
        let startNs: UInt64 = 50_000_000_000
        sensors.messyRate = 0.10
        var d = QuantapGridHuntDecision()
        for i in 1...6 {
            sensors.cadenceSeq = UInt64(i)
            sensors.nowNs = startNs + UInt64(i) * 50_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.apply, 0, "soft mid mod+confirm0 window \(i) must not rehunt")
            XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))
        }

        quantap_grid_hunt_set_proven_rate(hunt, 192_000)
        sensors.messyRate = 0.25
        sensors.nowNs = startNs + 1_000_000_000
        d = feedLockedSlidingOffDwell(
            hunt, sensors: &sensors, lockedHz: 192_000, startSeq: 10
        )
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "sustained locked slidingOff at 192 must Step")

        quantap_grid_hunt_set_proven_rate(hunt, 192_000)
        sensors.packHz = 96_000
        sensors.nowNs = startNs + 2_000_000_000
        d = feedLockedSlidingOffDwell(
            hunt, sensors: &sensors, lockedHz: 192_000, startSeq: 40
        )
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "sustained locked slidingOff must Step")
    }
}
