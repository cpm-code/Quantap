import Accelerate
@testable import Quantap
import Testing

extension DSPTruePeakLimiterTests {
    @Test func everyLHoldsCeilingAndQuietSineHasNoGR() {
        for L in [2, 4, 8, 16] {
            let s = make(rate: StreamFormat.cdRate, block: 1_024, L: L)
            defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
            var left = [Double](repeating: 0, count: 1_024)
            var right = left
            left[4] = 2.4
            right[4] = 2.4
            var peak = 0.0
            for _ in 0..<6 {
                left.withUnsafeMutableBufferPointer { l in
                    right.withUnsafeMutableBufferPointer { r in
                        quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 1_024)
                    }
                }
                peak = max(peak, left.map { abs($0) }.max() ?? 0)
                left[4] = 0
                right[4] = 0
            }
            #expect(peak <= ceiling + 2e-4, "L=\(L) impulse")

            quantap_dsp_true_peak_limiter_state_reset(s)
            let omega = 2 * Double.pi * 440 / StreamFormat.cdRate
            var t = 0
            for _ in 0..<10 {
                for i in 0..<1_024 {
                    let x = 0.25 * sin(omega * Double(t))
                    left[i] = x
                    right[i] = x
                    t += 1
                }
                left.withUnsafeMutableBufferPointer { l in
                    right.withUnsafeMutableBufferPointer { r in
                        quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 1_024)
                    }
                }
            }
            #expect(quantap_dsp_true_peak_limiter_state_last_gain(s) > 0.999, "L=\(L) quiet")
            let q = left.map { abs($0) }.max() ?? 0
            #expect(q < 0.28, "L=\(L) quiet peak \(q)")
            #expect(q > 0.18, "L=\(L) quiet peak \(q)")
        }
    }

    @Test func belowCeilingContinuousSineMatchesDelayedInput() {
        let rate = StreamFormat.dvdRate
        let block = 2_048
        let s = make(rate: rate, block: block, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        let delay = Int(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s))
        let omega = 2 * Double.pi * 1_000 / rate
        var t = 0
        var input: [Double] = []
        var output: [Double] = []
        var left = [Double](repeating: 0, count: block)
        var right = left
        for _ in 0..<16 {
            for i in 0..<block {
                let x = 0.25 * sin(omega * Double(t))
                left[i] = x
                right[i] = x
                t += 1
            }
            input.append(contentsOf: left)
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, Int32(block))
                }
            }
            output.append(contentsOf: left)
        }
        #expect(quantap_dsp_true_peak_limiter_state_last_gain(s) > 0.999)
        let settle = delay + 512
        var err = 0.0
        var n = 0
        for i in settle..<(output.count) {
            let want = input[i - delay]
            err = max(err, abs(output[i] - want))
            n += 1
        }
        #expect(n > 1_000)
        #expect(err < 1e-5, "delay identity err \(err) delay=\(delay)")
    }

    @Test func dCBelowCeilingStaysNearUnity() {
        let s = make(rate: StreamFormat.dvdRate, block: 2_048, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 0.25, count: 2_048)
        var right = left
        for _ in 0..<12 {
            left = [Double](repeating: 0.25, count: 2_048)
            right = left
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 2_048)
                }
            }
        }
        #expect(quantap_dsp_true_peak_limiter_state_last_gain(s) > 0.999)
        let mean = left.reduce(0, +) / Double(left.count)
        #expect(abs(mean - 0.25) <= 0.01)
        #expect(left.map { abs($0) }.max() ?? 0 < 0.28)
    }

    @Test func chunkedProcessHoldsCeiling() {
        let s = make(rate: StreamFormat.dvdRate, block: 4_096, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 1.7, count: 4_096)
        var right = left
        let chunks = [17, 100, 511, 1, 4_096 - 17 - 100 - 511 - 1]
        var offset = 0
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                for c in chunks {
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress! + offset, r.baseAddress! + offset, Int32(c))
                    offset += c
                }
            }
        }
        let peak = zip(left, right).reduce(0.0) { max($0, abs($1.0), abs($1.1)) }
        #expect(peak <= ceiling + 2e-4, "chunked peak \(peak)")
    }

    @Test func nonFiniteInputBecomesFiniteUnderCeiling() {
        let s = make(rate: StreamFormat.dvdRate, block: 256, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 0.1, count: 256)
        var right = left
        left[0] = .nan
        left[3] = .infinity
        right[1] = -.infinity
        right[8] = .nan
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 256)
            }
        }
        let allSatisfyKeyPath1 = left.allSatisfy(\.isFinite)
        #expect(allSatisfyKeyPath1)
        let allSatisfyKeyPath3 = right.allSatisfy(\.isFinite)
        #expect(allSatisfyKeyPath3)
        let peak = max(left.map { abs($0) }.max() ?? 0, right.map { abs($0) }.max() ?? 0)
        #expect(peak <= ceiling + 2e-4)
    }

    @Test func nonFiniteInputIsOneSilentSampleBitForBit() {
        for rate in [StreamFormat.dvdRate, 96_000.0, 192_000.0] {
            let block = 512
            let a = make(rate: rate, block: block, L: 2)
            let b = make(rate: rate, block: block, L: 2)
            defer {
                quantap_dsp_true_peak_limiter_state_destroy(a)
                quantap_dsp_true_peak_limiter_state_destroy(b)
            }
            var mismatches = 0
            var nonFinite = 0
            for k in 0..<6 {
                var la = [Double](repeating: 0, count: block)
                var ra = la
                for i in 0..<block {
                    let t = Double(k * block + i) / rate
                    la[i] = 1.1 * sin(2 * .pi * 3_001 * t)
                    ra[i] = 0.5 * sin(2 * .pi * 440 * t)
                }
                var lb = la
                var rb = ra
                if k == 2 {
                    la[100] = .nan
                    lb[100] = 0
                    ra[7] = -.infinity
                    rb[7] = 0
                    la[block - 1] = .infinity
                    lb[block - 1] = 0
                }
                la.withUnsafeMutableBufferPointer { l in
                    ra.withUnsafeMutableBufferPointer { r in
                        quantap_dsp_true_peak_limiter_state_process_planar(a, l.baseAddress!, r.baseAddress!, Int32(block))
                    }
                }
                lb.withUnsafeMutableBufferPointer { l in
                    rb.withUnsafeMutableBufferPointer { r in
                        quantap_dsp_true_peak_limiter_state_process_planar(b, l.baseAddress!, r.baseAddress!, Int32(block))
                    }
                }
                for i in 0..<block {
                    if la[i].bitPattern != lb[i].bitPattern || ra[i].bitPattern != rb[i].bitPattern {
                        mismatches += 1
                    }
                    if !la[i].isFinite || !ra[i].isFinite {
                        nonFinite += 1
                    }
                }
                #expect(quantap_dsp_true_peak_limiter_state_last_gain(a) == quantap_dsp_true_peak_limiter_state_last_gain(b), "\(rate) block \(k) gain")
                #expect(quantap_dsp_true_peak_limiter_state_true_peak_in(a) == quantap_dsp_true_peak_limiter_state_true_peak_in(b), "\(rate) block \(k) TP")
            }
            #expect(mismatches == 0, "\(rate): NaN / ±inf must be the same bytes as a zero sample")
            #expect(nonFinite == 0, "\(rate): output stays finite")
        }
    }

    @Test func polyphaseCascadeMatchesDenseHalfBandReference() {
        for (rate, expectedOS) in [(StreamFormat.dvdRate, 16), (192_000.0, 8), (352_800.0, 4)] {
            let block = 1_024
            let blocks = 6
            let s = make(rate: rate, block: block, L: 2)
            defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
            let os = Int(quantap_dsp_true_peak_limiter_state_oversampling(s))
            #expect(os == expectedOS, "\(rate)")
            let stages = Int(quantap_dsp_true_peak_limiter_state_stage_count(s))
            #expect(1 << stages == os)
            let taps = (0..<stages).map { Int(quantap_dsp_true_peak_limiter_stage_taps(Int32($0))) }
            let lookAhead = Int(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s))
            let cascadeDelay = Int(quantap_dsp_true_peak_limiter_state_cascade_delay_samples(s))

            var lcg: UInt32 = 0x1234_5678 &+ UInt32(rate)
            func next() -> Double {
                lcg = lcg &* 1_664_525 &+ 1_013_904_223
                return Double(lcg) / Double(UInt32.max) * 2 - 1
            }
            let total = block * blocks
            let x = (0..<total).map { _ in 0.2 * next() }
            var out = [Double](repeating: 0, count: total)
            var right = [Double](repeating: 0, count: block)
            for k in 0..<blocks {
                var chunk = Array(x[(k * block)..<((k + 1) * block)])
                chunk.withUnsafeMutableBufferPointer { l in
                    right.withUnsafeMutableBufferPointer { r in
                        quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, Int32(block))
                    }
                }
                #expect(quantap_dsp_true_peak_limiter_state_last_gain(s) == 1, "\(rate) block \(k) stays under the brick")
                for i in 0..<block {
                    out[k * block + i] = chunk[i]
                }
            }

            // Dense reference: the same exact half-bands, zero-stuffed and
            // convolved at full length, decimated on the phases that make the
            // cascade delay an integer (mirrors `configureCascade`).
            let kernels = taps.map { Self.denseHalfband(taps: $0) }
            var fraction = 0.0
            for k in 0..<stages {
                fraction += Double(taps[k] - 1) / Double(1 << (k + 1))
            }
            let integer = Int(floor(fraction + 1e-9))
            #expect(integer == cascadeDelay, "\(rate) cascade delay")
            var frac = fraction - Double(integer)
            var phase = [Int](repeating: 0, count: stages)
            for k in 0..<stages {
                let bit = 1.0 / Double(1 << (k + 1))
                if frac + 1e-9 >= bit {
                    phase[k] = 1
                    frac -= bit
                }
            }
            var cur = x
            for k in 0..<stages {
                var stuffed = [Double](repeating: 0, count: cur.count * 2)
                for i in cur.indices {
                    stuffed[2 * i] = cur[i]
                }
                cur = Self.denseConvolve(stuffed, kernels[k])
            }
            for k in stride(from: stages - 1, through: 0, by: -1) {
                let filtered = Self.denseConvolve(cur, kernels[k])
                var dec = [Double](repeating: 0, count: filtered.count / 2)
                for i in dec.indices {
                    dec[i] = filtered[2 * i + phase[k]] * 0.5
                }
                cur = dec
            }
            #expect(cur.count == total)

            let ring = lookAhead - cascadeDelay
            #expect(ring > 0)
            var maxErr = 0.0
            var maxRef = 0.0
            for n in ring..<total {
                maxErr = max(maxErr, abs(out[n] - cur[n - ring]))
                maxRef = max(maxRef, abs(cur[n - ring]))
            }
            #expect(maxRef > 0.1, "\(rate) reference carries signal")
            #expect(maxErr < 1e-12, "\(rate) OS \(os): polyphase cascade must be the dense half-band cascade, err \(maxErr)")
        }
    }

    static func denseHalfband(taps: Int) -> [Double] {
        var h = [Double](repeating: 0, count: taps)
        h.withUnsafeMutableBufferPointer { p in
            quantap_dsp_make_kaiser_sinc(p.baseAddress!, taps, 2, 0.5)
        }
        let c = (taps - 1) / 2
        var odd = 0.0
        for k in 0..<taps where k != c {
            if (k - c) & 1 == 0 {
                h[k] = 0
            } else {
                odd += h[k]
            }
        }
        h[c] = 1
        let scale = odd > 0 ? 1 / odd : 1
        for k in 0..<taps where k != c {
            h[k] *= scale
        }
        return h
    }

    static func denseConvolve(_ x: [Double], _ h: [Double]) -> [Double] {
        guard !x.isEmpty, !h.isEmpty else { return [Double](repeating: 0, count: x.count) }
        var padded = [Double](repeating: 0, count: h.count - 1 + x.count)
        padded.replaceSubrange((h.count - 1)..<padded.count, with: x)
        var y = [Double](repeating: 0, count: x.count)
        padded.withUnsafeBufferPointer { pBuf in
            h.withUnsafeBufferPointer { hBuf in
                y.withUnsafeMutableBufferPointer { yBuf in
                    vDSP_convD(
                        pBuf.baseAddress!,
                        1,
                        hBuf.baseAddress! + (h.count - 1),
                        -1,
                        yBuf.baseAddress!,
                        1,
                        vDSP_Length(x.count),
                        vDSP_Length(h.count)
                    )
                }
            }
        }
        return y
    }
}

extension DSPTruePeakLimiterTests {
    @Test func lookAheadIsMultipleOfLForEveryInterpolator() {
        for L in [2, 4, 8, 16] {
            let s = make(rate: StreamFormat.cdRate, block: 2_048, L: L)
            defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
            let tap = Int(quantap_dsp_true_peak_limiter_state_look_ahead_tap_frames(s))
            let out = Int(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s))
            #expect(tap > 0, "L=\(L)")
            #expect(out == tap * L, "L=\(L) TAP=\(tap) out=\(out)")
        }
    }

    @Test func eachPickerCeilingHoldsAHotImpulse() {
        for db in DSPLimitCeiling.allCases.map(\.db) {
            let brick = pow(10.0, db / 20.0)
            let s = make(rate: StreamFormat.dvdRate, block: 4_096, L: 1)
            defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
            quantap_dsp_true_peak_limiter_state_set_ceiling_db(s, db)
            quantap_dsp_true_peak_limiter_state_reset(s)
            var left = [Double](repeating: 0, count: 4_096)
            var right = [Double](repeating: 0, count: 4_096)
            left[8] = 2.2
            right[8] = 2.2
            var peak = 0.0
            for _ in 0..<8 {
                left.withUnsafeMutableBufferPointer { l in
                    right.withUnsafeMutableBufferPointer { r in
                        quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 4_096)
                    }
                }
                for i in 0..<4_096 {
                    peak = max(peak, abs(left[i]), abs(right[i]))
                }
                left[8] = 0
                right[8] = 0
            }
            #expect(peak <= brick + 2e-4, "ceiling \(db) peak \(peak)")
        }
    }

    @Test func setCeilingDbTightensTheBrickWithoutPrepare() {
        let s = make(rate: StreamFormat.dvdRate, block: 4_096, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        let tight = pow(10.0, -0.3 / 20.0)
        var left = [Double](repeating: 1.6, count: 4_096)
        var right = left
        for _ in 0..<4 {
            left = [Double](repeating: 1.6, count: 4_096)
            right = left
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 4_096)
                }
            }
        }
        quantap_dsp_true_peak_limiter_state_set_ceiling_db(s, -0.3)
        var peak = 0.0
        for _ in 0..<6 {
            left = [Double](repeating: 1.6, count: 4_096)
            right = left
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 4_096)
                }
            }
            for x in left {
                peak = max(peak, abs(x))
            }
        }
        #expect(peak <= tight + 2e-4, "after SetCeilingDb peak \(peak)")
    }

    @Test func resetClearsGainReduction() {
        let s = make(rate: StreamFormat.dvdRate, block: 2_048, L: 1)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [Double](repeating: 2.0, count: 2_048)
        var right = left
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 2_048)
            }
        }
        #expect(quantap_dsp_true_peak_limiter_state_last_gain(s) < 0.9)
        quantap_dsp_true_peak_limiter_state_reset(s)
        #expect(quantap_dsp_true_peak_limiter_state_last_gain(s) == 1)
        left = [Double](repeating: 0.2, count: 2_048)
        right = left
        for _ in 0..<8 {
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 2_048)
                }
            }
        }
        #expect(quantap_dsp_true_peak_limiter_state_last_gain(s) > 0.999)
    }

    @Test func pipelineOffIsZeroTapDelayAndOnIsOnGrid() {
        guard let off = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 4,
            sampleRate: StreamFormat.cdRate,
            blockFrames: 256,
            truePeakLimit: false
        ), let on = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 4,
            sampleRate: StreamFormat.cdRate,
            blockFrames: 256,
            truePeakLimit: true
        ) else {
            Issue.record("pipeline")
            return
        }
        #expect(off.limiterTapDelayFrames == 0)
        #expect(on.limiterTapDelayFrames > 0)
        #expect(on.limiterLastGain == 1)
    }

    @Test func pipelinePacksBelowCeilingFor24And32() {
        for bits in [24, 32] {
            guard let pipe = DSPLivePipeline(
                phase: .minimum,
                filterLength: DSPSincKernel.TapLength.allowed[0],
                multiplier: 2,
                sampleRate: StreamFormat.cdRate,
                blockFrames: 256,
                truePeakLimit: true,
                limitCeilingDb: -0.1
            ) else {
                Issue.record("pipeline \(bits)")
                return
            }
            pipe.outputBits = bits
            var src = [Float](repeating: 0, count: 512)
            let omega = 2 * Double.pi * 60 / StreamFormat.cdRate
            var t = 0
            var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
            var peak = 0.0
            for _ in 0..<24 {
                for i in 0..<256 {
                    let x = Float(1.4 * sin(omega * Double(t)))
                    src[i * 2] = x
                    src[i * 2 + 1] = x
                    t += 1
                }
                let words = DSPLiveWordFixtures.words(fromFloat: src, frames: 256)
                words.withUnsafeBufferPointer { s in
                    packed.withUnsafeMutableBufferPointer { d in
                        _ = pipe.processWords(s.baseAddress!, packed24: d.baseAddress!)
                    }
                }
                peak = max(peak, packedPeak(packed, frames: pipe.outFrames, bits: bits))
            }
            #expect(peak <= ceiling + 4e-4, "\(bits)-bit packed \(peak)")
            #expect(peak > 0.5)
        }
    }

    @Test func pipelineAdoptCeilingDbTightensPackedPeak() {
        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 2,
            sampleRate: StreamFormat.cdRate,
            blockFrames: 256,
            truePeakLimit: true,
            limitCeilingDb: -0.05
        ) else {
            Issue.record("pipeline")
            return
        }
        let src = [Float](repeating: 1.5, count: 512)
        let words = DSPLiveWordFixtures.words(fromFloat: src, frames: 256)
        var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
        for _ in 0..<8 {
            words.withUnsafeBufferPointer { s in
                packed.withUnsafeMutableBufferPointer { d in
                    _ = pipe.processWords(s.baseAddress!, packed24: d.baseAddress!)
                }
            }
        }
        pipe.adoptCeilingDb(-0.3)
        let brick = pow(10.0, -0.3 / 20.0)
        var peak = 0.0
        for _ in 0..<10 {
            words.withUnsafeBufferPointer { s in
                packed.withUnsafeMutableBufferPointer { d in
                    _ = pipe.processWords(s.baseAddress!, packed24: d.baseAddress!)
                }
            }
            peak = max(peak, packedPeak(packed, frames: pipe.outFrames, bits: 24))
        }
        #expect(peak <= brick + 4e-4, "adopt −0.3 packed \(peak)")
    }

    @Test func rendererProfileDecodesMissingCeilingAsDefault() throws {
        let json = Data(#"{"key":"box","name":"Box"}"#.utf8)
        let profile = try JSONDecoder().decode(RendererProfile.self, from: json)
        #expect(profile.maxDepth == RendererProfile.defaultMaxDepth)
        #expect(profile.dspOutputBits == DSPOutputDepth.default)
        #expect(abs((profile.dspLimitCeilingDb) - (DSPLimitCeiling.default.db)) <= 1e-12)
        var hot = profile
        hot.dspLimitCeilingDb = -1.0
        let data = try JSONEncoder().encode(hot)
        let round = try JSONDecoder().decode(RendererProfile.self, from: data)
        #expect(abs((round.dspLimitCeilingDb) - (DSPLimitCeiling.dacMargin.db)) <= 1e-12)
    }

    @Test func unpreparedAndZeroFramesAreIdentity() {
        let s = quantap_dsp_true_peak_limiter_create()
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        var left = [0.31, -0.22]
        var right = [0.18, 0.44]
        let wantL = left
        let wantR = right
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 2)
                quantap_dsp_true_peak_limiter_state_process_planar(s, l.baseAddress!, r.baseAddress!, 0)
            }
        }
        #expect(left == wantL)
        #expect(right == wantR)
        #expect(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s) == 0)
    }

    @Test func reenableRestoresLookAhead() {
        let s = make(rate: StreamFormat.dvdRate, block: 1_024, L: 4)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        let delay = quantap_dsp_true_peak_limiter_state_look_ahead_samples(s)
        #expect(delay > 0)
        quantap_dsp_true_peak_limiter_state_set_enabled(s, 0)
        #expect(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s) == 0)
        #expect(quantap_dsp_true_peak_limiter_state_last_gain(s) == 1)
        quantap_dsp_true_peak_limiter_state_set_enabled(s, 1)
        #expect(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s) == delay)
    }

    @Test func ceilingDbNaNAndPositiveClamp() {
        let s = make()
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        #expect(abs(quantap_dsp_true_peak_limiter_state_ceiling_db(s) - -0.1) <= 1e-12)
        quantap_dsp_true_peak_limiter_state_set_ceiling_db(s, .nan)
        #expect(abs(quantap_dsp_true_peak_limiter_state_ceiling_db(s) - -0.1) <= 1e-12)
        quantap_dsp_true_peak_limiter_state_set_ceiling_db(s, .infinity)
        #expect(abs(quantap_dsp_true_peak_limiter_state_ceiling_db(s) - -0.1) <= 1e-12)
        quantap_dsp_true_peak_limiter_state_set_ceiling_db(s, 12)
        #expect(abs(quantap_dsp_true_peak_limiter_state_ceiling_db(s) - 0) <= 1e-12)
        quantap_dsp_true_peak_limiter_state_set_ceiling_db(s, -80)
        #expect(abs(quantap_dsp_true_peak_limiter_state_ceiling_db(s) - -24) <= 1e-12)
        quantap_dsp_true_peak_limiter_state_set_ceiling_db(s, -0.05)
        #expect(abs(quantap_dsp_true_peak_limiter_state_ceiling_db(s) - -0.05) <= 1e-12)
    }

    @Test func overshootIsBoundedAndSetRateDoesNotAllocate() {
        let s = make(rate: StreamFormat.cdRate, block: 2_048, L: 2)
        defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
        let over = quantap_dsp_true_peak_limiter_state_overshoot(s)
        #expect(over >= 1)
        #expect(over <= 1.25)
        let d0 = quantap_dsp_true_peak_limiter_state_delay_capacity(s)
        let w0 = quantap_dsp_true_peak_limiter_state_work_capacity(s)
        #expect(quantap_dsp_true_peak_limiter_state_oversampling(s) == 16, "88.2 kHz reads on 16×")
        quantap_dsp_true_peak_limiter_state_set_rate(s, 192_000, 8)
        #expect(quantap_dsp_true_peak_limiter_state_oversampling(s) == 8, "192 kHz reads on 8×")
        #expect(quantap_dsp_true_peak_limiter_state_delay_capacity(s) == d0)
        #expect(quantap_dsp_true_peak_limiter_state_work_capacity(s) == w0)
        let over8 = quantap_dsp_true_peak_limiter_state_overshoot(s)
        #expect(over8 >= 1 && over8 <= 1.25, "per-cascade overshoot stays bounded across grids")
        let delay = Double(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s)) / 192_000
        #expect(delay > 0.003)
        #expect(delay < 0.025)
    }

    @Test func lookAheadDurationAtMusicRates() {
        for (rate, L) in [(StreamFormat.cdRate, 1), (StreamFormat.dvdRate, 1), (StreamFormat.cdRate, 4), (96_000.0, 2)] {
            let s = make(rate: rate, block: 2_048, L: L)
            defer { quantap_dsp_true_peak_limiter_state_destroy(s) }
            let sec = Double(quantap_dsp_true_peak_limiter_state_look_ahead_samples(s)) / rate
            #expect(sec > 0.003, "\(rate) L=\(L)")
            #expect(sec < 0.025, "\(rate) L=\(L) \(sec)")
        }
    }
}
