@testable import Quantap
import Testing

struct DSPABHoldTests {
    @Test func holdPackRepeatsEachTapFrameLTimes() {
        let tap: [Float] = [
            0.5, -0.25,
            0.125, 0,
        ]
        var packed = [UInt8](repeating: 0, count: 2 * 4 * 6)
        let peaks = tap.withUnsafeBufferPointer { src in
            packed.withUnsafeMutableBufferPointer { dest in
                DSPLivePipeline.packHold24(interleavedTap: src.baseAddress!, tapFrames: 2, multiplier: 4, packed24: dest.baseAddress!)
            }
        }
        #expect(abs((peaks.peakL) - 0.5) <= 0.0001)
        #expect(abs((peaks.peakR) - 0.25) <= 0.0001)
        let first = [
            DSPLivePipeline.floatToInt24(0.5),
            DSPLivePipeline.floatToInt24(-0.25),
        ]
        let second = [
            DSPLivePipeline.floatToInt24(0.125),
            DSPLivePipeline.floatToInt24(0),
        ]
        #expect(TapProbeFixtures.storePacked(first, bits: 24) != TapProbeFixtures.storePacked(second, bits: 24))
        for i in 0..<4 {
            assertHoldFrame(packed, frame: i, codes: first, bits: 24, "copy \(i)")
        }
        for i in 4..<8 {
            assertHoldFrame(packed, frame: i, codes: second, bits: 24, "copy \(i)")
        }
    }

    @Test func aBDelayLineReadsEarlierTap() {
        let blockFrames = 2
        let blocks = 3
        let delayFrames = 2
        var input = [Float](repeating: 0, count: blocks * blockFrames * 2)
        let left: [Float] = [1, 2, 3, 4, 5, 6]
        for (i, sample) in left.enumerated() {
            input[i * 2] = sample
        }
        var output = [Float](repeating: -1, count: input.count)
        quantap_float_delay_probe(input, &output, Int32(blocks), Int32(blockFrames), Int32(delayFrames))
        let want: [Float] = [0, 0, 1, 2, 3, 4]
        for (i, sample) in want.enumerated() {
            #expect(output[i * 2] == sample, "frame \(i) L")
            #expect(output[i * 2 + 1] == 0, "frame \(i) R")
        }
    }

    @Test func linearTapDelayIsPeakOverL() {
        let n = 1_048_576
        let visual = DSPSincKernel.delayVisual(length: n, multiplier: 4, phase: .linear)
        #expect(visual.peakIndex == (n - 1) / 2)
        #expect(visual.tapDelayFrames(multiplier: 4) == visual.peakIndex / 4)
    }

    @Test func sineHoldDiffersFromLiveInterpolator() {
        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 4,
            sampleRate: StreamFormat.cdRate
        ) else {
            Issue.record("live pipeline")
            return
        }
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
                DSPLivePipeline.packed24MaxAbsDelta(f.baseAddress!, h.baseAddress!, frames: pipe.outFrames)
            }
        }
        #expect(delta > 0.05, "1 kHz at 4×: Hold must not equal the interpolator (Δ=\(delta))")
    }

    @Test func holdTapDeltaIsZeroForCopies() {
        let tap: [Float] = [
            0.5, -0.25,
            0.125, 0,
        ]
        var packed = [UInt8](repeating: 0, count: 2 * 4 * 6)
        tap.withUnsafeBufferPointer { src in
            packed.withUnsafeMutableBufferPointer { dest in
                _ = DSPLivePipeline.packHold24(
                    interleavedTap: src.baseAddress!,
                    tapFrames: 2,
                    multiplier: 4,
                    packed24: dest.baseAddress!
                )
            }
        }
        let delta = tap.withUnsafeBufferPointer { src in
            packed.withUnsafeBufferPointer { p in
                DSPLivePipeline.packed24HoldTapDelta(p.baseAddress!, interleavedTap: src.baseAddress!, tapFrames: 2, multiplier: 4)
            }
        }
        #expect(delta == 0)
    }

    @Test func holdPipeTapDeltasAreZero() {
        let tap: [Float] = [
            0.5, -0.25,
            0.125, 0,
        ]
        var packed = [UInt8](repeating: 0, count: 2 * 4 * 6)
        tap.withUnsafeBufferPointer { src in
            packed.withUnsafeMutableBufferPointer { dest in
                _ = DSPLivePipeline.packHold24(
                    interleavedTap: src.baseAddress!,
                    tapFrames: 2,
                    multiplier: 4,
                    packed24: dest.baseAddress!
                )
            }
        }
        let hold = tap.withUnsafeBufferPointer { _ in
            packed.withUnsafeBufferPointer { p in
                DSPLivePipeline.packed24MaxAbsDelta(p.baseAddress!, p.baseAddress!, frames: 8)
            }
        }
        let tapGrid = tap.withUnsafeBufferPointer { src in
            packed.withUnsafeBufferPointer { p in
                DSPLivePipeline.packed24FIRTapDelta(
                    p.baseAddress!,
                    interleavedTap: src.baseAddress!,
                    tapFrames: 2,
                    multiplier: 4,
                    tapPhase: 3
                )
            }
        }
        #expect(hold == 0)
        #expect(tapGrid == 0)
        let wrapped = tap.withUnsafeBufferPointer { src in
            packed.withUnsafeBufferPointer { p in
                DSPLivePipeline.packed24FIRTapDelta(
                    p.baseAddress!,
                    interleavedTap: src.baseAddress!,
                    tapFrames: 2,
                    multiplier: 4,
                    tapPhase: -1
                )
            }
        }
        #expect(wrapped == tapGrid)
        #expect(DSPLivePipeline.packed24MaxAbsDelta(packed, packed, frames: 0) == 0)
        #expect(DSPLivePipeline.packed32MaxAbsDelta(packed, packed, frames: -4) == 0)
    }

    @Test func packScansIgnoreEmptyInput() {
        var tap: [Float] = [0.25, -0.5]
        var packed = [UInt8](repeating: 7, count: 16)
        var peakL: Float = 4
        var peakR: Float = 5
        quantap_dsp_pack_hold(nil, 1, 2, 24, &packed, &peakL, &peakR)
        #expect(peakL == 0)
        #expect(peakR == 0)
        #expect(packed[0] == 7)
        quantap_dsp_pack_hold(&tap, 1, 0, 32, nil, &peakL, &peakR)
        #expect(peakL == 0)
        peakL = 4
        let one = tap.withUnsafeBufferPointer { src in
            packed.withUnsafeMutableBufferPointer { dest -> (Float, Float) in
                var l: Float = 0
                var r: Float = 0
                quantap_dsp_pack_hold(src.baseAddress, 1, -3, 24, dest.baseAddress, &l, &r)
                return (l, r)
            }
        }
        #expect(abs((one.0) - 0.25) <= 0.0001)
        #expect(abs((one.1) - 0.5) <= 0.0001)
        #expect(quantap_dsp_packed_max_abs_delta(nil, &packed, 1, 24) == 0)
        #expect(quantap_dsp_packed_max_abs_delta(&packed, nil, 1, 32) == 0)
        #expect(quantap_dsp_packed_hold_tap_delta(nil, &tap, 1, 1, 24) == 0)
        #expect(quantap_dsp_packed_hold_tap_delta(&packed, nil, 1, 1, 32) == 0)
        #expect(quantap_dsp_packed_hold_tap_delta(&packed, &tap, 0, -2, 24) == 0)
        #expect(quantap_dsp_packed_fir_tap_delta(nil, &tap, 1, 4, -1, 32) == 0)
        #expect(quantap_dsp_packed_fir_tap_delta(&packed, nil, 1, 0, 3, 24) == 0)
        #expect(quantap_dsp_packed_fir_tap_delta(&packed, &tap, -1, 4, 1, 32) == 0)
    }

    @Test func fIRTapDeltaIsTapPhaseNotTheStairs() {
        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 4,
            sampleRate: StreamFormat.cdRate,
            truePeakLimit: false
        ) else {
            Issue.record("live pipeline")
            return
        }
        let visual = DSPSincKernel.delayVisual(length: pipe.filterLength, multiplier: pipe.multiplier, phase: .minimum)
        let delayFrames = visual.tapDelayFrames(multiplier: pipe.multiplier)
        let blocks = 8
        let block = pipe.blockFrames
        let frames = blocks * block
        var tap = [Float](repeating: 0, count: frames * 2)
        let omega = 2 * Double.pi * 1_000 / StreamFormat.cdRate
        for i in 0..<frames {
            let x = Float(sin(omega * Double(i)))
            tap[i * 2] = x
            tap[i * 2 + 1] = x
        }
        var delayed = [Float](repeating: 0, count: frames * 2)
        quantap_float_delay_probe(tap, &delayed, Int32(blocks), Int32(block), Int32(delayFrames))
        var fir = [UInt8](repeating: 0, count: pipe.packedBytes)
        var hold = [UInt8](repeating: 0, count: pipe.packedBytes)
        var lastHoldTap: Float = 1
        var lastFIRTap: Float = 0
        var lastFull: Float = 0
        for b in 0..<blocks {
            let start = b * block * 2
            let end = start + block * 2
            let blockTap = Array(tap[start..<end])
            let blockDelayed = Array(delayed[start..<end])
            let words = DSPLiveWordFixtures.words(fromFloat: blockTap, frames: block)
            words.withUnsafeBufferPointer { src in
                fir.withUnsafeMutableBufferPointer { dest in
                    _ = pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!)
                }
            }
            blockDelayed.withUnsafeBufferPointer { src in
                hold.withUnsafeMutableBufferPointer { dest in
                    _ = pipe.packHoldInterleavedFloat32(src.baseAddress!, packed24: dest.baseAddress!)
                }
            }
            lastHoldTap = blockDelayed.withUnsafeBufferPointer { src in
                hold.withUnsafeBufferPointer { p in
                    DSPLivePipeline.packed24HoldTapDelta(
                        p.baseAddress!,
                        interleavedTap: src.baseAddress!,
                        tapFrames: block,
                        multiplier: pipe.multiplier
                    )
                }
            }
            lastFIRTap = blockDelayed.withUnsafeBufferPointer { src in
                fir.withUnsafeBufferPointer { p in
                    DSPLivePipeline.packed24FIRTapDelta(
                        p.baseAddress!,
                        interleavedTap: src.baseAddress!,
                        tapFrames: block,
                        multiplier: pipe.multiplier,
                        tapPhase: visual.peakIndex
                    )
                }
            }
            lastFull = fir.withUnsafeBufferPointer { f in
                hold.withUnsafeBufferPointer { h in
                    DSPLivePipeline.packed24MaxAbsDelta(f.baseAddress!, h.baseAddress!, frames: pipe.outFrames)
                }
            }
        }
        #expect(lastHoldTap == 0)
        #expect(lastFull > 0.05, "stairs vs FIR still differ (Δ=\(lastFull))")
        #expect(lastFIRTap < lastFull, "TAP-aligned FIR vs TAP must be smaller than FIR vs hold stairs (FIR TAP=\(lastFIRTap), full=\(lastFull))")
    }

    @Test func identicalPackedStreamsHaveZeroDelta() {
        var packed = [UInt8](repeating: 0, count: 24)
        packed[0] = 1
        let delta = packed.withUnsafeBufferPointer { p in
            DSPLivePipeline.packed24MaxAbsDelta(p.baseAddress!, p.baseAddress!, frames: 4)
        }
        #expect(delta == 0)
    }
}
