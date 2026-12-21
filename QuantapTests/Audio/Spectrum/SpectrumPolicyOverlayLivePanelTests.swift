import Metal
@testable import Quantap
import Testing

extension SpectrumPolicyTests {
    @Test func overlayLivePanelBadgeDetectEdgesAndCopy() {
        let silent = SpectrumFrame.silent
        for trace in SpectrumOverlayTrace.allCases {
            #expect(trace.isLive(in: silent) == (trace == .tap), "\(trace)")
        }
        var frame = SpectrumFrame.silent
        frame.dspLive = true
        #expect(SpectrumOverlayTrace.dsp.isLive(in: frame))
        frame.dspLive = false
        frame.dsp = SpectrumLane(db: [-6], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2)
        #expect(SpectrumOverlayTrace.dsp.isLive(in: frame))
        frame.dsp = .silent
        #expect(!(SpectrumOverlayTrace.dsp.isLive(in: frame)))
        frame.bypassHold = SpectrumLane(db: [-12], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2)
        #expect(SpectrumOverlayTrace.bypassHold.isLive(in: frame))
        frame.bypassHold = .silent
        #expect(!(SpectrumOverlayTrace.bypassHold.isLive(in: frame)))
        frame.tone = SpectrumLane(db: [-9], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2)
        #expect(SpectrumOverlayTrace.tone.isLive(in: frame))
        frame.tone = .silent
        #expect(!(SpectrumOverlayTrace.tone.isLive(in: frame)))
        frame.soloDelta = SpectrumLane(db: [-40], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2)
        #expect(SpectrumOverlayTrace.soloDelta.isLive(in: frame))
        frame.soloDelta = .silent
        #expect(!(SpectrumOverlayTrace.soloDelta.isLive(in: frame)))
        frame.shaped = SpectrumLane(db: [-20], dbSecondary: [], sampleRate: 176_400, fftSize: 4)
        #expect(SpectrumOverlayTrace.shaped.isLive(in: frame))
        #expect(SpectrumChrome.from(frame).shapedLive)
        frame.shaped = .silent
        #expect(!(SpectrumOverlayTrace.shaped.isLive(in: frame)))
        #expect(!(SpectrumChrome.from(frame).shapedLive))
        #expect(SpectrumOverlayTrace.tap.isLive(in: frame))

        var chrome = SpectrumChrome.from(frame)
        #expect(chrome.tapLive == !frame.tap.db.isEmpty)
        #expect(chrome.dspTraceLive == false)
        frame.dspLive = true
        chrome = SpectrumChrome.from(frame)
        #expect(chrome.dspTraceLive)
        #expect(SpectrumOverlayTrace.dsp.isLive(in: chrome))
        let store = SpectrumStore()
        store.publish(frame)
        #expect(store.snapshotChrome().hopSeq == frame.hopSeq)
        #expect(store.snapshotChrome().dspLive == true)
        #expect(store.snapshot().dsp.db.isEmpty)
        #expect(store.publishedHopSeq() == frame.hopSeq)
        store.publish(.silent)
        #expect(store.publishedHopSeq() == 0)
        #expect(store.snapshotChrome().meters.clipCount == SpectrumMeters.silent.clipCount)

        chrome.bypassHoldLive = true
        chrome.toneLive = true
        chrome.soloLive = true
        chrome.dspLive = true
        chrome.combKind = .comb
        chrome.lastStage = .hpTPDFShaped
        let legend = SpectrumCopy.overlayLegendLine(chrome, kernel: .off, logHz: StreamFormat.cdRate, mode: .default)
        #expect(legend.contains(SpectrumCombKind.comb.pickerLabel))
        #expect(!(legend.contains(SpectrumOverlayTrace.dsp.pickerLabel)), "trace names are on the chips")
        let tapOnlyLegend = SpectrumCopy.overlayLegendLine(.silent, kernel: .off, logHz: StreamFormat.cdRate, mode: .default)
        #expect(tapOnlyLegend == "", "nothing beyond the chips to report")
        let meters = SpectrumCopy.metersLine(chrome, metering: .lufsML)
        let quietMeters = SpectrumCopy.metersLine(.silent, metering: .dbfs)
        #expect(meters.contains("LUFS "), "LUFS ML/SL labels the first slot LUFS")
        #expect(!(meters.contains("RMS ")), "LUFS ML/SL must not keep the RMS label")
        #expect(quietMeters.contains("RMS "), "dBFS keeps the RMS label")
        for line in [meters, quietMeters] {
            for kept in ["TP ", "dBTP", "Integr ", "Crest ", "Clip ", "TP clip "] {
                #expect(line.contains(kept), "\(kept) in \(line)")
            }
            // Sample peak is on the Source/DSP meters; Corr, L/R, peak Hz and the
            // DSP/A-B/Hold diagnostics are no longer on the line.
            for gone in ["Peak ", "Corr ", "L/R ", "f ", "Images Δ", "Hold img", "FIR img",
                         "Hold↔FIR", "Source↔Hold"] {
                #expect(!(line.contains(gone)), "\(gone) in \(line)")
            }
        }
        #expect(meters.contains("LUFS  ·"), "LUFS unit still follows the first slot")
        #expect(quietMeters.contains("    −∞ dB"), "fixed six-cell dB slot")
        let quietLines = quietMeters.split(separator: "\n")
        #expect(quietLines.count == 2)
        #expect(quietLines[0].count == quietLines[1].count, "same column grid")
        var loud = SpectrumChrome.silent
        loud.meters.rmsDb = -3.25
        loud.meters.truePeakDb = 0.4
        loud.meters.lufsIntegrated = -114.5
        loud.meters.crestDb = 12
        loud.meters.clipCount = 12_345
        loud.meters.truePeakClipCount = 7
        #expect(SpectrumCopy.metersLine(loud, metering: .dbfs).count == quietMeters.count, "no jiggle")
        var demo = SpectrumChrome.silent
        demo.meters.rmsDb = -12.5
        demo.meters.truePeakDb = 0.4
        demo.meters.lufsIntegrated = -9.6
        demo.meters.crestDb = 7.7
        demo.meters.clipCount = 0
        demo.meters.truePeakClipCount = 531
        #expect(SpectrumCopy.metersLine(demo, metering: .dbfs) == "RMS    -12.5 dB  ·  TP      0.4 dBTP  ·  Integr    -9.6 LUFS\n"
            + "Crest    7.7 dB  ·  Clip      0       ·  TP clip    531     ")
        #expect(!(SpectrumCopy.metersHelp.isEmpty))

        func badge(
            enable: SpectrumEnable = .on,
            deltaKind: SpectrumDeltaKind = .off
        ) -> String? {
            SpectrumPanelBadge.resolve(enable: enable, deltaKind: deltaKind)
        }
        #expect(badge() == nil)
        for enable in SpectrumEnable.allCases {
            for kind in SpectrumDeltaKind.allCases {
                let got = badge(enable: enable, deltaKind: kind)
                if enable.runsFFT, kind.isLive {
                    #expect(got == kind.paneTitle, "\(enable) \(kind)")
                } else {
                    #expect(got == nil, "\(enable) \(kind)")
                }
            }
        }
        #expect(SpectrumPanelBadge.liveEnable(.silent) == .off)
        #expect(SpectrumPanelBadge.resolve(.silent) == nil)
        let reserved = SpectrumPanelBadge.reservedTitles
        #expect(reserved.count == SpectrumDeltaEnd.allCases.count * SpectrumDeltaEnd.allCases.count)
        for a in SpectrumDeltaEnd.allCases {
            for b in SpectrumDeltaEnd.allCases {
                #expect(reserved.contains(SpectrumDeltaEnd.title(a: a, b: b)), "\(a) \(b)")
            }
        }
        #expect(!(reserved.contains(SpectrumDeltaKind.off.paneTitle)))

        #expect(SpectrumClockMismatch.resolve(logHz: 44_101, tapRate: StreamFormat.cdRate) == .logAboveTap)
        #expect(SpectrumClockMismatch.resolve(logHz: StreamFormat.cdRate, tapRate: 44_101) == .tapAboveLog)
        #expect(SpectrumClockMismatch.resolve(logHz: 44_100.999, tapRate: StreamFormat.cdRate) == .match)
        #expect(SpectrumClockMismatch.resolve(logHz: -1, tapRate: StreamFormat.cdRate) == .unknown)
        #expect(SpectrumClockMismatch.resolve(logHz: StreamFormat.cdRate, tapRate: -8_000) == .unknown)

        let floorHz = SpectrumMode.minDisplayHz
        #expect(SpectrumKernelBand.passband.bounds(
            tapNyquist: floorHz,
            dspNyquist: 88_200,
            passband: .sox,
            multiplier: 4
        ) == nil)
        #expect(SpectrumKernelBand.passband.bounds(
            tapNyquist: .infinity,
            dspNyquist: 88_200,
            passband: .sox,
            multiplier: 4
        ) == nil)
        #expect(SpectrumKernelBand.passband.bounds(
            tapNyquist: floorHz + 0.1,
            dspNyquist: 88_200,
            passband: .sox,
            multiplier: 4
        ) != nil)
        #expect(SpectrumKernelBand.images.bounds(
            tapNyquist: 22_050,
            dspNyquist: .nan,
            passband: .brickWall,
            multiplier: 4
        ) == nil)
        #expect(SpectrumKernelBand.images.bounds(
            tapNyquist: 22_050,
            dspNyquist: .infinity,
            passband: .brickWall,
            multiplier: 4
        ) == nil)
        #expect(SpectrumKernelBand.ultrasonic.bounds(
            tapNyquist: 22_050,
            dspNyquist: 22_050,
            passband: .brickWall,
            multiplier: 4
        ) == nil)

        #expect(SpectrumCombKind.detect(
            bins: [Float](repeating: -10, count: 8),
            sampleRate: StreamFormat.dvdRate,
            fftSize: 16
        ) == .none, "count 8 is not enough bins")
        var nine = [Float](repeating: -50, count: 9)
        nine[4] = -10
        #expect(SpectrumCombKind.detect(bins: nine, sampleRate: StreamFormat.dvdRate, fftSize: 16) == .none)
        var five = [Float](repeating: -50, count: 64)
        for k in [4, 8, 12, 16, 20] {
            five[k] = -10
        }
        #expect(SpectrumCombKind.detect(bins: five, sampleRate: StreamFormat.dvdRate, fftSize: 128) == .none, "five teeth is below minPeaks")
        var atFloor = [Float](repeating: -50, count: 64)
        for k in [4, 8, 12, 16, 20, 24] {
            atFloor[k] = SpectrumCombKind.minPeakDb
        }
        #expect(SpectrumCombKind.detect(bins: atFloor, sampleRate: StreamFormat.dvdRate, fftSize: 128) == .comb)
        var belowFloor = atFloor
        for k in [4, 8, 12, 16, 20, 24] {
            belowFloor[k] = SpectrumCombKind.minPeakDb - 0.1
        }
        #expect(SpectrumCombKind.detect(bins: belowFloor, sampleRate: StreamFormat.dvdRate, fftSize: 128) == .none)
        var weakProminence = [Float](repeating: -50, count: 64)
        for k in [4, 8, 12, 16, 20, 24] {
            weakProminence[k] = -40
            weakProminence[k - 1] = -40 - SpectrumCombKind.prominenceDb + 0.1
            weakProminence[k + 1] = -40 - SpectrumCombKind.prominenceDb + 0.1
        }
        #expect(SpectrumCombKind.detect(bins: weakProminence, sampleRate: StreamFormat.dvdRate, fftSize: 128) == .none)
        var nanComb = [Float](repeating: -50, count: 64)
        for k in [4, 8, 12, 16, 20, 24] {
            nanComb[k] = -10
        }
        nanComb[8] = .nan
        #expect(SpectrumCombKind.detect(bins: nanComb, sampleRate: StreamFormat.dvdRate, fftSize: 128) == .none)

        #expect(SpectrumLastStageView.resolve(dspLive: true, multiplier: 0) == .off)
        #expect(abs(quantap_spectrum_image_split_delta_db(-6, -6, SpectrumDelta.clipDb) - 0) <= 0)

        let emptyReadout = SpectrumCursorReadout.from(hz: 1_000, frame: .silent)
        #expect(!(emptyReadout.tapDb.isFinite))
        #expect(!(SpectrumCursorReadout.from(hz: .nan, frame: frame).tapDb.isFinite))
        #expect(!(SpectrumCursorReadout.from(hz: -1, frame: frame).tapDb.isFinite))
        frame.tap = SpectrumLane(db: [-6, -3, -12], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 4)
        #expect(!(SpectrumCursorReadout.from(hz: 30_000, frame: frame).tapDb.isFinite))
        let cursor = SpectrumCursorReadout.from(hz: 12_000, frame: frame)
        for showTone in [false, true] {
            for showSolo in [false, true] {
                let text = cursor.label(showTone: showTone, showSolo: showSolo)
                #expect(text.contains("PEQ") == showTone)
                #expect(text.contains("Solo") == showSolo)
                #expect(text.contains("Source"))
                #expect(text.contains("DSP Unshaped"))
                #expect(!(text.contains("DSP Shaped")))
                #expect(text.contains("Δ"))
            }
        }

        for text in [
            SpectrumCopy.cursorHelp,
            SpectrumCopy.overlayHelp,
            SpectrumCopy.kernelHelp,
            SpectrumCopy.nyquistHelp,
            SpectrumCopy.deltaPaneHelp,
        ] {
            #expect(!(text.isEmpty))
        }
        #expect(SpectrumCopy.overlayHelp.contains("FIR-peak"))
        #expect(SpectrumOverlayTrace.tone.help.contains("Empty while PEQ"))
    }

    @Test func spectrumMetersKeepsOnlyPublishedFields() {
        let names = Set(Mirror(reflecting: SpectrumMeters.silent).children.compactMap(\.label))
        #expect(names == ["rmsDb", "truePeakDb", "lufsIntegrated", "crestDb", "clipCount", "truePeakClipCount"])
    }
}

extension SpectrumPolicyTests {
    @Test func spectrumSourceOutGridEveryBranch() {
        #expect(SpectrumSourceOut.allCases == [.int16, .int24])
        #expect(SpectrumSourceOut.default == .int24)
        #expect(SpectrumSourceOut.clampedBits(16) == 16)
        #expect(SpectrumSourceOut.clampedBits(15) == 16)
        #expect(SpectrumSourceOut.clampedBits(Int.min) == 16)
        #expect(SpectrumSourceOut.clampedBits(17) == 24)
        #expect(SpectrumSourceOut.clampedBits(24) == 24)
        #expect(SpectrumSourceOut.clampedBits(32) == 24)
        #expect(SpectrumSourceOut.clampedBits(Int.max) == 24)
        #expect(SpectrumSourceOut.clamped(16) == .int16)
        #expect(SpectrumSourceOut.clamped(24) == .int24)
        #expect(SpectrumSourceOut.clamped(0) == .int16)
        #expect(SpectrumSourceOut.int16.scale == TapBlockGrid.scale16)
        #expect(SpectrumSourceOut.int24.scale == TapBlockGrid.scale24)
        #expect(SpectrumSourceOut.int16.minWord == -32_768)
        #expect(SpectrumSourceOut.int16.maxWord == 32_767)
        #expect(SpectrumSourceOut.int24.minWord == -8_388_608)
        #expect(SpectrumSourceOut.int24.maxWord == 8_388_607)
        for depth in SpectrumSourceOut.allCases {
            #expect(!(depth.pickerLabel.isEmpty), "\(depth)")
            #expect(depth.chromeLabel.contains("Source Out"), "\(depth)")
            #expect(depth.chromeLabel.contains(depth.pickerLabel), "\(depth)")
            #expect(depth.help.contains("integer source"), "\(depth)")
            #expect(depth.help.contains("64-bit floating-point"), "\(depth)")
            #expect(!(depth.help.contains("CATap")), "\(depth)")
            #expect(!(depth.help.contains("CATap is int")), "\(depth)")
        }

        #expect(SpectrumSourceOut.depth(kind: .int16, confirmed: false, modified: false, musicBits: 24) == .int16)
        #expect(SpectrumSourceOut.depth(kind: .int24, confirmed: true, modified: false, musicBits: 16) == .int24)
        #expect(SpectrumSourceOut.depth(kind: .unknown, confirmed: false, modified: false, musicBits: 16) == .int16)
        #expect(SpectrumSourceOut.depth(kind: .unknown, confirmed: false, modified: false, musicBits: 24) == .int24)
        #expect(SpectrumSourceOut.depth(kind: .float32, confirmed: true, modified: false, musicBits: 16) == .int24)
        #expect(SpectrumSourceOut.depth(kind: .int16, confirmed: false, modified: true, musicBits: 16) == .int24, "modified TAP is always 24")

        func snapped(_ x: Float, bits: Int32) -> Float {
            var frame = [x, 0]
            frame.withUnsafeMutableBufferPointer { buf in
                quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 1, bits)
            }
            return frame[0]
        }
        for word in [Int32(0), 1, -1, 12_345, -12_345, 32_767, -32_768] {
            let x16 = Float(Double(word) / TapBlockGrid.scale16)
            #expect(abs(snapped(x16, bits: 16) - x16) <= 0)
        }
        for word in [Int32(0), 1, -1, 100, 8_388_607, -8_388_608] {
            let x24 = Float(Double(word) / TapBlockGrid.scale24)
            #expect(abs(snapped(x24, bits: 24) - x24) <= 0)
        }

        #expect(abs(snapped(0, bits: 16) - 0) <= 0)
        #expect(abs(snapped(0, bits: 24) - 0) <= 0)
        #expect(abs(snapped(.nan, bits: 16) - 0) <= 0)
        #expect(abs(snapped(.infinity, bits: 24) - 0) <= 0)
        #expect(abs(snapped(-.infinity, bits: 16) - 0) <= 0)

        let under16 = Float(0.25 / TapBlockGrid.scale16)
        #expect(abs(snapped(under16, bits: 16) - 0) <= 0)
        let at24 = snapped(under16, bits: 24)
        #expect(at24 != 0)
        #expect(abs(snapped(at24, bits: 24) - at24) <= 0)

        var noisy = [Float](repeating: 0, count: 8)
        noisy[0] = under16
        noisy[1] = -under16
        noisy[2] = Float(1.0 / TapBlockGrid.scale16)
        noisy[3] = Float(-1.0 / TapBlockGrid.scale16)
        var as16 = noisy
        var as24 = noisy
        as16.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 4, 16)
        }
        as24.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 4, 24)
        }
        #expect(as16[0] == 0)
        #expect(as16[1] == 0)
        #expect(as16[2] == Float(1.0 / TapBlockGrid.scale16))
        #expect(as16[3] == Float(-1.0 / TapBlockGrid.scale16))
        #expect(as24[0] != 0)
        #expect(as24[1] != 0)

        var untouched: [Float] = [0.5, -0.5]
        untouched.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 0, 16)
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, -1, 16)
        }
        #expect(untouched == [0.5, -0.5])
        var rail16 = [Float(2), Float(-2)]
        rail16.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 1, 16)
        }
        #expect(abs(rail16[0] - Float(Double(32_767) / TapBlockGrid.scale16)) <= 0)
        #expect(abs(rail16[1] - Float(Double(-32_768) / TapBlockGrid.scale16)) <= 0)
        var rail24 = [Float(2), Float(-2)]
        rail24.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 1, 24)
        }
        #expect(abs(rail24[0] - Float(Double(8_388_607) / TapBlockGrid.scale24)) <= 0)
        #expect(abs(rail24[1] - Float(Double(-8_388_608) / TapBlockGrid.scale24)) <= 0)

        let alias = CaptureChrome.GridVoteHop.aliasRule
        let hopTitle = CaptureChrome.GridVoteHop.hopTitle
        #expect(SpectrumOverlayTrace.tap.help == CaptureChrome.GridVoteHop.spectrumSourceHopHelp)
        #expect(SpectrumOverlayTrace.tap.help.contains(hopTitle))
        #expect(SpectrumOverlayTrace.tap.help.contains(alias))
        #expect(SpectrumOverlayTrace.tap.help.contains("float Source In"))
        #expect(!(SpectrumOverlayTrace.tap.help.contains("CATap")))
        #expect(!(SpectrumOverlayTrace.tap.help.contains("TAP Out / PackedPipe")), "competing hop title without alias rule")
        #expect(SpectrumFFTJob.tap.help.contains(hopTitle))
        #expect(SpectrumFFTJob.tap.help.contains(alias))
        #expect(SpectrumFFTJob.tap.help.contains("float Source In"))
        #expect(SpectrumDeltaEnd.source.help.contains(hopTitle))
        #expect(SpectrumDeltaEnd.source.help == CaptureChrome.GridVoteHop.spectrumSourceShortHelp)
        #expect(SpectrumCopy.overlayHelp.contains("\(hopTitle) packed grid"))
        #expect(SpectrumCopy.overlayHelp.contains("not float Source In"))
        #expect(!(SpectrumCopy.overlayHelp.contains("CATap")))
        #expect(SpectrumCopy.overlayHelp.contains(alias))
        #expect(SpectrumOverlayTrace.tap.pickerLabel == "Source")
        #expect(SpectrumSourceOut.int16.help.contains("capture packing"))
        #expect(SpectrumSourceOut.int24.help.contains("capture packing"))
        #expect(SpectrumSourceOut.int16.help.contains(alias))
        #expect(SpectrumSourceOut.int24.help.contains(alias))
        for depth in SpectrumSourceOut.allCases {
            #expect(depth.chromeLabel.hasPrefix(hopTitle), "\(depth)")
            #expect(!(depth.chromeLabel.hasPrefix(CaptureChrome.GridVoteHop.gridAlias)), "\(depth): TAP Out must not compete as hop chrome")
        }

        var again16 = as16
        again16.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 4, 16)
        }
        #expect(again16 == as16, "16-bit quantize is idempotent")
        var again24 = as24
        again24.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 4, 24)
        }
        #expect(again24 == as24, "24-bit quantize is idempotent")
        for odd in [Int32(0), 15, 17, 32, -1] {
            var oddBits = noisy
            oddBits.withUnsafeMutableBufferPointer { buf in
                quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 4, odd)
            }
            #expect(oddBits == as24, "bits \(odd) → 24")
            #expect(oddBits[0] != as16[0], "bits \(odd) is not the 16-bit chrome clamp")
        }
        quantap_spectrum_grid_quantize_interleaved(nil, 4, 16)
        var empty = noisy
        empty.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 0, 16)
        }
        #expect(empty == noisy, "frames ≤ 0 is a no-op")
    }
}
