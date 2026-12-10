import Metal
@testable import Quantap
import XCTest

extension SpectrumPolicyTests {
    func testOverlayLivePanelBadgeDetectEdgesAndCopy() {
        let silent = SpectrumFrame.silent
        for trace in SpectrumOverlayTrace.allCases {
            XCTAssertEqual(trace.isLive(in: silent), trace == .tap, "\(trace)")
        }
        var frame = SpectrumFrame.silent
        frame.dspLive = true
        XCTAssertTrue(SpectrumOverlayTrace.dsp.isLive(in: frame))
        frame.dspLive = false
        frame.dsp = SpectrumLane(db: [-6], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2)
        XCTAssertTrue(SpectrumOverlayTrace.dsp.isLive(in: frame))
        frame.dsp = .silent
        XCTAssertFalse(SpectrumOverlayTrace.dsp.isLive(in: frame))
        frame.bypassHold = SpectrumLane(db: [-12], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2)
        XCTAssertTrue(SpectrumOverlayTrace.bypassHold.isLive(in: frame))
        frame.bypassHold = .silent
        XCTAssertFalse(SpectrumOverlayTrace.bypassHold.isLive(in: frame))
        frame.tone = SpectrumLane(db: [-9], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2)
        XCTAssertTrue(SpectrumOverlayTrace.tone.isLive(in: frame))
        frame.tone = .silent
        XCTAssertFalse(SpectrumOverlayTrace.tone.isLive(in: frame))
        frame.soloDelta = SpectrumLane(db: [-40], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2)
        XCTAssertTrue(SpectrumOverlayTrace.soloDelta.isLive(in: frame))
        frame.soloDelta = .silent
        XCTAssertFalse(SpectrumOverlayTrace.soloDelta.isLive(in: frame))
        frame.shaped = SpectrumLane(db: [-20], dbSecondary: [], sampleRate: 176_400, fftSize: 4)
        XCTAssertTrue(SpectrumOverlayTrace.shaped.isLive(in: frame))
        XCTAssertTrue(SpectrumChrome.from(frame).shapedLive)
        frame.shaped = .silent
        XCTAssertFalse(SpectrumOverlayTrace.shaped.isLive(in: frame))
        XCTAssertFalse(SpectrumChrome.from(frame).shapedLive)
        XCTAssertTrue(SpectrumOverlayTrace.tap.isLive(in: frame))

        var chrome = SpectrumChrome.from(frame)
        XCTAssertEqual(chrome.tapLive, !frame.tap.db.isEmpty)
        XCTAssertEqual(chrome.dspTraceLive, false)
        frame.dspLive = true
        chrome = SpectrumChrome.from(frame)
        XCTAssertTrue(chrome.dspTraceLive)
        XCTAssertTrue(SpectrumOverlayTrace.dsp.isLive(in: chrome))
        let store = SpectrumStore()
        store.publish(frame)
        XCTAssertEqual(store.snapshotChrome().hopSeq, frame.hopSeq)
        XCTAssertEqual(store.snapshotChrome().dspLive, true)
        XCTAssertTrue(store.snapshot().dsp.db.isEmpty)
        XCTAssertEqual(store.publishedHopSeq(), frame.hopSeq)
        store.publish(.silent)
        XCTAssertEqual(store.publishedHopSeq(), 0)
        XCTAssertEqual(store.snapshotChrome().meters.clipCount, SpectrumMeters.silent.clipCount)

        chrome.bypassHoldLive = true
        chrome.toneLive = true
        chrome.soloLive = true
        chrome.dspLive = true
        chrome.combKind = .comb
        chrome.lastStage = .hpTPDFShaped
        let legend = SpectrumCopy.overlayLegendLine(chrome, kernel: .off, logHz: StreamFormat.cdRate, mode: .default)
        XCTAssertTrue(legend.contains(SpectrumCombKind.comb.pickerLabel))
        XCTAssertFalse(legend.contains(SpectrumOverlayTrace.dsp.pickerLabel), "trace names are on the chips")
        let tapOnlyLegend = SpectrumCopy.overlayLegendLine(.silent, kernel: .off, logHz: StreamFormat.cdRate, mode: .default)
        XCTAssertEqual(tapOnlyLegend, "", "nothing beyond the chips to report")
        let meters = SpectrumCopy.metersLine(chrome, metering: .lufsML)
        let quietMeters = SpectrumCopy.metersLine(.silent, metering: .dbfs)
        XCTAssertTrue(meters.contains("LUFS "), "LUFS ML/SL labels the first slot LUFS")
        XCTAssertFalse(meters.contains("RMS "), "LUFS ML/SL must not keep the RMS label")
        XCTAssertTrue(quietMeters.contains("RMS "), "dBFS keeps the RMS label")
        for line in [meters, quietMeters] {
            for kept in ["TP ", "dBTP", "Integr ", "Crest ", "Clip ", "TP clip "] {
                XCTAssertTrue(line.contains(kept), "\(kept) in \(line)")
            }
            // Sample peak is on the Source/DSP meters; Corr, L/R, peak Hz and the
            // DSP/A-B/Hold diagnostics are no longer on the line.
            for gone in ["Peak ", "Corr ", "L/R ", "f ", "Images Δ", "Hold img", "FIR img",
                         "Hold↔FIR", "Source↔Hold"] {
                XCTAssertFalse(line.contains(gone), "\(gone) in \(line)")
            }
        }
        XCTAssertTrue(meters.contains("LUFS  ·"), "LUFS unit still follows the first slot")
        XCTAssertTrue(quietMeters.contains("    −∞ dB"), "fixed six-cell dB slot")
        let quietLines = quietMeters.split(separator: "\n")
        XCTAssertEqual(quietLines.count, 2)
        XCTAssertEqual(quietLines[0].count, quietLines[1].count, "same column grid")
        var loud = SpectrumChrome.silent
        loud.meters.rmsDb = -3.25
        loud.meters.truePeakDb = 0.4
        loud.meters.lufsIntegrated = -114.5
        loud.meters.crestDb = 12
        loud.meters.clipCount = 12_345
        loud.meters.truePeakClipCount = 7
        XCTAssertEqual(SpectrumCopy.metersLine(loud, metering: .dbfs).count, quietMeters.count, "no jiggle")
        var demo = SpectrumChrome.silent
        demo.meters.rmsDb = -12.5
        demo.meters.truePeakDb = 0.4
        demo.meters.lufsIntegrated = -9.6
        demo.meters.crestDb = 7.7
        demo.meters.clipCount = 0
        demo.meters.truePeakClipCount = 531
        XCTAssertEqual(
            SpectrumCopy.metersLine(demo, metering: .dbfs),
            "RMS    -12.5 dB  ·  TP      0.4 dBTP  ·  Integr    -9.6 LUFS\n"
                + "Crest    7.7 dB  ·  Clip      0       ·  TP clip    531     "
        )
        XCTAssertFalse(SpectrumCopy.metersHelp.isEmpty)

        func badge(
            enable: SpectrumEnable = .on,
            deltaKind: SpectrumDeltaKind = .off
        ) -> String? {
            SpectrumPanelBadge.resolve(enable: enable, deltaKind: deltaKind)
        }
        XCTAssertNil(badge())
        for enable in SpectrumEnable.allCases {
            for kind in SpectrumDeltaKind.allCases {
                let got = badge(enable: enable, deltaKind: kind)
                if enable.runsFFT, kind.isLive {
                    XCTAssertEqual(got, kind.paneTitle, "\(enable) \(kind)")
                } else {
                    XCTAssertNil(got, "\(enable) \(kind)")
                }
            }
        }
        XCTAssertEqual(SpectrumPanelBadge.liveEnable(.silent), .off)
        XCTAssertNil(SpectrumPanelBadge.resolve(.silent))
        let reserved = SpectrumPanelBadge.reservedTitles
        XCTAssertEqual(reserved.count, SpectrumDeltaEnd.allCases.count * SpectrumDeltaEnd.allCases.count)
        for a in SpectrumDeltaEnd.allCases {
            for b in SpectrumDeltaEnd.allCases {
                XCTAssertTrue(reserved.contains(SpectrumDeltaEnd.title(a: a, b: b)), "\(a) \(b)")
            }
        }
        XCTAssertFalse(reserved.contains(SpectrumDeltaKind.off.paneTitle))

        XCTAssertEqual(SpectrumClockMismatch.resolve(logHz: 44_101, tapRate: StreamFormat.cdRate), .logAboveTap)
        XCTAssertEqual(SpectrumClockMismatch.resolve(logHz: StreamFormat.cdRate, tapRate: 44_101), .tapAboveLog)
        XCTAssertEqual(SpectrumClockMismatch.resolve(logHz: 44_100.999, tapRate: StreamFormat.cdRate), .match)
        XCTAssertEqual(SpectrumClockMismatch.resolve(logHz: -1, tapRate: StreamFormat.cdRate), .unknown)
        XCTAssertEqual(SpectrumClockMismatch.resolve(logHz: StreamFormat.cdRate, tapRate: -8_000), .unknown)

        let floorHz = SpectrumMode.minDisplayHz
        XCTAssertNil(
            SpectrumKernelBand.passband.bounds(
                tapNyquist: floorHz,
                dspNyquist: 88_200,
                passband: .sox,
                multiplier: 4
            )
        )
        XCTAssertNil(
            SpectrumKernelBand.passband.bounds(
                tapNyquist: .infinity,
                dspNyquist: 88_200,
                passband: .sox,
                multiplier: 4
            )
        )
        XCTAssertNotNil(
            SpectrumKernelBand.passband.bounds(
                tapNyquist: floorHz + 0.1,
                dspNyquist: 88_200,
                passband: .sox,
                multiplier: 4
            )
        )
        XCTAssertNil(
            SpectrumKernelBand.images.bounds(
                tapNyquist: 22_050,
                dspNyquist: .nan,
                passband: .brickWall,
                multiplier: 4
            )
        )
        XCTAssertNil(
            SpectrumKernelBand.images.bounds(
                tapNyquist: 22_050,
                dspNyquist: .infinity,
                passband: .brickWall,
                multiplier: 4
            )
        )
        XCTAssertNil(
            SpectrumKernelBand.ultrasonic.bounds(
                tapNyquist: 22_050,
                dspNyquist: 22_050,
                passband: .brickWall,
                multiplier: 4
            )
        )

        XCTAssertEqual(
            SpectrumCombKind.detect(
                bins: [Float](repeating: -10, count: 8),
                sampleRate: StreamFormat.dvdRate,
                fftSize: 16
            ),
            .none,
            "count 8 is not enough bins"
        )
        var nine = [Float](repeating: -50, count: 9)
        nine[4] = -10
        XCTAssertEqual(SpectrumCombKind.detect(bins: nine, sampleRate: StreamFormat.dvdRate, fftSize: 16), .none)
        var five = [Float](repeating: -50, count: 64)
        for k in [4, 8, 12, 16, 20] {
            five[k] = -10
        }
        XCTAssertEqual(
            SpectrumCombKind.detect(bins: five, sampleRate: StreamFormat.dvdRate, fftSize: 128),
            .none,
            "five teeth is below minPeaks"
        )
        var atFloor = [Float](repeating: -50, count: 64)
        for k in [4, 8, 12, 16, 20, 24] {
            atFloor[k] = SpectrumCombKind.minPeakDb
        }
        XCTAssertEqual(SpectrumCombKind.detect(bins: atFloor, sampleRate: StreamFormat.dvdRate, fftSize: 128), .comb)
        var belowFloor = atFloor
        for k in [4, 8, 12, 16, 20, 24] {
            belowFloor[k] = SpectrumCombKind.minPeakDb - 0.1
        }
        XCTAssertEqual(SpectrumCombKind.detect(bins: belowFloor, sampleRate: StreamFormat.dvdRate, fftSize: 128), .none)
        var weakProminence = [Float](repeating: -50, count: 64)
        for k in [4, 8, 12, 16, 20, 24] {
            weakProminence[k] = -40
            weakProminence[k - 1] = -40 - SpectrumCombKind.prominenceDb + 0.1
            weakProminence[k + 1] = -40 - SpectrumCombKind.prominenceDb + 0.1
        }
        XCTAssertEqual(SpectrumCombKind.detect(bins: weakProminence, sampleRate: StreamFormat.dvdRate, fftSize: 128), .none)
        var nanComb = [Float](repeating: -50, count: 64)
        for k in [4, 8, 12, 16, 20, 24] {
            nanComb[k] = -10
        }
        nanComb[8] = .nan
        XCTAssertEqual(SpectrumCombKind.detect(bins: nanComb, sampleRate: StreamFormat.dvdRate, fftSize: 128), .none)

        XCTAssertEqual(SpectrumLastStageView.resolve(dspLive: true, multiplier: 0), .off)
        XCTAssertEqual(quantap_spectrum_image_split_delta_db(-6, -6, SpectrumDelta.clipDb), 0, accuracy: 0)

        let emptyReadout = SpectrumCursorReadout.from(hz: 1_000, frame: .silent)
        XCTAssertFalse(emptyReadout.tapDb.isFinite)
        XCTAssertFalse(SpectrumCursorReadout.from(hz: .nan, frame: frame).tapDb.isFinite)
        XCTAssertFalse(SpectrumCursorReadout.from(hz: -1, frame: frame).tapDb.isFinite)
        frame.tap = SpectrumLane(db: [-6, -3, -12], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 4)
        XCTAssertFalse(SpectrumCursorReadout.from(hz: 30_000, frame: frame).tapDb.isFinite)
        let cursor = SpectrumCursorReadout.from(hz: 12_000, frame: frame)
        for showTone in [false, true] {
            for showSolo in [false, true] {
                let text = cursor.label(showTone: showTone, showSolo: showSolo)
                XCTAssertEqual(text.contains("PEQ"), showTone)
                XCTAssertEqual(text.contains("Solo"), showSolo)
                XCTAssertTrue(text.contains("Source"))
                XCTAssertTrue(text.contains("DSP Unshaped"))
                XCTAssertFalse(text.contains("DSP Shaped"))
                XCTAssertTrue(text.contains("Δ"))
            }
        }

        for text in [
            SpectrumCopy.cursorHelp,
            SpectrumCopy.overlayHelp,
            SpectrumCopy.kernelHelp,
            SpectrumCopy.nyquistHelp,
            SpectrumCopy.deltaPaneHelp,
        ] {
            XCTAssertFalse(text.isEmpty)
        }
        XCTAssertTrue(SpectrumCopy.overlayHelp.contains("FIR-peak"))
        XCTAssertTrue(SpectrumOverlayTrace.tone.help.contains("Empty while PEQ"))
    }

    func testSpectrumMetersKeepsOnlyPublishedFields() {
        let names = Set(Mirror(reflecting: SpectrumMeters.silent).children.compactMap(\.label))
        XCTAssertEqual(names, ["rmsDb", "truePeakDb", "lufsIntegrated", "crestDb", "clipCount", "truePeakClipCount"])
    }
}

extension SpectrumPolicyTests {
    func testSpectrumSourceOutGridEveryBranch() {
        XCTAssertEqual(SpectrumSourceOut.allCases, [.int16, .int24])
        XCTAssertEqual(SpectrumSourceOut.default, .int24)
        XCTAssertEqual(SpectrumSourceOut.clampedBits(16), 16)
        XCTAssertEqual(SpectrumSourceOut.clampedBits(15), 16)
        XCTAssertEqual(SpectrumSourceOut.clampedBits(Int.min), 16)
        XCTAssertEqual(SpectrumSourceOut.clampedBits(17), 24)
        XCTAssertEqual(SpectrumSourceOut.clampedBits(24), 24)
        XCTAssertEqual(SpectrumSourceOut.clampedBits(32), 24)
        XCTAssertEqual(SpectrumSourceOut.clampedBits(Int.max), 24)
        XCTAssertEqual(SpectrumSourceOut.clamped(16), .int16)
        XCTAssertEqual(SpectrumSourceOut.clamped(24), .int24)
        XCTAssertEqual(SpectrumSourceOut.clamped(0), .int16)
        XCTAssertEqual(SpectrumSourceOut.int16.scale, TapBlockGrid.scale16)
        XCTAssertEqual(SpectrumSourceOut.int24.scale, TapBlockGrid.scale24)
        XCTAssertEqual(SpectrumSourceOut.int16.minWord, -32_768)
        XCTAssertEqual(SpectrumSourceOut.int16.maxWord, 32_767)
        XCTAssertEqual(SpectrumSourceOut.int24.minWord, -8_388_608)
        XCTAssertEqual(SpectrumSourceOut.int24.maxWord, 8_388_607)
        for depth in SpectrumSourceOut.allCases {
            XCTAssertFalse(depth.pickerLabel.isEmpty, "\(depth)")
            XCTAssertTrue(depth.chromeLabel.contains("Source Out"), "\(depth)")
            XCTAssertTrue(depth.chromeLabel.contains(depth.pickerLabel), "\(depth)")
            XCTAssertTrue(depth.help.contains("Source In is float32"), "\(depth)")
            XCTAssertTrue(depth.help.contains("float64"), "\(depth)")
            XCTAssertFalse(depth.help.contains("CATap"), "\(depth)")
            XCTAssertFalse(depth.help.contains("CATap is int"), "\(depth)")
        }

        XCTAssertEqual(SpectrumSourceOut.depth(kind: .int16, confirmed: false, modified: false, musicBits: 24), .int16)
        XCTAssertEqual(SpectrumSourceOut.depth(kind: .int24, confirmed: true, modified: false, musicBits: 16), .int24)
        XCTAssertEqual(SpectrumSourceOut.depth(kind: .unknown, confirmed: false, modified: false, musicBits: 16), .int16)
        XCTAssertEqual(SpectrumSourceOut.depth(kind: .unknown, confirmed: false, modified: false, musicBits: 24), .int24)
        XCTAssertEqual(SpectrumSourceOut.depth(kind: .float32, confirmed: true, modified: false, musicBits: 16), .int24)
        XCTAssertEqual(
            SpectrumSourceOut.depth(kind: .int16, confirmed: false, modified: true, musicBits: 16),
            .int24,
            "modified TAP is always 24"
        )

        func snapped(_ x: Float, bits: Int32) -> Float {
            var frame = [x, 0]
            frame.withUnsafeMutableBufferPointer { buf in
                quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 1, bits)
            }
            return frame[0]
        }
        for word in [Int32(0), 1, -1, 12_345, -12_345, 32_767, -32_768] {
            let x16 = Float(Double(word) / TapBlockGrid.scale16)
            XCTAssertEqual(snapped(x16, bits: 16), x16, accuracy: 0)
        }
        for word in [Int32(0), 1, -1, 100, 8_388_607, -8_388_608] {
            let x24 = Float(Double(word) / TapBlockGrid.scale24)
            XCTAssertEqual(snapped(x24, bits: 24), x24, accuracy: 0)
        }

        XCTAssertEqual(snapped(0, bits: 16), 0, accuracy: 0)
        XCTAssertEqual(snapped(0, bits: 24), 0, accuracy: 0)
        XCTAssertEqual(snapped(.nan, bits: 16), 0, accuracy: 0)
        XCTAssertEqual(snapped(.infinity, bits: 24), 0, accuracy: 0)
        XCTAssertEqual(snapped(-.infinity, bits: 16), 0, accuracy: 0)

        let under16 = Float(0.25 / TapBlockGrid.scale16)
        XCTAssertEqual(snapped(under16, bits: 16), 0, accuracy: 0)
        let at24 = snapped(under16, bits: 24)
        XCTAssertNotEqual(at24, 0)
        XCTAssertEqual(snapped(at24, bits: 24), at24, accuracy: 0)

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
        XCTAssertEqual(as16[0], 0)
        XCTAssertEqual(as16[1], 0)
        XCTAssertEqual(as16[2], Float(1.0 / TapBlockGrid.scale16))
        XCTAssertEqual(as16[3], Float(-1.0 / TapBlockGrid.scale16))
        XCTAssertNotEqual(as24[0], 0)
        XCTAssertNotEqual(as24[1], 0)

        var untouched: [Float] = [0.5, -0.5]
        untouched.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 0, 16)
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, -1, 16)
        }
        XCTAssertEqual(untouched, [0.5, -0.5])
        var rail16 = [Float(2), Float(-2)]
        rail16.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 1, 16)
        }
        XCTAssertEqual(rail16[0], Float(Double(32_767) / TapBlockGrid.scale16), accuracy: 0)
        XCTAssertEqual(rail16[1], Float(Double(-32_768) / TapBlockGrid.scale16), accuracy: 0)
        var rail24 = [Float(2), Float(-2)]
        rail24.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 1, 24)
        }
        XCTAssertEqual(rail24[0], Float(Double(8_388_607) / TapBlockGrid.scale24), accuracy: 0)
        XCTAssertEqual(rail24[1], Float(Double(-8_388_608) / TapBlockGrid.scale24), accuracy: 0)

        let alias = CaptureChrome.GridVoteHop.aliasRule
        let hopTitle = CaptureChrome.GridVoteHop.hopTitle
        XCTAssertEqual(SpectrumOverlayTrace.tap.help, CaptureChrome.GridVoteHop.spectrumSourceHopHelp)
        XCTAssertTrue(SpectrumOverlayTrace.tap.help.contains(hopTitle))
        XCTAssertTrue(SpectrumOverlayTrace.tap.help.contains(alias))
        XCTAssertTrue(SpectrumOverlayTrace.tap.help.contains("float Source In"))
        XCTAssertFalse(SpectrumOverlayTrace.tap.help.contains("CATap"))
        XCTAssertFalse(SpectrumOverlayTrace.tap.help.contains("TAP Out / PackedPipe"), "competing hop title without alias rule")
        XCTAssertTrue(SpectrumFFTJob.tap.help.contains(hopTitle))
        XCTAssertTrue(SpectrumFFTJob.tap.help.contains(alias))
        XCTAssertTrue(SpectrumFFTJob.tap.help.contains("float Source In"))
        XCTAssertTrue(SpectrumDeltaEnd.source.help.contains(hopTitle))
        XCTAssertEqual(SpectrumDeltaEnd.source.help, CaptureChrome.GridVoteHop.spectrumSourceShortHelp)
        XCTAssertTrue(SpectrumCopy.overlayHelp.contains("\(hopTitle) packed grid"))
        XCTAssertTrue(SpectrumCopy.overlayHelp.contains("not float Source In"))
        XCTAssertFalse(SpectrumCopy.overlayHelp.contains("CATap"))
        XCTAssertTrue(SpectrumCopy.overlayHelp.contains(alias))
        XCTAssertEqual(SpectrumOverlayTrace.tap.pickerLabel, "Source")
        XCTAssertTrue(SpectrumSourceOut.int16.help.contains("Hold snap"))
        XCTAssertTrue(SpectrumSourceOut.int24.help.contains("Hold snap"))
        XCTAssertTrue(SpectrumSourceOut.int16.help.contains(alias))
        XCTAssertTrue(SpectrumSourceOut.int24.help.contains(alias))
        for depth in SpectrumSourceOut.allCases {
            XCTAssertTrue(depth.chromeLabel.hasPrefix(hopTitle), "\(depth)")
            XCTAssertFalse(
                depth.chromeLabel.hasPrefix(CaptureChrome.GridVoteHop.gridAlias),
                "\(depth): TAP Out must not compete as hop chrome"
            )
        }

        var again16 = as16
        again16.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 4, 16)
        }
        XCTAssertEqual(again16, as16, "16-bit quantize is idempotent")
        var again24 = as24
        again24.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 4, 24)
        }
        XCTAssertEqual(again24, as24, "24-bit quantize is idempotent")
        for odd in [Int32(0), 15, 17, 32, -1] {
            var oddBits = noisy
            oddBits.withUnsafeMutableBufferPointer { buf in
                quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 4, odd)
            }
            XCTAssertEqual(oddBits, as24, "bits \(odd) → 24")
            XCTAssertNotEqual(oddBits[0], as16[0], "bits \(odd) is not the 16-bit chrome clamp")
        }
        quantap_spectrum_grid_quantize_interleaved(nil, 4, 16)
        var empty = noisy
        empty.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 0, 16)
        }
        XCTAssertEqual(empty, noisy, "frames ≤ 0 is a no-op")
    }
}
