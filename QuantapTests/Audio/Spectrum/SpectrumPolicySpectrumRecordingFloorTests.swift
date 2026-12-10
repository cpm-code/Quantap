import Metal
@testable import Quantap
import XCTest

extension SpectrumPolicyTests {
    func testSpectrumRecordingFloorPercentileIgnoresGridSilenceAndCaptionsExactDb() throws {
        XCTAssertEqual(SpectrumRecordingFloor.nearFloorMarginDb, 0.5)
        XCTAssertEqual(SpectrumRecordingFloor.contentPercentile, 0.05)
        XCTAssertEqual(SpectrumRecordingFloor.dashOn, 4)
        XCTAssertEqual(SpectrumRecordingFloor.dashOff, 2)
        XCTAssertEqual(SpectrumRecordingFloor.markAlpha, 0.28, accuracy: 1e-9)
        XCTAssertEqual(SpectrumRecordingFloor.captionPointSize, 8)
        XCTAssertEqual(SpectrumRecordingFloor.captionHeight, 11)
        XCTAssertEqual(SpectrumRecordingFloor.captionInset, 6)
        XCTAssertEqual(SpectrumRecordingFloor.captionWidth, 48)
        XCTAssertEqual(SpectrumRecordingFloor.captionGap, 1)
        XCTAssertEqual(SpectrumRecordingFloor.captionPrefix, "Res.")
        XCTAssertEqual(SpectrumRecordingFloor.ioProcWindowCount, 54)
        XCTAssertEqual(SpectrumRecordingFloor.ioProcFramesDefault, 4_096)
        XCTAssertEqual(SpectrumRecordingFloor.bitDepthMin, 1)
        XCTAssertEqual(SpectrumRecordingFloor.bitDepthMax, 32)
        // IOProc-aligned: 54 × 4096 / 44_100 ≈ 5.02 s (prior ~5 s feel at CD).
        XCTAssertEqual(
            SpectrumRecordingFloor.windowSeconds(sampleRate: StreamFormat.cdRate),
            Double(54 * 4_096) / StreamFormat.cdRate,
            accuracy: 1e-9
        )
        XCTAssertEqual(
            SpectrumRecordingFloor.displayAverageSeconds,
            SpectrumRecordingFloor.windowSeconds(sampleRate: StreamFormat.cdRate),
            accuracy: 1e-9
        )
        XCTAssertEqual(SpectrumRecordingFloor.windowSeconds(sampleRate: 96_000), Double(54 * 4_096) / 96_000, accuracy: 1e-9)
        XCTAssertEqual(SpectrumRecordingFloor.idleExcludeDb, -.infinity)

        XCTAssertEqual(SpectrumRecordingFloor.excludeGridDb(gridBits: 16), -96.33)
        XCTAssertEqual(SpectrumRecordingFloor.excludeGridDb(gridBits: 24), -144.49)
        XCTAssertEqual(SpectrumRecordingFloor.excludeGridDb(gridBits: 0), -.infinity)
        XCTAssertEqual(SpectrumRecordingFloor.excludeGridDb(gridBits: 32), -.infinity)

        XCTAssertTrue(SpectrumRecordingFloor.isFloorSlam(-96.33, gridBits: 16))
        XCTAssertTrue(SpectrumRecordingFloor.isFloorSlam(-96.0, gridBits: 16), "within nearFloorMarginDb of the 16-bit mark")
        XCTAssertFalse(SpectrumRecordingFloor.isFloorSlam(-95.0, gridBits: 16))
        XCTAssertTrue(
            SpectrumRecordingFloor.isFloorSlam(Float(SpectrumMode.floorDb).isFinite
                ? SpectrumMode.floorDb
                : -120,
                gridBits: 24)
        )
        XCTAssertTrue(SpectrumRecordingFloor.isFloorSlam(-119.6, gridBits: 0), "idle: FFT silence margin still excludes")
        XCTAssertTrue(SpectrumRecordingFloor.isFloorSlam(.nan, gridBits: 16))
        XCTAssertTrue(SpectrumRecordingFloor.isFloorSlam(.infinity, gridBits: 16))
        XCTAssertTrue(SpectrumRecordingFloor.isFloorSlam(-.infinity, gridBits: 16))

        XCTAssertNil(SpectrumRecordingFloor.levelDb(bins: [], gridBits: 16))
        XCTAssertNil(
            SpectrumRecordingFloor.levelDb(
                bins: [Float](repeating: -96.33, count: 64),
                gridBits: 16
            ),
            "all grid slam → no content floor"
        )
        XCTAssertNil(
            SpectrumRecordingFloor.levelDb(
                bins: [Float](repeating: Float(SpectrumMode.floorDb), count: 32),
                gridBits: 0
            ),
            "all FFT silence → no content floor"
        )

        let oneAbove = SpectrumRecordingFloor.levelDb(bins: [-96.33, -72.0, -96.33, -120], gridBits: 16)
        XCTAssertNotNil(oneAbove)
        XCTAssertEqual(try XCTUnwrap(oneAbove), -72.0, accuracy: 1e-9)

        var bins = [Float](repeating: -40, count: 100)
        bins[0] = -90
        bins[1] = -85
        bins[2] = -80
        bins[3] = -75
        bins[4] = -70
        for i in 50..<60 {
            bins[i] = -96.33
        }
        let floor = SpectrumRecordingFloor.levelDb(bins: bins, gridBits: 16)
        XCTAssertNotNil(floor)
        XCTAssertEqual(try XCTUnwrap(floor), -70, accuracy: 1e-9)

        let minPercentile = SpectrumRecordingFloor.levelDb(bins: [-50, -60, -40], gridExcludeDb: -96.33, percentile: 0)
        XCTAssertNotNil(minPercentile)
        XCTAssertEqual(try XCTUnwrap(minPercentile), -60, accuracy: 1e-9)
        let maxPercentile = SpectrumRecordingFloor.levelDb(bins: [-50, -60, -40], gridExcludeDb: -96.33, percentile: 1)
        XCTAssertNotNil(maxPercentile)
        XCTAssertEqual(try XCTUnwrap(maxPercentile), -40, accuracy: 1e-9)
        let singleBin = SpectrumRecordingFloor.levelDb(bins: [-55], gridExcludeDb: -96.33, percentile: 0.05)
        XCTAssertNotNil(singleBin)
        XCTAssertEqual(try XCTUnwrap(singleBin), -55, accuracy: 1e-9)
        let nanPercentileBins = [-50, -60, -40] + [Float](repeating: -45, count: 17)
        let nanPercentile = SpectrumRecordingFloor.levelDb(bins: nanPercentileBins, gridExcludeDb: -96.33, percentile: .nan)
        let defaultPercentile = SpectrumRecordingFloor.levelDb(
            bins: nanPercentileBins,
            gridExcludeDb: -96.33,
            percentile: SpectrumRecordingFloor.contentPercentile
        )
        XCTAssertNotNil(nanPercentile)
        XCTAssertNotNil(defaultPercentile)
        XCTAssertEqual(try XCTUnwrap(nanPercentile), try XCTUnwrap(defaultPercentile), accuracy: 1e-9)

        let floor24 = SpectrumRecordingFloor.levelDb(bins: [-144.49, -100.0, -144.0, -90.0, Float(SpectrumMode.floorDb)], gridBits: 24)
        XCTAssertNotNil(floor24)
        XCTAssertEqual(try XCTUnwrap(floor24), -100.0, accuracy: 1e-9)
        XCTAssertTrue(SpectrumRecordingFloor.isFloorSlam(-144.0, gridBits: 24))
        XCTAssertTrue(
            SpectrumRecordingFloor.isFloorSlam(-120.0, gridBits: 24),
            "FFT silence clamp is not content even when above the 24-bit mark"
        )

        XCTAssertEqual(SpectrumRecordingFloor.caption(levelDb: -96.33), "Res. 16")
        XCTAssertEqual(SpectrumRecordingFloor.caption(levelDb: -95.0), "Res. 16")
        XCTAssertEqual(SpectrumRecordingFloor.caption(levelDb: -120.41), "Res. 20")
        XCTAssertEqual(SpectrumRecordingFloor.caption(levelDb: -144.49), "Res. 24")
        XCTAssertEqual(SpectrumRecordingFloor.alignedBitDepth(levelDb: -102.35), 17)
        XCTAssertEqual(SpectrumRecordingFloor.caption(levelDb: -102.35), "Res. 17")
        XCTAssertEqual(SpectrumRecordingFloor.caption(levelDb: -70), "Res. 12")
        XCTAssertEqual(SpectrumRecordingFloor.caption(levelDb: .nan), "Res.")
        XCTAssertFalse(SpectrumRecordingFloor.caption(levelDb: -96.33).contains("−"))
        XCTAssertFalse(SpectrumRecordingFloor.caption(levelDb: -96.33).contains("96"))

        XCTAssertEqual(SpectrumRecordingFloor.alignedBitDepth(levelDb: -96.33), 16)
        XCTAssertEqual(SpectrumRecordingFloor.alignedBitDepth(levelDb: -110), 18)
        XCTAssertEqual(SpectrumRecordingFloor.alignedBitDepth(levelDb: -140), 23)
        XCTAssertEqual(SpectrumRecordingFloor.alignedBitDepth(levelDb: -70), 12)
        XCTAssertNil(SpectrumRecordingFloor.alignedBitDepth(levelDb: .nan))
        XCTAssertFalse(SpectrumRecordingFloor.isMeaningfulResidual(levelDb: -95, gridBits: 16), "Res. 16 on 16-bit grid is full depth")
        XCTAssertTrue(SpectrumRecordingFloor.isMeaningfulResidual(levelDb: -70, gridBits: 16))
        XCTAssertTrue(SpectrumRecordingFloor.isMeaningfulResidual(levelDb: -100, gridBits: 24))
        XCTAssertFalse(SpectrumRecordingFloor.isMeaningfulResidual(levelDb: -143, gridBits: 24))
        XCTAssertEqual(SpectrumRecordingFloor.displayLevelDb(-95, gridBits: 16), -.infinity)
        XCTAssertEqual(
            SpectrumRecordingFloor.displayLevelDb(-70, gridBits: 16),
            SpectrumRecordingFloor.levelDb(bits: 12),
            accuracy: 1e-9
        )
        XCTAssertEqual(SpectrumRecordingFloor.levelDb(bits: 16), SpectrumBitFloor.levelDb16, accuracy: 0.005)
        XCTAssertEqual(SpectrumRecordingFloor.levelDb(bits: 24), SpectrumBitFloor.levelDb24, accuracy: 0.005)
        XCTAssertEqual(SpectrumRecordingFloor.alignedLevelDb(-95), -96.33, accuracy: 0.01)
        XCTAssertEqual(SpectrumRecordingFloor.alignedLevelDb(-70), SpectrumRecordingFloor.levelDb(bits: 12), accuracy: 1e-9)

        XCTAssertTrue(SpectrumRecordingFloor.shows(levelDb: -72, floor: -110, ceiling: 0))
        XCTAssertTrue(SpectrumRecordingFloor.shows(levelDb: -96.33, floor: -110, ceiling: 0))
        XCTAssertTrue(SpectrumRecordingFloor.shows(levelDb: -95, floor: -110, ceiling: 0))
        XCTAssertTrue(SpectrumRecordingFloor.shows(levelDb: -110, floor: -144.49, ceiling: 0))
        XCTAssertFalse(SpectrumRecordingFloor.shows(levelDb: -110, floor: -96.33, ceiling: 0))
        XCTAssertFalse(SpectrumRecordingFloor.shows(levelDb: .nan, floor: -110, ceiling: 0))
        XCTAssertFalse(SpectrumRecordingFloor.shows(levelDb: -96.33, floor: .nan, ceiling: 0))
        XCTAssertFalse(SpectrumRecordingFloor.shows(levelDb: -96.33, floor: -110, ceiling: .nan))
        XCTAssertFalse(SpectrumRecordingFloor.shows(levelDb: -96.33, floor: 0, ceiling: -110))
        XCTAssertFalse(SpectrumRecordingFloor.shows(levelDb: -96.33, floor: -110, ceiling: -110))

        let height = SpectrumRecordingFloor.captionHeight
        XCTAssertEqual(SpectrumRecordingFloor.captionEdge(lineY: 100, plotMinY: 10, captionHeight: height), .towardCeiling)
        XCTAssertEqual(SpectrumRecordingFloor.captionOriginY(lineY: 100, plotMinY: 10), 100 - height)
        XCTAssertEqual(
            SpectrumRecordingFloor.captionOriginY(lineY: 10 + height - 0.1, plotMinY: 10),
            10 + height - 0.1 + SpectrumRecordingFloor.captionGap
        )

        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-96.33), "−96.33")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-144.49), "−144.49")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-96.329), "−96.33")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-110), "−110")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-72.15), "−72.15")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(.nan), "—")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(.infinity), "—")
        XCTAssertFalse(SpectrumCopy.plotAxisDbLabel(-96.33).contains("∞"))
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabelWidth, 44)

        XCTAssertEqual(SpectrumFrame.silent.recordingFloorDb, -.infinity)
        XCTAssertEqual(SpectrumChrome.silent.recordingFloorDb, -.infinity)
        var frame = SpectrumFrame.silent
        frame.recordingFloorDb = -72.15
        frame.sourceOutBits = 16
        let chrome = SpectrumChrome.from(frame)
        XCTAssertEqual(chrome.recordingFloorDb, -72.15)
        XCTAssertEqual(chrome.sourceOutBits, 16)
    }

    func testSpectrumRecordingFloorNthElementHandlesNonFinitePercentilesAndUnsortedBins() {
        let unsorted: [Float] = [-30, -82, -55, -71, -64, -96.33, -44, -88, -39, -77, -61]
        let validSorted = unsorted.filter { Double($0) > -96.33 + 0.5 }.map(Double.init).sorted()
        for p in [-1.0, 0.0, 0.05, 0.25, 0.5, 0.9, 1.0, 2.5, Double.nan, Double.infinity, -Double.infinity] {
            let clamped = p.isFinite ? min(max(p, 0), 1) : 0
            let expectedIndex = min(Int(floor(Double(validSorted.count - 1) * clamped)), validSorted.count - 1)
            let got = SpectrumRecordingFloor.levelDb(bins: unsorted, gridExcludeDb: -96.33, percentile: p)
            XCTAssertEqual(got ?? .nan, validSorted[expectedIndex], accuracy: 1e-6, "percentile=\(p)")
        }
    }
}

extension SpectrumPolicyTests {
    func testUsagePlanFollowsTheLiveRate() {
        XCTAssertEqual(SpectrumFFTSize.n65536.pickerLabel, "65536")
        XCTAssertEqual(SpectrumFFTSize.n131072.pickerLabel, "131072")
        XCTAssertEqual(
            SpectrumUsagePlan.help,
            "FFT length and hop follow the live sample rate. 44.1 kHz keeps about 1.3 Hz per bin and a hop inside one 120 Hz frame. Higher rates use a longer FFT, up to 131072."
        )
        XCTAssertEqual(SpectrumUsagePlan.idleReadout, "Follows the live rate")
        XCTAssertFalse(SpectrumUsagePlan.help.contains("SPAN"))
        XCTAssertEqual(SpectrumUsagePlan.targetBinHz, StreamFormat.cdRate / 32_768.0, accuracy: 0)

        let expected: [(Double, SpectrumFFTSize, Int)] = [
            (StreamFormat.cdRate, .n32768, 256),
            (StreamFormat.dvdRate, .n32768, 256),
            (50_000, .n32768, 256),
            (88_200, .n65536, 512),
            (96_000, .n65536, 512),
            (176_400, .n131072, 1_024),
            (192_000, .n131072, 1_024),
            (352_800, .n131072, 2_048),
            (384_000, .n131072, 2_048),
            (705_600, .n131072, 4_096),
            (768_000, .n131072, 4_096),
            (1_536_000, .n131072, 8_192),
        ]
        var usbSizes = Set<SpectrumFFTSize>()
        for rate in StreamFormat.usbPCMRates {
            let plan = SpectrumUsagePlan.resolve(sampleRate: rate)
            usbSizes.insert(plan.fftSize)
            XCTAssertTrue(plan.live, "\(rate)")
            XCTAssertEqual(plan.sampleRate, rate, accuracy: 0)
            XCTAssertEqual(plan.fftSize, SpectrumUsagePlan.nearestFFT(sampleRate: rate), "\(rate)")
            if let row = expected.first(where: { abs($0.0 - rate) < 1 }) {
                XCTAssertEqual(plan.fftSize, row.1, "\(rate)")
                XCTAssertEqual(plan.hopFrames, row.2, "\(rate)")
            }
            assertHopFitsOneFrame(plan)
            let scaledCeiling = Double(plan.fftSize.rawValue) * 2.0.squareRoot()
            let ideal = rate * 32_768.0 / StreamFormat.cdRate
            if ideal <= scaledCeiling {
                XCTAssertLessThan(plan.binHz, SpectrumUsagePlan.targetBinHz * 2.0.squareRoot(), "\(rate)")
            }
        }
        XCTAssertEqual(usbSizes, [.n32768, .n65536, .n131072])
        XCTAssertGreaterThanOrEqual(SpectrumSampleRing.capacityFrames, SpectrumFFTSize.max.rawValue)
        XCTAssertNotEqual(
            SpectrumUsagePlan.resolve(sampleRate: StreamFormat.cdRate).fftSize,
            SpectrumUsagePlan.resolve(sampleRate: 768_000).fftSize
        )

        for row in expected {
            let plan = SpectrumUsagePlan.resolve(sampleRate: row.0)
            XCTAssertTrue(plan.live, "\(row.0)")
            XCTAssertEqual(plan.fftSize, row.1, "\(row.0)")
            XCTAssertEqual(plan.hopFrames, row.2, "\(row.0)")
            XCTAssertEqual(plan.hopFrames, SpectrumUsagePlan.hopFrames(fftSize: row.1.rawValue, sampleRate: row.0))
            assertHopFitsOneFrame(plan)
        }

        let nearerShort = SpectrumUsagePlan.resolve(sampleRate: 40_000.0 * StreamFormat.cdRate / 32_768.0)
        XCTAssertEqual(nearerShort.fftSize, .n32768)
        let nearerLong = SpectrumUsagePlan.resolve(sampleRate: 60_000.0 * StreamFormat.cdRate / 32_768.0)
        XCTAssertEqual(nearerLong.fftSize, .n65536)
        let tieRate = (32_768.0 * 65_536.0).squareRoot() * StreamFormat.cdRate / 32_768.0
        XCTAssertEqual(SpectrumUsagePlan.nearestFFT(sampleRate: tieRate), .n65536, "the geometric mean is one ulp closer to 65536")
        XCTAssertEqual(
            SpectrumUsagePlan.chooseNearest([(.n32768, 0.5), (.n65536, 0.5)]),
            .n32768,
            "an exact distance tie keeps the shorter FFT"
        )
        XCTAssertEqual(SpectrumUsagePlan.chooseNearest([(.n32768, 0.8), (.n65536, 0.2)]), .n65536)
        XCTAssertEqual(SpectrumUsagePlan.chooseNearest([(.n32768, 0.2), (.n65536, 0.8)]), .n32768)
        XCTAssertEqual(SpectrumUsagePlan.chooseNearest([(.n32768, .nan), (.n65536, 0.1)]), .n65536)
        XCTAssertEqual(SpectrumUsagePlan.chooseNearest([(.n32768, 0.1), (.n65536, .nan)]), .n32768)
        XCTAssertEqual(SpectrumUsagePlan.chooseNearest([(.n2048, .infinity), (.n4096, 1)]), .n4096)
        XCTAssertEqual(SpectrumUsagePlan.chooseNearest([(.n8192, .infinity)]), .n2048)
        XCTAssertEqual(SpectrumUsagePlan.chooseNearest([]), .n2048)

        let badRates: [Double] = [0, -1, 7_999, .nan, .infinity, -Double.infinity]
        for bad in badRates {
            let plan = SpectrumUsagePlan.resolve(sampleRate: bad)
            XCTAssertFalse(plan.live, "\(bad)")
            XCTAssertEqual(plan.fftSize, .default)
            XCTAssertEqual(plan.hopFrames, 1)
            XCTAssertEqual(plan.binHz, 0, accuracy: 0)
            XCTAssertEqual(plan.hopSeconds, 0, accuracy: 0)
            XCTAssertEqual(plan.summary, SpectrumUsagePlan.idleReadout)
            XCTAssertEqual(SpectrumUsagePlan.readout(tapRate: bad, overlayNyquist: 0, dspLive: false), SpectrumUsagePlan.idleReadout)
            XCTAssertEqual(
                SpectrumUsagePlan.readout(tapRate: bad, overlayNyquist: 88_200, dspLive: true),
                SpectrumUsagePlan.idleReadout
            )
        }
        XCTAssertEqual(SpectrumUsagePlan.nearestFFT(sampleRate: .nan), .default)
        XCTAssertEqual(SpectrumUsagePlan.nearestFFT(sampleRate: 0), .default)
        XCTAssertEqual(SpectrumUsagePlan.nearestFFT(sampleRate: -.infinity), .default)
        XCTAssertEqual(SpectrumUsagePlan.hopFrames(fftSize: 1, sampleRate: StreamFormat.cdRate), 1)
        XCTAssertEqual(SpectrumUsagePlan.hopFrames(fftSize: 0, sampleRate: StreamFormat.cdRate), 1)
        XCTAssertEqual(SpectrumUsagePlan.hopFrames(fftSize: -8, sampleRate: StreamFormat.cdRate), 1)
        XCTAssertEqual(SpectrumUsagePlan.hopFrames(fftSize: 32_768, sampleRate: .nan), 1)
        XCTAssertEqual(SpectrumUsagePlan.hopFrames(fftSize: 32_768, sampleRate: 0), 1)
        XCTAssertEqual(SpectrumUsagePlan.hopFrames(fftSize: 32_768, sampleRate: -1), 1)
        XCTAssertEqual(SpectrumUsagePlan.hopFrames(fftSize: 32_768, sampleRate: .infinity), 1)

        let tap441 = SpectrumUsagePlan.resolve(sampleRate: StreamFormat.cdRate)
        let dsp4x = SpectrumUsagePlan.resolve(sampleRate: 176_400)
        XCTAssertEqual(SpectrumUsagePlan.matchingDSPWindow(tap: tap441, dsp: dsp4x), tap441)
        let dsp8x = SpectrumUsagePlan.resolve(sampleRate: 352_800)
        let matched8 = SpectrumUsagePlan.matchingDSPWindow(tap: tap441, dsp: dsp8x)
        XCTAssertEqual(matched8.fftSize, .n16384)
        XCTAssertLessThan(matched8.hopSeconds, SpectrumPumpCadence.fft.seconds + 1e-9)
        let dsp16 = SpectrumUsagePlan.resolve(sampleRate: 768_000)
        XCTAssertEqual(SpectrumUsagePlan.matchingDSPWindow(tap: tap441, dsp: dsp16).fftSize, .n8192)
        let idle = SpectrumUsagePlan.resolve(sampleRate: 0)
        XCTAssertEqual(SpectrumUsagePlan.matchingDSPWindow(tap: tap441, dsp: idle), tap441)
        XCTAssertEqual(SpectrumUsagePlan.matchingDSPWindow(tap: idle, dsp: dsp8x), idle)
        let longerDSP = SpectrumUsagePlan(sampleRate: StreamFormat.cdRate, fftSize: .n131072, hopFrames: 1_024, live: true)
        XCTAssertEqual(SpectrumUsagePlan.matchingDSPWindow(tap: tap441, dsp: longerDSP), tap441)

        let idlePlan = SpectrumUsagePlan.resolve(sampleRate: 0)
        XCTAssertEqual(SpectrumUsagePlan.shorterWindow(dsp4x, idlePlan).sampleRate, dsp4x.sampleRate)
        XCTAssertEqual(SpectrumUsagePlan.shorterWindow(idlePlan, dsp8x).sampleRate, dsp8x.sampleRate)
        XCTAssertFalse(SpectrumUsagePlan.shorterWindow(idlePlan, idlePlan).live)
        XCTAssertEqual(SpectrumUsagePlan.shorterWindow(tap441, dsp4x).fftSize, tap441.fftSize)
        XCTAssertEqual(SpectrumUsagePlan.shorterWindow(tap441, dsp8x).fftSize, dsp8x.fftSize)

        for dead in [8_000.0, 11_025, 16_000, 22_050, 24_000, 32_000, 44_099] {
            XCTAssertFalse(StreamFormat.isLiveRate(dead), "\(dead)")
            XCTAssertFalse(SpectrumUsagePlan.resolve(sampleRate: dead).live, "\(dead)")
        }
        let nativeRates = [
            StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000,
        ]
        for tapRate in nativeRates {
            for multiplier in DSPMultiplierMode.manualFactors {
                let pipe = tapRate * Double(multiplier)
                guard StreamFormat.isLiveRate(pipe) else { continue }
                let tap = SpectrumUsagePlan.resolve(sampleRate: tapRate)
                let shaped = SpectrumUsagePlan.resolve(sampleRate: pipe)
                let matched = SpectrumUsagePlan.matchingDSPWindow(tap: tap, dsp: shaped)
                let tapSeconds = Double(matched.fftSize.rawValue) / tapRate
                let shapedSeconds = Double(shaped.fftSize.rawValue) / pipe
                let label = "\(tapRate) ×\(multiplier) NS=\(multiplier >= DSPLastStage.noiseShapeAtMultiplier)"
                XCTAssertEqual(tapSeconds, shapedSeconds, accuracy: 1e-9, label)
                XCTAssertEqual(matched.fftSize.rawValue * multiplier, shaped.fftSize.rawValue, label)
                XCTAssertLessThanOrEqual(matched.fftSize.rawValue, tap.fftSize.rawValue, label)
            }
        }

        let atMin = SpectrumUsagePlan.resolve(sampleRate: StreamFormat.minRate)
        XCTAssertTrue(atMin.live)
        XCTAssertEqual(atMin.fftSize, .n32768)
        XCTAssertEqual(atMin.hopFrames, 256)
        XCTAssertEqual(atMin.summary, "44.1 kHz · 32768 · 1.35 Hz/bin · 5.8 ms")

        let cd = SpectrumUsagePlan.resolve(sampleRate: StreamFormat.cdRate)
        XCTAssertEqual(cd.summary, "44.1 kHz · 32768 · 1.35 Hz/bin · 5.8 ms")
        XCTAssertEqual(cd.binHz, StreamFormat.cdRate / 32_768.0, accuracy: 1e-9)
        XCTAssertEqual(cd.hopSeconds, 256.0 / StreamFormat.cdRate, accuracy: 1e-12)
        let hi = SpectrumUsagePlan.resolve(sampleRate: 768_000)
        XCTAssertEqual(hi.summary, "768 kHz · 131072 · 5.86 Hz/bin · 5.3 ms")
        XCTAssertEqual(SpectrumUsagePlan.readout(tapRate: StreamFormat.cdRate, overlayNyquist: 22_050, dspLive: false), cd.summary)
        XCTAssertEqual(
            SpectrumUsagePlan.readout(tapRate: StreamFormat.cdRate, overlayNyquist: 22_050, dspLive: true),
            cd.summary,
            "same plan on TAP and DSP stays one line"
        )
        XCTAssertEqual(SpectrumUsagePlan.readout(tapRate: StreamFormat.cdRate, overlayNyquist: 0, dspLive: true), cd.summary)
        XCTAssertEqual(SpectrumUsagePlan.readout(tapRate: StreamFormat.cdRate, overlayNyquist: .nan, dspLive: true), cd.summary)
        let dsp176 = SpectrumUsagePlan.resolve(sampleRate: 176_400)
        let paired = SpectrumUsagePlan.readout(tapRate: StreamFormat.cdRate, overlayNyquist: 88_200, dspLive: true)
        XCTAssertEqual(
            paired,
            """
            Source   44.1 kHz ·  32768 ·   1.35 Hz/bin ·  5.8 ms
            DSP     176.4 kHz · 131072 ·   1.35 Hz/bin ·  5.8 ms
            """
        )
        let pairedLines = paired.split(separator: "\n")
        XCTAssertEqual(pairedLines.count, 2)
        XCTAssertEqual(pairedLines[0].count, pairedLines[1].count, "same column grid")
        XCTAssertEqual(dsp176.summary, "176.4 kHz · 131072 · 1.35 Hz/bin · 5.8 ms")

        for tap in StreamFormat.usbPCMRates {
            let tapPlan = SpectrumUsagePlan.resolve(sampleRate: tap)
            for multiplier in [1, 2, 4, 8, 16] {
                let dspRate = tap * Double(multiplier)
                let dspPlan = SpectrumUsagePlan.resolve(sampleRate: dspRate)
                XCTAssertEqual(
                    dspPlan.hopFrames,
                    SpectrumDSPAlign.dspHopFrames(tapHop: tapPlan.hopFrames, multiplier: multiplier),
                    "\(tap) × \(multiplier)"
                )
                let scaled = tapPlan.fftSize.rawValue * multiplier
                let expect = scaled <= SpectrumFFTSize.max.rawValue ? scaled : SpectrumFFTSize.max.rawValue
                XCTAssertEqual(dspPlan.fftSize.rawValue, expect, "\(tap) × \(multiplier)")
                XCTAssertEqual(
                    SpectrumUsagePlan.resolve(sampleRate: dspRate).hopSeconds,
                    tapPlan.hopSeconds,
                    accuracy: 1e-9,
                    "\(tap) × \(multiplier) wall clock"
                )
            }
        }
    }

    func assertHopFitsOneFrame(_ plan: SpectrumUsagePlan, file: StaticString = #filePath, line: UInt = #line) {
        XCTAssertLessThanOrEqual(
            plan.hopSeconds,
            SpectrumPumpCadence.fft.seconds + 1e-12,
            "\(plan.sampleRate)",
            file: file,
            line: line
        )
        let doubled = plan.hopFrames * 2
        if doubled <= plan.fftSize.rawValue / 2 {
            XCTAssertGreaterThan(
                Double(doubled) / plan.sampleRate,
                SpectrumPumpCadence.fft.seconds,
                "\(plan.sampleRate)",
                file: file,
                line: line
            )
        }
        XCTAssertGreaterThanOrEqual(plan.hopFrames, 1, file: file, line: line)
        XCTAssertLessThanOrEqual(plan.hopFrames, plan.fftSize.rawValue / 2, file: file, line: line)
    }

    func testPumpLaneIsolatesTapVU() {
        XCTAssertEqual(SpectrumPumpLane.allCases, [.tapVU, .fft])
        XCTAssertEqual(SpectrumPumpLane.tapVU.queueLabel, "com.quantap.meters")
        XCTAssertEqual(SpectrumPumpLane.fft.queueLabel, "com.quantap.spectrum")
        XCTAssertNotEqual(SpectrumPumpLane.tapVU.queueLabel, SpectrumPumpLane.fft.queueLabel)
        XCTAssertTrue(SpectrumPumpLane.tapVU.sharesTapVUQueue)
        XCTAssertFalse(SpectrumPumpLane.fft.sharesTapVUQueue)
        for lane in SpectrumPumpLane.allCases {
            XCTAssertFalse(lane.queueLabel.isEmpty)
            XCTAssertEqual(SpectrumPumpLane(rawValue: lane.rawValue), lane)
            XCTAssertEqual(lane.sharesTapVUQueue, lane == .tapVU)
        }
        XCTAssertEqual(Set(SpectrumPumpLane.allCases.map(\.rawValue)).count, SpectrumPumpLane.allCases.count)
        XCTAssertTrue(quantap_spectrum_pump_may_start_fft(0) != 0)
        XCTAssertFalse(quantap_spectrum_pump_may_start_fft(1) != 0)
        XCTAssertEqual(SpectrumPumpCadence.allCases, [.tapVU, .fft])
        XCTAssertEqual(SpectrumPumpCadence.tapVU.hertz, 120)
        XCTAssertEqual(SpectrumPumpCadence.fft.hertz, 120)
        XCTAssertEqual(SpectrumPumpCadence.tapVU.hertz, SpectrumPumpCadence.fft.hertz)
        for cadence in SpectrumPumpCadence.allCases {
            XCTAssertGreaterThan(cadence.hertz, 0)
            XCTAssertEqual(cadence.seconds, 1.0 / cadence.hertz, accuracy: 1e-12)
            XCTAssertEqual(SpectrumPumpCadence(rawValue: cadence.rawValue), cadence)
        }
        XCTAssertFalse(quantap_spectrum_hop_should(0, 0, 2_048) != 0)
        XCTAssertFalse(quantap_spectrum_hop_should(100, 100, 2_048) != 0)
        XCTAssertTrue(quantap_spectrum_hop_should(0, 1, 2_048) != 0)
        XCTAssertFalse(quantap_spectrum_hop_should(100, 200, 2_048) != 0)
        XCTAssertTrue(quantap_spectrum_hop_should(100, 2_148, 2_048) != 0)
        XCTAssertTrue(quantap_spectrum_hop_should(5, 6, 0) != 0)
        XCTAssertEqual(SpectrumDSPAlign.allCases, [.tapNow, .firPeak])
    }
}
