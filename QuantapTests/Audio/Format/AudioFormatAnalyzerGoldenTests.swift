@testable import Quantap
import XCTest

/// Golden locks for TAP grid / LSB / packing math in `AudioFormatAnalyzer`.
/// Intentionally compiled against the same production source file (no app host).
final class AudioFormatAnalyzerGoldenTests: XCTestCase {
    var analyzer: AudioFormatAnalyzer!

    override func setUp() {
        super.setUp()
        analyzer = AudioFormatAnalyzer(maxSamples: 512)
    }

    override func tearDown() {
        analyzer = nil
        super.tearDown()
    }

    func testKeyThresholdConstants() {
        XCTAssertEqual(AudioFormatAnalyzer.windowFrames, Int(quantap_grid_depth_window_frames(192_000)))
        XCTAssertEqual(AudioFormatAnalyzer.confirmWindows, 2)
        XCTAssertEqual(AudioFormatAnalyzer.maxMeanResidual, 0.12)
        XCTAssertEqual(AudioFormatAnalyzer.minShapeUnitDyadicMass, 0.90)
        XCTAssertEqual(AudioFormatAnalyzer.maxShapeMessy, 0.08)
        XCTAssertEqual(AudioFormatAnalyzer.maxVolumeMean, 0.24)
        XCTAssertEqual(AudioFormatAnalyzer.maxBimodalMean, 0.20)
        XCTAssertEqual(AudioFormatAnalyzer.maxHotChorusMean, 0.23)
        XCTAssertEqual(AudioFormatAnalyzer.minHotChorusMass, 0.95)
        XCTAssertEqual(AudioFormatAnalyzer.maxHotChorusMessy, 0.08)
        XCTAssertEqual(AudioFormatAnalyzer.minBimodalHitRate, 0.50)
        XCTAssertEqual(AudioFormatAnalyzer.minBimodalMass, 0.80)
        XCTAssertEqual(AudioFormatAnalyzer.maxBimodalMessy, 0.20)
        XCTAssertEqual(AudioFormatAnalyzer.residualQuarterHi, 0.1875)
        XCTAssertEqual(AudioFormatAnalyzer.residualUnitDyadic25Hi, 0.3125)
        XCTAssertEqual(AudioFormatAnalyzer.minHalfResidual, 0.45)
        XCTAssertEqual(AudioFormatAnalyzer.minPadRateForScaled16, 0.95)
        XCTAssertEqual(AudioFormatAnalyzer.scale24, 8_388_608)
        XCTAssertEqual(AudioFormatAnalyzer.maxInt24, 8_388_607)
        XCTAssertEqual(AudioFormatAnalyzer.scale16, 32_768)
        XCTAssertEqual(AudioFormatAnalyzer.maxInt16, 32_767)
    }

    func testProbeSilenceAllZeros() {
        let buf = [Float](repeating: 0, count: 64)
        let probe = probe(buf)
        XCTAssertEqual(probe.verdict, .silence)
        XCTAssertEqual(probe.samples, 0)
        XCTAssertEqual(probe.tapBitDepth, 24)
    }

    func testProbeZeroCountIsSilence() {
        var sample: Float = 1
        let result = analyzer.probe(buffer: &sample, count: 0)
        XCTAssertEqual(result.verdict, .silence)
    }

    func testProbeTooQuietBelowOneLSB16() {
        // Peak ≤ 1/32768 → tooQuiet (non-zero but not grid-votable).
        let amp = (1 / AudioFormatAnalyzer.scale16) * 0.5
        XCTAssertGreaterThan(amp, 0)
        XCTAssertLessThanOrEqual(amp, 1 / AudioFormatAnalyzer.scale16)
        let buf = [Float](repeating: amp, count: 64)
        let probe = probe(buf)
        XCTAssertEqual(probe.verdict, .tooQuiet)
        XCTAssertEqual(probe.samples, 0)
    }

    func testProbeClean16In24OnGridDepth16() {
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
        XCTAssertEqual(result.verdict, .onGrid)
        XCTAssertLessThan(result.meanBest, AudioFormatAnalyzer.maxMeanResidual)
        XCTAssertEqual(result.padMaterialStrays, 0)
        XCTAssertGreaterThan(result.padConsidered, 16)
        XCTAssertEqual(result.padZeros, result.padConsidered)
        XCTAssertEqual(result.padRate, 1)
        XCTAssertEqual(result.tapBitDepth, 16)
        XCTAssertTrue(result.materialLSBHist.isEmpty)

        XCTAssertLessThan(result.padConsidered, AudioFormatAnalyzer.windowFrames)
        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        XCTAssertEqual(depth, .modified24)
        XCTAssertEqual(
            AudioFormatAnalyzer.depthVerdict(
                padZeros: result.padZeros,
                padMaterialStrays: result.padMaterialStrays,
                padConsidered: AudioFormatAnalyzer.windowFrames
            ),
            .perfect16
        )
    }

    func testProbeCleanNative24NotTreatedAs16() {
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
            XCTAssertNotEqual(lsb, 0)
            XCTAssertGreaterThanOrEqual(abs(w), 256)
        }
        let buf = words.map { floatFromI24($0) }
        assertRoundTripI24(buf, words)

        let result = probe(buf)
        XCTAssertEqual(result.verdict, .onGrid)
        XCTAssertLessThan(result.meanBest, AudioFormatAnalyzer.maxMeanResidual)
        XCTAssertGreaterThan(result.padMaterialStrays, 0)
        XCTAssertGreaterThan(result.padConsidered, 16)
        XCTAssertLessThan(result.padRate, AudioFormatAnalyzer.minPadRateForScaled16)
        XCTAssertEqual(result.tapBitDepth, 24)

        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        XCTAssertEqual(depth, .perfect24)
    }

    func testProbeVolumeScaledIsOffGrid() {
        // Volume-scaled 16-in-24: mean on 2²³ must exceed the grid threshold.
        let gain: Float = 0.7022
        let scaled = floatFromI16(12_345) * gain
        let r24 = AudioFormatAnalyzer.floatResidual(scaled, scale: AudioFormatAnalyzer.scale24)
        XCTAssertGreaterThanOrEqual(r24, AudioFormatAnalyzer.maxMeanResidual)
        let buf = [Float](repeating: scaled, count: 64)

        let result = probe(buf)
        XCTAssertEqual(result.verdict, .offGrid)
        XCTAssertGreaterThanOrEqual(result.meanBest, AudioFormatAnalyzer.maxMeanResidual)
        XCTAssertEqual(result.padMaterialStrays, 0)
        XCTAssertEqual(result.padConsidered, 0)
        XCTAssertEqual(result.padRate, 0)
        XCTAssertEqual(result.tapBitDepth, 24)
    }

    func testFloatResidualVolumeVsClean() {
        let clean = floatFromI16(12_345)
        XCTAssertEqual(AudioFormatAnalyzer.floatResidual(clean, scale: AudioFormatAnalyzer.scale24), 0, accuracy: 1e-5)
        XCTAssertTrue(AudioFormatAnalyzer.onGrid(clean))

        let scaled = clean * 0.87
        let r24 = AudioFormatAnalyzer.floatResidual(scaled, scale: AudioFormatAnalyzer.scale24)
        XCTAssertGreaterThan(r24, 0.05)
    }

    func testAccumulateBlendsMeansDoesNotORCallbackOffGrid() {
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
        XCTAssertEqual(cool.samples, 8_192)
        XCTAssertEqual(cool.meanBest, 0.11, accuracy: 0.0001)
        XCTAssertEqual(cool.verdict, .onGrid)
    }

    func testAccumulateSustainedHotWindowStaysOffGrid() {
        var a = TapGridProbe.silence
        a.verdict = .offGrid
        a.samples = 4_096
        a.meanBest = 0.20
        var b = a
        b.meanBest = 0.22
        a.accumulate(b)
        XCTAssertEqual(a.meanBest, 0.21, accuracy: 0.0001)
        XCTAssertEqual(a.verdict, .offGrid)
    }

    func testBimodalFloatULPGates() {
        XCTAssertTrue(AudioFormatAnalyzer.isBimodalFloatULP(meanBest: 0.14, hitRate: 0.70, halfRate: 0.28))
        // Money Honey shape: 0.125/0.25 sit between z and h.
        XCTAssertTrue(
            AudioFormatAnalyzer.isBimodalFloatULP(
                meanBest: 0.14,
                hitRate: 0.55,
                quarterRate: 0.12,
                unitDyadic25Rate: 0.10,
                messyRate: 0.06,
                halfRate: 0.17
            )
        )
        // Uniform / volume-shaped: messy band + weak unit-dyadic mass.
        XCTAssertFalse(AudioFormatAnalyzer.isBimodalFloatULP(meanBest: 0.14, hitRate: 0.30, halfRate: 0.15))
        XCTAssertFalse(
            AudioFormatAnalyzer.isBimodalFloatULP(
                meanBest: 0.14,
                hitRate: 0.30,
                quarterRate: 0.12,
                unitDyadic25Rate: 0.12,
                messyRate: 0.26,
                halfRate: 0.20
            )
        )
        // Mean in the volume pile — never treat as chorus.
        XCTAssertFalse(AudioFormatAnalyzer.isBimodalFloatULP(meanBest: 0.25, hitRate: 0.70, halfRate: 0.28))
        // Fader: 24m~0.25, messy filled, dy well under 1.
        XCTAssertFalse(
            AudioFormatAnalyzer.isBimodalFloatULP(
                meanBest: 0.249,
                hitRate: 0.19,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0.26,
                halfRate: 0.12
            )
        )
        // Hottest integer TAP (log: 24m=0.21 dy=1.00 m=0.00) — not a fader.
        XCTAssertTrue(
            AudioFormatAnalyzer.isBimodalFloatULP(
                meanBest: 0.216,
                hitRate: 0.50,
                quarterRate: 0.04,
                unitDyadic25Rate: 0.08,
                messyRate: 0,
                halfRate: 0.38
            )
        )
        // Clean mean already on-grid via 0.12; helper is only the gap.
        XCTAssertFalse(AudioFormatAnalyzer.isBimodalFloatULP(meanBest: 0.08, hitRate: 0.99, halfRate: 0))
    }

    func testFloatPCMUnitDyadicExactI24PassesShape() {
        let words: [Int32] = (0..<1_024).map { i in
            let lsb = Int32((i * 37) & 0xFF)
            let mag = Int32(0x40_0000 + ((i * 0x123) & 0x3F_FFFF))
            return (i.isMultiple(of: 2) ? mag : -mag) | lsb
        }
        let buf = words.map { floatFromI24($0) }
        assertRoundTripI24(buf, words)
        let result = TapProbeFixtures.probe(buf, analyzer: analyzer)
        XCTAssertLessThan(result.meanBest, AudioFormatAnalyzer.maxVolumeMean)
        XCTAssertEqual(result.verdict, .onGrid)
        XCTAssertFalse(result.floatPCMUnitDyadic)
        XCTAssertGreaterThan(result.padConsidered, 16)
    }

    func testFloatPCMUnitDyadicRescuesHighMeanWhenAllSamplesUnitDyadic() {
        // Shape rejects 24m≥0.24; float unit-dyadic pass rescues when messy is empty.
        XCTAssertFalse(
            AudioFormatAnalyzer.isOnGridWindow(
                meanBest: 0.25,
                hitRate: 0.2,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0,
                halfRate: 0.12,
                floatPCMUnitDyadic: false
            )
        )
        XCTAssertTrue(
            AudioFormatAnalyzer.isOnGridWindow(
                meanBest: 0.25,
                hitRate: 0.2,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0,
                halfRate: 0.12,
                floatPCMUnitDyadic: true
            )
        )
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
            XCTAssertTrue(AudioFormatAnalyzer.floatPCMUnitDyadicPass(residual: ptr.baseAddress!, count: residual.count))
        }
    }

    func testFloatPCMUnitDyadicFaderGoldenStillOffGrid() {
        let gain: Float = 0.7022
        let scaled = floatFromI16(12_345) * gain
        let buf = [Float](repeating: scaled, count: 256)
        let result = TapProbeFixtures.probe(buf, analyzer: analyzer)
        XCTAssertEqual(result.verdict, .offGrid)
        XCTAssertFalse(result.floatPCMUnitDyadic)
        XCTAssertGreaterThanOrEqual(result.meanBest, AudioFormatAnalyzer.maxVolumeMean)
    }

    func testFloatPCMUnitDyadicDegenerateConstantFaderStillOffGrid() {
        XCTAssertFalse(
            AudioFormatAnalyzer.isOnGridWindow(
                meanBest: 0.296,
                hitRate: 0,
                unitDyadic25Rate: 1,
                halfRate: 0,
                floatPCMUnitDyadic: false
            )
        )
        let scaled = floatFromI16(12_345) * 0.7022
        let buf = [Float](repeating: scaled, count: 256)
        let result = TapProbeFixtures.probe(buf, analyzer: analyzer)
        XCTAssertEqual(result.verdict, .offGrid)
        XCTAssertFalse(result.floatPCMUnitDyadic)
    }

    func testFloatPCMUnitDyadicRejectsMessyBand() {
        var residual = [Float](repeating: 0.02, count: 256)
        residual[0] = 0.35
        residual.withUnsafeBufferPointer { ptr in
            XCTAssertFalse(AudioFormatAnalyzer.floatPCMUnitDyadicPass(residual: ptr.baseAddress!, count: residual.count))
        }
    }
}
