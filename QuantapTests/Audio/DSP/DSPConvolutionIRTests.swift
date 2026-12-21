@testable import Quantap
import Testing

struct DSPConvolutionIRTests {
    private static let catalog: [Double] = [
        StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.cdTimes2, StreamFormat.dvdTimes2,
        StreamFormat.cdTimes4, StreamFormat.dvdTimes4, StreamFormat.cdTimes8, StreamFormat.dvdTimes8,
        StreamFormat.cdTimes16, StreamFormat.dvdTimes16,
    ]

    @Test func resampleIdentity() {
        let ir = [1.0, 0.5, 0.0, -0.25]
        for rate in Self.catalog {
            let out = DSPConvolutionImport.resample(ir, from: rate, to: rate)
            #expect(out == ir, "identity \(rate)")
        }
    }

    @Test func resampleDoublesLength() {
        let ir = [1.0, 0.0, -1.0, 0.0]
        for from in Self.catalog {
            let to = from * 2
            guard Self.catalog.contains(where: { abs($0 - to) < 0.5 }) else { continue }
            let out = DSPConvolutionImport.resample(ir, from: from, to: to)
            #expect(out.count == 8, "\(from) → \(to)")
        }
    }

    @Test func resampleKeepsTheIRGainUpAndDown() {
        // A 64-tap box loses DC once a large downsample leaves only a handful of taps.
        let taps = 512
        let box = [Double](repeating: 1.0 / Double(taps), count: taps)
        for from in Self.catalog {
            for to in Self.catalog {
                let out = DSPConvolutionImport.resample(box, from: from, to: to)
                #expect(out.count == Int((Double(taps) * to / from).rounded()), "\(from) → \(to)")
                #expect(abs((out.reduce(0, +)) - 1) <= 0.03, "DC gain \(from) → \(to)")
            }
        }
    }

    private static func hannTone(hz: Double, rate: Double, count: Int) -> [Double] {
        (0..<count).map { i in
            let w = 0.5 - 0.5 * cos(2 * Double.pi * Double(i) / Double(count - 1))
            return w * cos(2 * Double.pi * hz * Double(i) / rate)
        }
    }

    @Test func downsampleRejectsContentAboveTheNewNyquist() {
        for from in Self.catalog {
            for to in Self.catalog where from > to + 0.5 {
                let hz = (to / 2 + from / 2) / 2
                let tone = Self.hannTone(hz: hz, rate: from, count: 4_096)
                let out = DSPConvolutionImport.resample(tone, from: from, to: to)
                #expect(out.map(abs).max() ?? 1 < 1e-5, "\(hz) Hz must not fold \(from) → \(to)")
            }
        }
    }

    @Test func downsampleKeepsAnInBandToneAtTheRateScaledGain() {
        for from in Self.catalog {
            for to in Self.catalog where from > to + 0.5 {
                let hz = min(5_000, to / 8)
                let tone = Self.hannTone(hz: hz, rate: from, count: 4_096)
                let out = DSPConvolutionImport.resample(tone, from: from, to: to)
                let want = from / to
                #expect(abs((out.map(abs).max() ?? 0) - want) <= 0.02 * want, "in-band \(from) → \(to)")
            }
        }
    }

    @Test func upsampleStopsAtMaxTaps() {
        let ir = [Double](repeating: 0.001, count: DSPConvolutionStore.maxTaps)
        for from in Self.catalog {
            for to in Self.catalog where to > from + 0.5 {
                let out = DSPConvolutionImport.resample(ir, from: from, to: to)
                #expect(out.count == DSPConvolutionStore.maxTaps, "\(from) → \(to)")
            }
        }
    }

    @Test(arguments: [0.0, -1.0, Double.nan, Double.infinity, -Double.infinity])
    func resampleRejectsNonPositiveRates(_ bad: Double) {
        let ir = [1.0, 0.5, 0.0]
        for rate in Self.catalog {
            #expect(DSPConvolutionImport.resample(ir, from: bad, to: rate).isEmpty)
            #expect(DSPConvolutionImport.resample(ir, from: rate, to: bad).isEmpty)
        }
        #expect(DSPConvolutionImport.resample(ir, from: bad, to: bad).isEmpty)
    }

    @Test func resampleEmptyIRStaysEmpty() {
        for from in Self.catalog {
            for to in Self.catalog {
                #expect(DSPConvolutionImport.resample([], from: from, to: to).isEmpty)
            }
            #expect(DSPConvolutionImport.resample([], from: 0, to: from).isEmpty)
            #expect(DSPConvolutionImport.resample([], from: from, to: 0).isEmpty)
        }
    }

    @Test func sourceRateIRRejectsInvalidSourceRates() throws {
        let id = UUID()
        try DSPConvolutionStore.save(id: id, sampleRate: StreamFormat.dvdRate, left: [1, 0.5, 0], right: [0.25, 0, -0.25])
        defer { DSPConvolutionStore.remove(id: id) }
        let meta = DSPToneConvolution(
            id: id, name: "reject", fileName: "reject.wav", fileSampleRate: StreamFormat.dvdRate, channelCount: 2, tapCountAtFileRate: 3
        )
        for rate in Self.catalog {
            let pair = try #require(DSPConvolutionImport.sourceRateIR(meta, sourceRate: rate))
            #expect(!pair.left.isEmpty)
            #expect(pair.right?.isEmpty == false)
        }
        for bad in [0.0, -1.0, Double.nan, Double.infinity, -Double.infinity] {
            #expect(DSPConvolutionImport.sourceRateIR(meta, sourceRate: bad) == nil)
        }
    }

    @Test func storeRoundTripMono() throws {
        let left = [1.0, 0.5, 0.25, 0.125]
        for rate in Self.catalog {
            let id = UUID()
            try DSPConvolutionStore.save(id: id, sampleRate: rate, left: left, right: nil)
            defer { DSPConvolutionStore.remove(id: id) }
            let loaded = try #require(DSPConvolutionStore.load(id: id))
            #expect(abs((loaded.sampleRate) - rate) <= 0.1)
            #expect(loaded.left == left)
            #expect(loaded.right == nil)
        }
    }

    @Test func curveExclusiveUsesConvolution() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.convolution = DSPToneConvolution(
            id: UUID(),
            name: "test",
            fileName: "test.wav",
            fileSampleRate: StreamFormat.dvdRate,
            channelCount: 1,
            tapCountAtFileRate: 4
        )
        #expect(curve.usesConvolution)
        #expect(!(curve.usesGraphicEQ))
        #expect(curve.isShaping)
    }

    @Test func chipSubtitleDropsDuplicateChannel() {
        for rate in Self.catalog {
            let fileMeta = DSPToneConvolution(
                id: UUID(),
                name: "AutoEq",
                fileName: "AutoEq.wav",
                fileSampleRate: rate,
                channelCount: 2,
                tapCountAtFileRate: 8
            )
            #expect(fileMeta.chipSubtitle(sourceRate: rate) == "AutoEq")
            for source in Self.catalog where abs(source - rate) > 0.5 {
                #expect(fileMeta.chipSubtitle(sourceRate: source).hasPrefix("AutoEq · resampled from "))
            }
        }
    }

    @Test func soloingIgnoresConvolution() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.convolution = DSPToneConvolution(
            id: UUID(),
            name: "ir",
            fileName: "ir.wav",
            fileSampleRate: StreamFormat.cdRate,
            channelCount: 1,
            tapCountAtFileRate: 4
        )
        #expect(curve.soloing(band: 0) == curve)
    }

    @Test func designCarriesStereoIRR() throws {
        let left = [1.0, 0.0, 0.0, 0.0]
        let right = [0.0, 1.0, 0.0, 0.0]
        for rate in Self.catalog {
            let id = UUID()
            try DSPConvolutionStore.save(id: id, sampleRate: rate, left: left, right: right)
            defer { DSPConvolutionStore.remove(id: id) }
            var curve = DSPToneCurve.default
            curve.on = true
            curve.convolution = DSPToneConvolution(
                id: id,
                name: "stereo",
                fileName: "stereo.wav",
                fileSampleRate: rate,
                channelCount: 2,
                tapCountAtFileRate: 4
            )
            let design = DSPToneDesign.make(curve: curve, sampleRate: rate)
            #expect(design.graphicIR == left)
            #expect(design.graphicIRR == right)
            #expect(design.kindLabel.hasPrefix("convolution"))
            #expect(!(design.bypass))
        }
    }

    @Test func convolutionMagnitudeShowsIRNotFlatTrim() throws {
        // Unit impulse delayed: |H| ≈ 0 dB everywhere.
        let left = [0.0, 0.0, 1.0, 0.0]
        for rate in Self.catalog {
            let id = UUID()
            try DSPConvolutionStore.save(id: id, sampleRate: rate, left: left, right: nil)
            defer { DSPConvolutionStore.remove(id: id) }
            var curve = DSPToneCurve.default
            curve.on = true
            curve.trimDb = 0
            curve.convolution = DSPToneConvolution(
                id: id,
                name: "delay",
                fileName: "delay.wav",
                fileSampleRate: rate,
                channelCount: 1,
                tapCountAtFileRate: 4
            )
            let design = DSPToneDesign.make(curve: curve, sampleRate: rate)
            let db = design.magnitudeDb(atHz: 1_000)
            #expect(abs(db - 0) <= 0.05)

            curve.trimDb = -6
            let trimmed = DSPToneDesign.make(curve: curve, sampleRate: rate)
            #expect(abs((trimmed.magnitudeDb(atHz: 1_000)) - -6) <= 0.1)
        }
    }

    @Test func storeLoadSurvivesUnalignedDataCopy() throws {
        let left = [0.25, -0.5, 0.125]
        for rate in Self.catalog {
            let id = UUID()
            try DSPConvolutionStore.save(id: id, sampleRate: rate, left: left, right: [1, 0, -1])
            defer { DSPConvolutionStore.remove(id: id) }
            let loaded = try #require(DSPConvolutionStore.load(id: id))
            #expect(abs((loaded.sampleRate) - rate) <= 0.1)
            #expect(loaded.left == left)
            #expect(loaded.right == [1, 0, -1])
        }
    }

    @Test func removeUnlessReferencedKeepsSharedIR() throws {
        let id = UUID()
        try DSPConvolutionStore.save(id: id, sampleRate: StreamFormat.dvdRate, left: [1, 0], right: nil)
        defer { DSPConvolutionStore.remove(id: id) }
        var live = DSPToneCurve.default
        live.convolution = DSPToneConvolution(
            id: id,
            name: "live",
            fileName: "live.wav",
            fileSampleRate: StreamFormat.dvdRate,
            channelCount: 1,
            tapCountAtFileRate: 2
        )
        let preset = DSPToneUserConfig(id: UUID(), name: "keep", curve: live)
        // Leaving Live for a flat curve must not delete while a preset holds the id.
        var flat = DSPToneCurve.default
        flat.on = true
        let refs = DSPConvolutionStore.referencedIDs(live: flat, presets: [preset])
        DSPConvolutionStore.removeUnlessReferenced(id: id, by: refs)
        #expect(DSPConvolutionStore.load(id: id) != nil)

        // After the preset is gone and Live does not use it, delete.
        let refs2 = DSPConvolutionStore.referencedIDs(live: flat, presets: [])
        DSPConvolutionStore.removeUnlessReferenced(id: id, by: refs2)
        #expect(DSPConvolutionStore.load(id: id) == nil)
    }

    @Test func convolutionAndSketchCachesStayCoherentAcrossOverwriteAndRemove() throws {
        for fileRate in Self.catalog {
            let id = UUID()
            try DSPConvolutionStore.save(id: id, sampleRate: fileRate, left: [1, 0, 0, 0], right: nil)
            defer { DSPConvolutionStore.remove(id: id) }

            let meta = DSPToneConvolution(
                id: id, name: "cache", fileName: "cache.wav", fileSampleRate: fileRate, channelCount: 1, tapCountAtFileRate: 4
            )
            for sourceRate in Self.catalog {
                let first = try #require(DSPConvolutionImport.sourceRateIR(meta, sourceRate: sourceRate))
                let cached = try #require(DSPConvolutionImport.sourceRateIR(meta, sourceRate: sourceRate))
                #expect(first.left == cached.left, "cache \(fileRate) → \(sourceRate)")
            }

            var curve = DSPToneCurve.default
            curve.on = true
            curve.convolution = meta
            let traceUnity = DSPParametricEQ.magnitudeTrace(curve, sampleRate: fileRate, minHz: 20, maxHz: 20_000, count: 32)
            let traceUnityCached = DSPParametricEQ.magnitudeTrace(curve, sampleRate: fileRate, minHz: 20, maxHz: 20_000, count: 32)
            #expect(traceUnity.map(\.db) == traceUnityCached.map(\.db))
            #expect(traceUnity.map(\.hz) == traceUnityCached.map(\.hz))

            // Overwriting the same IR UUID with half amplitude (-6 dB) invalidates store, resample, and trace caches.
            try DSPConvolutionStore.save(id: id, sampleRate: fileRate, left: [0.5, 0, 0, 0], right: nil)
            let traceHalf = DSPParametricEQ.magnitudeTrace(curve, sampleRate: fileRate, minHz: 20, maxHz: 20_000, count: 32)
            #expect(abs((traceHalf[16].db - traceUnity[16].db) - -6.0206) <= 0.1, "overwrite \(fileRate)")
        }

        let snapA = DSPComboSnapshot(
            enabled: true, multiplierMode: .times2, multiplier: 2, taps: 4_096,
            phase: .default, passband: .default, allowImaging: false, prototype: .default,
            phaseMath: .default, hybridSplit: .default, convolve: .default,
            soloDelta: false, outputRateLabel: "88.2 k", delaySeconds: 0.5, delayRemainingSeconds: 0.4
        )
        let snapB = snapA.withLiveDelay(remaining: 0.1)
        let plotA = DSPHearingSketch.make(snapA)
        let plotB = DSPHearingSketch.make(snapB)
        #expect(plotA.traces.map(\DSPHearingTrace.samples) == plotB.traces.map(\DSPHearingTrace.samples))
        #expect(abs((plotA.peakFraction) - (plotB.peakFraction)) <= 1e-12)
        #expect(plotA.caption == plotB.caption)
    }
}
