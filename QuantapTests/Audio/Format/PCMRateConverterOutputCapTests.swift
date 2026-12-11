@testable import Quantap
import Testing

extension PCMRateConverterTests {
    @Test func outputCapSkipsAndStaysOnTheTimeline() {
        // 44.1 k → 768 k: 32 768 input frames are about 571 k output frames.
        let table = SRCKernelTable(inRate: StreamFormat.cdRate, outRate: 768_000)
        let stream = SRCStream(table: table)
        let n = SRCDesign.maxInputFrames
        var rng = SystemRandomNumberGenerator()
        let noise = (0..<(2 * n)).map { _ in Float.random(in: -0.5...0.5, using: &rng) }
        var out = [Double](repeating: 0, count: SRCDesign.maxOutputFrames * 2)
        let first = noise.withUnsafeBufferPointer { src in
            out.withUnsafeMutableBufferPointer { dst in
                stream.process(interleaved: src.baseAddress!, frames: n, out: dst.baseAddress!, maxOut: SRCDesign.maxOutputFrames)
            }
        }
        #expect(first == SRCDesign.maxOutputFrames)
        #expect(stream.skippedOutputFrames > 500_000)
        #expect(stream.held <= 2 * table.halfWidth + 1, "skipped input is consumed, the buffer cannot overflow")
        let second = noise.withUnsafeBufferPointer { src in
            out.withUnsafeMutableBufferPointer { dst in
                stream.process(interleaved: src.baseAddress!, frames: 1_000, out: dst.baseAddress!, maxOut: SRCDesign.maxOutputFrames)
            }
        }
        #expect(abs(Double(second) - (1_000.0 * 768_000 / StreamFormat.cdRate)) <= 2, "the next block resumes at the ratio")
        #expect(stream.producedTotal == first + second)

        // More input than one call accepts is clamped, never read past.
        let big = SRCStream(table: SRCKernelTable(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate))
        let clamped = noise.withUnsafeBufferPointer { src in
            out.withUnsafeMutableBufferPointer { dst in
                big.process(interleaved: src.baseAddress!, frames: 2 * n, out: dst.baseAddress!, maxOut: SRCDesign.maxOutputFrames)
            }
        }
        #expect(abs(Double(clamped) - ((Double(n) - Double(big.table.halfWidth) - 1) * StreamFormat.cdRate / StreamFormat.dvdRate + 1)) <= 2)
        // Guards: no frames / no room.
        let none = noise.withUnsafeBufferPointer { src in
            out.withUnsafeMutableBufferPointer { dst in
                big.process(interleaved: src.baseAddress!, frames: 0, out: dst.baseAddress!, maxOut: 10)
                    + big.process(interleaved: src.baseAddress!, frames: 10, out: dst.baseAddress!, maxOut: 0)
            }
        }
        #expect(none == 0)
    }

    @Test func converterResultsUnsupportedDesigningThenFrames() {
        let converter = PCMRateConverter()
        let n = 4_096
        let tone = (0..<n).map { Float(sin(Double($0) * 0.05)) }
        let interleaved = makeInterleaved(tone, tone)
        interleaved.withUnsafeBufferPointer { src in
            let base = src.baseAddress!
            #expect(converter.resample(interleaved: base, inFrames: n, inRate: 4_000, outRate: StreamFormat.cdRate) == .unsupported)
            #expect(converter.resample(interleaved: base, inFrames: n, inRate: StreamFormat.dvdRate, outRate: .nan) == .unsupported)
            #expect(converter.resample(interleaved: base, inFrames: 0, inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) == .unsupported)
            #expect(converter.designWaits == 0)
            #expect(converter.current == nil)
            #expect(converter.latencyInputFrames == 0)

            #expect(converter.resample(interleaved: base, inFrames: n, inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) == .designing)
            #expect(converter.designWaits == 1)
            converter.waitForDesign()
            let result = converter.resample(interleaved: base, inFrames: n, inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
            guard case .frames(let produced) = result else {
                Issue.record("expected frames, got \(result)")
                return
            }
            #expect(abs(Double(produced) - ((Double(n) - 261 - 1) * StreamFormat.cdRate / StreamFormat.dvdRate + 1)) <= 2, "one block minus the group delay")
            #expect(converter.latencyInputFrames == 261)
            #expect(converter.current?.table.matches(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) ?? false)
            var seen = 0
            converter.withOutput { out in
                for i in 0..<produced where out[2 * i] != 0 {
                    seen += 1
                }
            }
            #expect(seen > produced / 2)
            // Same pair again: no new design, straight to frames.
            #expect(converter.designWaits == 1)
            if case .frames(let more) = converter.resample(interleaved: base, inFrames: n, inRate: 48_000.3, outRate: 44_099.8) {
                #expect(abs(Double(more) - (Double(n) * StreamFormat.cdRate / StreamFormat.dvdRate)) <= 2, "steady state: a full block's worth")
            } else {
                Issue.record("tolerance inside 0.5 Hz is the same pair")
            }
            #expect(converter.designWaits == 1)
        }
    }

    @Test func prepareMakesTheFirstCallProduce() {
        let converter = PCMRateConverter()
        converter.prepare(inRate: StreamFormat.cdRate, outRate: 96_000)
        converter.prepare(inRate: 3_000, outRate: 96_000)
        let n = 2_048
        let tone = [Float](repeating: 0.25, count: n)
        let interleaved = makeInterleaved(tone, tone)
        interleaved.withUnsafeBufferPointer { src in
            let result = converter.resample(interleaved: src.baseAddress!, inFrames: n, inRate: StreamFormat.cdRate, outRate: 96_000)
            guard case .frames(let produced) = result else { Issue.record("\(result)"); return }
            #expect(produced > 3_000)
            #expect(converter.designWaits == 0)
            #expect(converter.latencyInputFrames == 240)
        }
    }

    @Test func ratioChangeDropsTheOldDesignAndRedesigns() {
        let converter = PCMRateConverter()
        converter.prepare(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
        let n = 1_024
        let tone = [Float](repeating: 0.5, count: n)
        let interleaved = makeInterleaved(tone, tone)
        interleaved.withUnsafeBufferPointer { src in
            let base = src.baseAddress!
            guard case .frames = converter.resample(interleaved: base, inFrames: n, inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) else {
                Issue.record("prepared pair must run")
                return
            }
            // Mix moved: the 48 → 44.1 kernel never runs on 96 kHz input.
            #expect(converter.resample(interleaved: base, inFrames: n, inRate: 96_000, outRate: StreamFormat.cdRate) == .designing)
            #expect(converter.current == nil, "stale ratio is dropped, not pitch-shifted")
            #expect(converter.resample(interleaved: base, inFrames: n, inRate: 96_000, outRate: StreamFormat.cdRate) == .designing, "one design in flight")
            converter.waitForDesign()
            guard case .frames = converter.resample(interleaved: base, inFrames: n, inRate: 96_000, outRate: StreamFormat.cdRate) else {
                Issue.record("new pair after design")
                return
            }
            #expect(converter.latencyInputFrames == 522)
            #expect(converter.designWaits == 2)
        }
    }

    @Test func resetForgetsTheStreamAndDiscardsAnInFlightDesign() {
        let converter = PCMRateConverter()
        converter.prepare(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
        let n = 1_024
        let tone = [Float](repeating: 0.5, count: n)
        let interleaved = makeInterleaved(tone, tone)
        interleaved.withUnsafeBufferPointer { src in
            let base = src.baseAddress!
            guard case .frames = converter.resample(interleaved: base, inFrames: n, inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) else {
                Issue.record("prepared pair must run")
                return
            }
            #expect(converter.current != nil)
            converter.reset()
            #expect(converter.resample(interleaved: base, inFrames: n, inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) == .designing, "history and design gone")
            #expect(converter.current == nil)
            // A design kicked before reset must not land after it.
            converter.reset()
            converter.waitForDesign()
            #expect(converter.resample(interleaved: base, inFrames: n, inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) == .designing, "stale build discarded; a fresh one is kicked")
            converter.waitForDesign()
            guard case .frames = converter.resample(interleaved: base, inFrames: n, inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) else {
                Issue.record("fresh design after reset")
                return
            }
            // prepare after reset also wins immediately.
            converter.reset()
            converter.prepare(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
            guard case .frames = converter.resample(interleaved: base, inFrames: n, inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) else {
                Issue.record("prepare posts a ready design")
                return
            }
        }
    }

    /// Little-endian `bytes`-wide word `index` of `out`, sign-extended.
    static func readWord(_ out: [UInt8], index: Int, bytes: Int) -> Int32 {
        var u: UInt32 = 0
        for b in 0..<bytes {
            u |= UInt32(out[index * bytes + b]) << UInt32(8 * b)
        }
        if bytes < 4, u & (UInt32(1) << UInt32(8 * bytes - 1)) != 0 {
            u |= ~((UInt32(1) << UInt32(8 * bytes)) - 1)
        }
        return Int32(bitPattern: u)
    }

    @Test func packGridsAndWord() {
        #expect(SRCPack.Grid.of(outBPS: 2) == SRCPack.Grid(bytes: 2, scale: 32_768, minValue: -32_768, maxValue: 32_767))
        #expect(SRCPack.Grid.of(outBPS: 3) == SRCPack.Grid(bytes: 3, scale: 8_388_608, minValue: -8_388_608, maxValue: 8_388_607))
        #expect(SRCPack.Grid.of(outBPS: 4) == SRCPack.Grid(bytes: 4, scale: 2_147_483_648, minValue: -2_147_483_648, maxValue: 2_147_483_647))
        #expect(SRCPack.Grid.of(outBPS: 1).bytes == 2, "below 16 clamps to 16")
        #expect(SRCPack.Grid.of(outBPS: 9).bytes == 4)
        #expect(SRCPack.Grid.of(outBPS: 3).scale == 8_388_608.0, "same 2^n full scale as the DSP last stage")
        #expect(SRCPack.Grid.of(outBPS: 4).scale == 2_147_483_648.0)

        let l24 = SRCPack.Grid.of(outBPS: 3)
        #expect(SRCPack.word(0.5, grid: l24, dither: 0) == 4_194_304)
        #expect(SRCPack.word(-0.5, grid: l24, dither: 0) == -4_194_304)
        #expect(SRCPack.word(1, grid: l24, dither: 0) == 8_388_607, "+1.0 clamps to the largest word")
        #expect(SRCPack.word(-1, grid: l24, dither: 0) == -8_388_608)
        #expect(SRCPack.word(3, grid: l24, dither: 0) == 8_388_607)
        #expect(SRCPack.word(-3, grid: l24, dither: 0) == -8_388_608)
        #expect(SRCPack.word(.nan, grid: l24, dither: 0) == 0, "non-finite is silence")
        #expect(SRCPack.word(.infinity, grid: l24, dither: 0) == 0)
        #expect(SRCPack.word(0.5, grid: l24, dither: .nan) == 4_194_304, "non-finite dither is ignored")
        #expect(SRCPack.word(0.5, grid: l24, dither: 0.6) == 4_194_305, "dither moves the rounding")
        #expect(SRCPack.word(0.5, grid: l24, dither: -0.6) == 4_194_303)
        #expect(SRCPack.word(0.5 + 0.3 / 8_388_608, grid: l24, dither: 0) == 4_194_304, "0.3 LSB rounds down")
        #expect(SRCPack.word(0.5 + 0.7 / 8_388_608, grid: l24, dither: 0) == 4_194_305, "0.7 LSB rounds up")
        #expect(SRCPack.word(0.5 + 0.5 / 8_388_608, grid: l24, dither: 0) == 4_194_305, "half LSB rounds away from zero")
        #expect(SRCPack.word(-0.5 - 0.5 / 8_388_608, grid: l24, dither: 0) == -4_194_305, "negative half LSB rounds away from zero")
        #expect(!(SRCDesign.sameRate(.nan, StreamFormat.cdRate)))
        #expect(!(SRCDesign.sameRate(StreamFormat.cdRate, .nan)))
        let l32 = SRCPack.Grid.of(outBPS: 4)
        #expect(SRCPack.word(0.25, grid: l32, dither: 0) == 536_870_912)
        #expect(SRCPack.word(1, grid: l32, dither: 0) == Int32.max)
        #expect(SRCPack.word(-1, grid: l32, dither: 0) == Int32.min)
        let l16 = SRCPack.Grid.of(outBPS: 2)
        #expect(SRCPack.word(-0.25, grid: l16, dither: 0) == -8_192)
        #expect(SRCPack.word(1, grid: l16, dither: 0) == 32_767)
    }

    @Test func packWritesLittleEndianWordsWithinOneLSBAndPreQuantizationPeaks() {
        let samples: [Double] = [0.5, -0.25, 0.75, -0.75, 0, 1.5]
        var dither = QuantapSRCHPTPDF(state: 0x5EED_A11D, prevL: 0, prevR: 0)
        for bps in [2, 3, 4] {
            let grid = SRCPack.Grid.of(outBPS: bps)
            var out = [UInt8](repeating: 0xAA, count: 3 * 2 * bps + 4)
            let peaks = samples.withUnsafeBufferPointer { src in
                out.withUnsafeMutableBufferPointer { dst in
                    SRCPack.pack(interleaved: src.baseAddress!, frames: 3, outBPS: bps, dither: &dither, out: dst.baseAddress!)
                }
            }
            #expect(abs((peaks.peakL) - 0.75) <= 1e-7, "left peak is |x| before the grid")
            #expect(abs((peaks.peakR) - 1.5) <= 1e-7, "right peak reports the over-full-scale input, the word clamps")
            for (i, x) in samples.enumerated() {
                let word = Double(Self.readWord(out, index: i, bytes: bps))
                let ideal = min(grid.maxValue, max(grid.minValue, x * grid.scale))
                #expect(abs(word - ideal) <= 1.0 + 1e-9, "\(bps) B sample \(i): HP-TPDF is within ±1 LSB, then one rounding")
            }
            #expect(out[3 * 2 * bps] == 0xAA, "nothing past frames × 2 × bytes")
        }
        // No frames: nothing written, zero peaks.
        var scratch = [UInt8](repeating: 7, count: 8)
        let none = samples.withUnsafeBufferPointer { src in
            scratch.withUnsafeMutableBufferPointer { dst in
                SRCPack.pack(interleaved: src.baseAddress!, frames: 0, outBPS: 3, dither: &dither, out: dst.baseAddress!)
            }
        }
        #expect(none.peakL == 0)
        #expect(none.peakR == 0)
        #expect(scratch.allSatisfy { $0 == 7 })
        // Non-finite input: silence words and a finite peak.
        let bad: [Double] = [.nan, 0.5, .infinity, -0.5]
        var out = [UInt8](repeating: 0, count: 2 * 2 * 3)
        let peaks = bad.withUnsafeBufferPointer { src in
            out.withUnsafeMutableBufferPointer { dst in
                SRCPack.pack(interleaved: src.baseAddress!, frames: 2, outBPS: 3, dither: &dither, out: dst.baseAddress!)
            }
        }
        #expect(peaks.peakL.isFinite)
        #expect(peaks.peakR.isFinite)
        #expect(abs(Self.readWord(out, index: 0, bytes: 3)) <= 1, "NaN → 0 ± dither")
        #expect(abs(Self.readWord(out, index: 2, bytes: 3)) <= 1, "∞ → 0 ± dither")
        #expect(abs(Double(Self.readWord(out, index: 1, bytes: 3)) - 4_194_304) <= 1.0)
        #expect(abs(Double(Self.readWord(out, index: 3, bytes: 3)) - -4_194_304) <= 1.0)
    }

    @Test func packDitherIsUnbiasedAndDecorrelatedBetweenChannels() {
        // A constant 0.3 LSB off the 24-bit grid: plain rounding is always
        // down (a −0.3 LSB bias); dithered rounding averages to the input.
        let frames = 40_000
        let grid = SRCPack.Grid.of(outBPS: 3)
        let xl = 0.25 + 0.3 / grid.scale
        let xr = -0.125 + 0.7 / grid.scale
        var src = [Double](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            src[2 * i] = xl
            src[2 * i + 1] = xr
        }
        var out = [UInt8](repeating: 0, count: frames * 6)
        var dither = QuantapSRCHPTPDF(state: 0x5C5C_2424, prevL: 0, prevR: 0)
        src.withUnsafeBufferPointer { s in
            out.withUnsafeMutableBufferPointer { d in
                _ = SRCPack.pack(interleaved: s.baseAddress!, frames: frames, outBPS: 3, dither: &dither, out: d.baseAddress!)
            }
        }
        func word(_ i: Int) -> Double {
            Double(Self.readWord(out, index: i, bytes: 3))
        }
        var sumL = 0.0
        var sumR = 0.0
        var cross = 0.0
        var distinctL = Set<Double>()
        let idealL = xl * grid.scale
        let idealR = xr * grid.scale
        for i in 0..<frames {
            let l = word(2 * i)
            let r = word(2 * i + 1)
            sumL += l - idealL
            sumR += r - idealR
            cross += (l - idealL) * (r - idealR)
            distinctL.insert(l)
            #expect(abs(l - idealL) <= 1.5)
        }
        #expect(abs((sumL / Double(frames)) - 0) <= 0.02, "mean error ≪ the −0.3 LSB rounding bias")
        #expect(abs((sumR / Double(frames)) - 0) <= 0.02)
        #expect(abs(cross / Double(frames)) < 0.05, "L/R noise decorrelated")
        #expect(distinctL.count >= 3, "the word moves: that is the dither, not a constant")
    }

    @Test func nullAndEmptyCAPIAreSilent() {
        quantap_src_table_kernel_table_destroy(nil)
        quantap_src_stream_destroy(nil)
        quantap_src_converter_destroy(nil)
        quantap_src_converter_reset(nil)
        quantap_src_converter_prepare(nil, StreamFormat.dvdRate, StreamFormat.cdRate)
        quantap_src_converter_wait(nil)
        quantap_tap_path_reset_src(nil)
        quantap_tap_path_wait_src(nil)
        #expect(quantap_src_table_stream_create(nil) == nil)
        #expect(quantap_src_stream_process(nil, nil, 4, nil, 4) == 0)
        var produced: Int32 = 7
        #expect(quantap_src_converter_resample(nil, nil, 4, StreamFormat.dvdRate, StreamFormat.cdRate, &produced) == Int32(quantapSRCResultUnsupported))
        #expect(produced == 0)
        var dither = QuantapSRCHPTPDF(state: 1, prevL: 0, prevR: 0)
        var scratch = [UInt8](repeating: 9, count: 8)
        let none = scratch.withUnsafeMutableBufferPointer { dst in
            quantap_src_pack(nil, 4, 3, &dither, dst.baseAddress!)
        }
        #expect(none.peakL == 0)
        #expect(none.peakR == 0)
        #expect(dither.state == 1, "a rejected pack does not draw")
        #expect(scratch.allSatisfy { $0 == 9 })
        quantap_src_pack_write(0x11, 1, scratch.withUnsafeMutableBufferPointer { $0.baseAddress! })
        #expect(scratch[0] == 9, "fewer than 2 bytes is not a pipe word")
    }
}
