@testable import Quantap
import XCTest

extension GridMixHuntTests {
    func testTrue176400StaleMusicIOWaitsThenConfirmPlays() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 185_000_000_000
        fx.arm(candidateHz: 176_400, startNs: startNs, candidateBits: 24)
        var seq: UInt64 = 0
        let settleNeed = Int(quantap_grid_hunt_cadence_tight_windows())
        for i in 0..<settleNeed {
            var settle = QuantapGridHuntSensors.fixture(measuredHz: 176_400, packHz: 176_400, tapHz: 176_400, lost: 0, silent: 0, musicIO: 0, absorb: 1, slidingOn: 0, slidingOff: 0, confirm16: 0, confirm24: 0, packBits: 24, candidateBits: 24, nowNs: startNs, ioprocBudget: 32, ioprocBadCount: 0, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: -1)
            seq += 1
            settle.cadenceSeq = seq
            let d = quantap_grid_hunt_on_window(hunt, settle)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "settle window \(i + 1) musicIO=0")
            XCTAssertEqual(d.apply, 0)
        }
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        let gridNeed = Int(quantap_grid_thresholds().confirmWindows)
        let staleWaitLoops = Int(quantap_grid_ioproc_count(176_400, Int32(quantapIOProcDialHuntWait))) + 2
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 176_400, packHz: 176_400, tapHz: 176_400, absorb: 1, packBits: 24, candidateBits: 24, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocFrames: Int32(quantapGridHuntCadenceWindowSamples), ioprocFirstOff: -1)
        var d = QuantapGridHuntDecision()
        for n in 1...staleWaitLoops {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 20_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "stale musicIO=0 must not Step (window \(n))")
            XCTAssertEqual(d.apply, 0)
            XCTAssertEqual(d.mayPlay, 0)
        }
        // Music live + dyadic 16 → Play (true rate).
        sensors.musicIO = 1
        sensors.confirm16 = Int32(gridNeed)
        sensors.slidingOn = 1
        sensors.depthFoldedBits = 16
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + 200_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay), "live + c16 → Play at true 176.4")
        XCTAssertEqual(d.apply, 1)
        XCTAssertEqual(d.mayPlay, 1)
        XCTAssertEqual(d.bits, 16)
    }

    func testTrue96000FirstArmHopResidueOffThenConfirmPlays() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 186_000_000_000
        fx.arm(candidateHz: 96_000, startNs: startNs, candidateBits: 24)
        var seq: UInt64 = 0
        let settleNeed = Int(quantap_grid_hunt_cadence_tight_windows())
        for i in 0..<settleNeed {
            var settle = QuantapGridHuntSensors.fixture(measuredHz: 96_000, packHz: 96_000, tapHz: 96_000, lost: 0, silent: 0, musicIO: 0, absorb: 1, slidingOn: 0, slidingOff: 0, confirm16: 0, confirm24: 0, packBits: 24, candidateBits: 24, nowNs: startNs, ioprocBudget: 32, ioprocBadCount: 0, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: -1)
            seq += 1
            settle.cadenceSeq = seq
            let d = quantap_grid_hunt_on_window(hunt, settle)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "settle \(i + 1)")
            XCTAssertEqual(d.apply, 0)
        }
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        let gridNeed = Int(quantap_grid_thresholds().confirmWindows)
        let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 96_000, packHz: 96_000, tapHz: 96_000, musicIO: 1, absorb: 1, slidingOff: 1, packBits: 24, candidateBits: 24, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: bad.first)
        // Under N live windows of Off IOProcs: Wait (the completing window Steps).
        for n in 1..<huntingOffGraceWindows(candidateHz: 96_000) {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 40_000_000
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "stale-open Off grace Wait \(n)")
            XCTAssertEqual(d.apply, 0)
        }
        sensors.slidingOff = 0
        sensors.slidingOn = 1
        sensors.confirm16 = Int32(gridNeed)
        sensors.depthFoldedBits = 16
        quantapFillCleanLock(&sensors, hz: 96_000)
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + 200_000_000
        let play = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(play.action, Int32(quantapGridHuntActionPlay), "c16 after stale-open Off grace → Play at true 96k")
        XCTAssertEqual(play.apply, 1)
        XCTAssertEqual(play.mayPlay, 1)
        XCTAssertEqual(play.bits, 16)
    }

    func testHaveACigarLeaveLockLiveMusicOffGraceThenPlays() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 196_000_000_000
        // Prior lock at 96; leave-lock Steps to candidate 192 with Music still live.
        fx.arm(candidateHz: 192_000, packHz: 96_000, startNs: startNs, candidateBits: 24)
        // Settle Cadence with musicIO=1 throughout (leave-lock, not cold first-arm).
        var seq = armHuntSettled(hunt, candidateHz: 192_000, startNs: startNs)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        let gridNeed = Int(quantap_grid_thresholds().confirmWindows)
        let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_000, packHz: 192_000, tapHz: 192_000, musicIO: 1, absorb: 1, slidingOff: 1, packBits: 24, candidateBits: 24, nowNs: startNs, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: bad.first)
        // Under N live windows of Off IOProcs: Wait (the N-th would Step).
        for n in 1..<huntingOffGraceWindows(candidateHz: 192_000) {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 40_000_000
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "leave-lock live Music Off grace Wait \(n)")
            XCTAssertEqual(d.apply, 0)
        }
        sensors.slidingOff = 0
        sensors.slidingOn = 1
        sensors.confirm16 = Int32(gridNeed)
        sensors.depthFoldedBits = 16
        quantapFillCleanLock(&sensors, hz: 192_000)
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + 200_000_000
        let play = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(play.action, Int32(quantapGridHuntActionPlay), "c16 after leave-lock Off grace → Play at true 192")
        XCTAssertEqual(play.apply, 1)
        XCTAssertEqual(play.mayPlay, 1)
        XCTAssertEqual(play.bits, 16)
    }

    /// Hunting Off grace ends on IOProc frames even when cadenceSeq freezes
    /// (continuous Off skips cadence close — DSP-off 44.1 stuck Cadence @ 192).
    /// Pack-match clear-out follows the hunt-wait dial at 44.1 (CD 2 IOProcs).
    /// Stop one short of Step, then a clean Play.
    func testTrue44100HopResidueOffGraceThenPlays() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 197_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs, candidateBits: 16)
        var seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        let gridNeed = Int(quantap_grid_thresholds().confirmWindows)
        let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, tapHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOff: 1, packBits: 16, candidateBits: 16, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: bad.first)
        let grace = huntingOffGraceWindows(candidateHz: StreamFormat.cdRate)
        let depths = Int(quantap_grid_hunt_lock_confirm_needed(StreamFormat.cdRate))
        XCTAssertEqual(
            depths,
            Int(quantap_grid_ioproc_count(StreamFormat.cdRate, Int32(quantapIOProcDialHuntWait))),
            "44.1 pack-match clear-out is the hunt-wait dial"
        )
        XCTAssertGreaterThanOrEqual(grace, depths, "44.1 Off grace covers clear-out")
        // Stop one IOProc short of the hunt-wait Step bar, then Play.
        for n in 1..<grace {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 40_000_000
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "44.1 hop-residue Off grace Wait \(n)/\(grace)")
            XCTAssertEqual(d.apply, 0)
        }
        sensors.slidingOff = 0
        sensors.slidingOn = 1
        sensors.confirm16 = Int32(gridNeed)
        sensors.depthFoldedBits = 16
        quantapFillCleanLock(&sensors, hz: StreamFormat.cdRate)
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + 400_000_000
        let play = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(play.action, Int32(quantapGridHuntActionPlay), "c16 after the hunt-wait allowance → Play at true 44.1")
        XCTAssertEqual(play.apply, 1)
        XCTAssertEqual(play.mayPlay, 1)
        XCTAssertEqual(play.bits, 16)
    }
}
