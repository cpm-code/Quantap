@testable import Quantap
import XCTest

final class DSPConvolutionIRTests: XCTestCase {
    func testResampleIdentity() {
        let ir = [1.0, 0.5, 0.0, -0.25]
        let out = DSPConvolutionImport.resample(ir, from: StreamFormat.dvdRate, to: StreamFormat.dvdRate)
        XCTAssertEqual(out, ir)
    }

    func testResampleDoublesLength() {
        let ir = [1.0, 0.0, -1.0, 0.0]
        let out = DSPConvolutionImport.resample(ir, from: StreamFormat.dvdRate, to: 96_000)
        XCTAssertEqual(out.count, 8)
    }

    func testResampleKeepsTheIRGainUpAndDown() {
        let box = [Double](repeating: 1.0 / 64, count: 64)
        for (from, to) in [(StreamFormat.dvdRate, 96_000.0), (StreamFormat.cdRate, 192_000.0), (96_000.0, StreamFormat.cdRate), (192_000.0, StreamFormat.cdRate), (StreamFormat.dvdRate, StreamFormat.cdRate)] {
            let out = DSPConvolutionImport.resample(box, from: from, to: to)
            XCTAssertEqual(out.count, Int((64 * to / from).rounded()), "\(from) → \(to)")
            XCTAssertEqual(out.reduce(0, +), 1, accuracy: 0.03, "DC gain \(from) → \(to)")
        }
    }

    private static func hannTone(hz: Double, rate: Double, count: Int) -> [Double] {
        (0..<count).map { i in
            let w = 0.5 - 0.5 * cos(2 * Double.pi * Double(i) / Double(count - 1))
            return w * cos(2 * Double.pi * hz * Double(i) / rate)
        }
    }

    func testDownsampleRejectsContentAboveTheNewNyquist() {
        let tone = Self.hannTone(hz: 43_200, rate: 96_000, count: 4_096)
        let out = DSPConvolutionImport.resample(tone, from: 96_000, to: StreamFormat.cdRate)
        XCTAssertLessThan(out.map(abs).max() ?? 1, 1e-6, "43.2 kHz must not fold into the 44.1 kHz band")
    }

    func testDownsampleKeepsAnInBandToneAtTheRateScaledGain() {
        let tone = Self.hannTone(hz: 5_000, rate: 96_000, count: 4_096)
        let out = DSPConvolutionImport.resample(tone, from: 96_000, to: StreamFormat.cdRate)
        XCTAssertEqual(out.map(abs).max() ?? 0, 96_000 / StreamFormat.cdRate, accuracy: 0.01)
    }

    func testUpsampleStopsAtMaxTaps() {
        let ir = [Double](repeating: 0.001, count: DSPConvolutionStore.maxTaps)
        let out = DSPConvolutionImport.resample(ir, from: StreamFormat.cdRate, to: 192_000)
        XCTAssertEqual(out.count, DSPConvolutionStore.maxTaps)
    }

    func testStoreRoundTripMono() throws {
        let id = UUID()
        let left = [1.0, 0.5, 0.25, 0.125]
        try DSPConvolutionStore.save(id: id, sampleRate: StreamFormat.cdRate, left: left, right: nil)
        defer { DSPConvolutionStore.remove(id: id) }
        let loaded = try XCTUnwrap(DSPConvolutionStore.load(id: id))
        XCTAssertEqual(loaded.sampleRate, StreamFormat.cdRate, accuracy: 0.1)
        XCTAssertEqual(loaded.left, left)
        XCTAssertNil(loaded.right)
    }

    func testCurveExclusiveUsesConvolution() {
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
        XCTAssertTrue(curve.usesConvolution)
        XCTAssertFalse(curve.usesGraphicEQ)
        XCTAssertTrue(curve.isShaping)
    }

    func testChipSubtitleDropsDuplicateChannel() {
        let meta = DSPToneConvolution(
            id: UUID(),
            name: "AutoEq",
            fileName: "AutoEq.wav",
            fileSampleRate: StreamFormat.dvdRate,
            channelCount: 2,
            tapCountAtFileRate: 8
        )
        XCTAssertEqual(meta.chipSubtitle(sourceRate: StreamFormat.dvdRate), "AutoEq")
        XCTAssertEqual(meta.chipSubtitle(sourceRate: 96_000), "AutoEq · resampled from 48 k")
    }

    func testSoloingIgnoresConvolution() {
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
        XCTAssertEqual(curve.soloing(band: 0), curve)
    }

    func testDesignCarriesStereoIRR() throws {
        let id = UUID()
        let left = [1.0, 0.0, 0.0, 0.0]
        let right = [0.0, 1.0, 0.0, 0.0]
        try DSPConvolutionStore.save(id: id, sampleRate: StreamFormat.dvdRate, left: left, right: right)
        defer { DSPConvolutionStore.remove(id: id) }
        var curve = DSPToneCurve.default
        curve.on = true
        curve.convolution = DSPToneConvolution(
            id: id,
            name: "stereo",
            fileName: "stereo.wav",
            fileSampleRate: StreamFormat.dvdRate,
            channelCount: 2,
            tapCountAtFileRate: 4
        )
        let design = DSPToneDesign.make(curve: curve, sampleRate: StreamFormat.dvdRate)
        XCTAssertEqual(design.graphicIR, left)
        XCTAssertEqual(design.graphicIRR, right)
        XCTAssertTrue(design.kindLabel.hasPrefix("convolution"))
        XCTAssertFalse(design.bypass)
    }

    func testConvolutionMagnitudeShowsIRNotFlatTrim() throws {
        let id = UUID()
        // Unit impulse delayed: |H| ≈ 0 dB everywhere.
        let left = [0.0, 0.0, 1.0, 0.0]
        try DSPConvolutionStore.save(id: id, sampleRate: StreamFormat.dvdRate, left: left, right: nil)
        defer { DSPConvolutionStore.remove(id: id) }
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = 0
        curve.convolution = DSPToneConvolution(
            id: id,
            name: "delay",
            fileName: "delay.wav",
            fileSampleRate: StreamFormat.dvdRate,
            channelCount: 1,
            tapCountAtFileRate: 4
        )
        let design = DSPToneDesign.make(curve: curve, sampleRate: StreamFormat.dvdRate)
        let db = design.magnitudeDb(atHz: 1_000)
        XCTAssertEqual(db, 0, accuracy: 0.05)

        curve.trimDb = -6
        let trimmed = DSPToneDesign.make(curve: curve, sampleRate: StreamFormat.dvdRate)
        XCTAssertEqual(trimmed.magnitudeDb(atHz: 1_000), -6, accuracy: 0.1)
    }

    func testStoreLoadSurvivesUnalignedDataCopy() throws {
        let id = UUID()
        let left = [0.25, -0.5, 0.125]
        try DSPConvolutionStore.save(id: id, sampleRate: 96_000, left: left, right: [1, 0, -1])
        defer { DSPConvolutionStore.remove(id: id) }
        let loaded = try XCTUnwrap(DSPConvolutionStore.load(id: id))
        XCTAssertEqual(loaded.sampleRate, 96_000, accuracy: 0.1)
        XCTAssertEqual(loaded.left, left)
        XCTAssertEqual(loaded.right, [1, 0, -1])
    }

    func testRemoveUnlessReferencedKeepsSharedIR() throws {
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
        XCTAssertNotNil(DSPConvolutionStore.load(id: id))

        // After the preset is gone and Live does not use it, delete.
        let refs2 = DSPConvolutionStore.referencedIDs(live: flat, presets: [])
        DSPConvolutionStore.removeUnlessReferenced(id: id, by: refs2)
        XCTAssertNil(DSPConvolutionStore.load(id: id))
    }

    func testConvolutionAndSketchCachesStayCoherentAcrossOverwriteAndRemove() throws {
        let id = UUID()
        try DSPConvolutionStore.save(id: id, sampleRate: StreamFormat.dvdRate, left: [1, 0, 0, 0], right: nil)
        defer { DSPConvolutionStore.remove(id: id) }

        let meta = DSPToneConvolution(
            id: id, name: "cache", fileName: "cache.wav", fileSampleRate: StreamFormat.dvdRate, channelCount: 1, tapCountAtFileRate: 4
        )
        let ir96First = try XCTUnwrap(DSPConvolutionImport.sourceRateIR(meta, sourceRate: 96_000))
        let ir96Cached = try XCTUnwrap(DSPConvolutionImport.sourceRateIR(meta, sourceRate: 96_000))
        XCTAssertEqual(ir96First.left, ir96Cached.left)

        var curve = DSPToneCurve.default
        curve.on = true
        curve.convolution = meta
        let traceUnity = DSPParametricEQ.magnitudeTrace(curve, sampleRate: StreamFormat.dvdRate, minHz: 20, maxHz: 20_000, count: 32)
        let traceUnityCached = DSPParametricEQ.magnitudeTrace(curve, sampleRate: StreamFormat.dvdRate, minHz: 20, maxHz: 20_000, count: 32)
        XCTAssertEqual(traceUnity.map(\.db), traceUnityCached.map(\.db))
        XCTAssertEqual(traceUnity.map(\.hz), traceUnityCached.map(\.hz))

        // Overwriting the same IR UUID with half amplitude (-6 dB) invalidates store, resample, and trace caches.
        try DSPConvolutionStore.save(id: id, sampleRate: StreamFormat.dvdRate, left: [0.5, 0, 0, 0], right: nil)
        let traceHalf = DSPParametricEQ.magnitudeTrace(curve, sampleRate: StreamFormat.dvdRate, minHz: 20, maxHz: 20_000, count: 32)
        XCTAssertEqual(traceHalf[16].db - traceUnity[16].db, -6.0206, accuracy: 0.1)

        let snapA = DSPComboSnapshot(
            enabled: true, multiplierMode: .times2, multiplier: 2, taps: 4_096,
            phase: .default, passband: .default, allowImaging: false, prototype: .default,
            phaseMath: .default, hybridSplit: .default, convolve: .default,
            soloDelta: false, outputRateLabel: "88.2 k", delaySeconds: 0.5, delayRemainingSeconds: 0.4
        )
        let snapB = snapA.withLiveDelay(remaining: 0.1)
        let plotA = DSPHearingSketch.make(snapA)
        let plotB = DSPHearingSketch.make(snapB)
        XCTAssertEqual(plotA.traces.map(\DSPHearingTrace.samples), plotB.traces.map(\DSPHearingTrace.samples))
        XCTAssertEqual(plotA.peakFraction, plotB.peakFraction, accuracy: 1e-12)
        XCTAssertEqual(plotA.caption, plotB.caption)
    }
}
