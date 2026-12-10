@testable import Quantap
import XCTest

/// LSB vote and PCM-trace dumps on the live C entries.
/// Separate from goldens so grid/depth locks stay in `AudioFormatAnalyzerGoldenTests`.
final class AudioFormatAnalyzerLSBTests: XCTestCase {
    func testVectorLSBMatchesRecoveredInt24On16Grid() {
        let codes: [Int16] = [
            -12_345, -8_000, -256, 1, 2, 128, 256, 1_000, 12_345, 20_000,
            100, 200, 300, 400, 500, 600, 700, 800, 900, 1_100,
        ]
        let buf = codes.map { floatFromI16($0) }
        for f in buf {
            XCTAssertEqual(AudioFormatAnalyzer.recoveredInt24(f) & 0xFF, 0)
        }
        let result = probe(buf)
        XCTAssertEqual(result.verdict, .onGrid)
        XCTAssertEqual(result.padMaterialStrays, 0)
        XCTAssertEqual(result.padZeros, result.padConsidered)
        XCTAssertEqual(result.tapBitDepth, 16)
    }

    func testVectorLSBSeesOddIndexMaterial() {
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
        XCTAssertEqual(result.verdict, .onGrid)
        XCTAssertEqual(result.samples, n)
        XCTAssertEqual(result.padMaterialStrays, n / 2)
        XCTAssertEqual(result.padZeros, n / 2)
        XCTAssertEqual(result.tapBitDepth, 24)
        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        XCTAssertEqual(depth, .perfect24)
    }

    func testLargeBufferClean16AndVolumeKeepVerdicts() {
        let n = 2_048
        let clean = [Float](repeating: floatFromI16(12_345), count: n)
        let cleanProbe = probe(clean, maxSamples: n)
        XCTAssertEqual(cleanProbe.verdict, .onGrid)
        XCTAssertEqual(cleanProbe.padRate, 1)
        XCTAssertEqual(cleanProbe.padMaterialStrays, 0)
        XCTAssertEqual(cleanProbe.tapBitDepth, 16)
        XCTAssertEqual(cleanProbe.samples, n)

        let scaled = floatFromI16(12_345) * 0.7022
        let volume = [Float](repeating: scaled, count: n)
        let volumeProbe = probe(volume, maxSamples: n)
        XCTAssertEqual(volumeProbe.verdict, .offGrid)
        XCTAssertEqual(volumeProbe.tapBitDepth, 24)
        XCTAssertEqual(volumeProbe.padConsidered, 0)
    }

    func testLargeBufferNative24StaysDepth24() {
        let n = 1_024
        let word: Int32 = 0x00_1234
        TapProbeFixtures.assertFeedAndVoteGridLSB(word: word, material: 1, zeros: 0)
        let buf = [Float](repeating: floatFromI24(word), count: n)
        let result = probe(buf, maxSamples: n)
        XCTAssertEqual(result.verdict, .onGrid)
        XCTAssertEqual(result.padMaterialStrays, n)
        XCTAssertEqual(result.tapBitDepth, 24)
        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        XCTAssertEqual(depth, .perfect24)
    }

    func testInterleavedStrideLSBUsesEveryFrame() {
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
        XCTAssertEqual(left.verdict, .onGrid)
        XCTAssertEqual(left.padMaterialStrays, 0)
        XCTAssertEqual(left.tapBitDepth, 16)

        let right = interleaved.withUnsafeBufferPointer { ptr in
            AudioFormatAnalyzer(maxSamples: frames).probe(
                buffer: ptr.baseAddress! + 1, stride: 2, count: frames
            )
        }
        XCTAssertEqual(right.verdict, .onGrid)
        XCTAssertEqual(right.padMaterialStrays, frames)
        XCTAssertEqual(right.tapBitDepth, 24)
    }

    func testCollectWorstMissesFromProbeKeepsTheHotFrame() throws {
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
        let hotIndex = try XCTUnwrap(bestE.indices.max { bestE[$0] < bestE[$1] })
        XCTAssertEqual(bestFr[hotIndex], 17)
        XCTAssertEqual(bestCh[hotIndex], 0)
        XCTAssertEqual(bestF[hotIndex], buf[17])
        XCTAssertGreaterThan(bestE[hotIndex], 0)
        for index in bestE.indices where index != hotIndex {
            XCTAssertGreaterThan(bestE[hotIndex], bestE[index])
        }
    }

    func testCollectWorstMaterialLSBFromProbeLocksMaterialBytes() {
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
        XCTAssertEqual(kept.map(\.0).sorted(by: >), [0x70, 0x40, 0x10])
        XCTAssertEqual(kept.map(\.1).sorted(), [3, 8, 15])
        XCTAssertEqual(bestLSB.filter { $0 == 0 }.count, 2)
        for i in 0..<5 where bestLSB[i] != 0 {
            XCTAssertEqual(bestCh[i], 2)
            XCTAssertEqual(bestW[i], quantap_tap_recovered_int24(bestF[i]))
            XCTAssertEqual(bestE[i], Double(quantap_tap_float_residual(bestF[i], AudioFormatAnalyzer.scale24)))
        }
    }

    func testLSBZeroStatsLocksTheMixedWindow() {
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
        XCTAssertEqual(shell.zeros, 128)
        XCTAssertEqual(shell.material, 768)
        XCTAssertEqual(shell.considered, 1_024)
        XCTAssertEqual(shell.zeros, Int(rawZeros))
        XCTAssertEqual(shell.material, Int(rawMaterial))
        XCTAssertEqual(shell.considered, Int(rawConsidered))
        XCTAssertEqual(shellBins, rawBins)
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
        XCTAssertEqual(shellBins, expect)
    }

    func testLSBZeroStatsCountZeroAndNegativeMaterialWord() {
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
        XCTAssertEqual(empty.zeros, 0)
        XCTAssertEqual(empty.material, 0)
        XCTAssertEqual(empty.considered, 0)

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
        XCTAssertEqual(stats.zeros, 0)
        XCTAssertEqual(stats.material, 3)
        XCTAssertEqual(stats.considered, 3)
        XCTAssertEqual(bins[0xD4], 1)
        XCTAssertEqual(bins[0xD8], 1)
        XCTAssertEqual(bins[0x00], 1)
        XCTAssertEqual(bins.reduce(0, +), 3)
    }
}
