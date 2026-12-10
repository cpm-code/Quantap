@testable import Quantap
import XCTest

final class GridHuntOrderTests: XCTestCase {
    override func setUp() {
        super.setUp()
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
    }

    override func tearDown() {
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        super.tearDown()
    }

    func testPresetCasesAreExhaustive() {
        XCTAssertEqual(GridHuntOrderPreset.allCases.count, 5)
        for preset in GridHuntOrderPreset.allCases {
            XCTAssertFalse(preset.title.isEmpty, "\(preset)")
            XCTAssertFalse(preset.help.isEmpty, "\(preset)")
            if preset != .custom {
                XCTAssertEqual(preset.fixedRates?.count, 6, "\(preset)")
            } else {
                XCTAssertNil(preset.fixedRates)
            }
        }
    }

    func testProductionDefaultOrderPreserved() {
        quantap_grid_hunt_reset_order()
        XCTAssertEqual(GridSession.huntRates, [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        XCTAssertEqual(GridSession.huntRates, GridHuntOrderPreset.production.fixedRates)
        XCTAssertEqual(GridMixHunt.nextCandidate(after: StreamFormat.cdRate, tried: []), StreamFormat.dvdRate)
        XCTAssertEqual(GridMixHunt.nextCandidate(after: 176_400, tried: []), 192_000)
        XCTAssertEqual(GridMixHunt.nextCandidate(after: 192_000, tried: []), 176_400)
    }

    func testHiResFirstPresetParksInConfiguredOrder() {
        XCTAssertTrue(GridHuntOrder.apply(preset: .hiResFirst, custom: GridHuntOrder.productionRates))
        XCTAssertEqual(GridSession.huntRates, [StreamFormat.cdRate, 88_200, 176_400, StreamFormat.dvdRate, 96_000, 192_000])
        // Park/start follows preset; Step queue is canonical Hz (up / wrap / from-top down).
        XCTAssertEqual(GridSession.huntOrderFirstHz, StreamFormat.cdRate)
        XCTAssertEqual(GridMixHunt.nextCandidate(after: StreamFormat.cdRate, tried: []), StreamFormat.dvdRate)
        XCTAssertEqual(GridMixHunt.nextCandidate(after: 96_000, tried: [StreamFormat.cdRate, 88_200, StreamFormat.dvdRate]), 176_400)
    }

    func testAllFixedPresetsApplyValidPermutations() {
        for preset in GridHuntOrderPreset.allCases where preset != .custom {
            XCTAssertTrue(GridHuntOrder.apply(preset: preset, custom: GridHuntOrder.productionRates), "\(preset)")
            XCTAssertEqual(GridSession.huntRates, preset.fixedRates, "\(preset)")
            XCTAssertEqual(Set(GridSession.huntRates), Set(GridHuntRate.allCases.map(\.hz)))
        }
    }

    func testStartHzWalkFirstPerFixedPreset() {
        // Single atomic read of gHuntOrder after apply — multi-call start_hz/order_first
        // pairs race other TEST_HOST walk writers on the shared process.
        for preset in GridHuntOrderPreset.allCases where preset != .custom {
            XCTAssertTrue(GridHuntOrder.apply(preset: preset, custom: GridHuntOrder.productionRates), "\(preset)")
            XCTAssertEqual(GridSession.huntRates, preset.fixedRates, "\(preset)")
            XCTAssertEqual(GridSession.huntOrderFirstHz, preset.fixedRates?.first, "\(preset)")
        }
    }

    func testDescendingInitialParkSkips44100Hop() {
        XCTAssertTrue(GridHuntOrder.apply(preset: .descending, custom: GridHuntOrder.productionRates))
        XCTAssertEqual(GridSession.startHz(dbHz: nil), 192_000)
        XCTAssertEqual(GridMixHunt.nextCandidate(after: 192_000, tried: []), 176_400)
        XCTAssertEqual(GridMixHunt.nextCandidate(after: 192_000, tried: [192_000]), 176_400)
    }

    func testLockedSlidingOffStepsAtPackMatch() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = 96_000
        sensors.slidingOff = 1
        sensors.modified24 = 1
        sensors.musicIO = 1
        sensors.packHz = 96_000
        sensors.packBits = 24
        sensors.nowNs = 1_000_000_000
        let d = feedLockedSlidingOffDwell(hunt, sensors: &sensors, lockedHz: 96_000, startSeq: 1)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(d.apply, 1, "sustained pack≈lock slidingOff must Step")
    }

    /// Rate in, whole-IOProc count out. The live window is the TAP feature test.
    func testPreRollSamplesAreFiveIOProcsAtEveryRate() {
        let pin = Int(quantapTapIOProcFrames)
        XCTAssertEqual(pin, 2_048)
        XCTAssertEqual(Int(quantapPrerollTapIOProcs), 5)
        let rates: [Double] = [0, StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000, 705_600, 768_000]
        for hz in rates {
            XCTAssertEqual(Int(quantap_preroll_samples(hz)), 5 * pin, "\(hz)")
        }
    }

    /// Hunt allowance is four IOProcs at 44.1 kHz. Other rates use that
    /// same duration, nearest whole IOProc. The five-IOProc unread lead stays
    /// on `quantap_preroll_samples`.
    func testHuntPreRollIsFourIOProcsAt44100() {
        let pin = Int(quantapTapIOProcFrames)
        XCTAssertEqual(pin, 2_048)
        let anchor = 4.0 * Double(pin) / StreamFormat.cdRate
        let rows: [(Double, Int)] = [
            (8_000, 4),
            (11_025, 4),
            (16_000, 4),
            (22_050, 4),
            (32_000, 4),
            (44_099, 4),
            (StreamFormat.cdRate, 4),
            (StreamFormat.dvdRate, 4),
            (88_200, 8),
            (96_000, 9),
            (176_400, 16),
            (192_000, 17),
        ]
        for (hz, procs) in rows {
            let n = Int(quantap_hunt_preroll_samples(hz))
            XCTAssertEqual(n, procs * pin, "\(hz)")
            guard hz >= StreamFormat.minRate else { continue }
            let dist = abs(Double(n) / hz - anchor)
            let farther = abs(Double((procs + 1) * pin) / hz - anchor)
            XCTAssertLessThanOrEqual(dist, farther, "\(hz) farther neighbor")
            if procs > 1 {
                let nearer = abs(Double((procs - 1) * pin) / hz - anchor)
                XCTAssertLessThanOrEqual(dist, nearer, "\(hz) nearer neighbor")
            }
        }
        XCTAssertEqual(Int(quantap_hunt_preroll_samples(0)), 4 * pin)
        XCTAssertEqual(Int(quantap_hunt_preroll_samples(-4)), 4 * pin)
        XCTAssertEqual(Int(quantap_hunt_preroll_samples(Double.nan)), 4 * pin)
        XCTAssertEqual(Int(quantap_hunt_preroll_samples(7_999)), 4 * pin)
        XCTAssertEqual(Int(quantap_hunt_preroll_samples(8_000)), 4 * pin)
        XCTAssertEqual(Int(quantap_preroll_samples(StreamFormat.cdRate)), 5 * pin)
        XCTAssertEqual(Int(quantap_preroll_samples(192_000)), 5 * pin)
    }
}

extension GridHuntOrderTests {
    func testNoIOProcListenDoesNotClearThePreRollOrPlay() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let rate = StreamFormat.dvdRate
        let pin = Int(quantapTapIOProcFrames)
        let procs = max(1, (Int(quantap_grid_depth_window_frames(rate)) + pin - 1) / pin)
        quantap_grid_hunt_set_proven_rate(hunt, rate)
        let startNs: UInt64 = 4_000_000_000
        func settle(at hz: Double, startNs: UInt64, startSeq: UInt64) -> UInt64 {
            var seq = startSeq
            for _ in 0..<8 {
                if quantap_grid_hunt_cadence_ready(hunt) == 1 {
                    break
                }
                var window = QuantapGridHuntSensors()
                window.measuredHz = hz
                window.musicIO = 1
                window.packHz = hz
                window.tapHz = 0
                window.nowNs = startNs
                window.cadenceSeq = seq
                _ = quantap_grid_hunt_on_window(hunt, window)
                seq += 1
            }
            XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
            return seq
        }
        let seq = settle(at: rate, startNs: startNs, startSeq: 1)
        let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
        XCTAssertGreaterThan(bad.count, 32)
        XCTAssertEqual(bad.first, 0)
        var sensors = QuantapGridHuntSensors()
        sensors.tapPeak = 1
        sensors.measuredHz = rate
        sensors.musicIO = 1
        sensors.packHz = rate
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFrames = Int32(pin)
        sensors.ioprocFirstOff = bad.first
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs
        let opened = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(opened.apply, 0, "the first bad IOProc stays inside the Source window")
        sensors.cadenceSeq += 1
        sensors.ioprocBudget = 0
        sensors.ioprocBadCount = 0
        sensors.ioprocFrames = 0
        sensors.ioprocFirstOff = -1
        let empty = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(empty.apply, 0)
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFrames = Int32(pin)
        sensors.ioprocFirstOff = 0
        var stepped = empty
        for n in 1..<procs {
            sensors.cadenceSeq += 1
            stepped = quantap_grid_hunt_on_window(hunt, sensors)
            if n < procs - 1 {
                XCTAssertEqual(stepped.apply, 0, "IOProc \(n + 1) is still inside the Source window")
            }
        }
        XCTAssertEqual(stepped.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(stepped.apply, 1, "the empty listen left the earlier IOProc counted")
        _ = quantap_grid_hunt_take_apply(hunt)
        quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), 96_000, 96_000, 0, startNs + 1_000_000_000, 0, 24)
        XCTAssertEqual(quantap_grid_hunt_pre_roll_open(hunt), 0, "leave-lock does not stick srcBlock across re-arm")
        let after = settle(at: 96_000, startNs: startNs + 2_000_000_000, startSeq: 1)
        sensors.measuredHz = 96_000
        sensors.packHz = 96_000
        sensors.tapHz = 0
        sensors.confirm24 = Int32(AudioFormatAnalyzer.confirmWindows)
        sensors.ioprocBudget = 0
        sensors.ioprocBadCount = 0
        sensors.ioprocFrames = 0
        sensors.slidingOff = 0
        sensors.cadenceSeq = after
        sensors.nowNs = startNs + 3_000_000_000
        let quiet = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quiet.action, Int32(quantapGridHuntActionWait), "no IOProc frames do not Play")
        XCTAssertEqual(quiet.apply, 0)
        XCTAssertEqual(quantap_grid_hunt_pre_roll_open(hunt), 0, "srcBlock stays clear")
        sensors.cadenceSeq = after + 1
        sensors.ioprocBudget = 32
        sensors.ioprocFrames = quantapCleanLockFrames(96_000)
        sensors.ioprocFirstOff = -1
        sensors.slidingOn = 1
        let blocked = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(
            blocked.action,
            Int32(quantapGridHuntActionPlay),
            "srcBlock is clear — a bit-perfect window is not held for an SRC pre-roll"
        )
        XCTAssertEqual(blocked.apply, 1)
    }

    func testCleanSettleIOProcsCreditGoodPreRollWithoutExtraPostSettleWall() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let locked = StreamFormat.dvdRate
        let next = 96_000.0
        let pin = Int(quantapTapIOProcFrames)
        quantap_grid_hunt_set_proven_rate(hunt, locked)
        let startNs: UInt64 = 5_000_000_000
        var seq = quantapArmHuntSettled(hunt, candidateHz: locked, startNs: startNs)
        let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
        var sensors = QuantapGridHuntSensors()
        sensors.tapPeak = 1
        sensors.measuredHz = locked
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = locked
        sensors.tapHz = locked
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFrames = Int32(pin)
        sensors.ioprocFirstOff = bad.first
        let procs = max(1, (Int(quantap_grid_depth_window_frames(locked)) + max(0, Int(bad.first)) + pin - 1) / pin)
        sensors.nowNs = startNs
        var stepped = QuantapGridHuntDecision()
        for n in 1...procs {
            seq += 1
            sensors.cadenceSeq = seq
            stepped = quantap_grid_hunt_on_window(hunt, sensors)
            if n < procs {
                XCTAssertEqual(stepped.apply, 0, "bad IOProc \(n) stays inside pre-roll")
            }
        }
        XCTAssertEqual(stepped.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(stepped.apply, 1)
        _ = quantap_grid_hunt_take_apply(hunt)
        fx.arm(candidateHz: next, startNs: startNs + 1_000_000_000, candidateBits: 24)
        XCTAssertEqual(quantap_grid_hunt_pre_roll_open(hunt), 0, "leave-lock does not leave srcBlock set")
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 0)
        let nextPreroll = Int(quantap_hunt_preroll_samples(next))
        let nextProcs = nextPreroll / pin
        XCTAssertGreaterThanOrEqual(nextProcs, 4)
        // Production settle overlap: credit_clean_ioproc while vote still closed.
        for n in 1...nextProcs {
            quantap_grid_hunt_credit_clean_ioproc(hunt, Int32(pin))
            XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 0, "credit \(n) must not open the Off vote")
        }
        sensors.measuredHz = next
        sensors.packHz = next
        sensors.tapHz = next
        sensors.ioprocBadCount = 0
        sensors.ioprocFirstOff = -1
        sensors.ioprocBudget = 32
        sensors.ioprocFrames = quantapCleanLockFrames(next) + Int32(pin)
        sensors.slidingOff = 0
        sensors.slidingOn = 0
        sensors.confirm24 = Int32(AudioFormatAnalyzer.confirmWindows)
        sensors.depthFoldedBits = 24
        sensors.nowNs = startNs + 2_000_000_000
        sensors.cadenceSeq = 1
        let play = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1)
        XCTAssertEqual(
            play.action,
            Int32(quantapGridHuntActionPlay),
            "settle-window clean credit meets the pre-roll; Play needs no extra good wall"
        )
        XCTAssertEqual(play.apply, 1)
    }
}
