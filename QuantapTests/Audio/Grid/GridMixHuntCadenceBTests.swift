@testable import Quantap
import XCTest

extension GridMixHuntTests {
    func testCadenceTightCandidateChangeResetsReady() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 40_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs)
        _ = advanceCadenceTightWindows(
            hunt,
            candidateHz: StreamFormat.cdRate,
            count: cadenceSettleWindows,
            startNs: startNs,
            measuredHz: StreamFormat.cdRate
        )
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        fx.arm(candidateHz: 96_000, startNs: startNs + 1, armCadenceSeq: 1)
        let sensors = QuantapGridHuntSensors.fixture(measuredHz: 96_000 * 1.03, packHz: 96_000, musicIO: 1, absorb: 1, slidingOff: 1, nowNs: startNs + 2, cadenceSeq: 2)
        _ = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 0, "new candidate +3% outlier does not settle")
    }

    func testCadenceTightWindowResetsOnHuntTickJitter() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 32_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 0)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, nowNs: startNs, cadenceSeq: 1)
        _ = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1, "one cadence window settles")
        sensors.cadenceSeq = 2
        _ = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1, "a second matching window stays settled")
        sensors.measuredHz = StreamFormat.cdRate * 1.03
        sensors.lost = 0
        sensors.silent = 0
        sensors.slidingOff = 0
        sensors.slidingOn = 0
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.cdRate
        sensors.nowNs = startNs
        sensors.cadenceSeq = 3
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 0, "+3% is off the 2% band")
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait))
        XCTAssertEqual(
            quantap_grid_hunt_is_alive_at_candidate(StreamFormat.cdRate * 1.03, 0, StreamFormat.cdRate),
            0,
            "alive and settle share the 2% band"
        )
    }

    /// Cadence-window settle opens the IOProc vote on that same window.
    /// Sliding on stays. Sliding off with no IOProc count steps.
    func testIoprocVoteOpensWhenCadenceReadyThenSteps() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 46_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs)
        var seq = advanceCadenceTightWindows(hunt, candidateHz: StreamFormat.cdRate, count: cadenceSettleWindows, startNs: startNs)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        XCTAssertEqual(quantap_grid_hunt_ioproc_vote_open(hunt, 1), 1, "cadence settle opens the IOProc vote")
        XCTAssertEqual(quantap_grid_hunt_ioproc_vote_open(hunt, 0), 0, "a cadence miss closes the vote and clears settle")
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 0)
        seq = advanceCadenceTightWindows(
            hunt,
            candidateHz: StreamFormat.cdRate,
            count: cadenceSettleWindows,
            startNs: startNs,
            startSeq: seq
        )
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOn: 1, nowNs: startNs, cadenceSeq: seq, tapPeak: 1)
        let stay = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(stay.action, Int32(quantapGridHuntActionWait))
        XCTAssertEqual(stay.apply, 0, "sliding on stays")
        seq = quantapFeedParkDirtyLiveWindows(
            hunt,
            candidateHz: StreamFormat.cdRate,
            startNs: startNs,
            startSeq: seq,
            count: huntingOffGraceWindows(candidateHz: StreamFormat.cdRate) - 1
        ).seq + 1
        quantapFillOffPin(&sensors)
        sensors.cadenceSeq = seq
        let step = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(step.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(step.apply, 1, "sliding off steps after Off grace")

        guard let finishing = quantap_grid_hunt_create() else {
            return XCTFail("hunt create")
        }
        defer { quantap_grid_hunt_destroy(finishing) }
        quantap_grid_hunt_arm(
            finishing,
            Int32(quantapGridHuntStateHunting),
            StreamFormat.cdRate,
            StreamFormat.cdRate,
            0,
            startNs,
            0,
            0
        )
        let finishSeq = advanceCadenceTightWindows(
            finishing,
            candidateHz: StreamFormat.cdRate,
            count: cadenceSettleWindows - 1,
            startNs: startNs
        )
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(finishing), 0)
        sensors.cadenceSeq = finishSeq
        sensors.slidingOff = 1
        sensors.slidingOn = 0
        let sameWindow = quantap_grid_hunt_on_window(finishing, sensors)
        XCTAssertEqual(
            sameWindow.action,
            Int32(quantapGridHuntActionWait),
            "Cadence-open + Off Waits hunting Off grace (Have a Cigar leave-lock)"
        )
        XCTAssertEqual(sameWindow.apply, 0)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(finishing), 1, "grace does not clear Cadence; hop residue must not Step yet")
        let afterGraceSeq = burnHuntingOffGrace(
            finishing,
            candidateHz: StreamFormat.cdRate,
            startNs: startNs,
            startSeq: finishSeq + 1,
            noGapWait: true
        )
        sensors.cadenceSeq = afterGraceSeq
        sensors.slidingOff = 1
        sensors.slidingOn = 0
        let afterGrace = quantap_grid_hunt_on_window(finishing, sensors)
        XCTAssertEqual(afterGrace.action, Int32(quantapGridHuntActionStep), "Off after hunting Off grace → Step")
        XCTAssertEqual(afterGrace.apply, 1)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(finishing), 0, "the step clears settle")
    }

    func testIoprocVoteOneOffStepsACleanIOProcStays() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 47_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs)
        var seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        seq = burnHuntingOffGrace(
            hunt,
            candidateHz: StreamFormat.cdRate,
            startNs: startNs,
            startSeq: seq
        )
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOff: 1, tapPeak: 1)
        let good = Float(Double(0x12_3456) / Double(AudioFormatAnalyzer.scale24))
        let yes = measuredIOProc([good])
        let no = measuredIOProc([0.001])
        XCTAssertEqual(yes.count, 0)
        XCTAssertEqual(no.count, 1)
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = yes.count
        sensors.nowNs = startNs
        sensors.cadenceSeq = seq - 1
        let stay = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(stay.action, Int32(quantapGridHuntActionWait))
        XCTAssertEqual(stay.apply, 0, "a clean IOProc stays")
        seq += 1
        sensors.ioprocBadCount = no.count
        sensors.ioprocFirstOff = no.first
        sensors.ioprocFrames = Int32(quantapGridHuntCadenceWindowSamples)
        sensors.cadenceSeq = seq
        let one = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(one.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(one.apply, 1, "hunting: one off sample/IOProc → Step")
    }
}

extension GridMixHuntTests {
    func testCadenceNonBpBeforeTightDoesNotBurnProveNeed() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 184_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs, candidateBits: 24)
        let preTight = 4
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_000 * 1.03, packHz: 192_000, tapHz: 192_000, musicIO: 1, absorb: 1, packBits: 24, candidateBits: 24, nowNs: startNs, ioprocFirstOff: -1)
        for n in 1...preTight {
            sensors.cadenceSeq = UInt64(n)
            sensors.nowNs = startNs + UInt64(n) * 30_000_000
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 0)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "pre-tight non-BP Wait")
            XCTAssertEqual(d.apply, 0)
        }
        sensors.measuredHz = 192_000
        var seq = UInt64(preTight)
        seq = advanceCadenceTightWindows(
            hunt,
            candidateHz: 192_000,
            count: cadenceSettleWindows,
            startNs: startNs + UInt64(preTight + 1) * 30_000_000,
            startSeq: seq
        )
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        quantapFillOffPin(&sensors)
        let huntWait = Int(quantap_grid_ioproc_count(192_000, Int32(quantapIOProcDialHuntWait)))
        var d = QuantapGridHuntDecision()
        for n in 1..<huntWait {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(preTight + 1 + n) * 30_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(
                d.action, Int32(quantapGridHuntActionWait),
                "post-Cadence off \(n)/\(huntWait); pre-tight did not spend the allowance"
            )
            XCTAssertEqual(d.apply, 0)
        }
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + UInt64(huntWait * 2 + 2) * 30_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "hunt-wait off IOProcs after Cadence → Step")
        XCTAssertEqual(d.apply, 1)
    }

    func testWrongMixSoftMessStepsEvenWhenTapMatchesCandidate() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 178_000_000_000
        fx.arm(candidateHz: StreamFormat.dvdRate, startNs: startNs, candidateBits: 24)
        var seq = armHuntSettled(hunt, candidateHz: StreamFormat.dvdRate, startNs: startNs)
        seq = burnHuntingOffGrace(
            hunt,
            candidateHz: StreamFormat.dvdRate,
            startNs: startNs,
            startSeq: seq
        )
        let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
        var sensors = QuantapGridHuntSensors()
        sensors.tapPeak = 1
        sensors.measuredHz = StreamFormat.dvdRate
        sensors.modified24 = 1
        sensors.messyRate = 0.45
        sensors.meanBest = 0.25
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.dvdRate
        sensors.packBits = 24
        sensors.candidateBits = 24
        sensors.tapHz = StreamFormat.dvdRate
        sensors.slidingOff = 1
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFrames = Int32(quantapGridHuntCadenceWindowSamples)
        sensors.ioprocFirstOff = bad.first
        sensors.nowNs = startNs
        let procs = Int(quantap_hunt_preroll_samples(StreamFormat.dvdRate)) / Int(quantapTapIOProcFrames)
        var d = QuantapGridHuntDecision()
        for n in 1...(procs + 2) {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 50_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            if d.action == Int32(quantapGridHuntActionStep) {
                break
            }
        }
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "SRC Off at wrong Mix must Step")
        XCTAssertEqual(d.apply, 1)
        XCTAssertEqual(d.nextHz, 88_200, accuracy: 0.5)
    }

    func testHuntingDoesNotFalseLockWhenModifiedWithoutConfirm() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 20_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, packHz: 96_000, startNs: startNs)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = StreamFormat.cdRate
        sensors.slidingOn = 1
        sensors.modified24 = 1
        sensors.messyRate = 0.25
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = 96_000
        sensors.depthConsidered = 100
        sensors.depthMaterialStrays = 1
        sensors.depthPadZeros = 100
        sensors.nowNs = startNs
        sensors.cadenceSeq = 1
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.mayPlay, 0, "pre-settle must not lock")
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait))
        XCTAssertEqual(d.apply, 0)
        XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))
    }

    func testHuntLocksOnDyOnAfterSettle() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 21_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs)
        let seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = StreamFormat.cdRate
        sensors.slidingOn = 1
        sensors.messyRate = 0.25
        sensors.confirm24 = Int32(gridFull)
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.cdRate
        sensors.depthConsidered = 100
        sensors.depthPadZeros = 100
        sensors.depthFoldedBits = 24
        quantapFillCleanLock(&sensors, hz: StreamFormat.cdRate)
        sensors.nowNs = startNs
        sensors.cadenceSeq = seq
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.mayPlay, 1)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay))
        XCTAssertEqual(d.apply, 1)
    }

    func testLockedModifiedSlideOffEventuallyRehunts() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = StreamFormat.cdRate
        sensors.slidingOff = 1
        sensors.modified24 = 1
        sensors.confirm24 = Int32(gridFull)
        sensors.messyRate = 0.25
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.tapHz = 96_000
        sensors.packHz = StreamFormat.cdRate
        sensors.nowNs = 26_000_000_000
        sensors.cadenceSeq = 1
        let d = feedLockedSlidingOffDwell(hunt, sensors: &sensors, lockedHz: StreamFormat.cdRate, startSeq: 1)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "first locked slidingOff window must leave lock")
        XCTAssertEqual(d.state, Int32(quantapGridHuntStateHunting))
    }

    func testLockedOffNeedsOneSourceWindow() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_disarm(hunt)
        let locked = 96_000.0
        let pin = Int(quantapTapIOProcFrames)
        quantap_grid_hunt_set_proven_rate(hunt, locked)
        quantap_grid_hunt_open_egress(hunt)
        let startNs: UInt64 = 32_000_000_000
        var seq = quantapArmHuntSettled(hunt, candidateHz: locked, startNs: startNs)
        let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
        let window = Int(quantap_grid_depth_window_frames(locked))
        let need = (window + Int(max(0, bad.first)) + pin - 1) / pin
        XCTAssertGreaterThanOrEqual(need, 2, "locked Off needs a multi-IOProc Source window")
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: locked, packHz: locked, tapHz: locked, musicIO: 1, absorb: 1, nowNs: startNs, tapPeak: 1, ioprocBudget: 64, ioprocBadCount: bad.count, ioprocFrames: Int32(pin), ioprocFirstOff: bad.first)
        var stepped = QuantapGridHuntDecision()
        for n in 1...need {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 30_000_000
            stepped = quantap_grid_hunt_on_window(hunt, sensors)
            if n < need {
                XCTAssertEqual(stepped.apply, 0, "IOProc \(n) inside the Source window")
                XCTAssertEqual(stepped.action, Int32(quantapGridHuntActionWait))
            }
        }
        XCTAssertEqual(stepped.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(stepped.apply, 1, "Step only after one Source window Off")
    }
}
