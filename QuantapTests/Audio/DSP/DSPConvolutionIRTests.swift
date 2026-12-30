import AVFoundation
@testable import Quantap
import QuantapCore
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
        let plotA = DSPExplainerSketch.make(snapA)
        let plotB = DSPExplainerSketch.make(snapB)
        #expect(plotA.traces.map(\DSPExplainerTrace.samples) == plotB.traces.map(\DSPExplainerTrace.samples))
        #expect(abs((plotA.peakFraction) - (plotB.peakFraction)) <= 1e-12)
        #expect(plotA.caption == plotB.caption)
    }

    private func writeFloat32WAV(left: [Float], right: [Float]? = nil, sampleRate: Double = 48_000) throws -> URL {
        let channels: AVAudioChannelCount = right == nil ? 1 : 2
        let format = try #require(AVAudioFormat(standardFormatWithSampleRate: sampleRate, channels: channels))
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-ir-\(UUID().uuidString).wav")
        let file = try AVAudioFile(forWriting: url, settings: format.settings, commonFormat: .pcmFormatFloat32, interleaved: false)
        let buffer = try #require(AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(left.count)))
        buffer.frameLength = AVAudioFrameCount(left.count)
        guard let chans = buffer.floatChannelData else {
            throw CocoaError(.fileWriteUnknown)
        }
        for i in left.indices {
            chans[0][i] = left[i]
            if let right { chans[1][i] = right[i] }
        }
        try file.write(from: buffer)
        return url
    }

    @MainActor
    @Test func convolutionIRImportAutoAppliesNegativeTrimForHotMonoAndStereoIRs() throws {
        // 1. Hot mono impulse (+6.02 dB passband peak -> conservative -6.1 dB trim)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [2.0], right: nil, sampleRate: 48_000) == -6.1)
        let hotURL = try writeFloat32WAV(left: [2.0, 0, 0, 0])
        defer { try? FileManager.default.removeItem(at: hotURL) }
        let hotImported = DSPConvolutionImport.importFile(at: hotURL)
        guard case .success(let hotResult) = hotImported else {
            Issue.record("expected hot mono IR import to succeed, got \(hotImported)")
            return
        }
        defer { DSPConvolutionStore.remove(id: hotResult.meta.id) }
        #expect(hotResult.autoTrimDb == -6.1)
        #expect(hotResult.caption.contains("auto trim -6.1 dB"))

        let session = StreamSession(preview: .idle)
        let outcome = session.applyImportedIRResult(hotImported)
        guard case .applied(let caption, _) = outcome else {
            Issue.record("expected applyImportedIRResult to apply")
            return
        }
        #expect(session.dsp.dspTone.trimDb == -6.1)
        #expect(caption.contains("auto trim -6.1 dB"))

        // 2. Asymmetric hot stereo IR where Right > Left (L = 0 dB, R = +6.02 dB -> -6.1 dB)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [1.0], right: [2.0], sampleRate: 48_000) == -6.1)

        // 3. Unity (0 dB) and pre-attenuated (-6.02 dB) IRs stay at 0 dB (never auto-boosted)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [1.0], right: nil, sampleRate: 48_000) == 0)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [0.5], right: [0.25], sampleRate: 48_000) == 0)
        let preAttenURL = try writeFloat32WAV(left: [0.5, 0, 0, 0])
        defer { try? FileManager.default.removeItem(at: preAttenURL) }
        let preAttenImported = DSPConvolutionImport.importFile(at: preAttenURL)
        guard case .success(let preAttenResult) = preAttenImported else {
            Issue.record("expected pre-attenuated IR import to succeed, got \(preAttenImported)")
            return
        }
        defer { DSPConvolutionStore.remove(id: preAttenResult.meta.id) }
        #expect(preAttenResult.autoTrimDb == 0)
        #expect(!preAttenResult.caption.contains("auto trim"))
        _ = session.applyImportedIRResult(preAttenImported)
        #expect(session.dsp.dspTone.trimDb == 0)

        // 4. Extreme gain (+40 dB) clamps to valid minimum trimDb
        let extremeTrim = DSPConvolutionImport.recommendedAutoTrimDb(left: [100.0], right: nil, sampleRate: 48_000)
        #expect(extremeTrim == DSPToneCurve.clampTrimDb(-40.0))
        #expect(extremeTrim == DSPToneCurve.minTrimDb)

        // 5. Multi-tap IR with time-domain sample peaks <= 1.0 but +6.02 dB passband gain
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [0.5, 0.5, 0.5, 0.5], right: nil, sampleRate: 48_000) == -6.1)

        // 6. Stereo WAV file import where Right > Left applies conservative trim from louder channel
        let stereoURL = try writeFloat32WAV(left: [1.0, 0, 0, 0], right: [2.0, 0, 0, 0])
        defer { try? FileManager.default.removeItem(at: stereoURL) }
        let stereoImported = DSPConvolutionImport.importFile(at: stereoURL)
        guard case .success(let stereoResult) = stereoImported else {
            Issue.record("expected stereo IR import to succeed, got \(stereoImported)")
            return
        }
        defer { DSPConvolutionStore.remove(id: stereoResult.meta.id) }
        #expect(stereoResult.autoTrimDb == -6.1)
        #expect(stereoResult.caption.contains("auto trim -6.1 dB"))

        // 7. Threshold boundary (< 0.05 dB ignored, >= 0.05 dB trimmed) and degenerate inputs
        let tinyBoost = pow(10.0, 0.02 / 20.0)
        let smallBoost = pow(10.0, 0.08 / 20.0)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [tinyBoost], right: nil, sampleRate: 48_000) == 0)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [smallBoost], right: nil, sampleRate: 48_000) == -0.1)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [], right: nil, sampleRate: 48_000) == 0)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [0, 0, 0, 0], right: nil, sampleRate: 48_000) == 0)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [2.0], right: nil, sampleRate: 0) == 0)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [2.0], right: nil, sampleRate: .nan) == 0)
        #expect(DSPConvolutionImport.recommendedAutoTrimDb(left: [2.0], right: nil, sampleRate: 20) == 0)
    }

    @Test func convolutionStoreRejectsNonFiniteSamplesAndInvalidRatesWithoutPoisoningCache() throws {
        let id = UUID()
        defer { DSPConvolutionStore.remove(id: id) }

        #expect(throws: Error.self) {
            try DSPConvolutionStore.save(id: id, sampleRate: 48_000, left: [0.0, .nan, 0.0], right: nil)
        }
        #expect(DSPConvolutionStore.load(id: id) == nil)
        #expect(!FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: id).path))

        #expect(throws: Error.self) {
            try DSPConvolutionStore.save(id: id, sampleRate: 48_000, left: [1.0, 0.0], right: [0.0, .infinity])
        }
        #expect(DSPConvolutionStore.load(id: id) == nil)

        #expect(throws: Error.self) {
            try DSPConvolutionStore.save(id: id, sampleRate: 0, left: [1.0, 0.0], right: nil)
        }
        #expect(throws: Error.self) {
            try DSPConvolutionStore.save(id: id, sampleRate: .nan, left: [1.0, 0.0], right: nil)
        }
        #expect(DSPConvolutionStore.load(id: id) == nil)

        // Corrupt on-disk .qir with a NaN sample must fail load cleanly rather than returning NaN.
        try DSPConvolutionStore.save(id: id, sampleRate: 48_000, left: [1.0, 0.5, 0.25, 0.0], right: nil)
        let url = DSPConvolutionStore.url(for: id)
        var raw = try Data(contentsOf: url)
        #expect(raw.count == 24 + 4 * 8)
        let nanBits = Double.nan.bitPattern.littleEndian
        withUnsafeBytes(of: nanBits) { bytes in
            raw.replaceSubrange(24..<(24 + 8), with: bytes)
        }
        DSPConvolutionStore.remove(id: id)
        try raw.write(to: url)
        #expect(DSPConvolutionStore.load(id: id) == nil)
    }

    @Test func convolutionImportCentersCropWindowAroundLinearPhasePeak() throws {
        let total = 100_000
        let peakIdx = 50_000
        var samples = [Float](repeating: 0.001, count: total)
        samples[peakIdx] = 1.0
        let url = try writeFloat32WAV(left: samples, sampleRate: 48_000)
        defer { try? FileManager.default.removeItem(at: url) }

        let imported = DSPConvolutionImport.importFile(at: url)
        guard case .success(let result) = imported else {
            Issue.record("expected centered crop import to succeed, got \(imported)")
            return
        }
        defer { DSPConvolutionStore.remove(id: result.meta.id) }
        #expect(result.meta.tapCountAtFileRate == DSPConvolutionStore.maxTaps)

        let stored = try #require(DSPConvolutionStore.load(id: result.meta.id))
        #expect(stored.left.count == DSPConvolutionStore.maxTaps)
        let maxIndex = stored.left.enumerated().max(by: { abs($0.element) < abs($1.element) })?.offset ?? -1
        let expectedCenter = DSPConvolutionStore.maxTaps / 2
        #expect(abs(maxIndex - expectedCenter) <= 2)
        #expect(abs(stored.left[maxIndex] - 1.0) < 1e-5)
        // Both cropped edges must taper to 0 rather than truncating at raw step amplitude.
        #expect(abs(stored.left[0]) < 1e-6)
        #expect(abs(stored.left[stored.left.count - 1]) < 1e-6)
    }

    @Test func convolutionStoreLoadWithPrecomputedStampMatchesAndRejectsOversizedStamp() throws {
        let id = UUID()
        defer { DSPConvolutionStore.remove(id: id) }
        try DSPConvolutionStore.save(id: id, sampleRate: 48_000, left: [1.0, -0.5, 0.25], right: [0.5, 0.25, -0.125])
        let url = DSPConvolutionStore.url(for: id)
        var stamp = try #require(FileStatStamp.read(path: url.path))

        let direct = try #require(DSPConvolutionStore.load(id: id))
        let stamped = try #require(DSPConvolutionStore.load(id: id, precomputedStamp: stamp))
        #expect(stamped.sampleRate == direct.sampleRate)
        #expect(stamped.left == direct.left)
        #expect(stamped.right == direct.right)

        stamp.size = off_t(24 + DSPConvolutionStore.maxTaps * 8 * 2 + 1)
        #expect(DSPConvolutionStore.load(id: id, precomputedStamp: stamp) == nil)
    }
}
