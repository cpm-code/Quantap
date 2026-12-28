import Foundation
@testable import Quantap
import Testing

extension DSPAdvancedGoldenTests {
    @Test func hybridHPSSIsNotComplementaryAndHalfbandFallsBack() {
        let n = 31
        let block = 32
        let m = 2
        var input = [Double](repeating: 0, count: block)
        for i in 0..<block {
            input[i] = sin(2.0 * Double.pi * 4.0 * Double(i) / Double(block))
        }
        input[8] = 1
        for phase in [DSPPhase.hybridBands, .hybridTransient] {
            guard
                let xo = DSPHybridRuntime(
                    phase: phase,
                    filterLength: n,
                    blockFrames: block,
                    multiplier: m,
                    sampleRate: StreamFormat.cdRate,
                    parameters: DSPAdvancedParameters(
                        prototype: .hann,
                        phaseMath: .soxLerp,
                        hybridSplit: .complementary,
                        convolve: .polyphase
                    )
                ),
                let hpss = DSPHybridRuntime(
                    phase: phase,
                    filterLength: n,
                    blockFrames: block,
                    multiplier: m,
                    sampleRate: StreamFormat.cdRate,
                    parameters: DSPAdvancedParameters(
                        prototype: .hann,
                        phaseMath: .soxLerp,
                        hybridSplit: .hpss,
                        convolve: .polyphase
                    )
                ),
                let half = DSPHybridRuntime(
                    phase: phase,
                    filterLength: n,
                    blockFrames: block,
                    multiplier: m,
                    sampleRate: StreamFormat.cdRate,
                    parameters: DSPAdvancedParameters(
                        prototype: .hann,
                        phaseMath: .soxLerp,
                        hybridSplit: .complementary,
                        convolve: .halfband
                    )
                ),
                let bw = DSPHybridRuntime(
                    phase: phase,
                    filterLength: n,
                    blockFrames: block,
                    multiplier: m,
                    sampleRate: StreamFormat.cdRate,
                    parameters: DSPAdvancedParameters(
                        prototype: .hann,
                        phaseMath: .soxLerp,
                        hybridSplit: .complementary,
                        convolve: .bandwidthMix
                    )
                )
            else {
                Issue.record("hybrid pair \(phase)")
                return
            }
            #expect(!(xo.spectralMix))
            #expect(!(hpss.spectralMix))
            #expect(!(half.spectralMix))
            #expect(!(bw.spectralMix))
            var a = [Double](repeating: 0, count: block * m)
            var b = [Double](repeating: 0, count: block * m)
            var c = [Double](repeating: 0, count: block * m)
            var d = [Double](repeating: 0, count: block * m)
            var e = [Double](repeating: 0, count: block * m)
            var f = [Double](repeating: 0, count: block * m)
            var g = [Double](repeating: 0, count: block * m)
            var h = [Double](repeating: 0, count: block * m)
            renderHybrid(xo, input, &a, &b, soloDelta: false)
            renderHybrid(hpss, input, &c, &d, soloDelta: false)
            renderHybrid(half, input, &e, &f, soloDelta: false)
            renderHybrid(bw, input, &g, &h, soloDelta: false)
            #expect(kernelsDiffer(a, c, tol: 1e-12), "HPSS vs complementary \(phase)")
            #expect(a == e, "halfband must not change hybrid \(phase)")
            #expect(b == f)
            #expect(a == g, "bandwidth mix must not change hybrid \(phase)")
            #expect(b == h)
        }
    }

    @Test func spectralMixMatchesTwoInterpolatorsAcrossBlocksAndPartitioned() {
        let cases: [(taps: Int, block: Int, L: Int)] = [
            (32, 64, 2),
            (256, 64, 2),
            (512, 64, 4),
        ]
        for spec in cases {
            let kernel = DSPSincKernel.make(length: spec.taps, multiplier: spec.L)
            let minK = DSPSincKernel.makeLive(length: spec.taps, multiplier: spec.L)
            guard
                let dual = quantap_interpolator_create(spec.taps, spec.block, spec.L),
                let a = quantap_interpolator_create(spec.taps, spec.block, spec.L),
                let b = quantap_interpolator_create(spec.taps, spec.block, spec.L)
            else {
                Issue.record("alloc \(spec)")
                return
            }
            defer { quantap_interpolator_destroy(dual) }
            defer { quantap_interpolator_destroy(a) }
            defer { quantap_interpolator_destroy(b) }
            #expect(quantap_interpolator_load_kernel(dual, kernel, spec.taps) != 0)
            #expect(quantap_interpolator_load_second_kernel(dual, minK, spec.taps) != 0)
            #expect(quantap_interpolator_load_kernel(a, kernel, spec.taps) != 0)
            #expect(quantap_interpolator_load_kernel(b, minK, spec.taps) != 0)
            for blockIndex in 0..<3 {
                var xin = [Double](repeating: 0, count: spec.block)
                xin[blockIndex == 0 ? 0 : 7] = 0.8
                var outLin = [Double](repeating: 0, count: spec.block * spec.L)
                var outMin = [Double](repeating: 0, count: spec.block * spec.L)
                var refLin = [Double](repeating: 0, count: spec.block * spec.L)
                var refMin = [Double](repeating: 0, count: spec.block * spec.L)
                xin.withUnsafeBufferPointer { src in
                    outLin.withUnsafeMutableBufferPointer { ol in
                        outMin.withUnsafeMutableBufferPointer { om in
                            quantap_interpolator_process_dual(dual, src.baseAddress!, ol.baseAddress!, om.baseAddress!)
                        }
                    }
                    refLin.withUnsafeMutableBufferPointer { ol in
                        quantap_interpolator_process(a, src.baseAddress!, ol.baseAddress!)
                    }
                    refMin.withUnsafeMutableBufferPointer { om in
                        quantap_interpolator_process(b, src.baseAddress!, om.baseAddress!)
                    }
                }
                for i in 0..<(spec.block * spec.L) {
                    #expect(abs(outLin[i] - refLin[i]) <= 1e-9, "\(spec) lin b\(blockIndex) \(i)")
                    #expect(abs(outMin[i] - refMin[i]) <= 1e-9, "\(spec) min b\(blockIndex) \(i)")
                }
            }
        }
    }

    @Test func spectralMixHybridMatchesQuadOnSameTapInput() {
        let n = 31
        let block = 16
        let m = 2
        var input = [Double](repeating: 0, count: block)
        input[0] = 1
        guard
            let mix = DSPHybridRuntime(
                phase: .hybridTransient,
                filterLength: n,
                blockFrames: block,
                multiplier: m,
                sampleRate: StreamFormat.cdRate,
                parameters: DSPAdvancedParameters(
                    prototype: .hann,
                    phaseMath: .soxLerp,
                    hybridSplit: .complementary,
                    convolve: .spectralMix
                )
            ),
            let quad = DSPHybridRuntime(
                phase: .hybridTransient,
                filterLength: n,
                blockFrames: block,
                multiplier: m,
                sampleRate: StreamFormat.cdRate
            )
        else {
            Issue.record("hybrid mix")
            return
        }
        #expect(mix.spectralMix)
        #expect(!(quad.spectralMix))
        var a = [Double](repeating: 0, count: block * m)
        var b = [Double](repeating: 0, count: block * m)
        var c = [Double](repeating: 0, count: block * m)
        var d = [Double](repeating: 0, count: block * m)
        renderHybrid(mix, input, &a, &b, soloDelta: false)
        renderHybrid(quad, input, &c, &d, soloDelta: false)
        for i in 0..<(block * m) {
            #expect(abs(a[i] - c[i]) <= 1e-9, "mix vs quad \(i)")
            #expect(abs(b[i] - d[i]) <= 1e-9, "mix vs quad R \(i)")
        }
    }

    @Test func bandwidthMixPairIsMinPhaseBrickAndWiderCutoff() {
        let n = 255
        let m = 4
        let pair = DSPSincKernel.makeBandwidthMixPair(length: n, multiplier: m)
        let brickLive = DSPSincKernel.makeLive(length: n, multiplier: m)
        let wideLive = DSPSincKernel.makeLive(length: n, multiplier: m, passband: .relaxed)
        #expect(pair.brick.count == n)
        #expect(pair.wide.count == n)
        let allSatisfyKeyPath1 = pair.brick.allSatisfy(\.isFinite)
        #expect(allSatisfyKeyPath1)
        let allSatisfyKeyPath3 = pair.wide.allSatisfy(\.isFinite)
        #expect(allSatisfyKeyPath3)
        #expect(abs((pair.brick.reduce(0, +)) - (brickLive.reduce(0, +))) <= 1e-9)
        #expect(abs((pair.wide.reduce(0, +)) - (wideLive.reduce(0, +))) <= 1e-9)
        for i in 0..<n {
            #expect(abs((pair.brick[i]) - brickLive[i]) <= 1e-12, "brick \(i)")
            #expect(abs((pair.wide[i]) - wideLive[i]) <= 1e-12, "wide \(i)")
        }
        #expect(kernelsDiffer(pair.brick, pair.wide, tol: 1e-12))
        let peakB = DSPSincKernel.peakIndex(pair.brick)
        let peakW = DSPSincKernel.peakIndex(pair.wide)
        #expect(peakB < n / 4)
        #expect(peakW < n / 4)
        #expect(abs(peakB - peakW) < 16)
        let fftN = 2_048
        let fNyquist = 0.5 / Double(m)
        let k = Int((0.95 * fNyquist) * Double(fftN))
        let brickLin = DSPSincKernel.make(length: n, multiplier: m, passband: .brickWall)
        let wideLin = DSPSincKernel.make(length: n, multiplier: m, passband: .relaxed)
        #expect(dftMag(wideLin, k: k, fftN: fftN) < dftMag(brickLin, k: k, fftN: fftN), "90% cutoff should be lower at 0.95 of original Nyquist")
        let same = DSPSincKernel.makeBandwidthMixPair(length: n, multiplier: m, passband: .relaxed)
        #expect(same.brick == same.wide)
        let kaiser = DSPSincKernel.makeBandwidthMixPair(length: n, multiplier: m, prototype: .kaiser)
        #expect(kernelsDiffer(kaiser.brick, pair.brick, tol: 1e-12))
        #expect(kernelsDiffer(kaiser.wide, pair.wide, tol: 1e-12))
        #expect(DSPBandwidthMixRuntime(filterLength: n, blockFrames: 16, multiplier: 1, sampleRate: StreamFormat.cdRate) == nil)
    }

    @Test func bandwidthMixMixZeroMatchesBrickAndMixOneIsWider() {
        let n = 31
        let block = 32
        let m = 2
        let sr = StreamFormat.cdRate
        let parameters = DSPAdvancedParameters(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .bandwidthMix)
        guard
            let rt = DSPBandwidthMixRuntime(filterLength: n, blockFrames: block, multiplier: m, sampleRate: sr, parameters: parameters),
            let brickUp = quantap_interpolator_create(n, block, m),
            let wideUp = quantap_interpolator_create(n, block, m)
        else {
            Issue.record("bandwidth alloc")
            return
        }
        defer { quantap_interpolator_destroy(brickUp) }
        defer { quantap_interpolator_destroy(wideUp) }
        #expect(rt.alignmentDelay < n / 2)
        #expect(rt.mixDelayLength < n / 4)
        let pair = DSPSincKernel.makeBandwidthMixPair(length: n, multiplier: m)
        #expect(quantap_interpolator_load_kernel(brickUp, pair.brick, n) != 0)
        #expect(quantap_interpolator_load_kernel(wideUp, pair.wide, n) != 0)
        let delay = DSPIntegerDelay(length: rt.alignmentDelay)
        var input = [Double](repeating: 0, count: block)
        input[0] = 1
        input[7] = 0.4
        let silence = [Double](repeating: 0, count: block)
        let mix0 = [Double](repeating: 0, count: block)
        let mix1 = [Double](repeating: 1, count: block)
        let mixHalf = [Double](repeating: 0.5, count: block)
        var out0L = [Double](repeating: 0, count: block * m)
        var out0R = [Double](repeating: 0, count: block * m)
        var out1L = [Double](repeating: 0, count: block * m)
        var out1R = [Double](repeating: 0, count: block * m)
        var outHL = [Double](repeating: 0, count: block * m)
        var outHR = [Double](repeating: 0, count: block * m)
        var refBrick = [Double](repeating: 0, count: block * m)
        var refWide = [Double](repeating: 0, count: block * m)
        var alignedWide = [Double](repeating: 0, count: block * m)
        renderBandwidth(rt, input, &out0L, &out0R, mix: mix0)
        input.withUnsafeBufferPointer { src in
            refBrick.withUnsafeMutableBufferPointer { dest in
                quantap_interpolator_process(brickUp, src.baseAddress!, dest.baseAddress!)
            }
        }
        for i in 0..<(block * m) {
            #expect(abs(out0L[i] - refBrick[i]) <= 1e-9, "mix0 L \(i)")
            #expect(abs(out0R[i] - refBrick[i]) <= 1e-9, "mix0 R \(i)")
        }
        rt.reset()
        quantap_interpolator_reset(brickUp)
        quantap_interpolator_reset(wideUp)
        delay.reset()
        renderBandwidth(rt, silence, &out1L, &out1R, mix: mix1)
        silence.withUnsafeBufferPointer { src in
            refWide.withUnsafeMutableBufferPointer { dest in
                quantap_interpolator_process(wideUp, src.baseAddress!, dest.baseAddress!)
            }
        }
        alignedWide.withUnsafeMutableBufferPointer { dest in
            refWide.withUnsafeBufferPointer { src in
                delay.process(input: src.baseAddress!, output: dest.baseAddress!, frames: block * m)
            }
        }
        renderBandwidth(rt, input, &out1L, &out1R, mix: mix1)
        input.withUnsafeBufferPointer { src in
            refWide.withUnsafeMutableBufferPointer { dest in
                quantap_interpolator_process(wideUp, src.baseAddress!, dest.baseAddress!)
            }
        }
        alignedWide.withUnsafeMutableBufferPointer { dest in
            refWide.withUnsafeBufferPointer { src in
                delay.process(input: src.baseAddress!, output: dest.baseAddress!, frames: block * m)
            }
        }
        for i in 0..<(block * m) {
            #expect(abs(out1L[i] - alignedWide[i]) <= 1e-9, "mix1 L \(i)")
            #expect(abs(out1R[i] - alignedWide[i]) <= 1e-9, "mix1 R \(i)")
        }
        #expect(kernelsDiffer(out0L, out1L, tol: 1e-12), "mix 0 vs 1")
        rt.reset()
        renderBandwidth(rt, input, &outHL, &outHR, mix: mixHalf)
        #expect(kernelsDiffer(outHL, out0L, tol: 1e-12), "0.5 vs 0")
        #expect(kernelsDiffer(outHL, out1L, tol: 1e-12), "0.5 vs 1")
    }
}
