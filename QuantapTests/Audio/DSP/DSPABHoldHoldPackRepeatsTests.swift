@testable import Quantap
import Testing

extension DSPABHoldTests {
    @Test func holdPackRepeatsEachTapFrameLTimesInt32() {
        let tap: [Float] = [
            0.5, -0.25,
            0.125, 0,
        ]
        var packed = [UInt8](repeating: 0, count: 2 * 4 * 8)
        let peaks = tap.withUnsafeBufferPointer { src in
            packed.withUnsafeMutableBufferPointer { dest in
                DSPLivePipeline.packHold32(interleavedTap: src.baseAddress!, tapFrames: 2, multiplier: 4, packed: dest.baseAddress!)
            }
        }
        #expect(abs((peaks.peakL) - 0.5) <= 0.0001)
        #expect(abs((peaks.peakR) - 0.25) <= 0.0001)
        func wide(_ sample: Float) -> Int32 {
            Int32(bitPattern: UInt32(bitPattern: DSPLivePipeline.floatToInt24(sample)) << 8)
        }
        let first = [wide(0.5), wide(-0.25)]
        let second = [wide(0.125), wide(0)]
        #expect(TapProbeFixtures.storePacked(first, bits: 32) != TapProbeFixtures.storePacked(second, bits: 32))
        for i in 0..<4 {
            assertHoldFrame(packed, frame: i, codes: first, bits: 32, "copy \(i)")
        }
        for i in 4..<8 {
            assertHoldFrame(packed, frame: i, codes: second, bits: 32, "copy \(i)")
        }
    }

    @Test func holdTapDeltaIsZeroForCopiesInt32() {
        let tap: [Float] = [
            0.5, -0.25,
            0.125, 0,
        ]
        var packed = [UInt8](repeating: 0, count: 2 * 4 * 8)
        tap.withUnsafeBufferPointer { src in
            packed.withUnsafeMutableBufferPointer { dest in
                _ = DSPLivePipeline.packHold32(
                    interleavedTap: src.baseAddress!,
                    tapFrames: 2,
                    multiplier: 4,
                    packed: dest.baseAddress!
                )
            }
        }
        let delta = tap.withUnsafeBufferPointer { src in
            packed.withUnsafeBufferPointer { p in
                DSPLivePipeline.packed32HoldTapDelta(p.baseAddress!, interleavedTap: src.baseAddress!, tapFrames: 2, multiplier: 4)
            }
        }
        #expect(delta == 0)
    }

    @Test func sineHoldDiffersFromLiveInterpolatorInt32() {
        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 4,
            sampleRate: StreamFormat.cdRate
        ) else {
            Issue.record("live pipeline")
            return
        }
        pipe.outputBits = 32
        #expect(pipe.packedBytes == pipe.outFrames * 8)
        var tap = [Float](repeating: 0, count: pipe.blockFrames * 2)
        let omega = 2 * Double.pi * 1_000 / StreamFormat.cdRate
        for i in 0..<pipe.blockFrames {
            let x = Float(sin(omega * Double(i)))
            tap[i * 2] = x
            tap[i * 2 + 1] = x
        }
        var fir = [UInt8](repeating: 0, count: pipe.packedBytes)
        var hold = [UInt8](repeating: 0, count: pipe.packedBytes)
        let words = DSPLiveWordFixtures.words(fromFloat: tap, frames: pipe.blockFrames)
        words.withUnsafeBufferPointer { src in
            fir.withUnsafeMutableBufferPointer { dest in
                for _ in 0..<6 {
                    _ = pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!)
                }
            }
        }
        words.withUnsafeBufferPointer { src in
            fir.withUnsafeMutableBufferPointer { dest in
                _ = pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!)
            }
        }
        tap.withUnsafeBufferPointer { src in
            hold.withUnsafeMutableBufferPointer { dest in
                _ = pipe.packHoldInterleavedFloat32(src.baseAddress!, packed24: dest.baseAddress!)
            }
        }
        let delta = fir.withUnsafeBufferPointer { f in
            hold.withUnsafeBufferPointer { h in
                DSPLivePipeline.packed32MaxAbsDelta(f.baseAddress!, h.baseAddress!, frames: pipe.outFrames)
            }
        }
        #expect(delta > 0.05, "1 kHz at 4× int32: Hold must not equal the interpolator (Δ=\(delta))")
    }

    func assertHoldFrame(
        _ packed: [UInt8],
        frame: Int,
        codes: [Int32],
        bits: Int,
        _ message: String,
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        let bpp = bits >= 32 ? 4 : 3
        let width = bpp * codes.count
        let start = frame * width
        #expect(Array(packed[start..<(start + width)]) == TapProbeFixtures.storePacked(codes, bits: bits), "\(message)", sourceLocation: sourceLocation)
    }

    /// Hold is the TAP int24 word itself: a `× 8_388_607` pack is 1 LSB short of `n / 2²³` above ~0.75 and at the top of the grid.
    @Test func holdPackIsTheTapWordAcrossTheGrid() {
        let words: [Int32] = [1, -1, 4_194_304, 6_291_456, 8_388_606, 8_388_607, -8_388_608, 0]
        var tap = [Float](repeating: 0, count: words.count * 2)
        for (i, n) in words.enumerated() {
            tap[i * 2] = Float(n) / 8_388_608
            tap[i * 2 + 1] = -Float(n) / 8_388_608
        }
        var packed = [UInt8](repeating: 0, count: words.count * 2 * 6)
        tap.withUnsafeBufferPointer { src in
            packed.withUnsafeMutableBufferPointer { dest in
                _ = DSPLivePipeline.packHold24(
                    interleavedTap: src.baseAddress!,
                    tapFrames: words.count,
                    multiplier: 2,
                    packed24: dest.baseAddress!
                )
            }
        }
        for (i, n) in words.enumerated() {
            let mirrored: Int32 = n == -8_388_608 ? 8_388_607 : -n
            for k in 0..<2 {
                assertHoldFrame(packed, frame: i * 2 + k, codes: [n, mirrored], bits: 24, "\(n) copy \(k)")
            }
        }
        #expect(DSPLivePipeline.floatToInt24(.nan) == 0)
        #expect(DSPLivePipeline.floatToInt24(2) == 8_388_607)
        #expect(DSPLivePipeline.floatToInt24(-2) == -8_388_608)
    }
}

/// Identity first. Timing is a budget tripwire, not a race against scalar.
extension DSPABHoldTests {
    @Test func sixteenKTapBlockStaysFiniteUnderBudget() {
        let taps = DSPSincKernel.TapLength.k16
        let block = DSPLive.blockFrames
        let L = DSPLive.defaultMultiplier
        guard let interp = quantap_interpolator_create(taps, block, L) else {
            Issue.record("interpolator alloc")
            return
        }
        defer { quantap_interpolator_destroy(interp) }
        let kernel = DSPSincKernel.make(length: taps, multiplier: L, phase: .minimum)
        #expect(kernel.withUnsafeBufferPointer { buf in
            quantap_interpolator_load_kernel(interp, buf.baseAddress!, kernel.count)
        } != 0)
        var input = [Double](repeating: 0, count: block)
        var output = [Double](repeating: 0, count: block * L)
        for i in 0..<block {
            input[i] = 0.2 * sin(2.0 * Double.pi * 440.0 * Double(i) / StreamFormat.cdRate)
        }
        input.withUnsafeBufferPointer { src in
            output.withUnsafeMutableBufferPointer { dest in
                quantap_interpolator_process(interp, src.baseAddress!, dest.baseAddress!)
            }
        }
        let allSatisfyKeyPath1 = output.allSatisfy(\.isFinite)
        #expect(allSatisfyKeyPath1)
        #expect(output.map { abs($0) }.max() ?? 0 > 1e-6)

        let budget = DSPLive.blockBudgetNs(tapRate: StreamFormat.cdRate) * 8
        let t0 = DispatchTime.now().uptimeNanoseconds
        input.withUnsafeBufferPointer { src in
            output.withUnsafeMutableBufferPointer { dest in
                quantap_interpolator_process(interp, src.baseAddress!, dest.baseAddress!)
            }
        }
        let elapsed = Double(DispatchTime.now().uptimeNanoseconds &- t0)
        let allSatisfyKeyPath3 = output.allSatisfy(\.isFinite)
        #expect(allSatisfyKeyPath3)
        #expect(elapsed < budget, "16k process \(elapsed) ns vs \(budget)")
    }

    @Test func oneMegTapBlockStaysFiniteUnderLooseBudget() {
        let taps = DSPSincKernel.TapLength.default
        let block = DSPLive.blockFrames
        let L = DSPLive.defaultMultiplier
        guard let interp = quantap_interpolator_create(taps, block, L) else {
            Issue.record("1M interpolator alloc")
            return
        }
        defer { quantap_interpolator_destroy(interp) }
        let kernel = DSPSincKernel.make(length: taps, multiplier: L, phase: .minimum)
        #expect(kernel.withUnsafeBufferPointer { buf in
            quantap_interpolator_load_kernel(interp, buf.baseAddress!, kernel.count)
        } != 0)
        var input = [Double](repeating: 0, count: block)
        var output = [Double](repeating: 0, count: block * L)
        input[0] = 0.5
        let budget = DSPLive.blockBudgetNs(tapRate: StreamFormat.cdRate) * 16
        let t0 = DispatchTime.now().uptimeNanoseconds
        input.withUnsafeBufferPointer { src in
            output.withUnsafeMutableBufferPointer { dest in
                quantap_interpolator_process(interp, src.baseAddress!, dest.baseAddress!)
            }
        }
        let elapsed = Double(DispatchTime.now().uptimeNanoseconds &- t0)
        let allSatisfyKeyPath5 = output.allSatisfy(\.isFinite)
        #expect(allSatisfyKeyPath5)
        #expect(output.map { abs($0) }.max() ?? 0 > 0)
        #expect(elapsed < budget, "1M process \(elapsed) ns vs \(budget)")
    }
}
