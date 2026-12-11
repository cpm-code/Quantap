@testable import Quantap
import Testing

/// Golden locks for TAP grid / LSB / packing math in `AudioFormatAnalyzer`.
/// Intentionally compiled against the same production source file (no app host).
final class AudioFormatAnalyzerGoldenTests {
    var analyzer: AudioFormatAnalyzer!

    init() {
        analyzer = AudioFormatAnalyzer(maxSamples: 512)
    }

    deinit {
        analyzer = nil
    }

    @Test func keyThresholdConstants() {
        #expect(AudioFormatAnalyzer.windowFrames == Int(quantap_grid_depth_window_frames(192_000)))
        #expect(AudioFormatAnalyzer.confirmWindows == 2)
        #expect(AudioFormatAnalyzer.maxMeanResidual == 0.12)
        #expect(AudioFormatAnalyzer.minShapeUnitDyadicMass == 0.90)
        #expect(AudioFormatAnalyzer.maxShapeMessy == 0.08)
        #expect(AudioFormatAnalyzer.maxVolumeMean == 0.24)
        #expect(AudioFormatAnalyzer.maxBimodalMean == 0.20)
        #expect(AudioFormatAnalyzer.maxHotChorusMean == 0.23)
        #expect(AudioFormatAnalyzer.minHotChorusMass == 0.95)
        #expect(AudioFormatAnalyzer.maxHotChorusMessy == 0.08)
        #expect(AudioFormatAnalyzer.minBimodalHitRate == 0.50)
        #expect(AudioFormatAnalyzer.minBimodalMass == 0.80)
        #expect(AudioFormatAnalyzer.maxBimodalMessy == 0.20)
        #expect(AudioFormatAnalyzer.residualQuarterHi == 0.1875)
        #expect(AudioFormatAnalyzer.residualUnitDyadic25Hi == 0.3125)
        #expect(AudioFormatAnalyzer.minHalfResidual == 0.45)
        #expect(AudioFormatAnalyzer.minPadRateForScaled16 == 0.95)
        #expect(AudioFormatAnalyzer.scale24 == 8_388_608)
        #expect(AudioFormatAnalyzer.maxInt24 == 8_388_607)
        #expect(AudioFormatAnalyzer.scale16 == 32_768)
        #expect(AudioFormatAnalyzer.maxInt16 == 32_767)
    }

    @Test func probeSilenceAllZeros() {
        let buf = [Float](repeating: 0, count: 64)
        let probe = probe(buf)
        #expect(probe.verdict == .silence)
        #expect(probe.samples == 0)
        #expect(probe.tapBitDepth == 24)
    }

    @Test func probeZeroCountIsSilence() {
        var sample: Float = 1
        let result = analyzer.probe(buffer: &sample, count: 0)
        #expect(result.verdict == .silence)
    }

    @Test func probeTooQuietBelowOneLSB16() {
        // Peak ≤ 1/32768 → tooQuiet (non-zero but not grid-votable).
        let amp = (1 / AudioFormatAnalyzer.scale16) * 0.5
        #expect(amp > 0)
        #expect(amp <= 1 / AudioFormatAnalyzer.scale16)
        let buf = [Float](repeating: amp, count: 64)
        let probe = probe(buf)
        #expect(probe.verdict == .tooQuiet)
        #expect(probe.samples == 0)
    }

    @Test func probeClean16In24OnGridDepth16() {
        // Exact 16-bit grid → i24 with LSByte 00.
        let codes: [Int16] = [
            -12_345, -8_000, -256, -128, -64, -32, -16, -8, -4, -2, -1,
            1, 2, 4, 8, 16, 32, 64, 128, 256, 1_000, 4_000, 8_000, 12_345,
            16_000, 20_000, 24_000, 28_000, -16_000, -20_000, -24_000, -28_000,
            100, 200, 300, 400, 500, 600, 700, 800,
        ]
        let buf = codes.map { floatFromI16($0) }
        assertRoundTripI16(buf)

        let result = probe(buf)
        #expect(result.verdict == .onGrid)
        #expect(result.meanBest < AudioFormatAnalyzer.maxMeanResidual)
        #expect(result.padMaterialStrays == 0)
        #expect(result.padConsidered > 16)
        #expect(result.padZeros == result.padConsidered)
        #expect(result.padRate == 1)
        #expect(result.tapBitDepth == 16)
        #expect(result.materialLSBHist.isEmpty)

        #expect(result.padConsidered < AudioFormatAnalyzer.windowFrames)
        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        #expect(depth == .modified24)
        #expect(AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: AudioFormatAnalyzer.windowFrames
        ) == .perfect16)
    }

    @Test func probeCleanNative24NotTreatedAs16() {
        // Exact 24-bit grid with material (non-ULP) LSBytes — not 16-in-24.
        let words: [Int32] = [
            0x00_1234, 0x00_ABCD, 0x01_2345, 0x02_468A,
            0x03_3377, 0x04_4488, 0x05_5599, 0x06_66AA,
            0x07_77BB, 0x08_88CC, 0x09_99DD, 0x0A_AA11,
            0x0B_BB22, 0x0C_CC33, 0x0D_DD44, 0x0E_EE55,
            0x0F_FF66, 0x10_1278, 0x11_349A, 0x12_56BC,
            -0x00_1234, -0x00_ABCD, -0x01_2345, -0x02_468A,
            -0x03_3377, -0x04_4488, -0x05_5599, -0x06_66AA,
            -0x07_77BB, -0x08_88CC, -0x09_99DD, -0x0A_AA11,
            0x20_1122, 0x21_3344, 0x22_5566, 0x23_7788,
            0x30_9911, 0x31_AA22, 0x32_BB33, 0x33_CC44,
        ]
        for w in words {
            let lsb = Int(w & 0xFF)
            TapProbeFixtures.assertFeedAndVoteGridLSB(word: w, material: 1, zeros: 0)
            #expect(lsb != 0)
            #expect(abs(w) >= 256)
        }
        let buf = words.map { floatFromI24($0) }
        assertRoundTripI24(buf, words)

        let result = probe(buf)
        #expect(result.verdict == .onGrid)
        #expect(result.meanBest < AudioFormatAnalyzer.maxMeanResidual)
        #expect(result.padMaterialStrays > 0)
        #expect(result.padConsidered > 16)
        #expect(result.padRate < AudioFormatAnalyzer.minPadRateForScaled16)
        #expect(result.tapBitDepth == 24)

        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        #expect(depth == .perfect24)
    }

    @Test func probeVolumeScaledIsOffGrid() {
        // Volume-scaled 16-in-24: mean on 2²³ must exceed the grid threshold.
        let gain: Float = 0.7022
        let scaled = floatFromI16(12_345) * gain
        let r24 = AudioFormatAnalyzer.floatResidual(scaled, scale: AudioFormatAnalyzer.scale24)
        #expect(r24 >= AudioFormatAnalyzer.maxMeanResidual)
        let buf = [Float](repeating: scaled, count: 64)

        let result = probe(buf)
        #expect(result.verdict == .offGrid)
        #expect(result.meanBest >= AudioFormatAnalyzer.maxMeanResidual)
        #expect(result.padMaterialStrays == 0)
        #expect(result.padConsidered == 0)
        #expect(result.padRate == 0)
        #expect(result.tapBitDepth == 24)
    }

    @Test func floatResidualVolumeVsClean() {
        let clean = floatFromI16(12_345)
        #expect(abs((AudioFormatAnalyzer.floatResidual(clean, scale: AudioFormatAnalyzer.scale24)) - 0) <= 1e-5)
        #expect(AudioFormatAnalyzer.onGrid(clean))

        let scaled = clean * 0.87
        let r24 = AudioFormatAnalyzer.floatResidual(scaled, scale: AudioFormatAnalyzer.scale24)
        #expect(r24 > 0.05)
    }

    @Test func accumulateBlendsMeansDoesNotORCallbackOffGrid() {
        var cool = TapGridProbe.silence
        cool.verdict = .onGrid
        cool.samples = 4_096
        cool.meanBest = 0.08
        cool.padZeros = 10
        cool.padConsidered = 4_000
        cool.tapBitDepth = 24

        var hot = TapGridProbe.silence
        hot.verdict = .offGrid
        hot.samples = 4_096
        hot.meanBest = 0.14
        hot.padZeros = 10
        hot.padConsidered = 4_000
        hot.tapBitDepth = 24

        cool.accumulate(hot)
        #expect(cool.samples == 8_192)
        #expect(abs((cool.meanBest) - 0.11) <= 0.0001)
        #expect(cool.verdict == .onGrid)
    }

    @Test func accumulateSustainedHotWindowStaysOffGrid() {
        var a = TapGridProbe.silence
        a.verdict = .offGrid
        a.samples = 4_096
        a.meanBest = 0.20
        var b = a
        b.meanBest = 0.22
        a.accumulate(b)
        #expect(abs((a.meanBest) - 0.21) <= 0.0001)
        #expect(a.verdict == .offGrid)
    }

    @Test func bimodalFloatULPGates() {
        #expect(AudioFormatAnalyzer.isBimodalFloatULP(meanBest: 0.14, hitRate: 0.70, halfRate: 0.28))
        // Money Honey shape: 0.125/0.25 sit between z and h.
        #expect(AudioFormatAnalyzer.isBimodalFloatULP(
            meanBest: 0.14,
            hitRate: 0.55,
            quarterRate: 0.12,
            unitDyadic25Rate: 0.10,
            messyRate: 0.06,
            halfRate: 0.17
        ))
        // Uniform / volume-shaped: messy band + weak unit-dyadic mass.
        #expect(!(AudioFormatAnalyzer.isBimodalFloatULP(meanBest: 0.14, hitRate: 0.30, halfRate: 0.15)))
        #expect(!(AudioFormatAnalyzer.isBimodalFloatULP(
            meanBest: 0.14,
            hitRate: 0.30,
            quarterRate: 0.12,
            unitDyadic25Rate: 0.12,
            messyRate: 0.26,
            halfRate: 0.20
        )))
        // Mean in the volume pile — never treat as chorus.
        #expect(!(AudioFormatAnalyzer.isBimodalFloatULP(meanBest: 0.25, hitRate: 0.70, halfRate: 0.28)))
        // Fader: 24m~0.25, messy filled, dy well under 1.
        #expect(!(AudioFormatAnalyzer.isBimodalFloatULP(
            meanBest: 0.249,
            hitRate: 0.19,
            quarterRate: 0.15,
            unitDyadic25Rate: 0.28,
            messyRate: 0.26,
            halfRate: 0.12
        )))
        // Hottest integer TAP (log: 24m=0.21 dy=1.00 m=0.00) — not a fader.
        #expect(AudioFormatAnalyzer.isBimodalFloatULP(
            meanBest: 0.216,
            hitRate: 0.50,
            quarterRate: 0.04,
            unitDyadic25Rate: 0.08,
            messyRate: 0,
            halfRate: 0.38
        ))
        // Clean mean already on-grid via 0.12; helper is only the gap.
        #expect(!(AudioFormatAnalyzer.isBimodalFloatULP(meanBest: 0.08, hitRate: 0.99, halfRate: 0)))
    }

    @Test func floatPCMUnitDyadicExactI24PassesShape() {
        let words: [Int32] = (0..<1_024).map { i in
            let lsb = Int32((i * 37) & 0xFF)
            let mag = Int32(0x40_0000 + ((i * 0x123) & 0x3F_FFFF))
            return (i.isMultiple(of: 2) ? mag : -mag) | lsb
        }
        let buf = words.map { floatFromI24($0) }
        assertRoundTripI24(buf, words)
        let result = TapProbeFixtures.probe(buf, analyzer: analyzer)
        #expect(result.meanBest < AudioFormatAnalyzer.maxVolumeMean)
        #expect(result.verdict == .onGrid)
        #expect(!(result.floatPCMUnitDyadic))
        #expect(result.padConsidered > 16)
    }

    @Test func floatPCMUnitDyadicRescuesHighMeanWhenAllSamplesUnitDyadic() {
        // Shape rejects 24m≥0.24; float unit-dyadic pass rescues when messy is empty.
        #expect(!(AudioFormatAnalyzer.isOnGridWindow(
            meanBest: 0.25,
            hitRate: 0.2,
            quarterRate: 0.15,
            unitDyadic25Rate: 0.28,
            messyRate: 0,
            halfRate: 0.12,
            floatPCMUnitDyadic: false
        )))
        #expect(AudioFormatAnalyzer.isOnGridWindow(
            meanBest: 0.25,
            hitRate: 0.2,
            quarterRate: 0.15,
            unitDyadic25Rate: 0.28,
            messyRate: 0,
            halfRate: 0.12,
            floatPCMUnitDyadic: true
        ))
        var residual = [Float](repeating: 0, count: 512)
        for i in 0..<residual.count {
            switch i % 4 {
            case 0: residual[i] = 0.02
            case 1: residual[i] = 0.14
            case 2: residual[i] = 0.22
            default: residual[i] = 0.50
            }
        }
        residual.withUnsafeBufferPointer { ptr in
            #expect(AudioFormatAnalyzer.floatPCMUnitDyadicPass(residual: ptr.baseAddress!, count: residual.count))
        }
    }

    @Test func floatPCMUnitDyadicFaderGoldenStillOffGrid() {
        let gain: Float = 0.7022
        let scaled = floatFromI16(12_345) * gain
        let buf = [Float](repeating: scaled, count: 256)
        let result = TapProbeFixtures.probe(buf, analyzer: analyzer)
        #expect(result.verdict == .offGrid)
        #expect(!(result.floatPCMUnitDyadic))
        #expect(result.meanBest >= AudioFormatAnalyzer.maxVolumeMean)
    }

    @Test func floatPCMUnitDyadicDegenerateConstantFaderStillOffGrid() {
        #expect(!(AudioFormatAnalyzer.isOnGridWindow(
            meanBest: 0.296,
            hitRate: 0,
            unitDyadic25Rate: 1,
            halfRate: 0,
            floatPCMUnitDyadic: false
        )))
        let scaled = floatFromI16(12_345) * 0.7022
        let buf = [Float](repeating: scaled, count: 256)
        let result = TapProbeFixtures.probe(buf, analyzer: analyzer)
        #expect(result.verdict == .offGrid)
        #expect(!(result.floatPCMUnitDyadic))
    }

    @Test func floatPCMUnitDyadicRejectsMessyBand() {
        var residual = [Float](repeating: 0.02, count: 256)
        residual[0] = 0.35
        residual.withUnsafeBufferPointer { ptr in
            #expect(!(AudioFormatAnalyzer.floatPCMUnitDyadicPass(residual: ptr.baseAddress!, count: residual.count)))
        }
    }
}
