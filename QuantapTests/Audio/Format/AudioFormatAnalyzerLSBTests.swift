@testable import Quantap
import Testing

/// LSB vote and PCM-trace dumps on the live C entries.
/// Separate from goldens so grid/depth locks stay in `AudioFormatAnalyzerGoldenTests`.
struct AudioFormatAnalyzerLSBTests {
    @Test func vectorLSBMatchesRecoveredInt24On16Grid() {
        let codes: [Int16] = [
            -12_345, -8_000, -256, 1, 2, 128, 256, 1_000, 12_345, 20_000,
            100, 200, 300, 400, 500, 600, 700, 800, 900, 1_100,
        ]
        let buf = codes.map { floatFromI16($0) }
        for f in buf {
            #expect(AudioFormatAnalyzer.recoveredInt24(f) & 0xFF == 0)
        }
        let result = probe(buf)
        #expect(result.verdict == .onGrid)
        #expect(result.padMaterialStrays == 0)
        #expect(result.padZeros == result.padConsidered)
        #expect(result.tapBitDepth == 16)
    }

    @Test func vectorLSBSeesOddIndexMaterial() {
        let n = 1_024
        var buf = [Float](repeating: 0, count: n)
        for i in 0..<n {
            if i % 2 == 0 {
                buf[i] = floatFromI16(1_000)
            } else {
                buf[i] = floatFromI24((1_000 << 8) | 0x30)
            }
        }
        let result = probe(buf, maxSamples: n)
        #expect(result.verdict == .onGrid)
        #expect(result.samples == n)
        #expect(result.padMaterialStrays == n / 2)
        #expect(result.padZeros == n / 2)
        #expect(result.tapBitDepth == 24)
        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        #expect(depth == .perfect24)
    }

    @Test func largeBufferClean16AndVolumeKeepVerdicts() {
        let n = 2_048
        let clean = [Float](repeating: floatFromI16(12_345), count: n)
        let cleanProbe = probe(clean, maxSamples: n)
        #expect(cleanProbe.verdict == .onGrid)
        #expect(cleanProbe.padRate == 1)
        #expect(cleanProbe.padMaterialStrays == 0)
        #expect(cleanProbe.tapBitDepth == 16)
        #expect(cleanProbe.samples == n)

        let scaled = floatFromI16(12_345) * 0.7022
        let volume = [Float](repeating: scaled, count: n)
        let volumeProbe = probe(volume, maxSamples: n)
        #expect(volumeProbe.verdict == .offGrid)
        #expect(volumeProbe.tapBitDepth == 24)
        #expect(volumeProbe.padConsidered == 0)
    }

    @Test func largeBufferNative24StaysDepth24() {
        let n = 1_024
        let word: Int32 = 0x00_1234
        TapProbeFixtures.assertFeedAndVoteGridLSB(word: word, material: 1, zeros: 0)
        let buf = [Float](repeating: floatFromI24(word), count: n)
        let result = probe(buf, maxSamples: n)
        #expect(result.verdict == .onGrid)
        #expect(result.padMaterialStrays == n)
        #expect(result.tapBitDepth == 24)
        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        #expect(depth == .perfect24)
    }

    @Test func interleavedStrideLSBUsesEveryFrame() {
        // stride 2: left = pad-00 16, right = material 24. Must see the right channel.
        let frames = 64
        var interleaved = [Float](repeating: 0, count: frames * 2)
        for f in 0..<frames {
            interleaved[f * 2] = floatFromI16(1_000)
            interleaved[f * 2 + 1] = floatFromI24((1_000 << 8) | 0x40)
        }
        let left = interleaved.withUnsafeBufferPointer { ptr in
            AudioFormatAnalyzer(maxSamples: frames).probe(
                buffer: ptr.baseAddress!, stride: 2, count: frames
            )
        }
        #expect(left.verdict == .onGrid)
        #expect(left.padMaterialStrays == 0)
        #expect(left.tapBitDepth == 16)

        let right = interleaved.withUnsafeBufferPointer { ptr in
            AudioFormatAnalyzer(maxSamples: frames).probe(
                buffer: ptr.baseAddress! + 1, stride: 2, count: frames
            )
        }
        #expect(right.verdict == .onGrid)
        #expect(right.padMaterialStrays == frames)
        #expect(right.tapBitDepth == 24)
    }

    @Test func collectWorstMissesFromProbeKeepsTheHotFrame() throws {
        let clean = floatFromI16(1_000)
        var buf = [Float](repeating: clean, count: 64)
        // 0.87 × this word is exact code 222720 (residual 0); the miss walk skips it.
        buf[17] = clean * 0.7022
        let analyzer = AudioFormatAnalyzer(maxSamples: 64)
        _ = TapProbeFixtures.probe(buf, analyzer: analyzer)

        var bestE = [Double](repeating: -1, count: 5)
        var bestF = [Float](repeating: 0, count: 5)
        var bestW = [Int32](repeating: 0, count: 5)
        var bestFr = [Int](repeating: -1, count: 5)
        var bestCh = [Int](repeating: -1, count: 5)
        buf.withUnsafeBufferPointer { ptr in
            analyzer.collectWorstMisses(
                floats: ptr.baseAddress!,
                stride: 1,
                count: buf.count,
                planar: true,
                channel: 0,
                channels: 1,
                bestF: &bestF,
                bestW: &bestW,
                bestE: &bestE,
                bestFr: &bestFr,
                bestCh: &bestCh
            )
        }
        let hotIndex = try #require(bestE.indices.max { bestE[$0] < bestE[$1] })
        #expect(bestFr[hotIndex] == 17)
        #expect(bestCh[hotIndex] == 0)
        #expect(bestF[hotIndex] == buf[17])
        #expect(bestE[hotIndex] > 0)
        for index in bestE.indices where index != hotIndex {
            #expect(bestE[hotIndex] > bestE[index])
        }
    }

    @Test func collectWorstMaterialLSBFromProbeLocksMaterialBytes() {
        let n = 32
        var buf = [Float](repeating: floatFromI16(1_000), count: n)
        let placed: [(Int, Int32)] = [
            (3, (1_000 << 8) | 0x10),
            (8, (1_000 << 8) | 0x70),
            (15, (1_000 << 8) | 0x40),
        ]
        for (index, word) in placed {
            buf[index] = floatFromI24(word)
        }
        let analyzer = AudioFormatAnalyzer(maxSamples: n)
        _ = TapProbeFixtures.probe(buf, analyzer: analyzer)

        var bestLSB = [Int](repeating: 0, count: 5)
        var bestF = [Float](repeating: 0, count: 5)
        var bestW = [Int32](repeating: 0, count: 5)
        var bestE = [Double](repeating: -1, count: 5)
        var bestFr = [Int](repeating: -1, count: 5)
        var bestCh = [Int](repeating: -1, count: 5)
        buf.withUnsafeBufferPointer { ptr in
            analyzer.collectWorstMaterialLSBFromLastProbe(
                floats: ptr.baseAddress!,
                stride: 1,
                count: n,
                planar: true,
                channel: 2,
                channels: 1,
                bestF: &bestF,
                bestW: &bestW,
                bestE: &bestE,
                bestFr: &bestFr,
                bestCh: &bestCh,
                bestLSB: &bestLSB
            )
        }
        let kept = zip(bestLSB, bestFr).filter { $0.0 != 0 }
        #expect(kept.map(\.0).sorted(by: >) == [0x70, 0x40, 0x10])
        #expect(kept.map(\.1).sorted() == [3, 8, 15])
        #expect(bestLSB.filter { $0 == 0 }.count == 2)
        for i in 0..<5 where bestLSB[i] != 0 {
            #expect(bestCh[i] == 2)
            #expect(bestW[i] == quantap_tap_recovered_int24(bestF[i]))
            #expect(bestE[i] == Double(quantap_tap_float_residual(bestF[i], AudioFormatAnalyzer.scale24)))
        }
    }

    @Test func lSBZeroStatsLocksTheMixedWindow() {
        let n = 1_024
        var fixed = [Int32](repeating: 0, count: n)
        var residual = [Float](repeating: 0, count: n)
        for i in 0..<n {
            switch i % 8 {
            case 0:
                residual[i] = 0.01
                fixed[i] = Int32(1_000) << 8
            case 1:
                residual[i] = 0.50
                fixed[i] = (Int32(1_000) << 8) | 0x30
            case 2:
                residual[i] = 0.01
                fixed[i] = 40
            case 3:
                residual[i] = 0.01
                fixed[i] = (Int32(1_000) << 8) | 1
            case 4:
                residual[i] = 0.01
                fixed[i] = (Int32(1_000) << 8) | 0xFD
            case 5:
                residual[i] = Float.nan
                fixed[i] = (Int32(2_000) << 8) | 0x40
            case 6:
                residual[i] = AudioFormatAnalyzer.maxMeanResidual
                fixed[i] = (Int32(1_000) << 8) | 0x20
            default:
                residual[i] = 0.01
                fixed[i] = (Int32(1_000 + (i % 200)) << 8) | Int32(0x10 + (i % 0x70))
            }
        }
        var shellBins = [Int](repeating: -1, count: 256)
        var rawBins = [Int](repeating: -1, count: 256)
        let shell = shellBins.withUnsafeMutableBufferPointer { bins in
            fixed.withUnsafeBufferPointer { f in
                residual.withUnsafeBufferPointer { r in
                    AudioFormatAnalyzer.lsbZeroStats(
                        fixed: f.baseAddress!,
                        residual: r.baseAddress!,
                        count: n,
                        bins256: bins.baseAddress!
                    )
                }
            }
        }
        var rawZeros = Int32(0)
        var rawMaterial = Int32(0)
        var rawConsidered = Int32(0)
        rawBins.withUnsafeMutableBufferPointer { bins in
            fixed.withUnsafeBufferPointer { f in
                residual.withUnsafeBufferPointer { r in
                    quantap_tap_lsb_zero_stats(
                        f.baseAddress!,
                        r.baseAddress!,
                        Int32(n),
                        AudioFormatAnalyzer.maxMeanResidual,
                        bins.baseAddress!,
                        &rawZeros,
                        &rawMaterial,
                        &rawConsidered
                    )
                }
            }
        }
        // Every sample is tested: near-silent and off-grid samples count too.
        #expect(shell.zeros == 128)
        #expect(shell.material == 768)
        #expect(shell.considered == 1_024)
        #expect(shell.zeros == Int(rawZeros))
        #expect(shell.material == Int(rawMaterial))
        #expect(shell.considered == Int(rawConsidered))
        #expect(shellBins == rawBins)
        var expect = [Int](repeating: 0, count: 256)
        let filled = [
            23: 10, 31: 10, 0x20: 128, 0x28: 128, 39: 9, 47: 9, 0x30: 128,
            55: 9, 63: 9, 64: 128,
            71: 9, 79: 9, 87: 9, 95: 9, 103: 9, 111: 9, 119: 9, 127: 9,
            0xFD: 128,
        ]
        for (index, count) in filled {
            expect[index] = count
        }
        #expect(shellBins == expect)
    }

    @Test func lSBZeroStatsCountZeroAndNegativeMaterialWord() {
        var bins = [Int](repeating: -1, count: 256)
        let empty = bins.withUnsafeMutableBufferPointer { slot in
            [Int32(1)].withUnsafeBufferPointer { fixed in
                [Float(0)].withUnsafeBufferPointer { residual in
                    AudioFormatAnalyzer.lsbZeroStats(
                        fixed: fixed.baseAddress!,
                        residual: residual.baseAddress!,
                        count: 0,
                        bins256: slot.baseAddress!
                    )
                }
            }
        }
        #expect(empty.zeros == 0)
        #expect(empty.material == 0)
        #expect(empty.considered == 0)

        let fixed: [Int32] = [-300, -40, 1_000 << 8]
        let residual: [Float] = [0, 0, 0.5]
        let stats = bins.withUnsafeMutableBufferPointer { slot in
            fixed.withUnsafeBufferPointer { f in
                residual.withUnsafeBufferPointer { r in
                    AudioFormatAnalyzer.lsbZeroStats(
                        fixed: f.baseAddress!,
                        residual: r.baseAddress!,
                        count: fixed.count,
                        bins256: slot.baseAddress!
                    )
                }
            }
        }
        // Near-silent -40 and the off-grid word count as material too.
        #expect(stats.zeros == 0)
        #expect(stats.material == 3)
        #expect(stats.considered == 3)
        #expect(bins[0xD4] == 1)
        #expect(bins[0xD8] == 1)
        #expect(bins[0x00] == 1)
        #expect(bins.reduce(0, +) == 3)
    }
}
