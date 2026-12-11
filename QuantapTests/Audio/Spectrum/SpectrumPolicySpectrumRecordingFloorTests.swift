import Metal
@testable import Quantap
import Testing

extension SpectrumPolicyTests {
    @Test func spectrumRecordingFloorPercentileIgnoresGridSilenceAndCaptionsExactDb() throws {
        #expect(SpectrumRecordingFloor.nearFloorMarginDb == 0.5)
        #expect(SpectrumRecordingFloor.contentPercentile == 0.05)
        #expect(SpectrumRecordingFloor.dashOn == 4)
        #expect(SpectrumRecordingFloor.dashOff == 2)
        #expect(abs((SpectrumRecordingFloor.markAlpha) - 0.28) <= 1e-9)
        #expect(SpectrumRecordingFloor.captionPointSize == 8)
        #expect(SpectrumRecordingFloor.captionHeight == 11)
        #expect(SpectrumRecordingFloor.captionInset == 6)
        #expect(SpectrumRecordingFloor.captionWidth == 48)
        #expect(SpectrumRecordingFloor.captionGap == 1)
        #expect(SpectrumRecordingFloor.captionPrefix == "Res.")
        #expect(SpectrumRecordingFloor.ioProcWindowCount == 54)
        #expect(SpectrumRecordingFloor.ioProcFramesDefault == 4_096)
        #expect(SpectrumRecordingFloor.bitDepthMin == 1)
        #expect(SpectrumRecordingFloor.bitDepthMax == 32)
        // IOProc-aligned: 54 × 4096 / 44_100 ≈ 5.02 s (prior ~5 s feel at CD).
        #expect(abs((SpectrumRecordingFloor.windowSeconds(sampleRate: StreamFormat.cdRate)) - (Double(54 * 4_096) / StreamFormat.cdRate)) <= 1e-9)
        #expect(abs((SpectrumRecordingFloor.displayAverageSeconds) - (SpectrumRecordingFloor.windowSeconds(sampleRate: StreamFormat.cdRate))) <= 1e-9)
        #expect(abs((SpectrumRecordingFloor.windowSeconds(sampleRate: 96_000)) - (Double(54 * 4_096) / 96_000)) <= 1e-9)
        #expect(SpectrumRecordingFloor.idleExcludeDb == -.infinity)

        #expect(SpectrumRecordingFloor.excludeGridDb(gridBits: 16) == -96.33)
        #expect(SpectrumRecordingFloor.excludeGridDb(gridBits: 24) == -144.49)
        #expect(SpectrumRecordingFloor.excludeGridDb(gridBits: 0) == -.infinity)
        #expect(SpectrumRecordingFloor.excludeGridDb(gridBits: 32) == -.infinity)

        #expect(SpectrumRecordingFloor.isFloorSlam(-96.33, gridBits: 16))
        #expect(SpectrumRecordingFloor.isFloorSlam(-96.0, gridBits: 16), "within nearFloorMarginDb of the 16-bit mark")
        #expect(!(SpectrumRecordingFloor.isFloorSlam(-95.0, gridBits: 16)))
        #expect(SpectrumRecordingFloor.isFloorSlam(Float(SpectrumMode.floorDb).isFinite
                ? SpectrumMode.floorDb
                : -120,
            gridBits: 24))
        #expect(SpectrumRecordingFloor.isFloorSlam(-119.6, gridBits: 0), "idle: FFT silence margin still excludes")
        #expect(SpectrumRecordingFloor.isFloorSlam(.nan, gridBits: 16))
        #expect(SpectrumRecordingFloor.isFloorSlam(.infinity, gridBits: 16))
        #expect(SpectrumRecordingFloor.isFloorSlam(-.infinity, gridBits: 16))

        #expect(SpectrumRecordingFloor.levelDb(bins: [], gridBits: 16) == nil)
        #expect(SpectrumRecordingFloor.levelDb(
            bins: [Float](repeating: -96.33, count: 64),
            gridBits: 16
        ) == nil, "all grid slam → no content floor")
        #expect(SpectrumRecordingFloor.levelDb(
            bins: [Float](repeating: Float(SpectrumMode.floorDb), count: 32),
            gridBits: 0
        ) == nil, "all FFT silence → no content floor")

        let oneAbove = SpectrumRecordingFloor.levelDb(bins: [-96.33, -72.0, -96.33, -120], gridBits: 16)
        #expect(oneAbove != nil)
        #expect(try abs(#require(oneAbove) - -72.0) <= 1e-9)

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
        #expect(floor != nil)
        #expect(try abs(#require(floor) - -70) <= 1e-9)

        let minPercentile = SpectrumRecordingFloor.levelDb(bins: [-50, -60, -40], gridExcludeDb: -96.33, percentile: 0)
        #expect(minPercentile != nil)
        #expect(try abs(#require(minPercentile) - -60) <= 1e-9)
        let maxPercentile = SpectrumRecordingFloor.levelDb(bins: [-50, -60, -40], gridExcludeDb: -96.33, percentile: 1)
        #expect(maxPercentile != nil)
        #expect(try abs(#require(maxPercentile) - -40) <= 1e-9)
        let singleBin = SpectrumRecordingFloor.levelDb(bins: [-55], gridExcludeDb: -96.33, percentile: 0.05)
        #expect(singleBin != nil)
        #expect(try abs(#require(singleBin) - -55) <= 1e-9)
        let nanPercentileBins = [-50, -60, -40] + [Float](repeating: -45, count: 17)
        let nanPercentile = SpectrumRecordingFloor.levelDb(bins: nanPercentileBins, gridExcludeDb: -96.33, percentile: .nan)
        let defaultPercentile = SpectrumRecordingFloor.levelDb(
            bins: nanPercentileBins,
            gridExcludeDb: -96.33,
            percentile: SpectrumRecordingFloor.contentPercentile
        )
        #expect(nanPercentile != nil)
        #expect(defaultPercentile != nil)
        #expect(try abs(#require(nanPercentile) - #require(defaultPercentile)) <= 1e-9)

        let floor24 = SpectrumRecordingFloor.levelDb(bins: [-144.49, -100.0, -144.0, -90.0, Float(SpectrumMode.floorDb)], gridBits: 24)
        #expect(floor24 != nil)
        #expect(try abs(#require(floor24) - -100.0) <= 1e-9)
        #expect(SpectrumRecordingFloor.isFloorSlam(-144.0, gridBits: 24))
        #expect(SpectrumRecordingFloor.isFloorSlam(-120.0, gridBits: 24), "FFT silence clamp is not content even when above the 24-bit mark")

        #expect(SpectrumRecordingFloor.caption(levelDb: -96.33) == "Res. 16")
        #expect(SpectrumRecordingFloor.caption(levelDb: -95.0) == "Res. 16")
        #expect(SpectrumRecordingFloor.caption(levelDb: -120.41) == "Res. 20")
        #expect(SpectrumRecordingFloor.caption(levelDb: -144.49) == "Res. 24")
        #expect(SpectrumRecordingFloor.alignedBitDepth(levelDb: -102.35) == 17)
        #expect(SpectrumRecordingFloor.caption(levelDb: -102.35) == "Res. 17")
        #expect(SpectrumRecordingFloor.caption(levelDb: -70) == "Res. 12")
        #expect(SpectrumRecordingFloor.caption(levelDb: .nan) == "Res.")
        #expect(!(SpectrumRecordingFloor.caption(levelDb: -96.33).contains("−")))
        #expect(!(SpectrumRecordingFloor.caption(levelDb: -96.33).contains("96")))

        #expect(SpectrumRecordingFloor.alignedBitDepth(levelDb: -96.33) == 16)
        #expect(SpectrumRecordingFloor.alignedBitDepth(levelDb: -110) == 18)
        #expect(SpectrumRecordingFloor.alignedBitDepth(levelDb: -140) == 23)
        #expect(SpectrumRecordingFloor.alignedBitDepth(levelDb: -70) == 12)
        #expect(SpectrumRecordingFloor.alignedBitDepth(levelDb: .nan) == nil)
        #expect(!(SpectrumRecordingFloor.isMeaningfulResidual(levelDb: -95, gridBits: 16)), "Res. 16 on 16-bit grid is full depth")
        #expect(SpectrumRecordingFloor.isMeaningfulResidual(levelDb: -70, gridBits: 16))
        #expect(SpectrumRecordingFloor.isMeaningfulResidual(levelDb: -100, gridBits: 24))
        #expect(!(SpectrumRecordingFloor.isMeaningfulResidual(levelDb: -143, gridBits: 24)))
        #expect(SpectrumRecordingFloor.displayLevelDb(-95, gridBits: 16) == -.infinity)
        #expect(abs((SpectrumRecordingFloor.displayLevelDb(-70, gridBits: 16)) - (SpectrumRecordingFloor.levelDb(bits: 12))) <= 1e-9)
        #expect(abs((SpectrumRecordingFloor.levelDb(bits: 16)) - (SpectrumBitFloor.levelDb16)) <= 0.005)
        #expect(abs((SpectrumRecordingFloor.levelDb(bits: 24)) - (SpectrumBitFloor.levelDb24)) <= 0.005)
        #expect(abs((SpectrumRecordingFloor.alignedLevelDb(-95)) - -96.33) <= 0.01)
        #expect(abs((SpectrumRecordingFloor.alignedLevelDb(-70)) - (SpectrumRecordingFloor.levelDb(bits: 12))) <= 1e-9)

        #expect(SpectrumRecordingFloor.shows(levelDb: -72, floor: -110, ceiling: 0))
        #expect(SpectrumRecordingFloor.shows(levelDb: -96.33, floor: -110, ceiling: 0))
        #expect(SpectrumRecordingFloor.shows(levelDb: -95, floor: -110, ceiling: 0))
        #expect(SpectrumRecordingFloor.shows(levelDb: -110, floor: -144.49, ceiling: 0))
        #expect(!(SpectrumRecordingFloor.shows(levelDb: -110, floor: -96.33, ceiling: 0)))
        #expect(!(SpectrumRecordingFloor.shows(levelDb: .nan, floor: -110, ceiling: 0)))
        #expect(!(SpectrumRecordingFloor.shows(levelDb: -96.33, floor: .nan, ceiling: 0)))
        #expect(!(SpectrumRecordingFloor.shows(levelDb: -96.33, floor: -110, ceiling: .nan)))
        #expect(!(SpectrumRecordingFloor.shows(levelDb: -96.33, floor: 0, ceiling: -110)))
        #expect(!(SpectrumRecordingFloor.shows(levelDb: -96.33, floor: -110, ceiling: -110)))

        let height = SpectrumRecordingFloor.captionHeight
        #expect(SpectrumRecordingFloor.captionEdge(lineY: 100, plotMinY: 10, captionHeight: height) == .towardCeiling)
        #expect(SpectrumRecordingFloor.captionOriginY(lineY: 100, plotMinY: 10) == 100 - height)
        #expect(SpectrumRecordingFloor.captionOriginY(lineY: 10 + height - 0.1, plotMinY: 10) == 10 + height - 0.1 + SpectrumRecordingFloor.captionGap)

        #expect(SpectrumCopy.plotAxisDbLabel(-96.33) == "−96.33")
        #expect(SpectrumCopy.plotAxisDbLabel(-144.49) == "−144.49")
        #expect(SpectrumCopy.plotAxisDbLabel(-96.329) == "−96.33")
        #expect(SpectrumCopy.plotAxisDbLabel(-110) == "−110")
        #expect(SpectrumCopy.plotAxisDbLabel(-72.15) == "−72.15")
        #expect(SpectrumCopy.plotAxisDbLabel(.nan) == "—")
        #expect(SpectrumCopy.plotAxisDbLabel(.infinity) == "—")
        #expect(!(SpectrumCopy.plotAxisDbLabel(-96.33).contains("∞")))
        #expect(SpectrumCopy.plotAxisDbLabelWidth == 44)

        #expect(SpectrumFrame.silent.recordingFloorDb == -.infinity)
        #expect(SpectrumChrome.silent.recordingFloorDb == -.infinity)
        var frame = SpectrumFrame.silent
        frame.recordingFloorDb = -72.15
        frame.sourceOutBits = 16
        let chrome = SpectrumChrome.from(frame)
        #expect(chrome.recordingFloorDb == -72.15)
        #expect(chrome.sourceOutBits == 16)
    }

    @Test func spectrumRecordingFloorNthElementHandlesNonFinitePercentilesAndUnsortedBins() {
        let unsorted: [Float] = [-30, -82, -55, -71, -64, -96.33, -44, -88, -39, -77, -61]
        let validSorted = unsorted.filter { Double($0) > -96.33 + 0.5 }.map(Double.init).sorted()
        for p in [-1.0, 0.0, 0.05, 0.25, 0.5, 0.9, 1.0, 2.5, Double.nan, Double.infinity, -Double.infinity] {
            let clamped = p.isFinite ? min(max(p, 0), 1) : 0
            let expectedIndex = min(Int(floor(Double(validSorted.count - 1) * clamped)), validSorted.count - 1)
            let got = SpectrumRecordingFloor.levelDb(bins: unsorted, gridExcludeDb: -96.33, percentile: p)
            #expect(abs((got ?? .nan) - validSorted[expectedIndex]) <= 1e-6, "percentile=\(p)")
        }
    }
}

extension SpectrumPolicyTests {
    @Test func usagePlanFollowsTheLiveRate() {
        #expect(SpectrumFFTSize.n65536.pickerLabel == "65536")
        #expect(SpectrumFFTSize.n131072.pickerLabel == "131072")
        #expect(SpectrumUsagePlan.help == "FFT length and hop follow the live sample rate. 44.1 kHz keeps about 1.3 Hz per bin and a hop inside one 120 Hz frame. Higher rates use a longer FFT, up to 131072.")
        #expect(SpectrumUsagePlan.idleReadout == "Follows the live rate")
        #expect(!(SpectrumUsagePlan.help.contains("SPAN")))
        #expect(abs((SpectrumUsagePlan.targetBinHz) - (StreamFormat.cdRate / 32_768.0)) <= 0)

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
            #expect(plan.live, "\(rate)")
            #expect(abs((plan.sampleRate) - rate) <= 0)
            #expect(plan.fftSize == SpectrumUsagePlan.nearestFFT(sampleRate: rate), "\(rate)")
            if let row = expected.first(where: { abs($0.0 - rate) < 1 }) {
                #expect(plan.fftSize == row.1, "\(rate)")
                #expect(plan.hopFrames == row.2, "\(rate)")
            }
            assertHopFitsOneFrame(plan)
            let scaledCeiling = Double(plan.fftSize.rawValue) * 2.0.squareRoot()
            let ideal = rate * 32_768.0 / StreamFormat.cdRate
            if ideal <= scaledCeiling {
                #expect(plan.binHz < SpectrumUsagePlan.targetBinHz * 2.0.squareRoot(), "\(rate)")
            }
        }
        #expect(usbSizes == [.n32768, .n65536, .n131072])
        #expect(SpectrumSampleRing.capacityFrames >= SpectrumFFTSize.max.rawValue)
        #expect(SpectrumUsagePlan.resolve(sampleRate: StreamFormat.cdRate).fftSize != SpectrumUsagePlan.resolve(sampleRate: 768_000).fftSize)

        for row in expected {
            let plan = SpectrumUsagePlan.resolve(sampleRate: row.0)
            #expect(plan.live, "\(row.0)")
            #expect(plan.fftSize == row.1, "\(row.0)")
            #expect(plan.hopFrames == row.2, "\(row.0)")
            #expect(plan.hopFrames == SpectrumUsagePlan.hopFrames(fftSize: row.1.rawValue, sampleRate: row.0))
            assertHopFitsOneFrame(plan)
        }

        let nearerShort = SpectrumUsagePlan.resolve(sampleRate: 40_000.0 * StreamFormat.cdRate / 32_768.0)
        #expect(nearerShort.fftSize == .n32768)
        let nearerLong = SpectrumUsagePlan.resolve(sampleRate: 60_000.0 * StreamFormat.cdRate / 32_768.0)
        #expect(nearerLong.fftSize == .n65536)
        let tieRate = (32_768.0 * 65_536.0).squareRoot() * StreamFormat.cdRate / 32_768.0
        #expect(SpectrumUsagePlan.nearestFFT(sampleRate: tieRate) == .n65536, "the geometric mean is one ulp closer to 65536")
        #expect(SpectrumUsagePlan.chooseNearest([(.n32768, 0.5), (.n65536, 0.5)]) == .n32768, "an exact distance tie keeps the shorter FFT")
        #expect(SpectrumUsagePlan.chooseNearest([(.n32768, 0.8), (.n65536, 0.2)]) == .n65536)
        #expect(SpectrumUsagePlan.chooseNearest([(.n32768, 0.2), (.n65536, 0.8)]) == .n32768)
        #expect(SpectrumUsagePlan.chooseNearest([(.n32768, .nan), (.n65536, 0.1)]) == .n65536)
        #expect(SpectrumUsagePlan.chooseNearest([(.n32768, 0.1), (.n65536, .nan)]) == .n32768)
        #expect(SpectrumUsagePlan.chooseNearest([(.n2048, .infinity), (.n4096, 1)]) == .n4096)
        #expect(SpectrumUsagePlan.chooseNearest([(.n8192, .infinity)]) == .n2048)
        #expect(SpectrumUsagePlan.chooseNearest([]) == .n2048)

        let badRates: [Double] = [0, -1, 7_999, .nan, .infinity, -Double.infinity]
        for bad in badRates {
            let plan = SpectrumUsagePlan.resolve(sampleRate: bad)
            #expect(!(plan.live), "\(bad)")
            #expect(plan.fftSize == .default)
            #expect(plan.hopFrames == 1)
            #expect(abs((plan.binHz) - 0) <= 0)
            #expect(abs((plan.hopSeconds) - 0) <= 0)
            #expect(plan.summary == SpectrumUsagePlan.idleReadout)
            #expect(SpectrumUsagePlan.readout(tapRate: bad, overlayNyquist: 0, dspLive: false) == SpectrumUsagePlan.idleReadout)
            #expect(SpectrumUsagePlan.readout(tapRate: bad, overlayNyquist: 88_200, dspLive: true) == SpectrumUsagePlan.idleReadout)
        }
        #expect(SpectrumUsagePlan.nearestFFT(sampleRate: .nan) == .default)
        #expect(SpectrumUsagePlan.nearestFFT(sampleRate: 0) == .default)
        #expect(SpectrumUsagePlan.nearestFFT(sampleRate: -.infinity) == .default)
        #expect(SpectrumUsagePlan.hopFrames(fftSize: 1, sampleRate: StreamFormat.cdRate) == 1)
        #expect(SpectrumUsagePlan.hopFrames(fftSize: 0, sampleRate: StreamFormat.cdRate) == 1)
        #expect(SpectrumUsagePlan.hopFrames(fftSize: -8, sampleRate: StreamFormat.cdRate) == 1)
        #expect(SpectrumUsagePlan.hopFrames(fftSize: 32_768, sampleRate: .nan) == 1)
        #expect(SpectrumUsagePlan.hopFrames(fftSize: 32_768, sampleRate: 0) == 1)
        #expect(SpectrumUsagePlan.hopFrames(fftSize: 32_768, sampleRate: -1) == 1)
        #expect(SpectrumUsagePlan.hopFrames(fftSize: 32_768, sampleRate: .infinity) == 1)

        let tap441 = SpectrumUsagePlan.resolve(sampleRate: StreamFormat.cdRate)
        let dsp4x = SpectrumUsagePlan.resolve(sampleRate: 176_400)
        #expect(SpectrumUsagePlan.matchingDSPWindow(tap: tap441, dsp: dsp4x) == tap441)
        let dsp8x = SpectrumUsagePlan.resolve(sampleRate: 352_800)
        let matched8 = SpectrumUsagePlan.matchingDSPWindow(tap: tap441, dsp: dsp8x)
        #expect(matched8.fftSize == .n16384)
        #expect(matched8.hopSeconds < SpectrumPumpCadence.fft.seconds + 1e-9)
        let dsp16 = SpectrumUsagePlan.resolve(sampleRate: 768_000)
        #expect(SpectrumUsagePlan.matchingDSPWindow(tap: tap441, dsp: dsp16).fftSize == .n8192)
        let idle = SpectrumUsagePlan.resolve(sampleRate: 0)
        #expect(SpectrumUsagePlan.matchingDSPWindow(tap: tap441, dsp: idle) == tap441)
        #expect(SpectrumUsagePlan.matchingDSPWindow(tap: idle, dsp: dsp8x) == idle)
        let longerDSP = SpectrumUsagePlan(sampleRate: StreamFormat.cdRate, fftSize: .n131072, hopFrames: 1_024, live: true)
        #expect(SpectrumUsagePlan.matchingDSPWindow(tap: tap441, dsp: longerDSP) == tap441)

        let idlePlan = SpectrumUsagePlan.resolve(sampleRate: 0)
        #expect(SpectrumUsagePlan.shorterWindow(dsp4x, idlePlan).sampleRate == dsp4x.sampleRate)
        #expect(SpectrumUsagePlan.shorterWindow(idlePlan, dsp8x).sampleRate == dsp8x.sampleRate)
        #expect(!(SpectrumUsagePlan.shorterWindow(idlePlan, idlePlan).live))
        #expect(SpectrumUsagePlan.shorterWindow(tap441, dsp4x).fftSize == tap441.fftSize)
        #expect(SpectrumUsagePlan.shorterWindow(tap441, dsp8x).fftSize == dsp8x.fftSize)

        for dead in [8_000.0, 11_025, 16_000, 22_050, 24_000, 32_000, 44_099] {
            #expect(!(StreamFormat.isLiveRate(dead)), "\(dead)")
            #expect(!(SpectrumUsagePlan.resolve(sampleRate: dead).live), "\(dead)")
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
                #expect(abs(tapSeconds - shapedSeconds) <= 1e-9, "\(label)")
                #expect(matched.fftSize.rawValue * multiplier == shaped.fftSize.rawValue, "\(label)")
                #expect(matched.fftSize.rawValue <= tap.fftSize.rawValue, "\(label)")
            }
        }

        let atMin = SpectrumUsagePlan.resolve(sampleRate: StreamFormat.minRate)
        #expect(atMin.live)
        #expect(atMin.fftSize == .n32768)
        #expect(atMin.hopFrames == 256)
        #expect(atMin.summary == "44.1 kHz · 32768 · 1.35 Hz/bin · 5.8 ms")

        let cd = SpectrumUsagePlan.resolve(sampleRate: StreamFormat.cdRate)
        #expect(cd.summary == "44.1 kHz · 32768 · 1.35 Hz/bin · 5.8 ms")
        #expect(abs((cd.binHz) - (StreamFormat.cdRate / 32_768.0)) <= 1e-9)
        #expect(abs((cd.hopSeconds) - (256.0 / StreamFormat.cdRate)) <= 1e-12)
        let hi = SpectrumUsagePlan.resolve(sampleRate: 768_000)
        #expect(hi.summary == "768 kHz · 131072 · 5.86 Hz/bin · 5.3 ms")
        #expect(SpectrumUsagePlan.readout(tapRate: StreamFormat.cdRate, overlayNyquist: 22_050, dspLive: false) == cd.summary)
        #expect(SpectrumUsagePlan.readout(tapRate: StreamFormat.cdRate, overlayNyquist: 22_050, dspLive: true) == cd.summary, "same plan on TAP and DSP stays one line")
        #expect(SpectrumUsagePlan.readout(tapRate: StreamFormat.cdRate, overlayNyquist: 0, dspLive: true) == cd.summary)
        #expect(SpectrumUsagePlan.readout(tapRate: StreamFormat.cdRate, overlayNyquist: .nan, dspLive: true) == cd.summary)
        let dsp176 = SpectrumUsagePlan.resolve(sampleRate: 176_400)
        let paired = SpectrumUsagePlan.readout(tapRate: StreamFormat.cdRate, overlayNyquist: 88_200, dspLive: true)
        #expect(paired == """
        Source   44.1 kHz ·  32768 ·   1.35 Hz/bin ·  5.8 ms
        DSP     176.4 kHz · 131072 ·   1.35 Hz/bin ·  5.8 ms
        """)
        let pairedLines = paired.split(separator: "\n")
        #expect(pairedLines.count == 2)
        #expect(pairedLines[0].count == pairedLines[1].count, "same column grid")
        #expect(dsp176.summary == "176.4 kHz · 131072 · 1.35 Hz/bin · 5.8 ms")

        for tap in StreamFormat.usbPCMRates {
            let tapPlan = SpectrumUsagePlan.resolve(sampleRate: tap)
            for multiplier in [1, 2, 4, 8, 16] {
                let dspRate = tap * Double(multiplier)
                let dspPlan = SpectrumUsagePlan.resolve(sampleRate: dspRate)
                #expect(dspPlan.hopFrames == SpectrumDSPAlign.dspHopFrames(tapHop: tapPlan.hopFrames, multiplier: multiplier), "\(tap) × \(multiplier)")
                let scaled = tapPlan.fftSize.rawValue * multiplier
                let expect = scaled <= SpectrumFFTSize.max.rawValue ? scaled : SpectrumFFTSize.max.rawValue
                #expect(dspPlan.fftSize.rawValue == expect, "\(tap) × \(multiplier)")
                #expect(abs((SpectrumUsagePlan.resolve(sampleRate: dspRate).hopSeconds) - (tapPlan.hopSeconds)) <= 1e-9, "\(tap) × \(multiplier) wall clock")
            }
        }
    }

    func assertHopFitsOneFrame(_ plan: SpectrumUsagePlan, sourceLocation: SourceLocation = #_sourceLocation) {
        #expect(plan.hopSeconds <= SpectrumPumpCadence.fft.seconds + 1e-12, "\(plan.sampleRate)", sourceLocation: sourceLocation)
        let doubled = plan.hopFrames * 2
        if doubled <= plan.fftSize.rawValue / 2 {
            #expect(Double(doubled) / plan.sampleRate > SpectrumPumpCadence.fft.seconds, "\(plan.sampleRate)", sourceLocation: sourceLocation)
        }
        #expect(plan.hopFrames >= 1, sourceLocation: sourceLocation)
        #expect(plan.hopFrames <= plan.fftSize.rawValue / 2, sourceLocation: sourceLocation)
    }

    @Test func pumpLaneIsolatesTapVU() {
        #expect(SpectrumPumpLane.allCases == [.tapVU, .fft])
        #expect(SpectrumPumpLane.tapVU.queueLabel == "com.quantap.meters")
        #expect(SpectrumPumpLane.fft.queueLabel == "com.quantap.spectrum")
        #expect(SpectrumPumpLane.tapVU.queueLabel != SpectrumPumpLane.fft.queueLabel)
        #expect(SpectrumPumpLane.tapVU.sharesTapVUQueue)
        #expect(!(SpectrumPumpLane.fft.sharesTapVUQueue))
        for lane in SpectrumPumpLane.allCases {
            #expect(!(lane.queueLabel.isEmpty))
            #expect(SpectrumPumpLane(rawValue: lane.rawValue) == lane)
            #expect(lane.sharesTapVUQueue == (lane == .tapVU))
        }
        #expect(Set(SpectrumPumpLane.allCases.map(\.rawValue)).count == SpectrumPumpLane.allCases.count)
        #expect(quantap_spectrum_pump_may_start_fft(0) != 0)
        #expect(!(quantap_spectrum_pump_may_start_fft(1) != 0))
        #expect(SpectrumPumpCadence.allCases == [.tapVU, .fft])
        #expect(SpectrumPumpCadence.tapVU.hertz == 120)
        #expect(SpectrumPumpCadence.fft.hertz == 120)
        #expect(SpectrumPumpCadence.tapVU.hertz == SpectrumPumpCadence.fft.hertz)
        for cadence in SpectrumPumpCadence.allCases {
            #expect(cadence.hertz > 0)
            #expect(abs((cadence.seconds) - (1.0 / cadence.hertz)) <= 1e-12)
            #expect(SpectrumPumpCadence(rawValue: cadence.rawValue) == cadence)
        }
        #expect(!(quantap_spectrum_hop_should(0, 0, 2_048) != 0))
        #expect(!(quantap_spectrum_hop_should(100, 100, 2_048) != 0))
        #expect(quantap_spectrum_hop_should(0, 1, 2_048) != 0)
        #expect(!(quantap_spectrum_hop_should(100, 200, 2_048) != 0))
        #expect(quantap_spectrum_hop_should(100, 2_148, 2_048) != 0)
        #expect(quantap_spectrum_hop_should(5, 6, 0) != 0)
        #expect(SpectrumDSPAlign.allCases == [.tapNow, .firPeak])
    }
}
