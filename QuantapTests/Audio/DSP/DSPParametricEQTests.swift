import CoreGraphics
@testable import Quantap
import Testing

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

struct DSPParametricEQTests {
    @Test func toneKindAllCasesAreLocked() {
        #expect(DSPToneKind.allCases == [.peak, .lowShelf, .highShelf, .lowCut, .highCut, .notch, .bandPass, .bandStop])
        for kind in DSPToneKind.allCases {
            #expect(!(kind.pickerLabel.isEmpty), "\(kind)")
            #expect(kind.usesGain == (kind == .peak || kind == .lowShelf || kind == .highShelf), "\(kind)")
            let topo = kind == .peak || kind == .lowShelf || kind == .highShelf || kind == .lowCut || kind == .highCut
            #expect(kind.usesTopology == topo, "\(kind)")
        }
    }

    @Test func defaultCurveIsUnityAndNotShaping() {
        #expect(!(DSPToneCurve.default.on))
        #expect(!(DSPToneCurve.default.isShaping))
        #expect(DSPToneCurve.default.bands.count == DSPToneCurve.defaultSlotCount)
        #expect(DSPToneCurve.defaultSlotCount == 10)
        #expect(DSPToneCurve.maxBandCount == 256)
        #expect(DSPToneCurve.maxGraphicNodes == 512)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate)
        var left = [Double](repeating: 0.25, count: 64)
        var right = [Double](repeating: -0.5, count: 64)
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                eq.process(left: l.baseAddress!, right: r.baseAddress!, frames: 64)
            }
        }
        #expect(left == [Double](repeating: 0.25, count: 64))
        #expect(right == [Double](repeating: -0.5, count: 64))
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - 0) <= 0.02)
    }

    @Test func peakingBandBoostsOneKilohertz() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands = DSPToneCurve.defaultGrid
        curve.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1)
        #expect(curve.isShaping)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate, curve: curve)
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - 6) <= 0.35)
        #expect(abs(eq.magnitudeDb(atHz: 100)) < 1.5)

        let n = 12_288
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
        let settled = left.dropFirst(8_192)
        let rms = sqrt(settled.reduce(0) { $0 + $1 * $1 } / Double(settled.count))
        #expect(rms > 0.1 * 1.5 / sqrt(2))
        #expect(rms < 0.1 * 2.4 / sqrt(2))
    }

    @Test func resetClearsRinging() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.linearPhase = false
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
        #expect(abs(left[4]) > 1e-6)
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
        #expect(abs(again[0] - left[0]) <= 1e-12)
        #expect(abs(again[4] - left[4]) <= 1e-12)
    }

    @Test func adoptTapRateRetunesCenterFrequency() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 2)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate, curve: curve)
        let at44 = eq.magnitudeDb(atHz: 1_000)
        eq.adoptSampleRate(StreamFormat.dvdRate)
        let at48 = eq.magnitudeDb(atHz: 1_000)
        #expect(abs(at44 - 6) <= 0.4)
        #expect(abs(at48 - 6) <= 0.4)
        #expect(abs(at44 - at48) <= 0.15)
    }

    @Test func livePipelineToneTapMatchesEQAndDefaultStaysIdentity() {
        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 2,
            sampleRate: StreamFormat.cdRate,
            blockFrames: 256
        ) else {
            Issue.record("pipeline")
            return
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
            #expect(abs(tone[i * 2] - snapped[i * 2]) <= 1e-5)
            #expect(abs(tone[i * 2 + 1] - snapped[i * 2 + 1]) <= 1e-5)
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
        #expect(abs(tone[20] - want) <= 1e-4)
    }

    @Test func shippedTonePresetsAreFourNamedGrids() {
        #expect(DSPToneUserConfig.factory.map(\.name) == [
            "Flat", "Headphones", "Small room", "Tilt",
        ])
        #expect(DSPToneUserConfig.factory[0].curve.on)
        #expect(!(DSPToneUserConfig.factory[0].curve.isShaping))
        #expect(DSPToneUserConfig.factory[1].curve.isShaping)
        #expect(DSPToneUserConfig.factory[2].curve.bands[0].enabled)
        #expect(DSPToneUserConfig.factory[2].curve.bands[0].kind == .lowCut)
        #expect(DSPToneUserConfig.factory[3].curve.isShaping)
        #expect(DSPToneUserConfig.isFactoryName("  headphones  "))
        #expect(!(DSPToneUserConfig.isFactoryName("Night")))
        let data = DSPToneUserConfig.encodeCurve(.shippedHeadphones())
        #expect(DSPToneUserConfig.decodeCurve(from: data) == .shippedHeadphones())
        #expect(DSPToneCurve.default.bands[5].frequency == 1_000)
    }

    @Test func eightBandJSONPadsToTen() {
        let eight = DSPToneCurve(on: true, trimDb: -3, bands: Array(DSPToneCurve.defaultGrid.prefix(8)))
        let data = DSPToneUserConfig.encodeCurve(eight)
        let decoded = DSPToneUserConfig.decodeCurve(from: data)
        #expect(decoded.bands.count == 10)
        #expect(decoded.trimDb == -3)
        #expect(decoded.bands[7].frequency == eight.bands[7].frequency)
        #expect(decoded.bands[8].kind == DSPToneCurve.defaultGrid[8].kind)
        #expect(decoded.bands[9].kind == DSPToneCurve.defaultGrid[9].kind)
    }

    @Test func headphonesPeakIsABoostAndTrimLowersIt() {
        let raw = DSPParametricEQ.peakMagnitude(.shippedHeadphones(), sampleRate: StreamFormat.cdRate, minHz: 20, maxHz: 20_000)
        #expect(raw.db > 2)
        var trimmed = DSPToneCurve.shippedHeadphones()
        trimmed.trimDb = -3.5
        let after = DSPParametricEQ.peakMagnitude(trimmed, sampleRate: StreamFormat.cdRate, minHz: 20, maxHz: 20_000)
        #expect(abs((after.db) - (raw.db - 3.5)) <= 0.25)
    }

    @Test func flattenKeepsFrequenciesAndDropsCuts() {
        var curve = DSPToneCurve.shippedSmallRoom()
        let hz = curve.bands.map(\.frequency)
        curve = curve.flattened()
        #expect(curve.bands.map(\.frequency) == hz)
        #expect(!(curve.bands[0].enabled))
        #expect(curve.bands[1].gainDb == 0)
        #expect(!(curve.isShaping))
    }

    @Test func listeningStoryNamesToneWhenShaping() {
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
            toneShaping: true,
            toneTrimDb: -3
        )
        let story = dspPaintStory(snap)
        #expect(story.chips.contains("PEQ"))
        #expect(story.extra.contains("Room / Headphones PEQ"))
        var geqSnap = snap
        geqSnap.toneKindCode = 2
        let geqStory = dspPaintStory(geqSnap)
        #expect(geqStory.chips.contains("GEQ"))
        #expect(geqStory.extra.contains("Room / Headphones GEQ"))
        var irSnap = snap
        irSnap.toneKindCode = 3
        let irStory = dspPaintStory(irSnap)
        #expect(irStory.chips.contains("IR"))
        #expect(irStory.extra.contains("Room / Headphones IR"))
        let peqCurve = DSPToneCurve.default
        #expect(peqCurve.shortBadge == "PEQ")
        #expect(peqCurve.sectionTitle == "EQ · Parametric")
        #expect(peqCurve.explainerToneKindCode == 1)
        let geqCurve = DSPToneCurve(
            on: true,
            trimDb: 0,
            bands: [],
            graphicNodes: [DSPToneGraphicNode(hz: 100, db: 1), DSPToneGraphicNode(hz: 1_000, db: -1)]
        )
        #expect(geqCurve.shortBadge == "GEQ")
        #expect(geqCurve.sectionTitle == "EQ · Graphic")
        #expect(geqCurve.explainerToneKindCode == 2)
        let convCurve = DSPToneCurve(
            on: true,
            trimDb: 0,
            bands: [],
            graphicNodes: [],
            convolution: DSPToneConvolution(
                id: UUID(),
                name: "Room",
                fileName: "room.wav",
                fileSampleRate: 48_000,
                channelCount: 1,
                tapCountAtFileRate: 256
            )
        )
        #expect(convCurve.shortBadge == "IR")
        #expect(convCurve.sectionTitle == "EQ · Convolution")
        #expect(convCurve.explainerToneKindCode == 3)
        let hold = dspPaintHold(multiplier: 4, outputRateLabel: "176.4 kHz", toneShaping: true)
        #expect(hold.chips.contains("PEQ"))
        #expect(hold.ring.contains("Room / Headphones PEQ"))
        snap.toneShaping = false
        #expect(!(dspPaintStory(snap).chips.contains("PEQ")))
        snap.toneABBypass = true
        let ab = dspPaintStory(snap)
        #expect(ab.chips.contains("A/B Curve Off"))
        #expect(ab.extra.contains("PEQ Bypass"))
        #expect(ab.extra.contains("bypassed on System B"))
        #expect(!(ab.chips.contains("PEQ")))
    }

    @Test func toneABBypassRestoresDryTapAndPackedMatchesUnity() {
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
            Issue.record("pipeline")
            return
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
        #expect(abs(toneWet[20] - want) <= 1e-4)
        #expect(abs(toneAB[20] - snapped[20]) <= 1e-5)
        #expect(abs(toneAB[21] - snapped[21]) <= 1e-5)
        #expect(packedAB == packedDry)
        #expect(packedWet != packedAB)
    }

    @Test func toneResponseUnifiedSpecMatchesDesignAcrossShapes() {
        var peq = DSPToneCurve.default
        peq.on = true
        peq.trimDb = -2.0
        peq.bands = DSPToneCurve.defaultGrid
        peq.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1.2)
        let peqDesign = DSPToneDesign.make(curve: peq, sampleRate: StreamFormat.dvdRate, synthesizeFIR: false)

        let trace = DSPToneResponse.magnitudeTrace(peq, sampleRate: StreamFormat.dvdRate, minHz: 20, maxHz: 20_000, count: 32)
        #expect(trace.count == 33)
        for pt in trace {
            #expect(abs(pt.db - peqDesign.magnitudeDb(atHz: pt.hz)) <= 1e-4)
        }
        let peak = DSPToneResponse.peakMagnitude(peq, sampleRate: StreamFormat.dvdRate, minHz: 20, maxHz: 20_000, count: 128)
        #expect(abs(peak.db - 4.0) < 0.35)

        let meanDb = DSPToneResponse.meanLevelDb(peq, sampleRate: StreamFormat.dvdRate, minHz: 20, maxHz: 20_000, count: 32)
        #expect(meanDb.isFinite)

        let graphic = DSPToneCurve(
            on: true,
            trimDb: -1.5,
            bands: [],
            graphicNodes: [
                DSPToneGraphicNode(hz: 60, db: 2),
                DSPToneGraphicNode(hz: 1_000, db: -3),
                DSPToneGraphicNode(hz: 16_000, db: 1),
            ]
        )
        #expect(abs(DSPToneResponse.magnitudeDb(graphic, sampleRate: StreamFormat.cdRate, atHz: 1_000) - -4.5) < 0.05)

        var halfIR = [Double](repeating: 0, count: 16)
        halfIR[0] = 0.5
        let irPeak = DSPToneResponse.convolutionPeakMagnitudeDb(
            ir: halfIR,
            sampleRate: StreamFormat.dvdRate,
            minHz: 20,
            maxHz: 20_000,
            count: 64
        )
        #expect(abs(irPeak - -6.0206) < 0.15)
    }
}
