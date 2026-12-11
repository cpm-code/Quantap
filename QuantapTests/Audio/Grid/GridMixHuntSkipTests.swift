@testable import Quantap
import Testing

extension GridMixHuntTests {
    @Test func skipLockLineAtHuntRateWithoutLock() throws {
        #expect(GridMixHunt.shouldLogSkipPlay(state: .hunting, candidateHz: 96_000, mayPlay: false))
        #expect(!(GridMixHunt.shouldLogSkipPlay(state: .hunting, candidateHz: 96_000, mayPlay: true)))
        #expect(!(GridMixHunt.shouldLogSkipPlay(state: .playing, candidateHz: 96_000, mayPlay: false)))
        let snap = GridMixHunt.tickSnap(96_000, silent: true, alive: 3)
        #expect(snap.why == .silent)
        #expect(!(snap.mayPlay))
        let tick = GridMixHuntLog.tickLine(snap)
        #expect(tick.contains("grid-hunt tick"))
        #expect(tick.contains("cand=96000"))
        #expect(tick.contains("cad=96000"))
        #expect(tick.contains("silent=1"))
        #expect(tick.contains("mayPlay=0"))
        #expect(tick.contains("why=silent"))
        #expect(tick.contains("action=wait"))
        #expect(tick.contains("alive=3/0"))
        #expect(GridMixHuntLog.packLabel(0) == "0")
        #expect(GridMixHuntLog.packLabel(StreamFormat.cdRate) == "44100")
        #expect(tick.contains("pack=0"))
        let skip = try #require(GridMixHuntLog.skipPlayLine(snap))
        #expect(skip.hasPrefix("grid-hunt skip-play 96000 Hz reason=silent"))
        #expect(skip.contains("c16=0"))
        #expect(skip.contains("c24=0"))
        let downPackSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, alive: 50, packHz: 96_000)
        #expect(downPackSnap.why == nil, "matched cadence is why=none")
        let packSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, alive: 50, packHz: StreamFormat.cdRate)
        #expect(packSnap.why == nil, "matched cadence is why=none")
        let packTick = GridMixHuntLog.tickLine(packSnap)
        #expect(packTick.contains("cand=48000"))
        #expect(packTick.contains("pack=44100"))
        #expect(packTick.contains("why=none"))
        #expect(GridMixHuntLog.skipPlayLine(packSnap) == nil)
        let midNeed = GridMixHunt.packMatchLockConfirmNeeded(candidateHz: 96_000)
        #expect(midNeed == Int(quantap_grid_ioproc_count(96_000, Int32(quantapIOProcDialHuntWait))))
        let thinLockSnap = GridMixHunt.tickSnap(96_000, c24: midNeed - 1, alive: midNeed - 1, action: .play)
        #expect(thinLockSnap.why == nil, "short of lock is why=none")
        #expect(GridMixHuntLog.skipPlayLine(thinLockSnap) == nil)
        let lockSnap = GridMixHunt.tickSnap(96_000, c24: midNeed, alive: midNeed, action: .play, slidingOn: true, depthBits: 24)
        #expect(lockSnap.why == nil)
        #expect(GridMixHuntLog.skipPlayLine(lockSnap) == nil)
        #expect(GridMixHuntLog.playLine(hz: 96_000, bits: 24, snap: lockSnap).contains("c24=\(midNeed)"))
        #expect(GridMixHuntLog.playLine(hz: 96_000, bits: 24, snap: lockSnap).contains("parkTo=none"))
        let oneModSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 3, packHz: StreamFormat.dvdRate, parkToMs: 1_005, armSeq: 7)
        #expect(!(oneModSnap.shouldReject), "one modified waits")
        #expect(oneModSnap.why == nil, "modified is not off-grid")
        #expect(GridMixHuntLog.parkToLine(oneModSnap) == nil)
        let oneMatchSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 3, packHz: StreamFormat.dvdRate, parkToMs: 1_005, armSeq: 7)
        #expect(!(oneMatchSnap.shouldReject), "pack≈cand streak=1 waits until the window is off-grid")
        #expect(oneMatchSnap.why == nil)
        let twoMatchSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 4, action: .step, packHz: StreamFormat.dvdRate, parkToMs: 1_120, armSeq: 7, offGrid: true)
        #expect(!(twoMatchSnap.shouldReject), "off-grid step names gridOff")
        #expect(twoMatchSnap.why == .gridOff)
        let packLagOneSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 3, packHz: 96_000, parkToMs: 1_080, armSeq: 7)
        #expect(!(packLagOneSnap.shouldReject), "pack lag streak=1 holds")
        #expect(packLagOneSnap.why == nil, "pack lag is not off-grid")
        let packLagTwoSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 4, packHz: 96_000, parkToMs: 1_120, armSeq: 7)
        #expect(!(packLagTwoSnap.shouldReject), "pack lag bar=2 still holds")
        #expect(packLagTwoSnap.why == nil, "pack lag is not off-grid")
        let fiveModSnap = GridMixHunt.tickSnap(96_000, measured: 95_990, mod24: true, alive: 10, action: .step, packHz: 96_000, parkToMs: 1_270, armSeq: 80, offGrid: true)
        #expect(!(fiveModSnap.shouldReject), "bar=3 — step is slidingOff dwell only")
        #expect(fiveModSnap.why == .gridOff)
        #expect(GridMixHuntLog.stepLine(to: StreamFormat.dvdRate, snap: fiveModSnap).contains("why=gridOff"))
        #expect(GridMixHuntLog.rejectLine(fiveModSnap).contains("why=gridOff"))
        #expect(GridMixHuntLog.rejectLine(fiveModSnap).contains("parkTo=1270ms"))
        let parkStep = try #require(GridMixHuntLog.parkToLine(fiveModSnap))
        #expect(parkStep == "grid-hunt park-to 96000 Hz outcome=step why=gridOff elapsed=1270ms alive=10/0 armSeq=80")
        let voteOnlyDirty = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 8, action: .step, packHz: StreamFormat.cdRate, parkToMs: 640, armSeq: 12, offGrid: true)
        #expect(!(voteOnlyDirty.shouldReject), "up-rate dirty×2 @48k — step is slidingOff dwell only")
        #expect(voteOnlyDirty.why == .gridOff)
        #expect(GridMixHuntLog.stepLine(to: 88_200, snap: voteOnlyDirty).contains("why=gridOff"))
        let timedLock = GridMixHunt.tickSnap(96_000, c24: 2, alive: 2, action: .play, parkToMs: 842, armSeq: 3)
        let lockLine = GridMixHuntLog.playLine(hz: 96_000, bits: 24, snap: timedLock)
        #expect(lockLine.contains("parkTo=842ms"))
        #expect(lockLine.contains("alive=2/"))
        let parkLock = try #require(GridMixHuntLog.parkToLine(timedLock))
        #expect(parkLock == "grid-hunt park-to 96000 Hz outcome=play elapsed=842ms alive=2/0 armSeq=3")
        let huntWaitSnap = GridMixHunt.tickSnap(StreamFormat.dvdRate, mod24: true, alive: 1, packHz: StreamFormat.cdRate, parkToMs: 120, offGrid: true)
        #expect(!(huntWaitSnap.shouldReject))
        #expect(!(huntWaitSnap.mayPlay))
        #expect(huntWaitSnap.why == .gridOff, "off-grid at the candidate is gridOff")
        #expect(huntWaitSnap.action == .wait)
        let huntWaitSkip = try #require(GridMixHuntLog.skipPlayLine(huntWaitSnap))
        #expect(huntWaitSkip.contains("reason=gridOff"))
        #expect(huntWaitSkip.contains("pack=44100"))
        #expect(huntWaitSkip.contains("parkTo=120ms"))
        #expect(GridMixHuntLog.tickLine(huntWaitSnap).contains("reject=0"))
        #expect(GridMixHuntLog.tickLine(huntWaitSnap).contains("action=wait"))
        #expect(GridMixHuntLog.tickLine(huntWaitSnap).contains("parkTo=120ms"))
        #expect(GridMixHuntLog.parkToLine(huntWaitSnap) == nil)
    }

    @Test func parkToMsCounters() {
        #expect(GridMixHunt.parkToMs(candidateStartNs: 0, nowNs: 1_000) == nil)
        #expect(GridMixHunt.parkToMs(candidateStartNs: 2_000, nowNs: 1_000) == nil)
        #expect(GridMixHunt.parkToMs(candidateStartNs: 1_000_000_000, nowNs: 1_000_000_000) == nil)
        #expect(GridMixHunt.parkToMs(candidateStartNs: 1_000_000_000, nowNs: 1_000_000_000 + 842_000_000) == nil)
        #expect(quantap_grid_hunt_park_to_ms() == -1)
        #expect(GridMixHuntLog.parkToLabel(nil) == "none")
        #expect(GridMixHuntLog.parkToLabel(-1) == "none")
    }

    @Test func lockedIdleHuntProbeSkipsHeartbeat() {
        let locked = GridMixHunt.probeDecision(
            action: Int32(quantapGridHuntActionWait),
            mayPlay: true,
            why: Int32(quantapGridHuntWhyNone),
            musicIO: true
        )
        let fp = GridMixHunt.logFingerprint(for: locked)
        #expect(!(GridMixHunt.shouldLogDecision(
            previous: fp,
            current: locked,
            nowNs: 1_000 + GridMixHunt.probeThrottleNs * 3,
            lastLogNs: 1_000
        )), "locked idle must not heartbeat after throttle")
        let lost = GridMixHunt.probeDecision(
            action: Int32(quantapGridHuntActionWait),
            lost: true,
            mayPlay: true,
            why: Int32(quantapGridHuntWhyDark),
            musicIO: true
        )
        #expect(GridMixHunt.shouldLogDecision(
            previous: fp,
            current: lost,
            nowNs: 1_000 + 50_000_000,
            lastLogNs: 1_000
        ), "locked idle still logs fingerprint edges")
    }
}

extension GridMixHuntTests {
    @Test func sparseWindowsNeverBurnProveButModifiedOnesDo() {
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
            #expect(d.action == Int32(quantapGridHuntActionWait), "sparse window \(n) waits")
            #expect(d.apply == 0, "silence must not Step past the true rate (window \(n))")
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
                #expect(stepped.action == Int32(quantapGridHuntActionWait), "modified window \(n) of \(stepNeed) waits")
                #expect(stepped.apply == 0)
            }
        }
        #expect(stepped.action == Int32(quantapGridHuntActionStep), "off IOProcs past the hunt-wait → Step")
        #expect(stepped.apply == 1)
    }

    @Test func cadenceAtMixAdvancesDespiteTapPhysLagThenPlays() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 70_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 191_997, packHz: 192_000, tapHz: 176_400, musicIO: 1, absorb: 1, slidingOn: 1, modified24: 1, nowNs: startNs + 640_000_000)
        let huntWait = Int(quantap_grid_ioproc_count(192_000, Int32(quantapIOProcDialHuntWait)))
        for i in 0..<huntWait {
            sensors.cadenceSeq = UInt64(i + 1)
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            #expect(d.action == Int32(quantapGridHuntActionWait), "dirty at Cadence@192 Wait (TAP lag ignored) window \(i)")
            #expect(d.apply == 0)
        }
        #expect(quantap_grid_hunt_cadence_ready(hunt) == 1, "Cadence must open on Mix measure even when TAP phys lags")

        sensors.modified24 = 0
        sensors.confirm24 = 1
        sensors.depthFoldedBits = 24
        quantapFillCleanLock(&sensors, hz: 192_000)
        sensors.cadenceSeq += 1
        sensors.nowNs = startNs + 900_000_000
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionPlay), "clean after Cadence Plays")
        #expect(d.apply == 1)
        #expect(d.bits == 24)
    }

    @Test func fileRateVoteMatrix() {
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
                Issue.record("\(row.name)")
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
            #expect(d.action == row.action, "\(row.name)")
            #expect(abs((d.nextHz) - (row.nextHz)) <= 1, "\(row.name)")
            let expectApply: Int32 = (row.action == step || row.action == play) ? 1 : 0
            #expect(d.apply == expectApply, "\(row.name)")
        }
    }
}
