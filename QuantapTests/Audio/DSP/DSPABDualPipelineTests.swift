@testable import Quantap
import XCTest

final class DSPABDualPipelineTests: XCTestCase {
    func testDualPEQMuxDoesNotUseLiveInputSwap() {
        let taps = DSPSincKernel.TapLength.allowed[0]
        guard let live = DSPLivePipeline(
            phase: .minimum,
            filterLength: taps,
            multiplier: 2,
            sampleRate: StreamFormat.cdRate,
            blockFrames: 256
        ), let compare = DSPLivePipeline(cloning: live) else {
            return XCTFail("pipelines")
        }
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = -6
        live.adoptTone(curve)
        compare.adoptTone(curve)
        live.resetRuntime()
        compare.resetRuntime()

        let src = [Float](repeating: 0.1, count: 512)
        let words = DSPLiveWordFixtures.words(fromFloat: src, frames: 256)
        var packedA = [UInt8](repeating: 0, count: live.packedBytes)
        var packedB = [UInt8](repeating: 0, count: compare.packedBytes)
        words.withUnsafeBufferPointer { s in
            packedA.withUnsafeMutableBufferPointer { a in
                packedB.withUnsafeMutableBufferPointer { b in
                    guard let sp = s.baseAddress, let ap = a.baseAddress, let bp = b.baseAddress else {
                        return
                    }
                    for _ in 0..<4 {
                        _ = live.processWords(sp, packed24: ap, toneABBypass: false)
                        _ = compare.processWords(sp, packed24: bp, toneABBypass: true)
                    }
                    let delta = DSPLivePipeline.packedMaxAbsDelta(ap, bp, frames: live.outFrames, outputBits: live.outputBits)
                    XCTAssertGreaterThan(delta, 0.001)
                    ap.update(from: bp, count: live.packedBytes)
                    let after = DSPLivePipeline.packedMaxAbsDelta(ap, bp, frames: live.outFrames, outputBits: live.outputBits)
                    XCTAssertEqual(after, 0, accuracy: 0.0001)
                }
            }
        }
        XCTAssertTrue(live.matchesLiveKernels(
            phase: compare.phase,
            filterLength: compare.filterLength,
            multiplier: compare.multiplier,
            passband: compare.passband,
            allowImaging: compare.allowImaging,
            knobs: compare.knobs,
            blockFrames: compare.blockFrames
        ))
    }

    /// Compare / Hold delay warm-up is silence at the full delay, then the
    /// input bit for bit. It must not shrink the delay and replay block 0.
    func testFloatDelayWarmUpIsSilenceThenTheExactDelayedInput() {
        for (blocks, blockFrames, delay) in [(4, 64, 100), (3, 64, 0), (5, 32, 32), (6, 16, 1)] {
            let frames = blocks * blockFrames
            var input = [Float](repeating: 0, count: frames * 2)
            for i in 0..<frames {
                input[2 * i] = Float(i + 1)
                input[2 * i + 1] = -Float(i + 1)
            }
            var output = [Float](repeating: .nan, count: frames * 2)
            quantap_float_delay_probe(input, &output, Int32(blocks), Int32(blockFrames), Int32(delay))
            for j in 0..<frames {
                let want: Float = j >= delay ? Float(j - delay + 1) : 0
                XCTAssertEqual(output[2 * j], want, "delay \(delay) frame \(j) L")
                XCTAssertEqual(output[2 * j + 1], -want, "delay \(delay) frame \(j) R")
            }
        }
    }

    func testWordDelayWarmUpIsSilenceThenTheExactDelayedWords() {
        let blocks = 4
        let blockFrames = 32
        let delay = 10
        let frames = blocks * blockFrames
        var input = [Int32](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            input[2 * i] = Int32(i + 1)
            input[2 * i + 1] = -Int32((i + 1) << 8)
        }
        var output = [Int32](repeating: 99, count: frames * 2)
        input.withUnsafeBufferPointer { inBuf in
            output.withUnsafeMutableBufferPointer { outBuf in
                quantap_word_delay_probe(inBuf.baseAddress, outBuf.baseAddress, Int32(blocks), Int32(blockFrames), Int32(delay))
            }
        }
        for j in 0..<frames {
            let want: Int32 = j >= delay ? Int32(j - delay + 1) : 0
            XCTAssertEqual(output[2 * j], want, "delay \(delay) frame \(j) L")
            XCTAssertEqual(output[2 * j + 1], j >= delay ? -Int32(want << 8) : 0, "delay \(delay) frame \(j) R")
        }
    }

    func testCppDSPRunStereoPublishRateHoldDelayAndCompareChrome() {
        let taps = DSPSincKernel.TapLength.allowed[0]
        guard let live = DSPLivePipeline(
                  phase: .minimum,
                  filterLength: taps,
                  multiplier: 2,
                  sampleRate: StreamFormat.cdRate,
                  blockFrames: 64
              ), let compare = DSPLivePipeline(cloning: live),
              let run = quantap_dsp_run_create() else {
            return XCTFail("setup failed")
        }
        defer { quantap_dsp_run_destroy(run) }

        quantap_dsp_run_set_hold_delay(run, 12)
        quantap_dsp_run_set_compare(run, compare.blockHandle, 8, 64, 1)

        var irL = [Double](repeating: 0, count: 8)
        var irR = [Double](repeating: 0, count: 8)
        irL[0] = 1.0
        irR[0] = 0.25
        let stereoDesign = DSPToneDesign(
            curve: .default,
            sampleRate: StreamFormat.dvdRate,
            sections: [],
            sosCoeffs: [],
            graphicIR: irL,
            graphicIRR: irR,
            trimGain: 1.0,
            bypass: false,
            kindLabel: "Convolution"
        )
        stereoDesign.withToneBlob { blobPtr in
            XCTAssertEqual(blobPtr.pointee.nTaps, 8)
            XCTAssertEqual(blobPtr.pointee.irR?[0], 0.25, "stereo IR must reach C++ as irR")
            quantap_dsp_run_publish_rate(run, StreamFormat.dvdRate, nil, 0, blobPtr)
        }
        live.notePublishedRate(stereoDesign)
        XCTAssertEqual(live.sampleRate, StreamFormat.dvdRate)

        let inRing = PCMRingBuffer(format: .dspIngress(sampleRate: StreamFormat.dvdRate))
        let outRing = PCMRingBuffer(format: StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2))
        quantap_dsp_run_start(run, live.blockHandle, inRing.rawRingPointer(), outRing.rawRingPointer())
        quantap_dsp_run_set_hold_delay(run, 16)
        quantap_dsp_run_request_stop(run)
        quantap_dsp_run_join(run)
    }
}

extension DSPLaneBlendTests {
    func testBlendInPlaceOverEitherLaneMatchesTheOutOfPlaceResult() {
        for bits in [Int32(24), Int32(32)] {
            let frames: Int32 = 48
            let fade: Int32 = 20
            let a = ramp(frames: Int(frames), base: 123_456, step: 987)
            let b = ramp(frames: Int(frames), base: -654_321, step: 1_234)
            let (reference, _) = blend(outgoing: a, incoming: b, frames: frames, fadeFrames: fade, bits: bits, seed: UInt32(3))

            var overOutgoing = pack(a, bits: bits)
            let bBytes = pack(b, bits: bits)
            var d1 = freshDither(UInt32(3))
            overOutgoing.withUnsafeMutableBufferPointer { po in
                bBytes.withUnsafeBufferPointer { pb in
                    quantap_dsp_lane_blend(UnsafePointer(po.baseAddress!), pb.baseAddress, frames, fade, bits, &d1, po.baseAddress)
                }
            }
            XCTAssertEqual(unpack(overOutgoing, bits: bits), reference, "in place over outgoing, bits=\(bits)")

            var overIncoming = pack(b, bits: bits)
            let aBytes = pack(a, bits: bits)
            var d2 = freshDither(UInt32(3))
            overIncoming.withUnsafeMutableBufferPointer { po in
                aBytes.withUnsafeBufferPointer { pa in
                    quantap_dsp_lane_blend(pa.baseAddress, UnsafePointer(po.baseAddress!), frames, fade, bits, &d2, po.baseAddress)
                }
            }
            XCTAssertEqual(unpack(overIncoming, bits: bits), reference, "in place over incoming, bits=\(bits)")
        }
    }

    func testCallerCapsTheFadeAndBlendUsesTheLengthItIsGiven() {
        XCTAssertEqual(quantap_dsp_lane_fade_frames(176_400, Int32(16)), Int32(16))
        for bits in [Int32(24), Int32(32)] {
            let frames: Int32 = 16
            let a = ramp(frames: Int(frames), base: 0, step: 0)
            let b = ramp(frames: Int(frames), base: 160_000, step: 0)
            let capped = quantap_dsp_lane_fade_frames(176_400, frames)
            let (out, _) = blend(outgoing: a, incoming: b, frames: frames, fadeFrames: capped, bits: bits)
            XCTAssertEqual(out[Int(frames - Int32(1)) * 2], b[0], "capped fade ends on incoming, bits=\(bits)")
            XCTAssertEqual(out[Int(frames - Int32(1)) * 2 + 1], b[1])

            let longFade: Int32 = 1_000
            let (mid, _) = blend(outgoing: a, incoming: b, frames: frames, fadeFrames: longFade, bits: bits)
            let wLast = quantap_dsp_lane_incoming_weight(frames - Int32(1), longFade)
            XCTAssertLessThan(wLast, 1.0, "blend does not recap a longer fade")
            XCTAssertEqual(Double(mid[Int(frames - Int32(1)) * 2]), wLast * Double(b[0]), accuracy: 1.5, "bits=\(bits)")
        }
    }
}
