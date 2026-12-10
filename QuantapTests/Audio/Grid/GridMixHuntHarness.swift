@testable import Quantap
import XCTest

/// Settles Cadence first, then feeds one Source window of Off IOProcs to trigger leave-lock Step.
@discardableResult
func feedLockedSlidingOffDwell(
    _ hunt: OpaquePointer,
    sensors: inout QuantapGridHuntSensors,
    lockedHz: Double,
    startSeq: UInt64,
    file: StaticString = #filePath,
    line: UInt = #line
) -> QuantapGridHuntDecision {
    let pin = Int(quantapTapIOProcFrames)
    let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
    let first = max(0, Int(bad.first))
    let need = max(1, (Int(quantap_grid_depth_window_frames(lockedHz)) + first + pin - 1) / pin)
    var seq = startSeq
    var now = sensors.nowNs == 0 ? UInt64(1_000_000_000) : sensors.nowNs
    if sensors.measuredHz < StreamFormat.minRate { sensors.measuredHz = lockedHz }
    if sensors.musicIO == 0 { sensors.musicIO = 1 }
    if sensors.absorb == 0 { sensors.absorb = 1 }
    if sensors.packHz < StreamFormat.minRate { sensors.packHz = lockedHz }
    if sensors.tapHz < StreamFormat.minRate { sensors.tapHz = lockedHz }
    sensors.lost = 0
    sensors.silent = 0
    sensors.slidingOff = 0
    sensors.slidingOn = 0
    sensors.ioprocBudget = 0
    sensors.ioprocBadCount = 0
    sensors.ioprocFrames = 0
    for _ in 0..<8 {
        if quantap_grid_hunt_cadence_ready(hunt) == 1 { break }
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = now
        now += 20_000_000
        _ = quantap_grid_hunt_on_window(hunt, sensors)
    }
    XCTAssertEqual(
        quantap_grid_hunt_cadence_ready(hunt),
        1,
        "locked Off fixture needs Cadence open before the Source window",
        file: file,
        line: line
    )
    sensors.slidingOff = 1
    sensors.slidingOn = 0
    sensors.ioprocBudget = 64
    sensors.ioprocBadCount = bad.count
    sensors.ioprocFrames = Int32(pin)
    sensors.ioprocFirstOff = bad.first
    // Leave-lock requires energy; a zero peak is silence and must not walk.
    sensors.tapPeak = 1
    var d = QuantapGridHuntDecision()
    for n in 1...need {
        seq += 1
        sensors.cadenceSeq = seq
        now += 30_000_000
        sensors.nowNs = now
        d = quantap_grid_hunt_on_window(hunt, sensors)
        if n < need {
            XCTAssertEqual(d.apply, 0, "locked Off IOProc \(n)/\(need) inside the Source window", file: file, line: line)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "locked Off waits the Source window", file: file, line: line)
        }
    }
    XCTAssertEqual(
        d.action,
        Int32(quantapGridHuntActionStep),
        "locked slidingOff must Step after one Source window",
        file: file,
        line: line
    )
    XCTAssertEqual(d.apply, 1, file: file, line: line)
    sensors.ioprocBudget = 0
    sensors.ioprocBadCount = 0
    sensors.ioprocFrames = 0
    sensors.ioprocFirstOff = -1
    return d
}

/// Feeds park windows short of Step until hunting_off_grace_remaining hits 0.
@discardableResult
func quantapFeedParkDirtyLiveWindows(
    _ hunt: OpaquePointer,
    candidateHz: Double,
    startNs: UInt64,
    startSeq: UInt64,
    count: Int,
    measuredHz: Double? = nil,
    file: StaticString = #filePath,
    line: UInt = #line
) -> (seq: UInt64, last: QuantapGridHuntDecision) {
    let hz = measuredHz ?? candidateHz
    var seq = startSeq
    var d = QuantapGridHuntDecision()
    var i = 0
    guard count > 0 else { return (startSeq, d) }
    for w in 1...count {
        do {
            i += 1
            seq += 1
            let sensors = QuantapGridHuntSensors.fixture(measuredHz: hz, packHz: candidateHz, tapHz: candidateHz, lost: 0, silent: 0, musicIO: 1, absorb: 1, slidingOn: 0, slidingOff: 1, modified24: 1, packBits: 24, candidateBits: 24, nowNs: startNs + UInt64(i) * 10_000_000, cadenceSeq: seq, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: 1, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: 0)
            d = quantap_grid_hunt_on_window(hunt, sensors)
        }
        if w < count {
            XCTAssertNotEqual(
                d.action, Int32(quantapGridHuntActionStep),
                "park dirty window \(w)/\(count) must Wait",
                file: file, line: line
            )
            XCTAssertEqual(d.apply, 0, file: file, line: line)
        }
    }
    return (seq, d)
}

/// Feeds one short of the Step bar (`noGapWait: true` uses the No-gap dial).
func quantapBurnHuntingOffGrace(
    _ hunt: OpaquePointer,
    candidateHz: Double,
    startNs: UInt64,
    startSeq: UInt64,
    measuredHz: Double? = nil,
    noGapWait: Bool = false
) -> UInt64 {
    let dial = noGapWait ? quantapIOProcDialNoGapWait : quantapIOProcDialHuntWait
    let n = Int(quantap_grid_ioproc_count(candidateHz, Int32(dial)))
    let (seq, _) = quantapFeedParkDirtyLiveWindows(
        hunt,
        candidateHz: candidateHz,
        startNs: startNs,
        startSeq: startSeq,
        count: max(0, n - 1),
        measuredHz: measuredHz
    )
    return seq + 1
}

/// One full dirty live window after burn — park budget Steps.
@discardableResult
func quantapParkDirtyLiveStep(
    _ hunt: OpaquePointer,
    candidateHz: Double,
    startNs: UInt64,
    startSeq: UInt64,
    measuredHz: Double? = nil,
    file: StaticString = #filePath,
    line: UInt = #line
) -> (seq: UInt64, decision: QuantapGridHuntDecision) {
    let (seq, d) = quantapFeedParkDirtyLiveWindows(
        hunt,
        candidateHz: candidateHz,
        startNs: startNs,
        startSeq: startSeq,
        count: 1,
        measuredHz: measuredHz,
        file: file,
        line: line
    )
    XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "N-th dirty live window must Step", file: file, line: line)
    XCTAssertEqual(d.apply, 1, file: file, line: line)
    return (seq, d)
}

@discardableResult
func quantapArmHuntSettled(
    _ hunt: OpaquePointer,
    candidateHz: Double,
    startNs: UInt64,
    startSeq: UInt64 = 1,
    measuredHz: Double? = nil
) -> UInt64 {
    let hz = measuredHz ?? candidateHz
    var seq = startSeq
    for _ in 0..<8 {
        if quantap_grid_hunt_cadence_ready(hunt) == 1 {
            break
        }
        let sensors = QuantapGridHuntSensors.fixture(measuredHz: hz, packHz: candidateHz, lost: 0, silent: 0, musicIO: 1, absorb: 1, slidingOn: 0, slidingOff: 0, nowNs: startNs, cadenceSeq: seq)
        _ = quantap_grid_hunt_on_window(hunt, sensors)
        seq += 1
    }
    XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
    XCTAssertEqual(quantap_grid_hunt_ioproc_vote_open(hunt, 1), 1)
    return seq
}

func quantapCleanLockFrames(_ hz: Double) -> Int32 {
    let need = max(1, Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialClean))))
    return Int32(need * Int(quantapTapIOProcFrames))
}

func quantapFillCleanLock(_ sensors: inout QuantapGridHuntSensors, hz: Double) {
    sensors.ioprocBudget = 32
    sensors.ioprocBadCount = 0
    sensors.ioprocFrames = quantapCleanLockFrames(hz)
    sensors.ioprocFirstOff = -1
    sensors.tapPeak = 1
}

func quantapFillOffPin(_ sensors: inout QuantapGridHuntSensors) {
    sensors.ioprocBudget = 32
    sensors.ioprocBadCount = 1
    sensors.ioprocFrames = Int32(quantapTapIOProcFrames)
    sensors.ioprocFirstOff = 0
    sensors.slidingOff = 1
    sensors.slidingOn = 0
    sensors.tapPeak = 1
}

struct LeaveLockRateRow {
    let lockHz: Double
    let nextHz: Double
    let proveStartNs: UInt64
    let staleStartNs: UInt64
    let stuckMessage: String
}

func gridHuntFullWalkMask() -> UInt32 {
    var full: UInt32 = 0
    let walkCount = Int(quantap_grid_hunt_order_count())
    for i in 0..<walkCount {
        full = quantap_grid_hunt_mask_insert(full, quantap_grid_hunt_order_hz(Int32(i)))
    }
    return full
}

func leaveLockOffProcBudget() -> Int {
    let pin = Int(quantapTapIOProcFrames)
    let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
    return max(1, (Int(quantapGridHuntCadenceWindowSamples) + max(0, Int(bad.first)) + pin - 1) / pin)
}

func leaveLockModifiedOffSensors(lockHz: Double, startNs: UInt64, bad: (count: Int32, first: Int32)) -> QuantapGridHuntSensors {
    QuantapGridHuntSensors.fixture(measuredHz: lockHz, packHz: lockHz, tapHz: lockHz, lost: 0, silent: 0, musicIO: 1, absorb: 1, slidingOn: 0, slidingOff: 1, confirm16: 0, confirm24: 0, modified24: 1, packBits: 24, candidateBits: 24, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: bad.first)
}

@discardableResult
func driveLeaveLockStepAfterProve(
    hunt: OpaquePointer,
    row: LeaveLockRateRow,
    armWithFullMask: Bool
) -> QuantapGridHuntDecision {
    let full = gridHuntFullWalkMask()
    quantap_grid_hunt_arm(
        hunt,
        Int32(quantapGridHuntStateHunting),
        row.lockHz,
        row.lockHz,
        armWithFullMask ? full : 0,
        row.proveStartNs,
        0,
        24
    )
    if armWithFullMask {
        XCTAssertEqual(quantap_grid_hunt_tried_mask(hunt), full)
    }
    quantap_grid_hunt_set_proven_rate(hunt, row.lockHz)
    if armWithFullMask {
        XCTAssertEqual(quantap_grid_hunt_tried_mask(hunt), 0, "Play must clear triedMask so leave-lock can walk from \(row.lockHz)")
    } else {
        quantap_grid_hunt_set_tried_mask(hunt, full)
    }
    var seq = quantapArmHuntSettled(hunt, candidateHz: row.lockHz, startNs: row.proveStartNs)
    let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
    let procs = leaveLockOffProcBudget()
    var sensors = leaveLockModifiedOffSensors(lockHz: row.lockHz, startNs: row.proveStartNs, bad: bad)
    var decision = QuantapGridHuntDecision()
    for n in 1...(procs + 2) {
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = row.proveStartNs + UInt64(n) * 10_000_000
        decision = quantap_grid_hunt_on_window(hunt, sensors)
        if decision.action == Int32(quantapGridHuntActionStep) {
            break
        }
    }
    return decision
}

final class GridHuntFixture {
    let hunt: OpaquePointer

    init?(file: StaticString = #filePath, line: UInt = #line) {
        guard let ptr = quantap_grid_hunt_create() else {
            XCTFail("hunt create", file: file, line: line)
            return nil
        }
        hunt = ptr
    }

    deinit {
        quantap_grid_hunt_destroy(hunt)
    }

    func arm(
        state: Int32 = Int32(quantapGridHuntStateHunting),
        candidateHz: Double,
        packHz: Double? = nil,
        triedMask: UInt32 = 0,
        startNs: UInt64 = 0,
        armCadenceSeq: UInt64 = 0,
        candidateBits: Int32 = 0
    ) {
        quantap_grid_hunt_arm(hunt, state, candidateHz, packHz ?? candidateHz, triedMask, startNs, armCadenceSeq, candidateBits)
    }

    static func makeSensors(
        measuredHz: Double,
        packHz: Double? = nil,
        tapHz: Double? = nil,
        musicIO: Int32 = 1,
        absorb: Int32 = 1,
        slidingOn: Int32 = 1,
        slidingOff: Int32 = 0,
        dspOn: Int32 = 0,
        confirm16: Int32 = 0,
        confirm24: Int32 = 0,
        modified24: Int32 = 0,
        depthFoldedBits: Int32 = 0,
        nowNs: UInt64 = 0
    ) -> QuantapGridHuntSensors {
        QuantapGridHuntSensors.fixture(measuredHz: measuredHz, packHz: packHz ?? measuredHz, tapHz: tapHz ?? measuredHz, musicIO: musicIO, absorb: absorb, slidingOn: slidingOn, slidingOff: slidingOff, dspOn: dspOn, confirm16: confirm16, confirm24: confirm24, modified24: modified24, depthFoldedBits: depthFoldedBits, nowNs: nowNs)
    }

    @discardableResult
    func step(_ sensors: QuantapGridHuntSensors) -> QuantapGridHuntDecision {
        quantap_grid_hunt_on_window(hunt, sensors)
    }
}

extension QuantapGridHuntSensors {
    static func fixture(
        measuredHz: Double = 0,
        packHz: Double? = nil,
        tapHz: Double? = nil,
        lost: Int32 = 0,
        silent: Int32 = 0,
        musicIO: Int32 = 0,
        absorb: Int32 = 0,
        slidingOn: Int32 = 0,
        slidingOff: Int32 = 0,
        dspOn: Int32 = 0,
        confirm16: Int32 = 0,
        confirm24: Int32 = 0,
        modified24: Int32 = 0,
        packBits: Int32 = 0,
        candidateBits: Int32 = 0,
        depthFoldedBits: Int32 = 0,
        nowNs: UInt64 = 0,
        cadenceSeq: UInt64 = 0,
        tapPeak: Float = 0,
        ioprocBudget: Int32 = 0,
        ioprocBadCount: Int32 = 0,
        ioprocFrames: Int32 = 0,
        ioprocFirstOff: Int32 = 0
    ) -> QuantapGridHuntSensors {
        var s = QuantapGridHuntSensors()
        s.measuredHz = measuredHz
        s.packHz = packHz ?? 0
        s.tapHz = tapHz ?? 0
        s.lost = lost
        s.silent = silent
        s.musicIO = musicIO
        s.absorb = absorb
        s.slidingOn = slidingOn
        s.slidingOff = slidingOff
        s.dspOn = dspOn
        s.confirm16 = confirm16
        s.confirm24 = confirm24
        s.modified24 = modified24
        s.packBits = packBits
        s.candidateBits = candidateBits
        s.depthFoldedBits = depthFoldedBits
        s.nowNs = nowNs
        s.cadenceSeq = cadenceSeq
        s.tapPeak = tapPeak
        s.ioprocBudget = ioprocBudget
        s.ioprocBadCount = ioprocBadCount
        s.ioprocFrames = ioprocFrames
        s.ioprocFirstOff = ioprocFirstOff
        return s
    }
}
