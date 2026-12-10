@testable import Quantap
import XCTest

final class DSPTruePeakLimiterTests: XCTestCase {
    let ceiling = pow(10.0, -0.1 / 20.0)

    func make(
        rate: Double = StreamFormat.cdRate,
        block: Int = 2_048,
        L: Int = 1
    ) -> OpaquePointer {
        let s = quantap_dsp_true_peak_limiter_create()
        quantap_dsp_true_peak_limiter_state_prepare(s, rate, Int32(block), Int32(L))
        quantap_dsp_true_peak_limiter_state_set_ceiling_db(s, -0.1)
        quantap_dsp_true_peak_limiter_state_set_enabled(s, 1)
        quantap_dsp_true_peak_limiter_state_reset(s)
        return s
    }

    func testImpulseAboveCeilingStaysAtOrUnderCeiling() {
        let rate = StreamFormat.dvdRate
        let block = 4_096
        let s = make(rate: rate, block: block, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        let delay = Int(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s))
        XCTAssertGreaterThan(delay, 0)

        var left = [Double](repeating: 0, count: block)
        var right = [Double](repeating: 0, count: block)
        left[0] = 1.8
        right[0] = 1.8
        var peak = 0.0
        var sawGR = false
        var sawTP = false
        for n in 0..<8 {
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, Int32(block))
                }
            }
            if n == 0 {
                sawGR = quantap_dsp_true_peak_limiter_state_last_gain(s) < 0.999
                sawTP = quantap_dsp_true_peak_limiter_state_true_peak_in(s) > 1
            }
            for i in 0..<block {
                peak = max(peak, abs(left[i]), abs(right[i]))
            }
            left[0] = 0
            right[0] = 0
        }
        XCTAssertLessThanOrEqual(peak, ceiling + 1e-4, "post-decim \(peak)")
        XCTAssertTrue(sawGR, "impulse must pull GR on the first block")
        XCTAssertTrue(sawTP, "OS must see TP > 1 on the impulse block")
    }

    func testBelowCeilingToneIsDelayedCopyWithoutGR() {
        let rate = StreamFormat.cdRate
        let block = 2_048
        let s = make(rate: rate, block: block, L: 2)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        let delay = Int(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s))
        XCTAssertEqual(delay % 2, 0)

        var left = [Double](repeating: 0, count: block)
        var right = [Double](repeating: 0, count: block)
        let omega = 2 * Double.pi * 440 / rate
        func fill() {
            for i in 0..<block {
                let x = 0.25 * sin(omega * Double(i))
                left[i] = x
                right[i] = x
            }
        }
        for _ in 0..<12 {
            fill()
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, Int32(block))
                }
            }
        }
        XCTAssertGreaterThan(quantap_dsp_true_peak_limiter_state_last_gain(s), 0.999)
        let peak = left.map { abs($0) }.max() ?? 0
        XCTAssertLessThan(peak, 0.3)
        XCTAssertGreaterThan(peak, 0.1)
    }

    func testDelayIdentityPlacesImpulseExactlyAtLookAhead() {
        let rate = StreamFormat.dvdRate
        let block = 8_192
        let s = make(rate: rate, block: block, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        let delay = Int(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s))
        var left = [Double](repeating: 0, count: block)
        var right = [Double](repeating: 0, count: block)
        left[0] = 0.4
        right[0] = 0.4
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, Int32(block))
            }
        }
        var peakI = 0
        var peakA = 0.0
        for i in 0..<block {
            let a = abs(left[i])
            if a > peakA {
                peakA = a
                peakI = i
            }
        }
        // A band-limited impulse peaks just under its sample value; the cascade
        // is an integer delay so it lands exactly on the reported sample.
        XCTAssertGreaterThan(peakA, 0.39)
        XCTAssertLessThanOrEqual(peakA, 0.4 + 1e-9)
        XCTAssertEqual(peakI, delay, "impulse must land on LookAheadSamples")
        XCTAssertEqual(left.reduce(0, +), 0.4, accuracy: 1e-6, "exact half-bands keep DC")
        var asymmetry = 0.0
        for k in 1..<min(400, peakI) {
            asymmetry = max(asymmetry, abs(left[peakI + k] - left[peakI - k]))
        }
        XCTAssertLessThan(asymmetry, 1e-12, "linear-phase cascade is symmetric about the delay")
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_last_gain(s), 1)
    }

    func testStereoLinkPullsQuietChannel() {
        let rate = StreamFormat.cdRate
        let block = 4_096
        let s = make(rate: rate, block: block, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 2.0, count: block)
        var right = [Double](repeating: 0.2, count: block)
        for _ in 0..<6 {
            left = [Double](repeating: 2.0, count: block)
            right = [Double](repeating: 0.2, count: block)
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, Int32(block))
                }
            }
        }
        XCTAssertLessThan(quantap_dsp_true_peak_limiter_state_last_gain(s), 0.6)
        let quietPeak = right.dropFirst(block / 2).map { abs($0) }.max() ?? 0
        XCTAssertLessThan(quietPeak, 0.2 * 0.7)
        XCTAssertGreaterThan(quietPeak, 0.02)
    }

    func testInterSamplePeakOverCeilingGetsGR() {
        let rate = StreamFormat.cdRate
        let block = 4_096
        let s = make(rate: rate, block: block, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 0, count: block)
        var right = [Double](repeating: 0, count: block)
        let amp = 0.97
        XCTAssertLessThan(amp, ceiling)
        func fill() {
            for i in 0..<block {
                let x = amp * cos(Double.pi * 0.91 * Double(i))
                left[i] = x
                right[i] = x
            }
        }
        fill()
        var samplePeak = 0.0
        for x in left {
            samplePeak = max(samplePeak, abs(x))
        }
        XCTAssertLessThan(samplePeak, ceiling)
        for _ in 0..<8 {
            fill()
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, Int32(block))
                }
            }
        }
        XCTAssertGreaterThan(quantap_dsp_true_peak_limiter_state_true_peak_in(s), Float(amp * 0.99))
        let outPeak = left.map { abs($0) }.max() ?? 0
        XCTAssertLessThanOrEqual(outPeak, ceiling + 2e-4)
    }

    func testSixtyHertzAboveCeilingHasStableGR() {
        let rate = StreamFormat.dvdRate
        let block = 4_096
        let s = make(rate: rate, block: block, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 0, count: block)
        var right = [Double](repeating: 0, count: block)
        let omega = 2 * Double.pi * 60 / rate
        var t = 0
        var gains: [Float] = []
        for _ in 0..<24 {
            for i in 0..<block {
                let x = 1.4 * sin(omega * Double(t))
                left[i] = x
                right[i] = x
                t += 1
            }
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, Int32(block))
                }
            }
            if t > Int(rate * 0.25) {
                gains.append(quantap_dsp_true_peak_limiter_state_last_gain(s))
            }
        }
        XCTAssertFalse(gains.isEmpty)
        let mean = gains.reduce(0, +) / Float(gains.count)
        let variance = gains.reduce(0) { $0 + ($1 - mean) * ($1 - mean) } / Float(gains.count)
        XCTAssertLessThan(mean, 0.85)
        XCTAssertLessThan(sqrt(variance), 0.08, "bass AM: σ=\(sqrt(variance)) mean=\(mean)")
        let peak = left.map { abs($0) }.max() ?? 0
        XCTAssertLessThanOrEqual(peak, ceiling + 2e-4)
    }

    func testShortPulseRecoversOnFastPath() {
        let rate = StreamFormat.dvdRate
        let block = 8_192
        let s = make(rate: rate, block: block, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 0, count: block)
        var right = [Double](repeating: 0, count: block)
        left[16] = 2.5
        right[16] = 2.5
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, Int32(block))
            }
        }
        XCTAssertLessThan(quantap_dsp_true_peak_limiter_state_last_gain(s), 0.9)
        left = [Double](repeating: 0, count: block)
        right = [Double](repeating: 0, count: block)
        let need = Int(rate * 0.040)
        var processed = 0
        while processed < need {
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, Int32(block))
                }
            }
            processed += block
        }
        XCTAssertGreaterThan(quantap_dsp_true_peak_limiter_state_last_gain(s), 0.97)
    }

    func testPrepareThenProcessDoesNotGrowAndRateChangeDoesNotRealloc() {
        let s = make(rate: StreamFormat.cdRate, block: 1_024, L: 4)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        let d0 = quantap_dsp_true_peak_limiter_state_delay_capacity(s)
        let w0 = quantap_dsp_true_peak_limiter_state_work_capacity(s)
        XCTAssertGreaterThan(d0, 0)
        XCTAssertGreaterThan(w0, 0)
        var left = [Double](repeating: 0.1, count: 1_024)
        var right = [Double](repeating: 0.1, count: 1_024)
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 1_024)
            }
        }
        quantap_dsp_true_peak_limiter_state_set_rate(s, 96_000, 4)
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 1_024)
            }
        }
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_delay_capacity(s), d0)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_work_capacity(s), w0)
    }
}

extension DSPTruePeakLimiterTests {
    /// The release coefficient is memoised on the last `mix`; the memo keys on
    /// `mix` alone, so a detection-rate change must drop it. A limiter that
    /// ran hot at 44.1 × 4, then moved to 48 × 4 and reset, must produce the
    /// same bits as one prepared fresh at 48 × 4 (a stale memo drifts ~5 k
    /// samples on this programme). The control shows Reset alone restores a
    /// fresh state, so any X ≠ Y difference could only be the memo.
    func testReleaseCoefficientMemoFollowsTheDetectionRate() {
        let L = 4
        let block = 4_096 * L
        let blocks = 12
        var left = [Double](repeating: 0, count: block * blocks)
        var right = [Double](repeating: 0, count: block * blocks)
        var s: UInt64 = 7
        for i in 0..<(block * blocks) {
            s ^= s << 13
            s ^= s >> 7
            s ^= s << 17
            let u = Double(s >> 11) / 9_007_199_254_740_992.0 * 2 - 1
            let env = (i % 6_000 < 300) ? 1.8 : 0.15
            left[i] = u * env
            right[i] = -u * env * 0.9
        }
        func run(_ lim: OpaquePointer) -> [Double] {
            var l = left
            var r = right
            l.withUnsafeMutableBufferPointer { lp in
                r.withUnsafeMutableBufferPointer { rp in
                    var p = 0
                    while p + block <= lp.count {
                        quantap_dsp_true_peak_limiter_state_process_planar(lim, lp.baseAddress! + p, rp.baseAddress! + p, Int32(block))
                        p += block
                    }
                }
            }
            return l + r
        }
        let rateA = StreamFormat.cdRate * Double(L)
        let rateB = StreamFormat.dvdRate * Double(L)
        XCTAssertNotEqual(rateA, rateB)

        let x = make(rate: rateA, block: block, L: L)
        let y = make(rate: rateB, block: block, L: L)
        defer {
            quantap_dsp_true_peak_limiter_state_destroy(x)
            quantap_dsp_true_peak_limiter_state_destroy(y)
        }
        _ = run(x)
        XCTAssertLessThan(quantap_dsp_true_peak_limiter_state_last_gain(x), 1, "programme must be hot enough to release")
        quantap_dsp_true_peak_limiter_state_set_rate(x, rateB, Int32(L))
        quantap_dsp_true_peak_limiter_state_reset(x)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_detection_rate(x), quantap_dsp_true_peak_limiter_state_detection_rate(y))
        let afterChange = run(x)
        let fresh = run(y)
        XCTAssertEqual(afterChange.count, fresh.count)
        var diffs = 0
        for i in 0..<fresh.count where afterChange[i].bitPattern != fresh[i].bitPattern {
            diffs += 1
        }
        XCTAssertEqual(diffs, 0, "release memo must be rebuilt for the new detection rate")
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_last_gain(x), quantap_dsp_true_peak_limiter_state_last_gain(y))

        // Control: same rate, Reset alone ⇒ fresh bits.
        let z = make(rate: rateA, block: block, L: L)
        let w = make(rate: rateA, block: block, L: L)
        defer {
            quantap_dsp_true_peak_limiter_state_destroy(z)
            quantap_dsp_true_peak_limiter_state_destroy(w)
        }
        _ = run(z)
        quantap_dsp_true_peak_limiter_state_reset(z)
        let again = run(z)
        let control = run(w)
        var controlDiffs = 0
        for i in 0..<control.count where again[i].bitPattern != control[i].bitPattern {
            controlDiffs += 1
        }
        XCTAssertEqual(controlDiffs, 0)
    }

    func testDisabledIsIdentity() {
        let s = make(rate: StreamFormat.cdRate, block: 256, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        quantap_dsp_true_peak_limiter_state_set_enabled(s, 0)
        XCTAssertEqual(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s), 0)
        var left = (0..<256).map { 0.3 * sin(Double($0)) }
        var right = left
        let want = left
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 256)
            }
        }
        XCTAssertEqual(left, want)
    }

    func testUnityFastPathAndOddLengthNonFiniteScrubMatchChunkedOracle() {
        let a = make(rate: 96_000, block: 1_024, L: 2)
        let b = make(rate: 96_000, block: 1_024, L: 2)
        defer { quantap_dsp_true_peak_limiter_state_destroy(a); quantap_dsp_true_peak_limiter_state_destroy(b) }
        let total = 8 * 1_024 + 13
        var lBulk = (0..<total).map { i in (i >= 5 * 1_024 && i < 5 * 1_024 + 200) ? 1.65 : 0.25 * sin(Double(i) * 0.05) }
        var rBulk = (0..<total).map { i in (i >= 5 * 1_024 && i < 5 * 1_024 + 200) ? -1.4 : 0.20 * cos(Double(i) * 0.03) }
        lBulk[5] = .nan; rBulk[total - 1] = .infinity; lBulk[total - 2] = -.infinity
        var lChunk = lBulk, rChunk = rBulk
        lBulk.withUnsafeMutableBufferPointer { lb in
            rBulk.withUnsafeMutableBufferPointer { rb in
                quantap_dsp_true_peak_limiter_state_process_planar(a, lb.baseAddress!, rb.baseAddress!, Int32(total))
            }
        }
        lChunk.withUnsafeMutableBufferPointer { ls in
            rChunk.withUnsafeMutableBufferPointer { rs in
                var p = 0
                while p < total {
                    let n = min(128, total - p)
                    quantap_dsp_true_peak_limiter_state_process_planar(b, ls.baseAddress! + p, rs.baseAddress! + p, Int32(n))
                    p += n
                }
            }
        }
        for i in 0..<total {
            XCTAssertTrue(lBulk[i].isFinite && rBulk[i].isFinite)
            XCTAssertLessThanOrEqual(max(abs(lBulk[i]), abs(rBulk[i])), ceiling + 1e-9)
            XCTAssertEqual(lBulk[i], lChunk[i], accuracy: 1e-13, "L mismatch at \(i)")
            XCTAssertEqual(rBulk[i], rChunk[i], accuracy: 1e-13, "R mismatch at \(i)")
        }
    }
}
