@testable import Quantap
import XCTest

final class GridHuntHandoffTests: XCTestCase {
    private let rates: [Double] = [
        StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000, 705_600, 768_000,
    ]
    private let pin = Int(quantapTapIOProcFrames)
    private let window = Int(quantapGridHuntCadenceWindowSamples)

    private func lockedHunt(_ hz: Double, startNs: UInt64) -> (OpaquePointer, UInt64)? {
        guard let hunt = quantap_grid_hunt_create() else { return nil }
        quantap_grid_hunt_disarm(hunt)
        quantap_grid_hunt_set_proven_rate(hunt, hz)
        quantap_grid_hunt_open_egress(hunt)
        return (hunt, quantapArmHuntSettled(hunt, candidateHz: hz, startNs: startNs))
    }

    private func live(_ hz: Double) -> QuantapGridHuntSensors {
        var s = QuantapGridHuntSensors()
        s.measuredHz = hz
        s.musicIO = 1
        s.absorb = 1
        s.packHz = hz
        s.tapHz = hz
        s.ioprocFirstOff = -1
        return s
    }

    /// Isolated Off bursts followed by clean IOProcs must not accumulate into a leave-lock Step.
    func testDSPHandoffBurstsNeverStepALockAtAnyRate() {
        let lead = 654
        let burst = [Float](repeating: 0, count: lead)
            + [Float](repeating: 0.001, count: 600)
            + [Float](repeating: 0, count: pin - lead - 600)
        let bad = measuredIOProc(burst)
        XCTAssertGreaterThan(bad.count, 0)
        let handoffs = 3 * window / pin
        for hz in rates {
            guard let (hunt, startSeq) = lockedHunt(hz, startNs: 40_000_000_000) else {
                return XCTFail("hunt create")
            }
            defer { quantap_grid_hunt_destroy(hunt) }
            var seq = startSeq
            var io: UInt64 = 0
            var now: UInt64 = 41_000_000_000
            for h in 0..<handoffs {
                var s = live(hz)
                io += 1
                seq += 1
                now += 30_000_000
                s.cadenceSeq = seq
                s.nowNs = now
                s.ioprocSeq = io
                s.slidingOff = 1
                s.ioprocBudget = 64
                s.ioprocBadCount = bad.count
                s.ioprocFrames = Int32(pin)
                s.ioprocFirstOff = bad.first
                var d = quantap_grid_hunt_on_window(hunt, s)
                XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionStep), "\(hz) handoff \(h) burst")
                // Next IOProc is clean; the grid window still holds the burst.
                io += 1
                now += 30_000_000
                s.nowNs = now
                s.ioprocSeq = io
                s.ioprocBadCount = 0
                s.ioprocFirstOff = -1
                d = quantap_grid_hunt_on_window(hunt, s)
                XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionStep), "\(hz) handoff \(h) clean tail")
                io += 6 // clean IOProcs with no listen
            }
            XCTAssertEqual(quantap_grid_hunt_candidate_hz(hunt), hz, accuracy: 0.5, "\(hz) lock kept")
            XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "\(hz) egress stays open")
        }
    }

    /// Same-rate soft Off leaves after the scrub allowance (one TAP
    /// callback is one unit, including a fat splice). A clean IOProc
    /// between Off IOProcs restarts the run. Pack/tap mismatch and dense
    /// hard still use the Source-depth leave. Sustained Off still leaves
    /// with a real reason (never why=none).
    func testSustainedSourceOffStepsWithGridOffAtAnyRate() {
        let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
        for hz in rates {
            let need = Int(quantap_grid_hunt_allowance_scrub_units(hz))
            XCTAssertGreaterThanOrEqual(need, 2)
            guard let (hunt, startSeq) = lockedHunt(hz, startNs: 50_000_000_000) else {
                return XCTFail("hunt create")
            }
            defer { quantap_grid_hunt_destroy(hunt) }
            var seq = startSeq
            var io: UInt64 = 0
            var now: UInt64 = 51_000_000_000
            var d = QuantapGridHuntDecision()
            func off() {
                var s = live(hz)
                s.tapPeak = 1
                io += 1
                seq += 1
                now += 30_000_000
                s.cadenceSeq = seq
                s.nowNs = now
                s.ioprocSeq = io
                s.slidingOff = 1
                s.ioprocBudget = 64
                s.ioprocBadCount = bad.count
                s.ioprocFrames = Int32(pin)
                s.ioprocFirstOff = bad.first
                d = quantap_grid_hunt_on_window(hunt, s)
            }
            for n in 1..<need {
                off()
                XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionStep), "\(hz) off \(n)")
            }
            io += 1 // one clean IOProc, no listen
            for n in 1...need {
                off()
                if n < need {
                    XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionStep), "\(hz) restarted run \(n)")
                }
            }
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "\(hz) one full Off window leaves")
            XCTAssertEqual(d.why, Int32(quantapGridHuntWhyGridOff), "\(hz) reject names its reason")
        }
    }

    func testIdleSilentWindowsOnAWrongRungNeverPlayAtAnyRate() {
        let zeros = [Float](repeating: 0, count: pin)
        for hz in rates {
            guard let hunt = quantap_grid_hunt_create(),
                  let grid = quantap_sliding_grid_create() else {
                return XCTFail("create")
            }
            defer {
                quantap_grid_hunt_destroy(hunt)
                quantap_sliding_grid_destroy(grid)
            }
            let startNs: UInt64 = 60_000_000_000
            quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), hz, hz, 0, startNs, 0, 0)
            var seq = quantapArmHuntSettled(hunt, candidateHz: hz, startNs: startNs)
            for w in 0..<8 {
                for _ in 0..<(window / pin) {
                    zeros.withUnsafeBufferPointer { p in
                        quantap_sliding_grid_feed_float(grid, p.baseAddress, 1, nil, 1, Int32(pin), 1)
                    }
                }
                quantap_sliding_grid_commit_depth_window(grid)
                var snap = QuantapSlidingGridHuntSnapshot()
                quantap_sliding_grid_snapshot_hunt(grid, &snap)
                XCTAssertEqual(snap.confirmWindows, 0, "\(hz) silent window \(w) is no vote")
                var s = live(hz)
                s.musicIO = w < 6 ? 0 : 1
                s.confirm16 = snap.confirmBits == 16 ? snap.confirmWindows : 0
                s.confirm24 = snap.confirmBits == 24 ? snap.confirmWindows : 0
                s.windowSparse = snap.lastWindowInformative == 0 ? 1 : 0
                s.slidingOn = snap.slidingOn
                s.depthFoldedBits = snap.depthFoldedBits
                seq += 1
                s.cadenceSeq = seq
                s.nowNs = startNs + UInt64(w + 1) * 400_000_000
                let d = quantap_grid_hunt_on_window(hunt, s)
                XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionPlay), "\(hz) silent window \(w)")
            }
        }
    }
}
