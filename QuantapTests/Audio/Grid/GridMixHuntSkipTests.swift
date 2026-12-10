@testable import Quantap
import XCTest

extension GridMixHuntTests {
    func testSkipLockLineAtHuntRateWithoutLock() throws {
        XCTAssertTrue(GridMixHunt.shouldLogSkipPlay(state: .hunting, candidateHz: 96_000, mayPlay: false))
        XCTAssertFalse(GridMixHunt.shouldLogSkipPlay(state: .hunting, candidateHz: 96_000, mayPlay: true))
        XCTAssertFalse(GridMixHunt.shouldLogSkipPlay(state: .playing, candidateHz: 96_000, mayPlay: false))
        let snap = GridMixHunt.tickSnap(96_000, silent: true, alive: 3)
        XCTAssertEqual(snap.why, .silent)
        XCTAssertFalse(snap.mayPlay)
        let tick = GridMixHuntLog.tickLine(snap)
        XCTAssertTrue(tick.contains("grid-hunt tick"))
        XCTAssertTrue(tick.contains("cand=96000"))
        XCTAssertTrue(tick.contains("cad=96000"))
        XCTAssertTrue(tick.contains("silent=1"))
        XCTAssertTrue(tick.contains("mayPlay=0"))
        XCTAssertTrue(tick.contains("why=silent"))
        XCTAssertTrue(tick.contains("action=wait"))
        XCTAssertTrue(tick.contains("alive=3/0"))
        XCTAssertEqual(GridMixHuntLog.packLabel(0), "0")
        XCTAssertEqual(GridMixHuntLog.packLabel(StreamFormat.cdRate), "44100")
        XCTAssertTrue(tick.contains("pack=0"))
        let skip = try XCTUnwrap(GridMixHuntLog.skipPlayLine(snap))
        XCTAssertTrue(skip.hasPrefix("grid-hunt skip-play 96000 Hz reason=silent"))
        XCTAssertTrue(skip.contains("c16=0"))
        XCTAssertTrue(skip.contains("c24=0"))
        let downPackSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, alive: 50, packHz: 96_000)
        XCTAssertNil(downPackSnap.why, "matched cadence is why=none")
        let packSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, alive: 50, packHz: StreamFormat.cdRate)
        XCTAssertNil(packSnap.why, "matched cadence is why=none")
        let packTick = GridMixHuntLog.tickLine(packSnap)
        XCTAssertTrue(packTick.contains("cand=48000"))
        XCTAssertTrue(packTick.contains("pack=44100"))
        XCTAssertTrue(packTick.contains("why=none"))
        XCTAssertNil(GridMixHuntLog.skipPlayLine(packSnap))
        let midNeed = GridMixHunt.packMatchLockConfirmNeeded(candidateHz: 96_000)
        XCTAssertEqual(midNeed, Int(quantap_grid_ioproc_count(96_000, Int32(quantapIOProcDialHuntWait))))
        let thinLockSnap = GridMixHunt.tickSnap(96_000, c24: midNeed - 1, alive: midNeed - 1, action: .play)
        XCTAssertNil(thinLockSnap.why, "short of lock is why=none")
        XCTAssertNil(GridMixHuntLog.skipPlayLine(thinLockSnap))
        let lockSnap = GridMixHunt.tickSnap(96_000, c24: midNeed, alive: midNeed, action: .play, slidingOn: true, depthBits: 24)
        XCTAssertNil(lockSnap.why)
        XCTAssertNil(GridMixHuntLog.skipPlayLine(lockSnap))
        XCTAssertTrue(GridMixHuntLog.playLine(hz: 96_000, bits: 24, snap: lockSnap).contains("c24=\(midNeed)"))
        XCTAssertTrue(GridMixHuntLog.playLine(hz: 96_000, bits: 24, snap: lockSnap).contains("parkTo=none"))
        let oneModSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 3, packHz: StreamFormat.dvdRate, parkToMs: 1_005, armSeq: 7)
        XCTAssertFalse(oneModSnap.shouldReject, "one modified waits")
        XCTAssertNil(oneModSnap.why, "modified is not off-grid")
        XCTAssertNil(GridMixHuntLog.parkToLine(oneModSnap))
        let oneMatchSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 3, packHz: StreamFormat.dvdRate, parkToMs: 1_005, armSeq: 7)
        XCTAssertFalse(oneMatchSnap.shouldReject, "pack≈cand streak=1 waits until the window is off-grid")
        XCTAssertNil(oneMatchSnap.why)
        let twoMatchSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 4, action: .step, packHz: StreamFormat.dvdRate, parkToMs: 1_120, armSeq: 7, offGrid: true)
        XCTAssertFalse(twoMatchSnap.shouldReject, "off-grid step names gridOff")
        XCTAssertEqual(twoMatchSnap.why, .gridOff)
        let packLagOneSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 3, packHz: 96_000, parkToMs: 1_080, armSeq: 7)
        XCTAssertFalse(packLagOneSnap.shouldReject, "pack lag streak=1 holds")
        XCTAssertNil(packLagOneSnap.why, "pack lag is not off-grid")
        let packLagTwoSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 4, packHz: 96_000, parkToMs: 1_120, armSeq: 7)
        XCTAssertFalse(packLagTwoSnap.shouldReject, "pack lag bar=2 still holds")
        XCTAssertNil(packLagTwoSnap.why, "pack lag is not off-grid")
        let fiveModSnap = GridMixHunt.tickSnap(96_000, measured: 95_990, mod24: true, alive: 10, action: .step, packHz: 96_000, parkToMs: 1_270, armSeq: 80, offGrid: true)
        XCTAssertFalse(fiveModSnap.shouldReject, "bar=3 — step is slidingOff dwell only")
        XCTAssertEqual(fiveModSnap.why, .gridOff)
        XCTAssertTrue(GridMixHuntLog.stepLine(to: StreamFormat.dvdRate, snap: fiveModSnap).contains("why=gridOff"))
        XCTAssertTrue(GridMixHuntLog.rejectLine(fiveModSnap).contains("why=gridOff"))
        XCTAssertTrue(GridMixHuntLog.rejectLine(fiveModSnap).contains("parkTo=1270ms"))
        let parkStep = try XCTUnwrap(GridMixHuntLog.parkToLine(fiveModSnap))
        XCTAssertEqual(parkStep, "grid-hunt park-to 96000 Hz outcome=step why=gridOff elapsed=1270ms alive=10/0 armSeq=80")
        let voteOnlyDirty = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 8, action: .step, packHz: StreamFormat.cdRate, parkToMs: 640, armSeq: 12, offGrid: true)
        XCTAssertFalse(voteOnlyDirty.shouldReject, "up-rate dirty×2 @48k — step is slidingOff dwell only")
        XCTAssertEqual(voteOnlyDirty.why, .gridOff)
        XCTAssertTrue(GridMixHuntLog.stepLine(to: 88_200, snap: voteOnlyDirty).contains("why=gridOff"))
        let timedLock = GridMixHunt.tickSnap(96_000, c24: 2, alive: 2, action: .play, parkToMs: 842, armSeq: 3)
        let lockLine = GridMixHuntLog.playLine(hz: 96_000, bits: 24, snap: timedLock)
        XCTAssertTrue(lockLine.contains("parkTo=842ms"))
        XCTAssertTrue(lockLine.contains("alive=2/"))
        let parkLock = try XCTUnwrap(GridMixHuntLog.parkToLine(timedLock))
        XCTAssertEqual(parkLock, "grid-hunt park-to 96000 Hz outcome=play elapsed=842ms alive=2/0 armSeq=3")
        let huntWaitSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 1, packHz: StreamFormat.cdRate, parkToMs: 120, offGrid: true)
        XCTAssertFalse(huntWaitSnap.shouldReject)
        XCTAssertFalse(huntWaitSnap.mayPlay)
        XCTAssertEqual(huntWaitSnap.why, .gridOff, "off-grid at the candidate is gridOff")
        XCTAssertEqual(huntWaitSnap.action, .wait)
        let huntWaitSkip = try XCTUnwrap(GridMixHuntLog.skipPlayLine(huntWaitSnap))
        XCTAssertTrue(huntWaitSkip.contains("reason=gridOff"))
        XCTAssertTrue(huntWaitSkip.contains("pack=44100"))
        XCTAssertTrue(huntWaitSkip.contains("parkTo=120ms"))
        XCTAssertTrue(GridMixHuntLog.tickLine(huntWaitSnap).contains("reject=0"))
        XCTAssertTrue(GridMixHuntLog.tickLine(huntWaitSnap).contains("action=wait"))
        XCTAssertTrue(GridMixHuntLog.tickLine(huntWaitSnap).contains("parkTo=120ms"))
        XCTAssertNil(GridMixHuntLog.parkToLine(huntWaitSnap))
    }

    func testParkToMsCounters() {
        XCTAssertNil(GridMixHunt.parkToMs(candidateStartNs: 0, nowNs: 1_000))
        XCTAssertNil(GridMixHunt.parkToMs(candidateStartNs: 2_000, nowNs: 1_000))
        XCTAssertNil(GridMixHunt.parkToMs(candidateStartNs: 1_000_000_000, nowNs: 1_000_000_000))
        XCTAssertNil(GridMixHunt.parkToMs(candidateStartNs: 1_000_000_000, nowNs: 1_000_000_000 + 842_000_000))
        XCTAssertEqual(quantap_grid_hunt_park_to_ms(), -1)
        XCTAssertEqual(GridMixHuntLog.parkToLabel(nil), "none")
        XCTAssertEqual(GridMixHuntLog.parkToLabel(-1), "none")
    }

    func testLockedIdleHuntProbeSkipsHeartbeat() {
        let locked = GridMixHunt.probeDecision(
            action: Int32(quantapGridHuntActionWait),
            mayPlay: true,
            why: Int32(quantapGridHuntWhyNone),
            musicIO: true
        )
        let fp = GridMixHunt.logFingerprint(for: locked)
        XCTAssertFalse(
            GridMixHunt.shouldLogDecision(
                previous: fp,
                current: locked,
                nowNs: 1_000 + GridMixHunt.probeThrottleNs * 3,
                lastLogNs: 1_000
            ),
            "locked idle must not heartbeat after throttle"
        )
        let lost = GridMixHunt.probeDecision(
            action: Int32(quantapGridHuntActionWait),
            lost: true,
            mayPlay: true,
            why: Int32(quantapGridHuntWhyDark),
            musicIO: true
        )
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: fp,
                current: lost,
                nowNs: 1_000 + 50_000_000,
                lastLogNs: 1_000
            ),
            "locked idle still logs fingerprint edges"
        )
    }
}

extension GridMixHuntTests {
    func testSparseWindowsNeverBurnProveButModifiedOnesDo() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 201_000_000_000
        fx.arm(candidateHz: 96_000, startNs: startNs, candidateBits: 24)
        var seq = armHuntSettled(hunt, candidateHz: 96_000, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 96_000, packHz: 96_000, tapHz: 96_000, musicIO: 1, absorb: 1, packBits: 24, candidateBits: 24, ioprocBudget: 32, ioprocFrames: quantap_grid_depth_window_frames(96_000), ioprocFirstOff: -1)
        let stepNeed = Int(quantap_grid_ioproc_count(96_000, Int32(quantapIOProcDialHuntWait)))
        let sparseLoops = stepNeed * 4
        sensors.windowSparse = 1
        for n in 1...sparseLoops {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 171_000_000
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "sparse window \(n) waits")
            XCTAssertEqual(d.apply, 0, "silence must not Step past the true rate (window \(n))")
        }
        sensors.windowSparse = 0
        sensors.modified24 = 1
        quantapFillOffPin(&sensors)
        var stepped = QuantapGridHuntDecision()
        for n in 1...stepNeed {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(sparseLoops + n) * 171_000_000
            stepped = quantap_grid_hunt_on_window(hunt, sensors)
            if n < stepNeed {
                XCTAssertEqual(stepped.action, Int32(quantapGridHuntActionWait), "modified window \(n) of \(stepNeed) waits")
                XCTAssertEqual(stepped.apply, 0)
            }
        }
        XCTAssertEqual(stepped.action, Int32(quantapGridHuntActionStep), "off IOProcs past the hunt-wait → Step")
        XCTAssertEqual(stepped.apply, 1)
    }

    func testCadenceAtMixAdvancesDespiteTapPhysLagThenPlays() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 70_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 191_997, packHz: 192_000, tapHz: 176_400, musicIO: 1, absorb: 1, slidingOn: 1, modified24: 1, nowNs: startNs + 640_000_000)
        let huntWait = Int(quantap_grid_ioproc_count(192_000, Int32(quantapIOProcDialHuntWait)))
        for i in 0..<huntWait {
            sensors.cadenceSeq = UInt64(i + 1)
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "dirty at Cadence@192 Wait (TAP lag ignored) window \(i)")
            XCTAssertEqual(d.apply, 0)
        }
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1, "Cadence must open on Mix measure even when TAP phys lags")

        sensors.modified24 = 0
        sensors.confirm24 = 1
        sensors.depthFoldedBits = 24
        quantapFillCleanLock(&sensors, hz: 192_000)
        sensors.cadenceSeq += 1
        sensors.nowNs = startNs + 900_000_000
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay), "clean after Cadence Plays")
        XCTAssertEqual(d.apply, 1)
        XCTAssertEqual(d.bits, 24)
    }

    func testFileRateVoteMatrix() {
        struct Row {
            let name: String
            let candidate: Double
            let locked: Bool
            let cadence: Double
            let tap: Double
            let pack: Double
            let dspOn: Bool
            let modified: Bool
            let slidingOff: Bool
            let confirm16: Int
            let confirm24: Int
            let settleFirst: Bool
            let triedHz: Double?
            let action: Int32
            let nextHz: Double
        }
        let step = Int32(quantapGridHuntActionStep)
        let wait = Int32(quantapGridHuntActionWait)
        let play = Int32(quantapGridHuntActionPlay)
        let rows: [Row] = [
            Row(name: "hunting TAP 192 ahead of 44.1 waits (Cadence@Mix is truth)",
                candidate: StreamFormat.cdRate, locked: false, cadence: StreamFormat.cdRate, tap: 192_000,
                pack: StreamFormat.cdRate, dspOn: false, modified: true, slidingOff: true,
                confirm16: 0, confirm24: 0, settleFirst: false, triedHz: nil,
                action: wait, nextHz: 0),
            Row(name: "hunting measured 192 away from 44.1 Steps (Mix wall-clock)",
                candidate: StreamFormat.cdRate, locked: false, cadence: 192_000, tap: 0,
                pack: StreamFormat.cdRate, dspOn: false, modified: true, slidingOff: true,
                confirm16: 0, confirm24: 0, settleFirst: false, triedHz: nil,
                action: step, nextHz: 192_000),
            Row(name: "hunting TAP 176.4 behind 192 waits",
                candidate: 192_000, locked: false, cadence: 192_000, tap: 176_400,
                pack: 192_000, dspOn: false, modified: true, slidingOff: true,
                confirm16: 0, confirm24: 0, settleFirst: false, triedHz: nil,
                action: wait, nextHz: 0),
            Row(name: "hunting mid-hop TAP waits",
                candidate: StreamFormat.cdRate, locked: false, cadence: StreamFormat.cdRate, tap: 134_000,
                pack: StreamFormat.cdRate, dspOn: false, modified: false, slidingOff: false,
                confirm16: 0, confirm24: 0, settleFirst: false, triedHz: nil,
                action: wait, nextHz: 0),
            Row(name: "hunting pack lag with an off unit-dyadic Steps",
                candidate: 192_000, locked: false, cadence: 192_000, tap: 192_000,
                pack: StreamFormat.cdRate, dspOn: false, modified: true, slidingOff: true,
                confirm16: 0, confirm24: 0, settleFirst: true, triedHz: nil,
                action: step, nextHz: 176_400),
            Row(name: "hunting pack lag with a clean grid waits",
                candidate: 192_000, locked: false, cadence: 192_000, tap: 192_000,
                pack: StreamFormat.cdRate, dspOn: false, modified: false, slidingOff: false,
                confirm16: 0, confirm24: 0, settleFirst: false, triedHz: nil,
                action: wait, nextHz: 0),
            Row(name: "cadence not at candidate Steps to measured Cadence (#655)",
                candidate: 192_000, locked: false, cadence: StreamFormat.cdRate, tap: 192_000,
                pack: 192_000, dspOn: false, modified: false, slidingOff: false,
                confirm16: 0, confirm24: 0, settleFirst: false, triedHz: nil,
                action: step, nextHz: StreamFormat.cdRate),
            Row(name: "rejected 192 does not jump-loop from 44.1",
                candidate: StreamFormat.cdRate, locked: false, cadence: StreamFormat.cdRate, tap: 192_000,
                pack: StreamFormat.cdRate, dspOn: false, modified: false, slidingOff: false,
                confirm16: 0, confirm24: 0, settleFirst: false, triedHz: 192_000,
                action: wait, nextHz: 0),
            Row(name: "settled window off unit-dyadic Steps (SRC at Mix)",
                candidate: 192_000, locked: false, cadence: 192_000, tap: 192_000,
                pack: 192_000, dspOn: false, modified: true, slidingOff: true,
                confirm16: 0, confirm24: 0, settleFirst: true, triedHz: nil,
                action: step, nextHz: 176_400),
            Row(name: "modified24 on a clean grid waits (no 16|24, not an off IOProc)",
                candidate: 192_000, locked: false, cadence: 192_000, tap: 192_000,
                pack: 192_000, dspOn: false, modified: true, slidingOff: false,
                confirm16: 0, confirm24: 0, settleFirst: true, triedHz: nil,
                action: wait, nextHz: 0),
            Row(name: "settled bit-perfect 24 plays",
                candidate: 192_000, locked: false, cadence: 192_000, tap: 192_000,
                pack: 192_000, dspOn: false, modified: false, slidingOff: false,
                confirm16: 0, confirm24: 2, settleFirst: true, triedHz: nil,
                action: play, nextHz: 0),
            Row(name: "settled bit-perfect 16 plays",
                candidate: StreamFormat.cdRate, locked: false, cadence: StreamFormat.cdRate, tap: StreamFormat.cdRate,
                pack: StreamFormat.cdRate, dspOn: false, modified: false, slidingOff: false,
                confirm16: 2, confirm24: 0, settleFirst: true, triedHz: nil,
                action: play, nextHz: 0),
            Row(name: "16 confirm still building waits (two full pad-only windows)",
                candidate: StreamFormat.cdRate, locked: false, cadence: StreamFormat.cdRate, tap: StreamFormat.cdRate,
                pack: StreamFormat.cdRate, dspOn: false, modified: false, slidingOff: false,
                confirm16: 1, confirm24: 0, settleFirst: true, triedHz: nil,
                action: wait, nextHz: 0),
            Row(name: "one dense clean 24 window plays (24 fold is positive evidence)",
                candidate: 192_000, locked: false, cadence: 192_000, tap: 192_000,
                pack: 192_000, dspOn: false, modified: false, slidingOff: false,
                confirm16: 0, confirm24: 1, settleFirst: true, triedHz: nil,
                action: play, nextHz: 0),
            Row(name: "DSP-on Mix-side pack lag Off Steps (Off does not wait on pack; Play still Mix-gates)",
                candidate: 192_000, locked: false, cadence: 192_000, tap: 192_000,
                pack: StreamFormat.cdRate, dspOn: true, modified: true, slidingOff: true,
                confirm16: 0, confirm24: 0, settleFirst: true, triedHz: nil,
                action: step, nextHz: 176_400),
            Row(name: "locked IOProc off waits to see if it recovers",
                candidate: 192_000, locked: true, cadence: 192_000, tap: 192_000,
                pack: 192_000, dspOn: false, modified: true, slidingOff: true,
                confirm16: 0, confirm24: 0, settleFirst: true, triedHz: nil,
                action: wait, nextHz: 0),
            Row(name: "locked same-rate join stays (Set Fire to the Rain)",
                candidate: StreamFormat.cdRate, locked: true, cadence: StreamFormat.cdRate, tap: StreamFormat.cdRate,
                pack: StreamFormat.cdRate, dspOn: false, modified: true, slidingOff: false,
                confirm16: 0, confirm24: 0, settleFirst: true, triedHz: nil,
                action: wait, nextHz: 0),
            Row(name: "locked Cadence@192 ignores TAP-claimed 44.1 (measure is truth)",
                candidate: 192_000, locked: true, cadence: 192_000, tap: StreamFormat.cdRate,
                pack: 192_000, dspOn: false, modified: false, slidingOff: false,
                confirm16: 0, confirm24: 2, settleFirst: false, triedHz: nil,
                action: wait, nextHz: 0),
            Row(name: "locked Cadence@192 Off waits (TAP-claimed 44.1 not leave)",
                candidate: 192_000, locked: true, cadence: 192_000, tap: StreamFormat.cdRate,
                pack: 192_000, dspOn: false, modified: true, slidingOff: true,
                confirm16: 0, confirm24: 0, settleFirst: false, triedHz: StreamFormat.cdRate,
                action: wait, nextHz: 0),
            Row(name: "locked measured 44.1 away from 192 Steps (catalog rate-change)",
                candidate: 192_000, locked: true, cadence: StreamFormat.cdRate, tap: 0,
                pack: 192_000, dspOn: false, modified: true, slidingOff: true,
                confirm16: 0, confirm24: 0, settleFirst: false, triedHz: nil,
                action: step, nextHz: StreamFormat.cdRate),
            Row(name: "locked mid-hop TAP waits",
                candidate: 192_000, locked: true, cadence: 192_000, tap: 134_000,
                pack: 192_000, dspOn: false, modified: true, slidingOff: true,
                confirm16: 0, confirm24: 0, settleFirst: false, triedHz: nil,
                action: wait, nextHz: 0),
        ]
        for row in rows {
            guard let hunt = quantap_grid_hunt_create() else {
                XCTFail(row.name)
                continue
            }
            defer { quantap_grid_hunt_destroy(hunt) }
            let startNs: UInt64 = 5_000_000_000
            let tried = row.triedHz.map { quantap_grid_hunt_mask_insert(0, $0) } ?? 0
            quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), row.candidate, row.candidate, tried, startNs, 0, 0)
            if row.locked {
                quantap_grid_hunt_set_proven_rate(hunt, row.candidate)
            }
            var seq: UInt64 = 1
            if row.settleFirst {
                seq = armHuntSettled(
                    hunt,
                    candidateHz: row.candidate,
                    startNs: startNs,
                    startSeq: 1
                )
                // Locked leave is one depth window. Do not feed that many off
                // pins before the row's own callback.
                if !row.locked {
                    seq = burnHuntingOffGrace(
                        hunt,
                        candidateHz: row.candidate,
                        startNs: startNs,
                        startSeq: seq
                    )
                }
            }
            var sensors = QuantapGridHuntSensors.fixture(measuredHz: row.cadence, packHz: row.pack, tapHz: row.tap, musicIO: 1, absorb: 1, slidingOn: row.slidingOff ? 0 : 1, slidingOff: row.slidingOff ? 1 : 0, dspOn: row.dspOn ? 1 : 0, confirm16: Int32(row.confirm16), confirm24: Int32(row.confirm24), modified24: row.modified ? 1 : 0)
            if row.action == play {
                quantapFillCleanLock(&sensors, hz: row.candidate)
            } else if row.action == step && row.slidingOff && row.settleFirst {
                quantapFillOffPin(&sensors)
            }
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + 8_000_000_000
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, row.action, row.name)
            XCTAssertEqual(d.nextHz, row.nextHz, accuracy: 1, row.name)
            let expectApply: Int32 = (row.action == step || row.action == play) ? 1 : 0
            XCTAssertEqual(d.apply, expectApply, row.name)
        }
    }
}
