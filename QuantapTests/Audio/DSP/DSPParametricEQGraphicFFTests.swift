import Accelerate
import CoreGraphics
@testable import Quantap
import XCTest

extension DSPParametricEQTests {
    func testGraphicFFTContract() {
        let ir = Self.graphicKernel(taps: 2_048, seed: 3)
        let g = ir.withUnsafeBufferPointer { quantap_dsp_tone_graphic_fft_create($0.baseAddress!, 2_048, 4_096) }
        XCTAssertNotNil(g)
        defer { quantap_dsp_tone_graphic_fft_destroy(g) }
        XCTAssertEqual(quantap_dsp_tone_graphic_fft_taps(g), 2_048)
        XCTAssertEqual(quantap_dsp_tone_graphic_fft_block_frames(g), 4_096)
        XCTAssertEqual(quantap_dsp_tone_graphic_fft_size(g), 8_192, "next power of two ≥ 4096 + 2047")
        let small = ir.withUnsafeBufferPointer { quantap_dsp_tone_graphic_fft_create($0.baseAddress!, 2_048, 64) }
        XCTAssertEqual(quantap_dsp_tone_graphic_fft_size(small), 4_096, "64 + 2047 → 4096")
        quantap_dsp_tone_graphic_fft_destroy(small)
        let one = [1.0].withUnsafeBufferPointer { quantap_dsp_tone_graphic_fft_create($0.baseAddress!, 1, 4_096) }
        XCTAssertEqual(quantap_dsp_tone_graphic_fft_size(one), 4_096)
        quantap_dsp_tone_graphic_fft_destroy(one)

        ir.withUnsafeBufferPointer { irBuf in
            XCTAssertNil(quantap_dsp_tone_graphic_fft_create(irBuf.baseAddress!, 0, 4_096))
            XCTAssertNil(quantap_dsp_tone_graphic_fft_create(irBuf.baseAddress!, -3, 4_096))
            XCTAssertNil(quantap_dsp_tone_graphic_fft_create(irBuf.baseAddress!, 2_048, 0))
            XCTAssertNotEqual(quantap_dsp_tone_graphic_fft_load(g, irBuf.baseAddress!, 2_048), 0, "same tap count reloads in place")
            XCTAssertEqual(quantap_dsp_tone_graphic_fft_load(g, irBuf.baseAddress!, 2_047), 0, "other tap count is refused")
            XCTAssertEqual(quantap_dsp_tone_graphic_fft_load(nil, irBuf.baseAddress!, 2_048), 0)
        }
        XCTAssertEqual(quantap_dsp_tone_graphic_fft_taps(nil), 0)
        XCTAssertEqual(quantap_dsp_tone_graphic_fft_block_frames(nil), 0)
        XCTAssertEqual(quantap_dsp_tone_graphic_fft_size(nil), 0)
        quantap_dsp_tone_graphic_fft_reset(nil)
        quantap_dsp_tone_graphic_fft_destroy(nil)

        var l = [Double](repeating: 0.9, count: 4_096)
        var r = l
        l.withUnsafeMutableBufferPointer { lp in
            r.withUnsafeMutableBufferPointer { rp in
                quantap_dsp_tone_graphic_fft_process(g, lp.baseAddress!, rp.baseAddress!, 4_096)
            }
        }
        var impulseL = [Double](repeating: 0, count: 64)
        var impulseR = impulseL
        impulseL[0] = 1
        impulseR[0] = 1
        impulseL.withUnsafeMutableBufferPointer { lp in
            impulseR.withUnsafeMutableBufferPointer { rp in
                quantap_dsp_tone_graphic_fft_process(g, lp.baseAddress!, rp.baseAddress!, 64)
            }
        }
        XCTAssertGreaterThan(abs(impulseL[1] - ir[1]), 1e-6, "tail of the loud block still rings")

        quantap_dsp_tone_graphic_fft_reset(g)
        var coldL = [Double](repeating: 0, count: 64)
        var coldR = coldL
        coldL[0] = 1
        coldR[0] = 1
        coldL.withUnsafeMutableBufferPointer { lp in
            coldR.withUnsafeMutableBufferPointer { rp in
                quantap_dsp_tone_graphic_fft_process(g, lp.baseAddress!, rp.baseAddress!, 64)
            }
        }
        for i in 0..<64 {
            XCTAssertEqual(coldL[i], ir[i], accuracy: 1e-12, "L[\(i)]")
            XCTAssertEqual(coldR[i], ir[i], accuracy: 1e-12, "R[\(i)]")
        }

        let halfIR = ir.map { $0 * 0.5 }
        XCTAssertNotEqual(halfIR.withUnsafeBufferPointer { quantap_dsp_tone_graphic_fft_load(g, $0.baseAddress!, 2_048) }, 0)
        quantap_dsp_tone_graphic_fft_reset(g)
        var reloadL = [Double](repeating: 0, count: 64)
        var reloadR = reloadL
        reloadL[0] = 1
        reloadR[0] = 1
        reloadL.withUnsafeMutableBufferPointer { lp in
            reloadR.withUnsafeMutableBufferPointer { rp in
                quantap_dsp_tone_graphic_fft_process(g, lp.baseAddress!, rp.baseAddress!, 64)
            }
        }
        for i in 0..<64 {
            XCTAssertEqual(reloadL[i], halfIR[i], accuracy: 1e-12, "L[\(i)]")
            XCTAssertEqual(reloadR[i], halfIR[i], accuracy: 1e-12, "R[\(i)]")
        }

        var keep = [Double](repeating: 0.5, count: 8)
        keep.withUnsafeMutableBufferPointer { kp in
            quantap_dsp_tone_graphic_fft_process(g, kp.baseAddress!, kp.baseAddress!, 0)
            quantap_dsp_tone_graphic_fft_process(nil, kp.baseAddress!, kp.baseAddress!, 8)
        }
        XCTAssertEqual(keep, [Double](repeating: 0.5, count: 8))
    }

    func testLoopPressureIgnoresStartupThenFlagsOverflow() {
        XCTAssertFalse(quantap_dsp_loop_pressure_is_pressed(1.2, 3, 4, 1, 0.1, 1.9, 2) != 0, "First DSP blocks / FIR fill")
        XCTAssertTrue(quantap_dsp_loop_pressure_is_pressed(0.2, 20, 1, 1, 0.2, 0.1, 2) != 0)
        XCTAssertFalse(
            quantap_dsp_loop_pressure_is_pressed(
                0.45,
                40,
                54,
                1,
                8,
                0.1,
                8
            ) != 0,
            "Stale design-time DSP-in drops must not orange a 45% session"
        )
        XCTAssertTrue(quantap_dsp_loop_pressure_is_pressed(0.9, 20, 0, 0, 0, 0.1, 2) != 0)
        XCTAssertTrue(quantap_dsp_loop_pressure_is_pressed(0.2, 20, 0, 0, 0, 1.4, 2) != 0, "DSP-in filling toward the cap")
        XCTAssertFalse(quantap_dsp_loop_pressure_is_pressed(0.4, 40, 0, 0, 0, 0.2, 2) != 0)
    }

    func testStarveGapIgnoresPollStartupAndHealthyRefill() {
        let budget = DSPLive.blockBudgetNs(tapRate: StreamFormat.cdRate, blockFrames: 4_096)
        XCTAssertEqual(budget / 1_000_000, 92.88, accuracy: 0.05)
        var health = DSPLoopHealth()
        health.running = true
        health.blocks = 40
        XCTAssertEqual(health.overloadLabel, "in budget", "Poll ticks must not appear as wait")
        health.overBudgetBlocks = 111
        health.overflowDrops = 54
        XCTAssertEqual(health.overloadLabel, "over budget 111 blocks · DSP-in drop 54")
        health.starvedBlocks = 2
        XCTAssertEqual(health.overloadLabel, "over budget 111 blocks · DSP-in drop 54 · wait 2 blocks")
    }

    func testLoopLoadWarnIgnoresHoldSpikeAndLatchesOnEMA() {
        let budget = DSPLive.blockBudgetNs(tapRate: StreamFormat.cdRate)
        let liveNs = UInt64(budget * 0.40)
        let holdNs = UInt64(budget * 0.60)
        XCTAssertEqual(DSPLoopLoadWarn.liveUsage(totalNs: liveNs &+ holdNs, holdNs: holdNs, budgetNs: budget), 0.40, accuracy: 0.02)
        XCTAssertGreaterThan(
            min(Double(liveNs &+ holdNs) / budget, 16),
            DSPLoopLoadWarn.fireAt,
            "Hold-inclusive usage is the Session spam case"
        )

        var fire = false
        var warned = false
        (fire, warned) = DSPLoopLoadWarn.nextWarnState(usageEMA: 0.45, blocks: 20, warned: false)
        XCTAssertFalse(fire, "Hold-only spike must not log when EMA is the live path")
        XCTAssertFalse(warned)

        (fire, warned) = DSPLoopLoadWarn.nextWarnState(usageEMA: 0.90, blocks: 3, warned: false)
        XCTAssertFalse(fire, "FIR fill")

        (fire, warned) = DSPLoopLoadWarn.nextWarnState(usageEMA: 0.90, blocks: 20, warned: false)
        XCTAssertTrue(fire)
        XCTAssertTrue(warned)
        (fire, warned) = DSPLoopLoadWarn.nextWarnState(usageEMA: 0.90, blocks: 21, warned: warned)
        XCTAssertFalse(fire, "latched")
        (fire, warned) = DSPLoopLoadWarn.nextWarnState(usageEMA: 0.40, blocks: 22, warned: warned)
        XCTAssertFalse(fire)
        XCTAssertFalse(warned)
        (fire, warned) = DSPLoopLoadWarn.nextWarnState(usageEMA: 0.90, blocks: 23, warned: warned)
        XCTAssertTrue(fire)
    }
}

extension DSPParametricEQTests {
    func testToneABBypassKeepsSOSOnContinuousSine() {
        guard let always = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 2,
            sampleRate: StreamFormat.cdRate,
            blockFrames: 256
        ), let ab = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 2,
            sampleRate: StreamFormat.cdRate,
            blockFrames: 256
        ) else {
            return XCTFail("pipeline")
        }
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 2)
        always.adoptTone(curve)
        ab.adoptTone(curve)
        always.resetRuntime()
        ab.resetRuntime()

        let frames = 256
        var packed = [UInt8](repeating: 0, count: always.packedBytes)
        var toneAlways = [Float](repeating: 0, count: frames * 2)
        var toneAB = [Float](repeating: 0, count: frames * 2)
        let omega = 2 * Double.pi * 1_000 / StreamFormat.cdRate
        // Bypass for blocks 4…7, wet again from 8; the 20 ms A/B fade
        // (882 frames ≈ 3.5 blocks) has finished by block 12.
        for block in 0..<13 {
            var src = [Float](repeating: 0, count: frames * 2)
            for i in 0..<frames {
                let x = Float(0.1 * sin(omega * Double(block * frames + i)))
                src[i * 2] = x
                src[i * 2 + 1] = x
            }
            let bypass = block >= 4 && block < 8
            let words = DSPLiveWordFixtures.words(fromFloat: src, frames: frames)
            words.withUnsafeBufferPointer { s in
                packed.withUnsafeMutableBufferPointer { d in
                    toneAlways.withUnsafeMutableBufferPointer { t in
                        _ = always.processWords(s.baseAddress!, packed24: d.baseAddress!, toneTap: t.baseAddress!)
                    }
                    toneAB.withUnsafeMutableBufferPointer { t in
                        _ = ab.processWords(s.baseAddress!, packed24: d.baseAddress!, toneTap: t.baseAddress!, toneABBypass: bypass)
                    }
                }
            }
        }
        XCTAssertEqual(toneAB[20], toneAlways[20], accuracy: 1e-5)
        XCTAssertEqual(toneAB[40], toneAlways[40], accuracy: 1e-5)
    }

    func testGraphicVdspMatchesScalar() {
        let taps = 64
        var ir = [Double](repeating: 0, count: taps)
        ir[0] = 1
        ir[1] = 0.25
        ir[3] = -0.125
        ir[8] = 0.05
        let frames = 256
        var src = [Double](repeating: 0, count: frames)
        for i in 0..<frames {
            src[i] = 0.02 * sin(Double(i) * 0.07) + (i == 10 ? 0.5 : 0)
        }
        var scalarL = src
        var scalarR = src
        var circL = [Double](repeating: 0, count: taps)
        var circR = [Double](repeating: 0, count: taps)
        var write: Int32 = 0
        ir.withUnsafeBufferPointer { irBuf in
            circL.withUnsafeMutableBufferPointer { hl in
                circR.withUnsafeMutableBufferPointer { hr in
                    scalarL.withUnsafeMutableBufferPointer { l in
                        scalarR.withUnsafeMutableBufferPointer { r in
                            quantap_dsp_tone_eq_process_graphic_scalar(
                                irBuf.baseAddress!,
                                Int32(taps),
                                hl.baseAddress!,
                                hr.baseAddress!,
                                &write,
                                l.baseAddress!,
                                r.baseAddress!,
                                Int32(frames)
                            )
                        }
                    }
                }
            }
        }
        var convL = src
        var convR = src
        var histL = [Double](repeating: 0, count: taps - 1)
        var histR = [Double](repeating: 0, count: taps - 1)
        var workL = [Double](repeating: 0, count: taps - 1 + frames)
        var workR = [Double](repeating: 0, count: taps - 1 + frames)
        ir.withUnsafeBufferPointer { irBuf in
            histL.withUnsafeMutableBufferPointer { hl in
                workL.withUnsafeMutableBufferPointer { wl in
                    convL.withUnsafeMutableBufferPointer { l in
                        quantap_dsp_tone_eq_process_graphic(
                            irBuf.baseAddress!,
                            Int32(taps),
                            hl.baseAddress!,
                            wl.baseAddress!,
                            l.baseAddress!,
                            Int32(frames)
                        )
                    }
                }
            }
            histR.withUnsafeMutableBufferPointer { hr in
                workR.withUnsafeMutableBufferPointer { wr in
                    convR.withUnsafeMutableBufferPointer { r in
                        quantap_dsp_tone_eq_process_graphic(
                            irBuf.baseAddress!,
                            Int32(taps),
                            hr.baseAddress!,
                            wr.baseAddress!,
                            r.baseAddress!,
                            Int32(frames)
                        )
                    }
                }
            }
        }
        for i in 0..<frames {
            XCTAssertEqual(convL[i], scalarL[i], accuracy: 1e-9, "L[\(i)]")
            XCTAssertEqual(convR[i], scalarR[i], accuracy: 1e-9, "R[\(i)]")
        }
    }

    static func graphicKernel(taps: Int, seed: UInt64) -> [Double] {
        var rng = SplitMix64(seed: seed)
        var ir = [Double](repeating: 0, count: taps)
        for i in 0..<taps {
            ir[i] = i == 0 ? 1 : 0.3 * rng.nextUnit() * pow(0.997, Double(i))
        }
        return ir
    }

    static func graphicSignal(count: Int, seed: UInt64, scale: Double) -> [Double] {
        var rng = SplitMix64(seed: seed)
        var x = [Double](repeating: 0, count: count)
        for i in 0..<count {
            x[i] = scale * (0.5 * rng.nextUnit() + 0.3 * sin(Double(i) * 0.013))
        }
        if count > 10 { x[10] = 0.99 * scale }
        return x
    }

    static func scalarGraphic(ir: [Double], left: [Double], right: [Double]) -> ([Double], [Double]) {
        let taps = ir.count
        var l = left
        var r = right
        var histL = [Double](repeating: 0, count: taps)
        var histR = [Double](repeating: 0, count: taps)
        var write: Int32 = 0
        ir.withUnsafeBufferPointer { irBuf in
            histL.withUnsafeMutableBufferPointer { hl in
                histR.withUnsafeMutableBufferPointer { hr in
                    l.withUnsafeMutableBufferPointer { lp in
                        r.withUnsafeMutableBufferPointer { rp in
                            quantap_dsp_tone_eq_process_graphic_scalar(
                                irBuf.baseAddress!,
                                Int32(taps),
                                hl.baseAddress!,
                                hr.baseAddress!,
                                &write,
                                lp.baseAddress!,
                                rp.baseAddress!,
                                Int32(left.count)
                            )
                        }
                    }
                }
            }
        }
        return (l, r)
    }

    static func fftGraphicWorstDelta(
        taps: Int,
        block: Int,
        chunks: [Int],
        total: Int
    ) -> Double {
        let ir = graphicKernel(taps: taps, seed: UInt64(7 + taps))
        let srcL = graphicSignal(count: total, seed: 11, scale: 1)
        let srcR = graphicSignal(count: total, seed: 23, scale: -0.7)
        let (refL, refR) = scalarGraphic(ir: ir, left: srcL, right: srcR)
        var outL = srcL
        var outR = srcR
        let g = ir.withUnsafeBufferPointer { quantap_dsp_tone_graphic_fft_create($0.baseAddress!, Int32(taps), Int32(block)) }
        XCTAssertNotNil(g)
        defer { quantap_dsp_tone_graphic_fft_destroy(g) }
        var pos = 0
        var index = 0
        outL.withUnsafeMutableBufferPointer { lp in
            outR.withUnsafeMutableBufferPointer { rp in
                while pos < total {
                    let count = min(chunks[index % chunks.count], total - pos)
                    index += 1
                    quantap_dsp_tone_graphic_fft_process(g, lp.baseAddress! + pos, rp.baseAddress! + pos, Int32(count))
                    pos += count
                }
            }
        }
        var worst = 0.0
        for i in 0..<total {
            worst = max(worst, abs(outL[i] - refL[i]), abs(outR[i] - refR[i]))
        }
        return worst
    }

    func testGraphicFFTMatchesScalarAcrossEveryChunkPattern() {
        let cases: [(taps: Int, block: Int, chunks: [Int], total: Int)] = [
            (2_048, 4_096, [4_096], 4_096 * 6),
            (2_048, 4_096, [7, 100, 2_047, 2_048, 4_096, 1], 30_000),
            (2_048, 4_096, [9_000, 4_097, 8_192], 40_000),
            (2_048, 64, [64, 3, 1_000], 12_000),
            (2, 4_096, [1, 2, 4_096, 5], 9_000),
            (1, 4_096, [3, 4_096, 5_000], 9_000),
            (33, 128, [1, 127, 128, 129, 300], 5_000),
            (2_047, 4_096, [2_046, 2_047, 2_048], 20_000),
        ]
        for c in cases {
            let worst = Self.fftGraphicWorstDelta(taps: c.taps, block: c.block, chunks: c.chunks, total: c.total)
            XCTAssertLessThan(worst, 1e-9, "taps \(c.taps) block \(c.block) chunks \(c.chunks)")
        }
    }

    func testGraphicFFTSingleTapIsAGain() {
        let ir = [0.37]
        let g = ir.withUnsafeBufferPointer { quantap_dsp_tone_graphic_fft_create($0.baseAddress!, 1, 4_096) }
        defer { quantap_dsp_tone_graphic_fft_destroy(g) }
        var l = Self.graphicSignal(count: 5_000, seed: 1, scale: 1)
        var r = Self.graphicSignal(count: 5_000, seed: 2, scale: 1)
        var expectL = l
        var expectR = r
        var gain = 0.37
        vDSP_vsmulD(expectL, 1, &gain, &expectL, 1, 5_000)
        vDSP_vsmulD(expectR, 1, &gain, &expectR, 1, 5_000)
        l.withUnsafeMutableBufferPointer { lp in
            r.withUnsafeMutableBufferPointer { rp in
                quantap_dsp_tone_graphic_fft_process(g, lp.baseAddress!, rp.baseAddress!, 5_000)
            }
        }
        XCTAssertEqual(l, expectL)
        XCTAssertEqual(r, expectR)
        XCTAssertEqual(quantap_dsp_tone_graphic_fft_taps(g), 1)
    }
}
