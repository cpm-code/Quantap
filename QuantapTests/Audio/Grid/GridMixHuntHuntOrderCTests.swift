@testable import Quantap
import XCTest

extension GridMixHuntTests {
    func testHuntWaitProbeLogsOnChangeOrThrottleOnly() {
        XCTAssertEqual(GridMixHunt.probeThrottleNs, 1_500_000_000)
        XCTAssertEqual(GridMixHunt.probeThrottleNs, quantap_grid_hunt_probe_throttle_ns())

        let wait = GridMixHunt.probeDecision(why: Int32(quantapGridHuntWhyGridOff), musicIO: false)
        XCTAssertTrue(GridMixHunt.shouldLogDecision(previous: nil, current: wait, nowNs: 1_000, lastLogNs: 0), "first wait entry logs")
        let fp = GridMixHunt.logFingerprint(for: wait)
        XCTAssertEqual(fp.valid, 1)
        XCTAssertEqual(fp.why, Int32(quantapGridHuntWhyGridOff))
        XCTAssertEqual(fp.musicIO, 0)
        XCTAssertEqual(fp.action, Int32(quantapGridHuntActionWait))

        XCTAssertFalse(
            GridMixHunt.shouldLogDecision(
                previous: fp,
                current: wait,
                nowNs: 1_000 + 100_000_000,
                lastLogNs: 1_000
            ),
            "unchanged musicIO=0 wait must not thrash"
        )
        XCTAssertFalse(
            GridMixHunt.shouldLogDecision(
                previous: fp,
                current: wait,
                nowNs: 1_000 + GridMixHunt.probeThrottleNs - 1,
                lastLogNs: 1_000
            ),
            "still quiet just under 1.5 s throttle"
        )
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: fp,
                current: wait,
                nowNs: 1_000 + GridMixHunt.probeThrottleNs,
                lastLogNs: 1_000
            ),
            "1.5 s throttle re-emits unchanged wait"
        )

        let ioOn = GridMixHunt.probeDecision(why: Int32(quantapGridHuntWhyGridOff), musicIO: true)
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: fp,
                current: ioOn,
                nowNs: 1_000 + 50_000_000,
                lastLogNs: 1_000
            ),
            "musicIO edge logs"
        )

        let wrong = GridMixHunt.probeDecision(cadenceHz: 96_000, why: Int32(quantapGridHuntWhyWrongHz), musicIO: true)
        let wrongFp = GridMixHunt.logFingerprint(for: wrong)
        let atCand = GridMixHunt.probeDecision(why: Int32(quantapGridHuntWhyGridOff), musicIO: true)
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: wrongFp,
                current: atCand,
                nowNs: 2_000,
                lastLogNs: 1_000
            ),
            "why change logs"
        )

        let clean = GridMixHunt.probeDecision(modified24: false, why: Int32(quantapGridHuntWhyGridOff), musicIO: true)
        let cleanFp = GridMixHunt.logFingerprint(for: clean)
        let sticky = GridMixHunt.probeDecision(modified24: true, why: Int32(quantapGridHuntWhyGridOff), musicIO: true)
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: cleanFp,
                current: sticky,
                nowNs: 3_000,
                lastLogNs: 2_000
            ),
            "modified24 edge logs"
        )

        let empty = GridMixHunt.probeDecision(musicIO: true)
        let emptyFp = GridMixHunt.logFingerprint(for: empty)
        let c16 = GridMixHunt.probeDecision(confirm16: 1, musicIO: true)
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: emptyFp,
                current: c16,
                nowNs: 4_000,
                lastLogNs: 3_000
            ),
            "confirm progress logs"
        )
        let modWait = GridMixHunt.probeDecision(modified24: true, why: Int32(quantapGridHuntWhyGridOff), musicIO: true)
        let modWaitFp = GridMixHunt.logFingerprint(for: modWait)
        let hog = GridMixHunt.probeDecision(absorb: false, why: Int32(quantapGridHuntWhyHogPark), musicIO: true)
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: modWaitFp,
                current: hog,
                nowNs: 5_000,
                lastLogNs: 4_000
            ),
            "why hogPark logs"
        )

        let a = GridMixHunt.probeDecision(cadenceHz: 44_100.2, musicIO: true)
        let aFp = GridMixHunt.logFingerprint(for: a)
        let b = GridMixHunt.probeDecision(cadenceHz: 44_099.8, musicIO: true)
        XCTAssertFalse(
            GridMixHunt.shouldLogDecision(
                previous: aFp,
                current: b,
                nowNs: 5_000 + 10_000_000,
                lastLogNs: 5_000
            ),
            "cadence float jitter is not a state change"
        )

        let lock = GridMixHunt.probeDecision(
            action: Int32(quantapGridHuntActionPlay),
            confirm16: 2,
            why: Int32(quantapGridHuntWhyNone),
            musicIO: true,
            apply: true,
            bits: 16
        )
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: emptyFp,
                current: lock,
                nowNs: 6_000,
                lastLogNs: 5_000
            ),
            "apply lock always logs"
        )
        let step = GridMixHunt.probeDecision(
            action: Int32(quantapGridHuntActionStep),
            modified24: true,
            shouldReject: true,
            why: Int32(quantapGridHuntWhyGridOff),
            musicIO: true,
            apply: true,
            nextHz: StreamFormat.dvdRate
        )
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: modWaitFp,
                current: step,
                nowNs: 7_000,
                lastLogNs: 6_000
            ),
            "apply step always logs"
        )
        let park = GridMixHunt.probeDecision(action: Int32(quantapGridHuntActionPark), apply: true)
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: emptyFp,
                current: park,
                nowNs: 8_000,
                lastLogNs: 7_000
            ),
            "apply park always logs"
        )

        for why in [
            Int32(quantapGridHuntWhySilent),
            Int32(quantapGridHuntWhyDark),
            Int32(quantapGridHuntWhyHogPark),
        ] {
            let w = GridMixHunt.probeDecision(
                action: Int32(quantapGridHuntActionHeld),
                state: Int32(quantapGridHuntStateHeld),
                lost: why == Int32(quantapGridHuntWhyDark),
                silent: why == Int32(quantapGridHuntWhySilent),
                why: why,
                musicIO: true
            )
            let wFp = GridMixHunt.logFingerprint(for: w)
            assertProbeShouldLogRows([
                ProbeShouldLogRow(previous: nil, current: w, nowNs: 9_000, lastLogNs: 0, want: true, label: "first held why=\(why)"),
                ProbeShouldLogRow(
                    previous: wFp, current: w, nowNs: 9_000 + 100_000_000, lastLogNs: 9_000,
                    want: false,
                    label: "steady held why=\(why) quiet"
                ),
            ])
        }

        let c44 = GridMixHunt.probeDecision(candidateHz: StreamFormat.cdRate, musicIO: true)
        let c44Fp = GridMixHunt.logFingerprint(for: c44)
        let c48 = GridMixHunt.probeDecision(candidateHz: StreamFormat.dvdRate, musicIO: true)
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: c44Fp,
                current: c48,
                nowNs: 10_000,
                lastLogNs: 9_000
            ),
            "candidate Hz change logs"
        )

        var invalid = QuantapGridHuntLogFingerprint()
        invalid.valid = 0
        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: invalid,
                current: wait,
                nowNs: 11_000,
                lastLogNs: 0
            ),
            "valid=0 previous is first entry"
        )

        XCTAssertTrue(
            GridMixHunt.shouldLogDecision(
                previous: fp,
                current: wait,
                nowNs: 500,
                lastLogNs: 1_000
            ),
            "nowNs < lastLogNs still emits"
        )
    }

    func testIdentitySwitchLogUsesKeyKindsNotNames() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "0xSECRET", trackKey: nil))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}Song"))
        XCTAssertEqual(a.keyKind, Int32(quantapTrackRateKeyKindPID))
        XCTAssertEqual(b.keyKind, Int32(quantapTrackRateKeyKindTK))
        XCTAssertEqual(quantap_track_rate_key_kind(nil), Int32(quantapTrackRateKeyKindNone))
        let repark = GridMixHuntLog.identitySwitchLine(
            huntState: .hunting,
            from: Int32(quantapTrackRateKeyKindPID),
            to: Int32(quantapTrackRateKeyKindTK),
            notify: .switchTrackRepark(flushPendingToNew: false)
        )
        XCTAssertEqual(repark, "track-rate identity switch hunting pid→tk repark")
        XCTAssertFalse((repark ?? "").contains("SECRET"))
        XCTAssertFalse((repark ?? "").contains("Band"))
        XCTAssertEqual(
            GridMixHuntLog.identitySwitchLine(
                huntState: .playing,
                from: Int32(quantapTrackRateKeyKindPID),
                to: Int32(quantapTrackRateKeyKindPID),
                notify: .switchTrackKeepLock(flushPendingToNew: false)
            ),
            "track-rate identity switch playing pid→pid keep",
            "same-rate album keep must log keep (not repark)"
        )
        XCTAssertNil(
            GridMixHuntLog.identitySwitchLine(
                huntState: .playing,
                from: Int32(quantapTrackRateKeyKindPID),
                to: Int32(quantapTrackRateKeyKindPID),
                notify: .adopt(flushPending: true)
            ),
            "same-identity adopt must not spam"
        )
        XCTAssertEqual(
            GridMixHuntLog.identitySwitchLine(
                huntState: .idle,
                from: Int32(quantapTrackRateKeyKindNone),
                to: Int32(quantapTrackRateKeyKindPID),
                notify: .adopt(flushPending: false)
            ),
            "track-rate identity adopt idle none→pid"
        )
        XCTAssertNil(
            GridMixHuntLog.identitySwitchLine(
                huntState: .hunting,
                from: Int32(quantapTrackRateKeyKindPID),
                to: Int32(quantapTrackRateKeyKindTK),
                notify: .ignore
            )
        )
    }
}

extension GridMixHuntTests {
    func testHuntingOffIOProcNeverPlaysEvenWhenConfirmReadsBitPerfect() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 198_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs, candidateBits: 16)
        var seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        let gridNeed = Int(quantap_grid_thresholds().confirmWindows)
        let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
        XCTAssertGreaterThan(bad.count, 0)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, tapHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, packBits: 16, candidateBits: 16)
        // Stale meter confirm says 16-bit clean while this IOProc is Off.
        sensors.confirm16 = Int32(gridNeed)
        sensors.depthFoldedBits = 16
        sensors.slidingOff = 1
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFrames = Int32(quantapTapIOProcFrames)
        sensors.ioprocFirstOff = bad.first
        XCTAssertGreaterThan(
            quantap_grid_hunt_hunting_off_grace_remaining(hunt, StreamFormat.cdRate, 16, StreamFormat.cdRate, 16),
            0,
            "fixture must sit inside hunting Off grace"
        )
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + 40_000_000
        let off = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(off.action, Int32(quantapGridHuntActionWait), "Off IOProc in grace waits")
        XCTAssertEqual(off.apply, 0, "Off IOProc must not commit a lock on a stale confirm")
        XCTAssertEqual(off.mayPlay, 0, "mayPlay follows the IOProc in hand")
        XCTAssertEqual(quantap_grid_hunt_state(hunt), Int32(quantapGridHuntStateHunting))
        XCTAssertEqual(quantap_audio_locked_hz(), 0, accuracy: 0.1, "no lock published")

        sensors.ioprocBudget = 0
        sensors.ioprocBadCount = 0
        sensors.ioprocFrames = 0
        sensors.ioprocFirstOff = -1
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + 60_000_000
        let offOnly = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertNotEqual(offOnly.action, Int32(quantapGridHuntActionPlay), "slidingOff alone never Plays")
        XCTAssertEqual(offOnly.apply, 0)

        sensors.slidingOff = 0
        sensors.slidingOn = 1
        quantapFillCleanLock(&sensors, hz: StreamFormat.cdRate)
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + 80_000_000
        let play = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(play.action, Int32(quantapGridHuntActionPlay), "clean IOProc Plays")
        XCTAssertEqual(play.apply, 1)
        XCTAssertEqual(play.mayPlay, 1)
        XCTAssertEqual(play.bits, 16)
    }

    func testStaleOpenOffGraceEndsOnSameCadenceSeqIOProcFrames() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 192_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs, candidateBits: 24)
        var seq: UInt64 = 0
        let settleNeed = Int(quantap_grid_hunt_cadence_tight_windows())
        for i in 0..<settleNeed {
            var settle = QuantapGridHuntSensors.fixture(measuredHz: 192_000, packHz: 192_000, tapHz: 192_000, lost: 0, silent: 0, musicIO: 0, absorb: 1, slidingOn: 0, slidingOff: 0, confirm16: 0, confirm24: 0, packBits: 24, candidateBits: 24, nowNs: startNs, ioprocBudget: 32, ioprocBadCount: 0, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: -1)
            seq += 1
            settle.cadenceSeq = seq
            let d = quantap_grid_hunt_on_window(hunt, settle)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "settle \(i + 1)")
        }
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        let depthFrames = Int(quantap_grid_depth_window_frames(192_000))
        let ioproc = Int(quantapTapIOProcFrames)
        XCTAssertGreaterThan(depthFrames, 0)
        XCTAssertGreaterThan(ioproc, 0)
        let bad = measuredIOProc([Float](repeating: 0.001, count: ioproc))
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_000, packHz: 192_000, tapHz: 192_000, musicIO: 1, absorb: 1, slidingOff: 1, packBits: 24, candidateBits: 24, cadenceSeq: seq, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(ioproc), ioprocFirstOff: bad.first)
        let graceIOProcs = Int(quantap_grid_ioproc_count(192_000, Int32(quantapIOProcDialHuntWait)))
        _ = depthFrames
        for n in 1..<graceIOProcs {
            sensors.nowNs = startNs + UInt64(n) * 10_000_000
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "same-seq Off grace Wait \(n)/\(graceIOProcs)")
            XCTAssertEqual(d.apply, 0)
        }
        sensors.nowNs = startNs + UInt64(graceIOProcs) * 10_000_000
        let step = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(
            step.action, Int32(quantapGridHuntActionStep),
            "Off after the opening pre-Play window ends → Step (not Cadence forever)"
        )
        XCTAssertEqual(step.apply, 1)
        XCTAssertEqual(step.shouldReject, 1)
    }

    func testTrue44100DyadicConfirmPlaysWithinCheck() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 181_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs, candidateBits: 16)
        var seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        let gridNeed = Int(quantap_grid_thresholds().confirmWindows)
        let depthFrames = Int(quantap_grid_depth_window_frames(StreamFormat.cdRate))
        let huntWaitDial = Int(quantap_grid_ioproc_count(StreamFormat.cdRate, Int32(quantapIOProcDialHuntWait)))
        XCTAssertEqual(depthFrames, 8 * Int(quantap_tap_read_quantum(StreamFormat.cdRate)))
        XCTAssertEqual(depthFrames, Int(quantap_grid_depth_window_frames(StreamFormat.dvdRate)))
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, tapHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOn: 1, packBits: 16, candidateBits: 16, depthFoldedBits: 16, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: -1)
        seq += 1
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs + 50_000_000
        var d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "check open, not yet 16|24")
        XCTAssertEqual(d.mayPlay, 0)
        XCTAssertEqual(d.apply, 0)
        seq += 1
        sensors.cadenceSeq = seq
        sensors.confirm16 = Int32(gridNeed)
        sensors.nowNs = startNs + 100_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay), "dyadic 16 → Play")
        XCTAssertEqual(d.apply, 1)
        XCTAssertEqual(d.mayPlay, 1)
        XCTAssertEqual(d.bits, 16)
        XCTAssertGreaterThanOrEqual(huntWaitDial, gridNeed, "hunt-wait never shorter than the grid confirm")
    }

    func testNoStepWhileCadenceTightClosed() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 182_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs, candidateBits: 16)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 0)
        let sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate * 1.03, packHz: StreamFormat.cdRate, tapHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, packBits: 16, candidateBits: 16, nowNs: startNs + 10_000_000, cadenceSeq: 1, ioprocBudget: 32, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: -1)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 0)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "cadReady=0 → Wait")
        XCTAssertEqual(d.apply, 0)
        XCTAssertEqual(d.mayPlay, 0)
    }

    func testCadenceEarlyBitPerfectPlaysOnTightWindow() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 183_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs, candidateBits: 16)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 0)
        let gridNeed = Int(quantap_grid_thresholds().confirmWindows)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, tapHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOn: 1, confirm16: Int32(gridNeed), packBits: 16, candidateBits: 16, depthFoldedBits: 16, ioprocBudget: 32, ioprocFrames: Int32(quantapTapIOProcFrames), ioprocFirstOff: -1)
        quantapFillCleanLock(&sensors, hz: StreamFormat.cdRate)
        sensors.ioprocFrames = quantapCleanLockFrames(StreamFormat.cdRate) + Int32(quantapTapIOProcFrames)
        sensors.cadenceSeq = 1
        sensors.nowNs = startNs + 20_000_000
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1, "first in-band window tightens")
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay), "BP already ready → Play on tight")
        XCTAssertEqual(d.apply, 1)
        XCTAssertEqual(d.mayPlay, 1)
        XCTAssertEqual(d.bits, 16)
    }
}
