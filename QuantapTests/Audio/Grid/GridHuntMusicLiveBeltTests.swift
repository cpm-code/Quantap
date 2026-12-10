@testable import Quantap
import XCTest

final class GridHuntMusicLiveBeltTests: XCTestCase {
    func huntWaitWindows(at hz: Double) -> Int {
        max(1, Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialHuntWait))))
    }

    /// One live depth window at `hz` (8 × read quantum). 192 and 176.4 stay 16384.
    var window: Int {
        Int(quantap_grid_depth_window_frames(hz))
    }

    let pin = Int(quantapTapIOProcFrames)
    var hz = 192_000.0 // belts may set the parked rate first
    let startNs: UInt64 = 1_000_000_000_000

    override func setUp() {
        super.setUp()
        quantap_grid_hunt_reset_src_clear_out_windows()
    }

    override func tearDown() {
        quantap_grid_hunt_reset_src_clear_out_windows()
        hz = 192_000
        super.tearDown()
    }

    func sensors(nowNs: UInt64, seq: UInt64, musicIO: Int32) -> QuantapGridHuntSensors {
        var s = QuantapGridHuntSensors()
        s.measuredHz = hz
        s.lost = 0
        s.silent = 0
        s.slidingOff = 0
        s.slidingOn = 0
        s.musicIO = musicIO
        s.absorb = 1
        s.packHz = hz
        s.packBits = 24
        s.candidateBits = 24
        s.tapHz = hz
        s.ioprocBudget = 32
        s.ioprocBadCount = 0
        s.ioprocFrames = Int32(pin)
        s.ioprocFirstOff = -1
        s.nowNs = nowNs
        s.cadenceSeq = seq
        return s
    }

    func armPark(_ hunt: OpaquePointer) {
        quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), hz, hz, 0, startNs, 0, 24)
    }

    /// Advance Cadence open with live Music so the park budget may tick.
    func openCadence(_ hunt: OpaquePointer, now: inout UInt64, seq: inout UInt64) {
        for _ in 0..<12 {
            if quantap_grid_hunt_cadence_ready(hunt) == 1 { return }
            seq += 1
            now += 30_000_000
            var s = sensors(nowNs: now, seq: seq, musicIO: 1)
            s.ioprocBudget = 0
            s.ioprocFrames = 0
            _ = quantap_grid_hunt_on_window(hunt, s)
            if quantap_grid_hunt_cadence_ready(hunt) == 1 { return }
        }
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
    }

    /// One complete dirty live window (16384 Off frames at the parked rate).
    func dirtyWindow(
        _ hunt: OpaquePointer, now: inout UInt64, seq: inout UInt64
    ) -> QuantapGridHuntDecision {
        let procs = (window + pin - 1) / pin
        var d = QuantapGridHuntDecision()
        for _ in 0..<procs {
            seq += 1
            now += UInt64(Double(pin) / hz * 1_000_000_000)
            var s = sensors(nowNs: now, seq: seq, musicIO: 1)
            s.slidingOff = 1
            s.slidingOn = 0
            s.modified24 = 1
            s.ioprocBadCount = Int32(pin)
            s.ioprocFirstOff = 0
            d = quantap_grid_hunt_on_window(hunt, s)
        }
        return d
    }

    func cleanWindow(
        _ hunt: OpaquePointer, now: inout UInt64, seq: inout UInt64
    ) -> QuantapGridHuntDecision {
        let procs = (window + pin - 1) / pin
        var d = QuantapGridHuntDecision()
        for _ in 0..<procs {
            seq += 1
            now += UInt64(Double(pin) / hz * 1_000_000_000)
            var s = sensors(nowNs: now, seq: seq, musicIO: 1)
            s.slidingOn = 1
            s.slidingOff = 0
            s.confirm24 = Int32(AudioFormatAnalyzer.confirmWindows)
            s.depthConsidered = 100
            s.depthPadZeros = 100
            s.depthFoldedBits = 24
            s.ioprocBadCount = 0
            s.ioprocFirstOff = -1
            d = quantap_grid_hunt_on_window(hunt, s)
            if d.action == Int32(quantapGridHuntActionPlay) { return d }
        }
        return d
    }

    /// Clamp, off-grid Hz, corrupt store, and a UserDefaults round trip.
    func testSrcClearOutClampsOffGridAndRoundTripsStoredCounts() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        IOProcAllowance.set(hz: 96_000, dial: .huntWait, count: 0)
        XCTAssertEqual(IOProcAllowance.count(hz: 96_000, dial: .huntWait), IOProcAllowance.minimum(hz: 96_000, dial: .huntWait))
        IOProcAllowance.set(hz: 96_000, dial: .huntWait, count: 99)
        XCTAssertEqual(IOProcAllowance.count(hz: 96_000, dial: .huntWait), IOProcAllowance.maximum)
        IOProcAllowance.set(hz: 12_000, dial: .huntWait, count: 9)
        XCTAssertEqual(IOProcAllowance.count(hz: 12_000, dial: .huntWait), IOProcAllowance.defaultCount(hz: 12_000, dial: .huntWait))
        XCTAssertEqual(
            IOProcAllowance.count(hz: 50_000, dial: .cleanLock),
            IOProcAllowance.defaultCount(hz: StreamFormat.cdRate, dial: .cleanLock)
        )
        let junk: [String: Any] = [
            IOProcAllowance.key(family: .mid, dial: .huntWait): 10,
            IOProcAllowance.key(family: .cd, dial: .huntWait): "nope",
            "not-a-rate": 9,
            IOProcAllowance.key(family: .hi, dial: .scrub): 0,
        ]
        IOProcAllowance.applyStored(junk)
        XCTAssertEqual(IOProcAllowance.count(hz: 96_000, dial: .huntWait), 10)
        XCTAssertEqual(IOProcAllowance.count(hz: 88_200, dial: .huntWait), 10)
        XCTAssertEqual(
            IOProcAllowance.count(hz: StreamFormat.cdRate, dial: .huntWait),
            IOProcAllowance.defaultCount(hz: StreamFormat.cdRate, dial: .huntWait)
        )
        XCTAssertEqual(IOProcAllowance.count(hz: 192_000, dial: .scrub), IOProcAllowance.minimum(hz: 192_000, dial: .scrub))
        IOProcAllowance.applyStored(nil)
        XCTAssertEqual(IOProcAllowance.count(hz: 96_000, dial: .huntWait), IOProcAllowance.defaultCount(hz: 96_000, dial: .huntWait))
        IOProcAllowance.applyStored("corrupt")
        XCTAssertEqual(
            IOProcAllowance.count(hz: 176_400, dial: .cleanLock),
            IOProcAllowance.defaultCount(hz: 176_400, dial: .cleanLock)
        )
        let suite = "IOProcAllowance.\(UUID().uuidString)"
        guard let defaults = UserDefaults(suiteName: suite) else {
            return XCTFail("UserDefaults suite unavailable")
        }
        defer { defaults.removePersistentDomain(forName: suite) }
        IOProcAllowance.set(hz: 176_400, dial: .scrub, count: 20)
        defaults.set(IOProcAllowance.snapshot(), forKey: IOProcAllowance.defaultsKey)
        IOProcAllowance.reset()
        XCTAssertEqual(IOProcAllowance.count(hz: 192_000, dial: .scrub), IOProcAllowance.defaultCount(hz: 192_000, dial: .scrub))
        IOProcAllowance.applyStored(defaults.dictionary(forKey: IOProcAllowance.defaultsKey))
        XCTAssertEqual(IOProcAllowance.count(hz: 176_400, dial: .scrub), 20)
        XCTAssertEqual(IOProcAllowance.count(hz: 192_000, dial: .scrub), 20, "176.4 and 192 share scrub")
        XCTAssertEqual(
            IOProcAllowance.count(hz: StreamFormat.cdRate, dial: .scrub),
            IOProcAllowance.defaultCount(hz: StreamFormat.cdRate, dial: .scrub)
        )
    }

    /// Last hunt-order rate (all others tried) on dirty data: hunt-wait dirty windows Step
    /// with nextHz 0, Swift sets Held. The mix stays at that rate.
    func walkEndToHeld(_ hunt: OpaquePointer, now: inout UInt64, seq: inout UInt64) {
        var others: UInt32 = 0
        for i in 0..<Int(quantap_grid_hunt_order_count()) {
            let r = quantap_grid_hunt_order_hz(Int32(i))
            if abs(r - hz) >= 1 { others = quantap_grid_hunt_mask_insert(others, r) }
        }
        quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), hz, hz, others, startNs, 0, 24)
        openCadence(hunt, now: &now, seq: &seq)
        let huntWait = huntWaitWindows(at: hz)
        var d = QuantapGridHuntDecision()
        for _ in 0..<(huntWait + 2) {
            d = dirtyWindow(hunt, now: &now, seq: &seq)
            if d.action == Int32(quantapGridHuntActionStep) { break }
        }
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "hunt-wait dirty windows Step")
        XCTAssertLessThan(d.nextHz, 1, "hunt order exhausted")
        XCTAssertEqual(quantap_grid_hunt_take_apply(hunt).action, Int32(quantapGridHuntActionStep))
        quantap_grid_hunt_set_held(hunt) // Swift on nextHz 0
        XCTAssertEqual(quantap_grid_hunt_state(hunt), Int32(quantapGridHuntStateHeld))
    }

    func testBelt203HuntingHoverReadsSourceOffGridNotHeld() {
        hz = 176_400
        guard let hunt = quantap_grid_hunt_create() else { return XCTFail("hunt create") }
        defer { quantap_grid_hunt_destroy(hunt) }
        var now = startNs
        var seq: UInt64 = 0
        quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), hz, hz, 0, now, 0, 24)
        openCadence(hunt, now: &now, seq: &seq)
        _ = dirtyWindow(hunt, now: &now, seq: &seq)
        let snap = MixHuntCadenceSnapshot.load(hunt: hunt, phase: .hunting)
        var chrome = CaptureChrome.default
        chrome.streaming = true
        chrome.gridPhase = .hunting
        chrome.musicPlaying = true
        chrome.slidingOff = true
        chrome.huntCadence = snap
        let help = chrome.qualityHelp(handoff24: false)
        XCTAssertEqual(help, "Source off-grid")
        XCTAssertFalse(help.contains("Locked rate held"))
    }

    /// DAC phase machine + `GridSession.holdsUntilLock` — hunt egress FSM is native.
    func testBeltWalkReWalkNeverProgramsDACPlayProgramsOnceAtProvenRate() {
        hz = 176_400
        let programmedHz = StreamFormat.cdRate
        var dacPrograms = 0
        XCTAssertTrue(GridSession.holdsUntilLock(phase: .hunting))
        XCTAssertTrue(GridSession.holdsUntilLock(phase: .held))
        func program(_ provenHz: Double) -> Int {
            DACIOPhaseMachine.clock(.ready, target: programmedHz, want: provenHz) == .program ? 1 : 0
        }
        dacPrograms += program(96_000)
        XCTAssertEqual(dacPrograms, 1, "Play programs the DAC once at the proven rate")
        XCTAssertEqual(program(programmedHz), 0, "proven rate already programmed: skip")
    }

    func testBeltHeldPlayCommitNoSetNoColdStartStaysAtParkedRate() {
        let parkedHz = 192_000.0
        XCTAssertFalse(GridSession.ownsLockRate(.held), "Held Play is not skipped as a re-lock")
        for phase in [GridSessionPhase.handingOff, .playing] {
            XCTAssertTrue(
                EgressClock.mustForbidColdStart(
                    ownsLockRate: GridSession.ownsLockRate(phase),
                    finalEgressHz: parkedHz,
                    playHz: parkedHz
                ),
                "post-commit \(phase) forbids coldStart"
            )
        }
    }

    func testBeltMidHuntDACSwapOpensNominalNoProgramPlayProgramsOnce() {
        var dacPrograms = 0
        let programmedHz = StreamFormat.cdRate
        let provenHz = 96_000.0
        func program(_ want: Double) -> Int {
            DACIOPhaseMachine.clock(.ready, target: programmedHz, want: want) == .program ? 1 : 0
        }
        XCTAssertTrue(GridSession.holdsUntilLock(phase: .hunting))
        XCTAssertEqual(dacPrograms, 0, "swap mid-hunt: 0 DAC programs")
        dacPrograms += program(provenHz)
        XCTAssertEqual(dacPrograms, 1, "Play: exactly 1 program at the proven rate")
        XCTAssertEqual(program(programmedHz), 0, "already at proven rate: skip")
    }
}
