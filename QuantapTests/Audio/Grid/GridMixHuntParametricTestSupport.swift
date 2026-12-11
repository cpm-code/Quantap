@testable import Quantap
import Testing

func withGridHunt<T>(
    sourceLocation: SourceLocation = #_sourceLocation,
    _ body: (OpaquePointer) throws -> T
) rethrows -> T {
    guard let hunt = quantap_grid_hunt_create() else {
        Issue.record("hunt create", sourceLocation: sourceLocation)
        fatalError("hunt create failed")
    }
    defer { quantap_grid_hunt_destroy(hunt) }
    return try body(hunt)
}

struct LockedPlayingEgressOpen {
    let hz: Double
    let startNs: UInt64
}

struct LockedPlayingEgressSession {
    var seq: UInt64
    let pin: Int
    var sensors: QuantapGridHuntSensors
}

func prepareLockedPlayingEgressOpen(
    hunt: OpaquePointer,
    open: LockedPlayingEgressOpen,
    sourceLocation: SourceLocation = #_sourceLocation
) -> LockedPlayingEgressSession {
    quantap_grid_hunt_disarm(hunt)
    quantap_grid_hunt_set_proven_rate(hunt, open.hz)
    quantap_grid_hunt_open_egress(hunt)
    #expect(quantap_audio_hunt_egress_gated() == 0, "playing: gate open", sourceLocation: sourceLocation)
    let seq = quantapArmHuntSettled(hunt, candidateHz: open.hz, startNs: open.startNs)
    let pin = Int(quantapTapIOProcFrames)
    let sensors = QuantapGridHuntSensors.fixture(measuredHz: open.hz, packHz: open.hz, tapHz: open.hz, absorb: 1, tapPeak: 1, ioprocBudget: 32, ioprocFrames: Int32(pin), ioprocFirstOff: -1)
    return LockedPlayingEgressSession(seq: seq, pin: pin, sensors: sensors)
}

@discardableResult
func driveLockedWindows(
    hunt: OpaquePointer,
    session: inout LockedPlayingEgressSession,
    count: Int,
    startNs: UInt64,
    nsStep: UInt64 = 30_000_000,
    sourceLocation: SourceLocation = #_sourceLocation
) -> QuantapGridHuntDecision {
    var last = QuantapGridHuntDecision()
    for n in 1...count {
        session.seq += 1
        session.sensors.cadenceSeq = session.seq
        session.sensors.nowNs = startNs + UInt64(n) * nsStep
        last = quantap_grid_hunt_on_window(hunt, session.sensors)
    }
    return last
}

struct RejectAfterAliveRow {
    let cadenceHz: Double
    let candidateHz: Double
    let silent: Bool
    let gridMayAbsorb: Bool
    let want: Bool
    let label: String
}

extension GridMixHuntTests {
    func assertRejectAfterAliveRows(
        _ rows: [RejectAfterAliveRow],
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        for row in rows {
            let cadence = TapCadenceSnapshot(measuredHz: row.cadenceHz, lost: false)
            #expect(huntShouldRejectAfterAlive(
                cadence: cadence,
                candidateHz: row.candidateHz,
                silent: row.silent,
                gridMayAbsorb: row.gridMayAbsorb
            ) == row.want, "\(row.label)", sourceLocation: sourceLocation)
        }
    }
}

struct ProbeShouldLogRow {
    let previous: QuantapGridHuntLogFingerprint?
    let current: QuantapGridHuntDecision
    let nowNs: UInt64
    let lastLogNs: UInt64
    let want: Bool
    let label: String
}

func assertProbeShouldLogRows(
    _ rows: [ProbeShouldLogRow],
    sourceLocation: SourceLocation = #_sourceLocation
) {
    for row in rows {
        #expect(GridMixHunt.shouldLogDecision(
            previous: row.previous,
            current: row.current,
            nowNs: row.nowNs,
            lastLogNs: row.lastLogNs
        ) == row.want, "\(row.label)", sourceLocation: sourceLocation)
    }
}

func huntingArmedSensors(
    measuredHz: Double,
    packHz: Double,
    packBits: Int32 = 0,
    candidateBits: Int32 = 0,
    tapHz: Double,
    musicIO: Int32 = 1
) -> QuantapGridHuntSensors {
    QuantapGridHuntSensors.fixture(measuredHz: measuredHz, packHz: packHz, tapHz: tapHz, musicIO: musicIO, absorb: 1, packBits: packBits, candidateBits: candidateBits)
}

@discardableResult
func driveCadenceTightSettle(
    hunt: OpaquePointer,
    hz: Double,
    packBits: Int32,
    startNs: UInt64,
    musicIO: Int32,
    startSeq: UInt64 = 0,
    sourceLocation: SourceLocation = #_sourceLocation
) -> UInt64 {
    let settleNeed = Int(quantap_grid_hunt_cadence_tight_windows())
    var seq = startSeq
    for i in 0..<settleNeed {
        var settle = huntingArmedSensors(
            measuredHz: hz,
            packHz: hz,
            packBits: packBits,
            candidateBits: packBits,
            tapHz: hz,
            musicIO: musicIO
        )
        settle.slidingOff = 0
        settle.slidingOn = 0
        settle.confirm16 = 0
        settle.confirm24 = 0
        settle.ioprocBudget = 32
        settle.ioprocBadCount = 0
        settle.ioprocFrames = Int32(quantapGridHuntCadenceWindowSamples)
        settle.ioprocFirstOff = -1
        settle.tapPeak = 0
        settle.nowNs = startNs
        seq += 1
        settle.cadenceSeq = seq
        let d = quantap_grid_hunt_on_window(hunt, settle)
        #expect(d.action == Int32(quantapGridHuntActionWait), "settle window \(i + 1) musicIO=\(musicIO)", sourceLocation: sourceLocation)
        #expect(d.apply == 0, sourceLocation: sourceLocation)
    }
    return seq
}

@discardableResult
func driveHuntOnWindowWaitLoop(
    hunt: OpaquePointer,
    sensors: inout QuantapGridHuntSensors,
    seq: inout UInt64,
    startNs: UInt64,
    through count: Int,
    nsStep: UInt64,
    message: (Int) -> String,
    sourceLocation: SourceLocation = #_sourceLocation
) -> QuantapGridHuntDecision {
    var d = QuantapGridHuntDecision()
    for n in 1...count {
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + UInt64(n) * nsStep
        d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionWait), "\(message(n))", sourceLocation: sourceLocation)
        #expect(d.mayPlay == 0, sourceLocation: sourceLocation)
        #expect(d.apply == 0, sourceLocation: sourceLocation)
    }
    return d
}
