@testable import Quantap
import XCTest

extension DSPTruePeakLimiterTests {
    func testQuietTailReleasesWithoutAGainStep() {
        let rate = StreamFormat.dvdRate
        let s = make(rate: rate, block: 256, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var out: [Double] = []
        var t = 0
        let omega = 2 * Double.pi * 1_000 / rate
        for b in 0..<200 {
            var left = [Double](repeating: 0, count: 256)
            var right = left
            for i in 0..<256 {
                let x = 0.03 * sin(omega * Double(t))
                left[i] = x
                right[i] = x
                t += 1
            }
            if b == 2 {
                left[0] = 2.5
                right[0] = 2.5
            }
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 256)
                }
            }
            out.append(contentsOf: left)
        }
        // 1 ms envelope windows after the pulse: the −30 dBFS tone must come
        // back on a smooth tail, never a step.
        let window = 48
        var previous = -1.0
        var worstStepDb = 0.0
        var i = 3_000
        while i + window <= out.count {
            var peak = 0.0
            for k in 0..<window {
                peak = max(peak, abs(out[i + k]))
            }
            if previous > 0 {
                worstStepDb = max(worstStepDb, 20 * log10(peak / previous))
            }
            previous = peak
            i += window
        }
        XCTAssertLessThan(worstStepDb, 1.0, "quiet-tail envelope step \(worstStepDb) dB per ms")
        XCTAssertGreaterThan(worstStepDb, 0.05, "the gain did come back")
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_last_gain(s), 1, accuracy: 1e-6)
    }

    func testHotNoiseWithRandomChunksHoldsCeilingAndLongRunDoesNotDrift() {
        let s = make(rate: 96_000, block: 4_096, L: 2)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var lcg: UInt32 = 12_345
        func next() -> Double {
            lcg = lcg &* 1_664_525 &+ 1_013_904_223
            return Double(lcg >> 8) / 8_388_608.0 - 1.0
        }
        var peak = 0.0
        var finite = true
        var left = [Double](repeating: 0, count: 4_096)
        var right = left
        for _ in 0..<40 {
            for i in 0..<4_096 {
                left[i] = 3.0 * next()
                right[i] = 3.0 * next()
            }
            var offset = 0
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    while offset < 4_096 {
                        lcg = lcg &* 1_664_525 &+ 1_013_904_223
                        let chunk = min(1 + Int((lcg >> 8) % 1_500), 4_096 - offset)
                        quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress! + offset, r.baseAddress! + offset, Int32(chunk))
                        offset += chunk
                    }
                }
            }
            for i in 0..<4_096 {
                finite = finite && left[i].isFinite && right[i].isFinite
                peak = max(peak, abs(left[i]), abs(right[i]))
            }
        }
        XCTAssertTrue(finite)
        XCTAssertLessThanOrEqual(peak, ceiling + 2e-4, "noise peak \(peak)")
        XCTAssertLessThan(quantap_dsp_true_peak_limiter_state_last_gain(s), 0.6)

        quantap_dsp_true_peak_limiter_state_reset(s)
        let omega = 2 * Double.pi * 997 / 96_000
        var t = 0
        for _ in 0..<(96_000 * 30 / 4_096) {
            for i in 0..<4_096 {
                let x = 0.5 * sin(omega * Double(t))
                left[i] = x
                right[i] = x
                t += 1
            }
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 4_096)
                }
            }
        }
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_last_gain(s), 1, "box re-summation keeps the envelope at exactly 1 after 30 s")
        XCTAssertEqual(left.map { abs($0) }.max() ?? 0, 0.5, accuracy: 1e-5, "long-run amplitude")
    }

    func testRisingRequirementLongerThanTheWindowSettlesOnTheBrick() {
        // A 40 ms decaying ramp above the ceiling keeps the requirement rising
        // for ten look-ahead windows (the sliding-minimum deque fills with
        // n + 1 increasing entries); a 2 s hold then lets the slow release
        // land the output on the brick to 1e-6.
        let rate = 88_200.0
        let s = make(rate: rate, block: 1_024, L: 2)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        let brick = ceiling / Double(quantap_dsp_true_peak_limiter_state_overshoot(s))
        let rampN = Int(rate * 0.040)
        let holdN = Int(rate * 2.0)
        var left = [Double](repeating: 0, count: 1_024)
        var right = left
        var tail: [Double] = []
        var t = 0
        while t < rampN + holdN {
            for i in 0..<1_024 {
                let a = t < rampN ? 2.0 - 0.8 * Double(t) / Double(rampN) : 1.2
                left[i] = a
                right[i] = a
                t += 1
            }
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 1_024)
                }
            }
            if t > rampN + holdN - Int(rate * 0.020) {
                tail.append(contentsOf: left)
            }
        }
        XCTAssertFalse(tail.isEmpty)
        XCTAssertLessThanOrEqual(tail.max() ?? 1, ceiling + 1e-9)
        XCTAssertGreaterThanOrEqual(tail.min() ?? 0, brick - 1e-6, "steady 1.2 input must sit on the brick, not under it")
    }

    func testSmoothSurvivesRateHopAndDisableEnableWhileHot() {
        let s = make(rate: 192_000, block: 2_048, L: 4)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 1.4, count: 2_048)
        var right = left
        let rates: [(Double, Int32)] = [
            (192_000, 4), (96_000, 4), (StreamFormat.dvdRate, 2), (StreamFormat.cdRate, 1),
            (176_400, 8), (88_200, 2), (192_000, 4),
        ]
        for (rate, L) in rates {
            quantap_dsp_true_peak_limiter_state_set_rate(s, rate, L)
            for _ in 0..<4 {
                left.withUnsafeMutableBufferPointer { l in
                    right.withUnsafeMutableBufferPointer { r in
                        quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 2_048)
                    }
                }
                XCTAssertTrue(left.allSatisfy(\.isFinite))
                XCTAssertTrue(right.allSatisfy(\.isFinite))
            }
            quantap_dsp_true_peak_limiter_state_set_enabled(s, 0)
            quantap_dsp_true_peak_limiter_state_set_rate(s, rate * 0.5, max(L / 2, 1))
            quantap_dsp_true_peak_limiter_state_set_enabled(s, 1)
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 2_048)
                }
            }
            XCTAssertTrue(left.allSatisfy(\.isFinite))
        }
        XCTAssertLessThanOrEqual(left.map { abs($0) }.max() ?? 0, ceiling + 1e-3)
    }

    /// Neighbour of the Off teardown race: many small blocks across a box-size
    /// change must never trip libc++ vector[] hardening in `smooth`.
    func testSmoothAcrossManySmallBlocksAfterBoxShrink() {
        let s = make(rate: 96_000, block: 512, L: 4)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 1.2, count: 512)
        var right = left
        for _ in 0..<32 {
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 512)
                }
            }
        }
        quantap_dsp_true_peak_limiter_state_set_rate(s, StreamFormat.cdRate, 1)
        for _ in 0..<64 {
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 512)
                }
            }
            XCTAssertTrue(left.allSatisfy(\.isFinite))
        }
    }

    func testDisabledStateZeroesTruePeakAndSetRateOnUnpreparedIsIgnored() {
        let s = make(rate: StreamFormat.dvdRate, block: 1_024, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 1.5, count: 1_024)
        var right = left
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 1_024)
            }
        }
        XCTAssertGreaterThan(quantap_dsp_true_peak_limiter_state_true_peak_in(s), 1)
        quantap_dsp_true_peak_limiter_state_set_enabled(s, 0)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_true_peak_in(s), 0)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_last_gain(s), 1)
        quantap_dsp_true_peak_limiter_state_set_rate(s, .nan, 2)
        quantap_dsp_true_peak_limiter_state_set_rate(s, 0, 2)
        quantap_dsp_true_peak_limiter_state_set_enabled(s, 1)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_detection_rate(s), StreamFormat.dvdRate * 16, accuracy: 1e-6, "bad rates are ignored")
        let u = quantap_dsp_true_peak_limiter_create()
        defer { quantap_dsp_true_peak_limiter_state_destroy(u) }
        quantap_dsp_true_peak_limiter_state_prepare(u, .infinity, 256, 2)
        quantap_dsp_true_peak_limiter_state_prepare(u, StreamFormat.cdRate, 0, 2)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_delay_capacity(u), 0, "bad prepare allocates nothing")
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_look_ahead_samples(u), 0)
    }

    func testShiftDelaySurvivesWriteCursorPastShrunkWindow() {
        let s = make(rate: 192_000, block: 2_048, L: 4)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 1.35, count: 2_048)
        var right = left
        // Fill the look-ahead ring so mWrite sits well into the old window.
        for _ in 0..<64 {
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 2_048)
                }
            }
        }
        let shrinks: [(Double, Int32)] = [
            (96_000, 2), (StreamFormat.dvdRate, 1), (StreamFormat.cdRate, 1), (88_200, 2),
        ]
        for (rate, L) in shrinks {
            quantap_dsp_true_peak_limiter_state_set_rate(s, rate, L)
            for _ in 0..<8 {
                left.withUnsafeMutableBufferPointer { l in
                    right.withUnsafeMutableBufferPointer { r in
                        quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 2_048)
                    }
                }
                XCTAssertTrue(left.allSatisfy(\.isFinite))
                XCTAssertTrue(right.allSatisfy(\.isFinite))
            }
            quantap_dsp_true_peak_limiter_state_set_enabled(s, 0)
            quantap_dsp_true_peak_limiter_state_set_enabled(s, 1)
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 2_048)
                }
            }
            XCTAssertTrue(left.allSatisfy(\.isFinite))
        }
    }

    func packedPeak(_ packed: [UInt8], frames: Int, bits: Int) -> Double {
        var peak = 0.0
        if bits >= 32 {
            let scale = 2_147_483_648.0
            for i in 0..<frames {
                for ch in 0..<2 {
                    let o = i * 8 + ch * 4
                    let u = UInt32(packed[o])
                        | UInt32(packed[o + 1]) << 8
                        | UInt32(packed[o + 2]) << 16
                        | UInt32(packed[o + 3]) << 24
                    peak = max(peak, abs(Double(Int32(bitPattern: u)) / scale))
                }
            }
        } else {
            let scale = 8_388_608.0
            for i in 0..<frames {
                for ch in 0..<2 {
                    let o = i * 6 + ch * 3
                    var v = Int32(packed[o]) | Int32(packed[o + 1]) << 8 | Int32(packed[o + 2]) << 16
                    if v & 0x80_0000 != 0 { v |= ~0xFF_FFFF }
                    peak = max(peak, abs(Double(v) / scale))
                }
            }
        }
        return peak
    }
}

extension DSPTruePeakLimiterTests {
    func testStereoRightHotPullsLeft() {
        let s = make(rate: StreamFormat.cdRate, block: 4_096, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 0.2, count: 4_096)
        var right = [Double](repeating: 2.0, count: 4_096)
        for _ in 0..<6 {
            left = [Double](repeating: 0.2, count: 4_096)
            right = [Double](repeating: 2.0, count: 4_096)
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 4_096)
                }
            }
        }
        XCTAssertLessThan(quantap_dsp_true_peak_limiter_state_last_gain(s), 0.6)
        let quietPeak = left.dropFirst(4_096 / 2).map { abs($0) }.max() ?? 0
        XCTAssertLessThan(quietPeak, 0.2 * 0.7)
        XCTAssertGreaterThan(quietPeak, 0.02)
    }

    func testPrepareGrowsThenShrinkDoesNotReallocDown() {
        let s = quantap_dsp_true_peak_limiter_create()
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        quantap_dsp_true_peak_limiter_state_prepare(s, StreamFormat.cdRate, 256, 2)
        let dSmall = quantap_dsp_true_peak_limiter_state_delay_capacity(s)
        quantap_dsp_true_peak_limiter_state_prepare(s, StreamFormat.cdRate, 4_096, 2)
        let dBig = quantap_dsp_true_peak_limiter_state_delay_capacity(s)
        XCTAssertGreaterThanOrEqual(dBig, dSmall)
        quantap_dsp_true_peak_limiter_state_prepare(s, StreamFormat.cdRate, 512, 2)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_delay_capacity(s), dBig)
        var left = [Double](repeating: 0.2, count: 512)
        var right = left
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 512)
            }
        }
        XCTAssertTrue(left.allSatisfy(\.isFinite))
    }

    func testInterSamplePeakAtNinetySixK() {
        let rate = 96_000.0
        let s = make(rate: rate, block: 4_096, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 0, count: 4_096)
        var right = left
        let amp = 0.97
        func fill() {
            for i in 0..<4_096 {
                let x = amp * cos(Double.pi * 0.91 * Double(i))
                left[i] = x
                right[i] = x
            }
        }
        for _ in 0..<8 {
            fill()
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 4_096)
                }
            }
        }
        XCTAssertGreaterThan(quantap_dsp_true_peak_limiter_state_true_peak_in(s), Float(amp * 0.99))
        XCTAssertLessThanOrEqual(left.map { abs($0) }.max() ?? 0, ceiling + 2e-4)
    }

    func testPipelineNanosLimitWhenEnabledAndOffIsZeroDelay() {
        guard let on = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 2,
            sampleRate: StreamFormat.cdRate,
            blockFrames: 256,
            truePeakLimit: true
        ), let off = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 2,
            sampleRate: StreamFormat.cdRate,
            blockFrames: 256,
            truePeakLimit: false
        ) else {
            return XCTFail("pipeline")
        }
        let src = [Float](repeating: 0.2, count: 512)
        let words = DSPLiveWordFixtures.words(fromFloat: src, frames: 256)
        var packed = [UInt8](repeating: 0, count: on.packedBytes)
        var nanos = DSPBlockNanos()
        words.withUnsafeBufferPointer { s in
            packed.withUnsafeMutableBufferPointer { d in
                _ = on.processWords(s.baseAddress!, packed24: d.baseAddress!, nanos: &nanos)
            }
        }
        XCTAssertGreaterThan(nanos.limit, 0)
        XCTAssertGreaterThan(nanos.render, 0)
        off.adoptCeilingDb(-0.3)
        let hot = [Float](repeating: 1.5, count: 512)
        let hotWords = DSPLiveWordFixtures.words(fromFloat: hot, frames: 256)
        var packedOff = [UInt8](repeating: 0, count: off.packedBytes)
        for _ in 0..<4 {
            hotWords.withUnsafeBufferPointer { s in
                packedOff.withUnsafeMutableBufferPointer { d in
                    _ = off.processWords(s.baseAddress!, packed24: d.baseAddress!)
                }
            }
        }
        XCTAssertEqual(off.limiterTapDelayFrames, 0)
        XCTAssertEqual(off.limiterLastGain, 1)
    }

    func testComboCopyAndStoryUseSelectedCeiling() {
        func snap(L: Int, db: Double) -> DSPComboSnapshot {
            DSPComboSnapshot(
                enabled: true,
                multiplierMode: DSPMultiplierMode.clamped(L),
                multiplier: L,
                taps: 1_048_576,
                phase: .minimum,
                passband: .brickWall,
                allowImaging: false,
                prototype: .hann,
                phaseMath: .soxLerp,
                hybridSplit: .complementary,
                convolve: .polyphase,
                soloDelta: false,
                outputRateLabel: "44.1 kHz",
                limitCeilingDb: db,
                delaySeconds: 0.002,
                delayRemainingSeconds: 0
            )
        }
        let copy = DSPComboCopy.make(snap(L: 2, db: -0.3))
        XCTAssertTrue(copy.joined.contains("−0.3 dBFS"), copy.joined)
        let story = dspPaintStory(snap(L: 4, db: -0.05))
        XCTAssertTrue(story.chips.contains("Limit −0.05 dBFS"))
        XCTAssertTrue(story.extra.contains("−0.05 dBFS"), story.extra)
    }

    func testLimitCeilingClampsNonFiniteAndCodable() throws {
        XCTAssertEqual(DSPLimitCeiling.clamped(.nan), .standard, "nan")
        XCTAssertEqual(DSPLimitCeiling.clamped(.infinity), .standard, "inf")
        XCTAssertEqual(DSPLimitCeiling.clamped(-.infinity), .standard, "-inf")
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.15), .standard, "-0.15")
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.25), .dacMargin, "-0.25")
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.08), .standard, "-0.08")
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.04), .tight, "-0.04")
        let data = try JSONEncoder().encode(DSPLimitCeiling.dacMargin)
        let round = try JSONDecoder().decode(DSPLimitCeiling.self, from: data)
        XCTAssertEqual(round, .dacMargin, String(data: data, encoding: .utf8) ?? "json")
        XCTAssertEqual(round.db, -0.3, accuracy: 1e-15)
    }

    func testOversamplingFollowsTheDetectionGridTarget() {
        let table: [(Double, Int32)] = [
            (StreamFormat.cdRate, 16), (StreamFormat.dvdRate, 16), (88_200, 16), (96_000, 16),
            (176_400, 8), (192_000, 8),
            (352_800, 4), (384_000, 4), (705_600, 2), (768_000, 2),
        ]
        for (rate, os) in table {
            XCTAssertEqual(quantap_dsp_true_peak_limiter_oversampling_for_rate(rate), os, "\(rate)")
            let grid = rate * Double(os)
            XCTAssertTrue(grid >= 1.4e6 || os == 16, "\(rate) grid must reach 1.4 MHz or the 16× cap (got \(grid))")
            let s = make(rate: rate, block: 512, L: 2)
            defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
            XCTAssertEqual(quantap_dsp_true_peak_limiter_state_oversampling(s), os, "\(rate)")
            XCTAssertEqual(quantap_dsp_true_peak_limiter_state_detection_rate(s), rate * Double(os), accuracy: 1e-6)
            XCTAssertEqual(quantap_dsp_true_peak_limiter_state_stage_count(s), Int32(os.trailingZeroBitCount), "\(rate) stages")
        }
        XCTAssertEqual(quantap_dsp_true_peak_limiter_oversampling_for_rate(.nan), 16, "non-finite rate falls to the finest grid")
        XCTAssertEqual(quantap_dsp_true_peak_limiter_oversampling_for_rate(0), 16)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_oversampling_for_rate(-StreamFormat.cdRate), 16)
        let unprepared = quantap_dsp_true_peak_limiter_create()
        defer { quantap_dsp_true_peak_limiter_state_destroy(unprepared) }
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_oversampling(unprepared), 4, "unprepared state reports the ITU floor")
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_stage_count(unprepared), 2)
    }

    func testCascadeTablesAreIntegerAndGuarded() {
        XCTAssertEqual(quantap_dsp_true_peak_limiter_cascade_delay_for_oversampling(2), 127)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_cascade_delay_for_oversampling(4), 190)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_cascade_delay_for_oversampling(8), 222)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_cascade_delay_for_oversampling(16), 238)
        for bad: Int32 in [0, 1, 3, 5, 6, 12, 32, -4] {
            XCTAssertEqual(quantap_dsp_true_peak_limiter_cascade_delay_for_oversampling(bad), 0, "\(bad)")
        }
        XCTAssertEqual(quantap_dsp_true_peak_limiter_stage_taps(0), 255, "every stage is the sharp half-band")
        XCTAssertEqual(quantap_dsp_true_peak_limiter_stage_taps(1), 255)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_stage_taps(2), 255)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_stage_taps(3), 255)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_stage_taps(4), 0)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_stage_taps(-1), 0)
        for stage: Int32 in 0..<4 {
            XCTAssertEqual(quantap_dsp_true_peak_limiter_stage_taps(stage) % 2, 1, "half-bands are odd length")
        }
        for (rate, os) in [(88_200.0, Int32(16)), (176_400.0, 8), (352_800.0, 4)] {
            let s = make(rate: rate, block: 512, L: 4)
            defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
            XCTAssertEqual(quantap_dsp_true_peak_limiter_state_cascade_delay_samples(s), quantap_dsp_true_peak_limiter_cascade_delay_for_oversampling(os))
            let la = quantap_dsp_true_peak_limiter_state_look_ahead_samples(s)
            let cascade = quantap_dsp_true_peak_limiter_state_cascade_delay_samples(s)
            XCTAssertGreaterThanOrEqual(Double(la - cascade), 0.004 * rate - 1, "\(rate) look-ahead ≥ 4 ms")
            XCTAssertLessThan(Double(la - cascade), 0.004 * rate + 4, "\(rate) look-ahead walked up by less than L")
            XCTAssertEqual(la % 4, 0)
        }
    }

    func testTwentyKilohertzReadsTheAnalogPeakOnEveryGrid() {
        for rate in [88_200.0, 176_400.0, 352_800.0] {
            let s = make(rate: rate, block: 4_096, L: 2)
            defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
            var worst = 1.0
            let omega = 2 * Double.pi * 20_000 / rate
            var left = [Double](repeating: 0, count: 4_096)
            var right = left
            for phaseStep in 0..<16 {
                quantap_dsp_true_peak_limiter_state_reset(s)
                let phase = Double(phaseStep) * Double.pi / 16
                var tp: Float = 0
                for b in 0..<4 {
                    for i in 0..<4_096 {
                        let x = 0.5 * cos(omega * Double(b * 4_096 + i) + phase)
                        left[i] = x
                        right[i] = x
                    }
                    left.withUnsafeMutableBufferPointer { l in
                        right.withUnsafeMutableBufferPointer { r in
                            quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 4_096)
                        }
                    }
                    tp = max(tp, quantap_dsp_true_peak_limiter_state_true_peak_in(s))
                }
                worst = min(worst, Double(tp) / 0.5)
            }
            let underReadDb = 20 * log10(worst)
            XCTAssertGreaterThan(underReadDb, -0.012, "\(rate) OS \(quantap_dsp_true_peak_limiter_state_oversampling(s)) under-read \(underReadDb) dB")
            XCTAssertLessThanOrEqual(worst, 1.0 + 2e-4, "\(rate) never over-reads past the cascade ripple")
        }
    }
}
