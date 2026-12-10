@testable import Quantap
import XCTest

extension SpectrumAlignBinTests {
    func testImagesAboveMixNyquistKeepsPipeDensity() {
        let mixBin = SpectrumDisplayBinning.mixBinHz(sampleRate: StreamFormat.dvdRate, fftSize: 4_096)
        let hpp = SpectrumDisplayBinning.hzPerPixel(fMin: 20, fMax: 100_000, pixels: 800)
        XCTAssertFalse(
            SpectrumDisplayBinning.shouldCollapseToMix(
                hzPerPixel: max(hpp, mixBin * 2),
                mixBinHz: mixBin,
                mixNyquist: 24_000,
                fMax: 100_000
            )
        )
    }

    func testFullZoomSharesMixPassbandKeepsPipeGeometry() {
        let mixBin = SpectrumDisplayBinning.mixBinHz(sampleRate: StreamFormat.dvdRate, fftSize: 32_768)
        let hpp = SpectrumDisplayBinning.hzPerPixel(fMin: 20, fMax: 100_000, pixels: 800)
        XCTAssertTrue(
            SpectrumDisplayBinning.shouldShareMixPassband(
                hzPerPixel: max(hpp, mixBin),
                mixBinHz: mixBin,
                mixNyquist: 24_000,
                fMin: 20,
                fMax: 100_000
            )
        )
        XCTAssertFalse(
            SpectrumDisplayBinning.shouldShareMixPassband(
                hzPerPixel: max(hpp, mixBin),
                mixBinHz: mixBin,
                mixNyquist: 24_000,
                fMin: 24_000,
                fMax: 100_000
            )
        )
    }

    func testDisplayLaneCollapsesPipeOntoMixGrid() {
        let pipeBins = [Float](repeating: -12, count: 65)
        let mixBins = [Float](repeating: -6, count: 16_385)
        let pipe = SpectrumLane(db: pipeBins, dbSecondary: [], sampleRate: 192_000, fftSize: 128)
        let mix = SpectrumLane(db: mixBins, dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 32_768)
        let collapsed = SpectrumDisplayBinning.displayLane(pipe: pipe, mix: mix, fMin: 20, fMax: 20_000, pixels: 800)
        XCTAssertEqual(collapsed.sampleRate, mix.sampleRate, accuracy: 0.5)
        XCTAssertEqual(collapsed.fftSize, mix.fftSize)
        XCTAssertEqual(collapsed.db.count, mix.fftSize / 2 + 1)

        let native = SpectrumDisplayBinning.displayLane(pipe: pipe, mix: mix, fMin: 1_000, fMax: 1_020, pixels: 800)
        XCTAssertEqual(native.sampleRate, pipe.sampleRate, accuracy: 0.5)
        XCTAssertEqual(native.fftSize, pipe.fftSize)
        XCTAssertEqual(native.db.count, pipe.db.count)

        let full = SpectrumDisplayBinning.displayLane(pipe: pipe, mix: mix, fMin: 20, fMax: 100_000, pixels: 800)
        XCTAssertEqual(full.sampleRate, pipe.sampleRate, accuracy: 0.5)
        XCTAssertEqual(full.fftSize, pipe.fftSize)
        XCTAssertEqual(full.db.count, pipe.db.count)
    }

    func testHoldOutputAlignedUsesZeroDelayLag() {
        XCTAssertEqual(
            SpectrumLRebin.holdEndMatchingPipeLag(
                holdHead: 100_000,
                pipeHead: 400_000,
                pipeEnd: 400_000,
                stride: 4,
                tapDelayFrames: 0
            ),
            100_000
        )
        XCTAssertEqual(
            SpectrumLRebin.holdEndMatchingPipeLag(
                holdHead: 100_000,
                pipeHead: 400_000,
                pipeEnd: 400_000 - 1_024,
                stride: 4,
                tapDelayFrames: 0
            ),
            100_000 - 256
        )
    }

    func testSourceWantFramesMatchesShapedShortenedDuration() {
        let tapFFT = 32_768
        for L in [1, 2, 4, 8, 16] {
            let want = SpectrumLRebin.sourceFrames(tapFFT: tapFFT, stride: L) / L
            XCTAssertEqual(want, tapFFT, "L=\(L)")
        }
    }

    func testStrideFromLiveRatesPrefersPipeOverTapRatio() {
        XCTAssertEqual(SpectrumLRebin.stride(pipeRate: 705_600, tapRate: StreamFormat.cdRate, multiplier: 4), 16)
        XCTAssertEqual(SpectrumLRebin.stride(pipeRate: 176_400, tapRate: StreamFormat.cdRate, multiplier: 16), 4)
        XCTAssertEqual(SpectrumLRebin.stride(pipeRate: 0, tapRate: StreamFormat.cdRate, multiplier: 8), 8)
    }

    func testHoldZOHExpandFillsFFTForEveryLegalL() {
        let fftN = 8_192
        for L in [2, 4, 8, 16] {
            let taps = Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(fftN), Int32(L)))
            XCTAssertEqual(taps * L, fftN, "L=\(L)")
            let tap = [Float](repeating: 0.25, count: taps * 2)
            var dest = [Float](repeating: 0, count: fftN * 2)
            let wrote = dest.withUnsafeMutableBufferPointer { d -> Int in
                tap.withUnsafeBufferPointer { s in
                    Int(quantap_spectrum_hold_expand(
                        s.baseAddress!, Int32(taps), Int32(L),
                        d.baseAddress!, Int32(fftN)
                    ))
                }
            }
            XCTAssertEqual(wrote, fftN, "L=\(L)")
            XCTAssertEqual(
                quantap_spectrum_hold_dsp_sample_rate(StreamFormat.dvdRate, Int32(L), StreamFormat.isLiveRate(StreamFormat.dvdRate) ? 1 : 0),
                StreamFormat.dvdRate * Double(L),
                accuracy: 0
            )
        }
    }

    func testGPULanesKeepHoldNativeNotMixCollapsed() {
        var mode = SpectrumMode.default
        mode.legend = SpectrumLegend()
        XCTAssertTrue(mode.shows(.bypassHold))
        let mixBins = [Float](repeating: -6, count: 1_025)
        let pipeBins = [Float](repeating: -12, count: 4_097)
        let holdBins = [Float](repeating: -9, count: 4_097)
        var frame = SpectrumFrame.silent
        frame.dspLive = true
        frame.tap = SpectrumLane(db: mixBins, dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2_048)
        frame.shaped = SpectrumLane(db: pipeBins, dbSecondary: [], sampleRate: 192_000, fftSize: 8_192)
        frame.bypassHold = SpectrumLane(db: holdBins, dbSecondary: [], sampleRate: 192_000, fftSize: 8_192)
        frame.dspPipeSampleRate = 192_000
        let lanes = SpectrumGPUTrace.lanes(frame: frame, mode: mode, deltaPlot: false, fMin: 20, fMax: 100_000, pixels: 800)
        let holdLanes = lanes.filter { $0.color == SpectrumGPUMesh.purple }
        XCTAssertEqual(holdLanes.count, 1, "one purple Hold lane")
        guard let hold = holdLanes.first else { return }
        XCTAssertEqual(hold.sampleRate, 192_000, accuracy: 0.5)
        XCTAssertEqual(hold.fftSize, 8_192)
        XCTAssertEqual(hold.bins.count, holdBins.count)
    }

    func testPassbandMixSharedUsesMixBinsNotPipeRoundTrip() {
        let pipe = SpectrumLane(db: [-6, -6, -6, -3, -3], dbSecondary: [], sampleRate: 192_000, fftSize: 8)
        let mix = SpectrumLane(db: [-40, -40, -40], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 4)
        let shared = pipe.passbandMixShared(onto: mix)
        XCTAssertEqual(shared.sampleRate, 192_000, accuracy: 0.5)
        XCTAssertEqual(Double(shared.db[0]), -40, accuracy: 1.5)
        XCTAssertEqual(Double(shared.db[4]), -3, accuracy: 0.5)
        let images = SpectrumDisplayBinning.shapedDisplayLane(
            shaped: mix,
            shapedPipe: pipe,
            mix: mix,
            fMin: 24_000,
            fMax: 96_000,
            pixels: 400
        )
        XCTAssertEqual(images.sampleRate, 192_000, accuracy: 0.5)
    }

    func testShapedDisplayLaneMatchesPipeZoomCollapseAndNativeRules() {
        let pipeBins = [Float](repeating: -18, count: 65) // 128/2+1
        let shapedMixBins = [Float](repeating: -18, count: 16_385) // 32768/2+1
        let mixBins = [Float](repeating: -6, count: 16_385)
        let shapedPipe = SpectrumLane(db: pipeBins, dbSecondary: [], sampleRate: 192_000, fftSize: 128)
        let shapedMix = SpectrumLane(db: shapedMixBins, dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 32_768)
        let mix = SpectrumLane(db: mixBins, dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 32_768)

        let collapsed = SpectrumDisplayBinning.shapedDisplayLane(
            shaped: shapedMix,
            shapedPipe: shapedPipe,
            mix: mix,
            fMin: 20,
            fMax: 20_000,
            pixels: 800
        )
        XCTAssertEqual(collapsed.sampleRate, StreamFormat.dvdRate, accuracy: 0.5)
        XCTAssertEqual(collapsed.fftSize, 32_768)

        let deep = SpectrumDisplayBinning.shapedDisplayLane(
            shaped: shapedMix,
            shapedPipe: shapedPipe,
            mix: mix,
            fMin: 1_000,
            fMax: 1_020,
            pixels: 800
        )
        XCTAssertEqual(deep.sampleRate, 192_000, accuracy: 0.5)
        XCTAssertEqual(deep.fftSize, 128)

        let full = SpectrumDisplayBinning.shapedDisplayLane(
            shaped: shapedMix,
            shapedPipe: shapedPipe,
            mix: mix,
            fMin: 20,
            fMax: 96_000,
            pixels: 800
        )
        XCTAssertEqual(full.sampleRate, 192_000, accuracy: 0.5)
        XCTAssertEqual(full.fftSize, 128)
        XCTAssertEqual(Double(full.db[0]), -18, accuracy: 0.5)

        let fromMix = SpectrumDisplayBinning.shapedDisplayLane(
            shaped: .silent,
            shapedPipe: shapedPipe,
            mix: mix,
            fMin: 20,
            fMax: 96_000,
            pixels: 800
        )
        XCTAssertEqual(Double(fromMix.db[0]), -6, accuracy: 0.5)
        let pipeEmpty = SpectrumDisplayBinning.shapedDisplayLane(
            shaped: shapedMix,
            shapedPipe: .silent,
            mix: mix,
            fMin: 20,
            fMax: 96_000,
            pixels: 800
        )
        XCTAssertEqual(pipeEmpty.sampleRate, StreamFormat.dvdRate, accuracy: 0.5)
    }

    func testGPULanesPreserveDSPPassbandShapeInsteadOfOverwritingWithSource() {
        var mode = SpectrumMode.default
        mode.legend = SpectrumLegend()
        let tapBins = [Float](repeating: -6, count: 1_025) // 2048 @ 48k
        let dspBins = [Float](repeating: -15, count: 4_097) // 8192 @ 192k (-9 dB EQ cut)
        var frame = SpectrumFrame.silent
        frame.dspLive = true
        frame.tap = SpectrumLane(db: tapBins, dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2_048)
        frame.dsp = SpectrumLane(db: dspBins, dbSecondary: [], sampleRate: 192_000, fftSize: 8_192)
        frame.dspPipeSampleRate = 192_000
        let lanes = SpectrumGPUTrace.lanes(frame: frame, mode: mode, deltaPlot: false, fMin: 20, fMax: 96_000, pixels: 800)
        let dspLane = lanes.first { $0.color == SpectrumGPUMesh.teal || $0.color == SpectrumGPUMesh.tealSolid }
        XCTAssertNotNil(dspLane)
        if let dspLane {
            XCTAssertEqual(dspLane.sampleRate, 192_000, accuracy: 0.5)
            XCTAssertEqual(Double(dspLane.bins[10]), -15, accuracy: 0.5)
        }
    }
}
