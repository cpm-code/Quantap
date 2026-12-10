import CoreGraphics
@testable import Quantap
import XCTest

/// Deterministic test noise (SplitMix64).
struct SplitMix64 {
    private var state: UInt64

    init(seed: UInt64) {
        state = seed
    }

    mutating func next() -> UInt64 {
        state &+= 0x9E37_79B9_7F4A_7C15
        var z = state
        z = (z ^ (z >> 30)) &* 0xBF58_476D_1CE4_E5B9
        z = (z ^ (z >> 27)) &* 0x94D0_49BB_1331_11EB
        return z ^ (z >> 31)
    }

    mutating func nextUnit() -> Double {
        Double(next() >> 11) / Double(1 << 53) * 2 - 1
    }

    mutating func nextDouble() -> Double {
        Double(next() >> 11) / Double(1 << 53)
    }
}

final class DSPParametricEQTests: XCTestCase {
    func testToneKindAllCasesAreLocked() {
        XCTAssertEqual(DSPToneKind.allCases, [.peak, .lowShelf, .highShelf, .lowCut, .highCut, .notch, .bandPass, .bandStop])
        for kind in DSPToneKind.allCases {
            XCTAssertFalse(kind.pickerLabel.isEmpty, "\(kind)")
            XCTAssertEqual(kind.usesGain, kind == .peak || kind == .lowShelf || kind == .highShelf, "\(kind)")
            let topo = kind == .peak || kind == .lowShelf || kind == .highShelf || kind == .lowCut || kind == .highCut
            XCTAssertEqual(kind.usesTopology, topo, "\(kind)")
        }
    }

    func testDefaultCurveIsUnityAndNotShaping() {
        XCTAssertFalse(DSPToneCurve.default.on)
        XCTAssertFalse(DSPToneCurve.default.isShaping)
        XCTAssertEqual(DSPToneCurve.default.bands.count, DSPToneCurve.defaultSlotCount)
        XCTAssertEqual(DSPToneCurve.defaultSlotCount, 10)
        XCTAssertEqual(DSPToneCurve.maxBandCount, 256)
        XCTAssertEqual(DSPToneCurve.maxGraphicNodes, 512)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate)
        var left = [Double](repeating: 0.25, count: 64)
        var right = [Double](repeating: -0.5, count: 64)
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                eq.process(left: l.baseAddress!, right: r.baseAddress!, frames: 64)
            }
        }
        XCTAssertEqual(left, [Double](repeating: 0.25, count: 64))
        XCTAssertEqual(right, [Double](repeating: -0.5, count: 64))
        XCTAssertEqual(eq.magnitudeDb(atHz: 1_000), 0, accuracy: 0.02)
    }

    func testPeakingBandBoostsOneKilohertz() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands = DSPToneCurve.defaultGrid
        curve.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1)
        XCTAssertTrue(curve.isShaping)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate, curve: curve)
        XCTAssertEqual(eq.magnitudeDb(atHz: 1_000), 6, accuracy: 0.35)
        XCTAssertLessThan(abs(eq.magnitudeDb(atHz: 100)), 1.5)

        let n = 4_096
        var left = [Double](repeating: 0, count: n)
        var right = [Double](repeating: 0, count: n)
        let omega = 2 * Double.pi * 1_000 / StreamFormat.cdRate
        for i in 0..<n {
            let s = 0.1 * sin(omega * Double(i))
            left[i] = s
            right[i] = s
        }
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                eq.process(left: l.baseAddress!, right: r.baseAddress!, frames: n)
            }
        }
        let rms = sqrt(left.dropFirst(2_000).reduce(0) { $0 + $1 * $1 } / Double(n - 2_000))
        XCTAssertGreaterThan(rms, 0.1 * 1.5 / sqrt(2))
        XCTAssertLessThan(rms, 0.1 * 2.4 / sqrt(2))
    }

    func testResetClearsRinging() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 4)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate, curve: curve)
        var left = [Double](repeating: 0, count: 32)
        var right = [Double](repeating: 0, count: 32)
        left[0] = 1
        right[0] = 1
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                eq.process(left: l.baseAddress!, right: r.baseAddress!, frames: 32)
            }
        }
        XCTAssertGreaterThan(abs(left[4]), 1e-6)
        eq.reset()
        var again = [Double](repeating: 0, count: 32)
        var againR = [Double](repeating: 0, count: 32)
        again[0] = 1
        againR[0] = 1
        again.withUnsafeMutableBufferPointer { l in
            againR.withUnsafeMutableBufferPointer { r in
                eq.process(left: l.baseAddress!, right: r.baseAddress!, frames: 32)
            }
        }
        XCTAssertEqual(again[0], left[0], accuracy: 1e-12)
        XCTAssertEqual(again[4], left[4], accuracy: 1e-12)
    }

    func testAdoptTapRateRetunesCenterFrequency() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 2)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate, curve: curve)
        let at44 = eq.magnitudeDb(atHz: 1_000)
        eq.adoptSampleRate(StreamFormat.dvdRate)
        let at48 = eq.magnitudeDb(atHz: 1_000)
        XCTAssertEqual(at44, 6, accuracy: 0.4)
        XCTAssertEqual(at48, 6, accuracy: 0.4)
        XCTAssertEqual(at44, at48, accuracy: 0.15)
    }

    func testLivePipelineToneTapMatchesEQAndDefaultStaysIdentity() {
        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 2,
            sampleRate: StreamFormat.cdRate,
            blockFrames: 256
        ) else {
            return XCTFail("pipeline")
        }
        let src = [Float](repeating: 0.1, count: 512)
        let words = DSPLiveWordFixtures.words(fromFloat: src, frames: 256)
        let snapped = DSPLiveWordFixtures.snappedFloat(fromWords: words, frames: 256)
        var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
        var tone = [Float](repeating: 0, count: 512)
        words.withUnsafeBufferPointer { s in
            packed.withUnsafeMutableBufferPointer { d in
                tone.withUnsafeMutableBufferPointer { t in
                    _ = pipe.processWords(s.baseAddress!, packed24: d.baseAddress!, toneTap: t.baseAddress!)
                }
            }
        }
        for i in 0..<256 {
            XCTAssertEqual(tone[i * 2], snapped[i * 2], accuracy: 1e-5)
            XCTAssertEqual(tone[i * 2 + 1], snapped[i * 2 + 1], accuracy: 1e-5)
        }

        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = -6
        pipe.adoptTone(curve)
        pipe.resetRuntime()
        words.withUnsafeBufferPointer { s in
            packed.withUnsafeMutableBufferPointer { d in
                tone.withUnsafeMutableBufferPointer { t in
                    _ = pipe.processWords(s.baseAddress!, packed24: d.baseAddress!, toneTap: t.baseAddress!)
                }
            }
        }
        let want = Float(Double(snapped[20]) * pow(10, -6.0 / 20))
        XCTAssertEqual(tone[20], want, accuracy: 1e-4)
    }

    func testShippedTonePresetsAreFourNamedGrids() {
        XCTAssertEqual(DSPToneUserConfig.factory.map(\.name), [
            "Flat", "Headphones", "Small room", "Tilt",
        ])
        XCTAssertTrue(DSPToneUserConfig.factory[0].curve.on)
        XCTAssertFalse(DSPToneUserConfig.factory[0].curve.isShaping)
        XCTAssertTrue(DSPToneUserConfig.factory[1].curve.isShaping)
        XCTAssertTrue(DSPToneUserConfig.factory[2].curve.bands[0].enabled)
        XCTAssertEqual(DSPToneUserConfig.factory[2].curve.bands[0].kind, .lowCut)
        XCTAssertTrue(DSPToneUserConfig.factory[3].curve.isShaping)
        XCTAssertTrue(DSPToneUserConfig.isFactoryName("  headphones  "))
        XCTAssertFalse(DSPToneUserConfig.isFactoryName("Night"))
        let data = DSPToneUserConfig.encodeCurve(.shippedHeadphones())
        XCTAssertEqual(DSPToneUserConfig.decodeCurve(from: data), .shippedHeadphones())
        XCTAssertEqual(DSPToneCurve.default.bands[5].frequency, 1_000)
    }

    func testEightBandJSONPadsToTen() {
        let eight = DSPToneCurve(on: true, trimDb: -3, bands: Array(DSPToneCurve.defaultGrid.prefix(8)))
        let data = DSPToneUserConfig.encodeCurve(eight)
        let decoded = DSPToneUserConfig.decodeCurve(from: data)
        XCTAssertEqual(decoded.bands.count, 10)
        XCTAssertEqual(decoded.trimDb, -3)
        XCTAssertEqual(decoded.bands[7].frequency, eight.bands[7].frequency)
        XCTAssertEqual(decoded.bands[8].kind, DSPToneCurve.defaultGrid[8].kind)
        XCTAssertEqual(decoded.bands[9].kind, DSPToneCurve.defaultGrid[9].kind)
    }

    func testHeadphonesPeakIsABoostAndTrimLowersIt() {
        let raw = DSPParametricEQ.peakMagnitude(.shippedHeadphones(), sampleRate: StreamFormat.cdRate, minHz: 20, maxHz: 20_000)
        XCTAssertGreaterThan(raw.db, 2)
        var trimmed = DSPToneCurve.shippedHeadphones()
        trimmed.trimDb = -3.5
        let after = DSPParametricEQ.peakMagnitude(trimmed, sampleRate: StreamFormat.cdRate, minHz: 20, maxHz: 20_000)
        XCTAssertEqual(after.db, raw.db - 3.5, accuracy: 0.25)
    }

    func testFlattenKeepsFrequenciesAndDropsCuts() {
        var curve = DSPToneCurve.shippedSmallRoom()
        let hz = curve.bands.map(\.frequency)
        curve = curve.flattened()
        XCTAssertEqual(curve.bands.map(\.frequency), hz)
        XCTAssertFalse(curve.bands[0].enabled)
        XCTAssertEqual(curve.bands[1].gainDb, 0)
        XCTAssertFalse(curve.isShaping)
    }

    func testListeningStoryNamesToneWhenShaping() {
        var snap = DSPComboSnapshot(
            enabled: true,
            multiplierMode: .times4,
            multiplier: 4,
            taps: 1_048_576,
            phase: .minimum,
            passband: .brickWall,
            allowImaging: false,
            prototype: .hann,
            phaseMath: .soxLerp,
            hybridSplit: .complementary,
            convolve: .polyphase,
            soloDelta: false,
            outputRateLabel: "176.4 kHz",
            delaySeconds: 0.01,
            delayRemainingSeconds: 0,
            toneOn: true,
            toneShaping: true,
            toneTrimDb: -3
        )
        let story = dspPaintStory(snap)
        XCTAssertTrue(story.chips.contains("PEQ"))
        XCTAssertTrue(story.extra.contains("Room / Headphones PEQ"))
        let hold = dspPaintHold(multiplier: 4, outputRateLabel: "176.4 kHz", toneShaping: true)
        XCTAssertTrue(hold.chips.contains("PEQ"))
        XCTAssertTrue(hold.ring.contains("Room / Headphones PEQ"))
        snap.toneShaping = false
        XCTAssertFalse(dspPaintStory(snap).chips.contains("PEQ"))
        snap.toneABBypass = true
        let ab = dspPaintStory(snap)
        XCTAssertTrue(ab.chips.contains("A/B Curve Off"))
        XCTAssertTrue(ab.extra.contains("A/B Curve Off"))
        XCTAssertTrue(ab.extra.contains("Press P"))
        XCTAssertFalse(ab.chips.contains("PEQ"))
    }

    func testToneABBypassRestoresDryTapAndPackedMatchesUnity() {
        guard let wet = DSPLivePipeline(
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
        ), let dry = DSPLivePipeline(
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
        curve.trimDb = -6
        wet.adoptTone(curve)
        ab.adoptTone(curve)
        wet.resetRuntime()
        ab.resetRuntime()
        dry.resetRuntime()

        let src = [Float](repeating: 0.1, count: 512)
        let words = DSPLiveWordFixtures.words(fromFloat: src, frames: 256)
        let snapped = DSPLiveWordFixtures.snappedFloat(fromWords: words, frames: 256)
        var packedWet = [UInt8](repeating: 0, count: wet.packedBytes)
        var packedAB = [UInt8](repeating: 0, count: ab.packedBytes)
        var packedDry = [UInt8](repeating: 0, count: dry.packedBytes)
        var toneWet = [Float](repeating: 0, count: 512)
        var toneAB = [Float](repeating: 0, count: 512)
        words.withUnsafeBufferPointer { s in
            packedWet.withUnsafeMutableBufferPointer { d in
                toneWet.withUnsafeMutableBufferPointer { t in
                    for _ in 0..<4 {
                        _ = wet.processWords(s.baseAddress!, packed24: d.baseAddress!, toneTap: t.baseAddress!)
                    }
                }
            }
            packedAB.withUnsafeMutableBufferPointer { d in
                toneAB.withUnsafeMutableBufferPointer { t in
                    for _ in 0..<4 {
                        _ = ab.processWords(s.baseAddress!, packed24: d.baseAddress!, toneTap: t.baseAddress!, toneABBypass: true)
                    }
                }
            }
            packedDry.withUnsafeMutableBufferPointer { d in
                for _ in 0..<4 {
                    _ = dry.processWords(s.baseAddress!, packed24: d.baseAddress!)
                }
            }
        }
        let want = Float(Double(snapped[20]) * pow(10, -6.0 / 20))
        XCTAssertEqual(toneWet[20], want, accuracy: 1e-4)
        XCTAssertEqual(toneAB[20], snapped[20], accuracy: 1e-5)
        XCTAssertEqual(toneAB[21], snapped[21], accuracy: 1e-5)
        XCTAssertEqual(packedAB, packedDry)
        XCTAssertNotEqual(packedWet, packedAB)
    }
}
