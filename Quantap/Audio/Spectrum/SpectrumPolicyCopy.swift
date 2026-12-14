import AudioToolbox
import CoreAudio
import Dispatch
import Foundation
import os

enum SpectrumCopy {
    static let panelTitle = String(localized: "Analyser")
    static let offStateHelp =
        String(localized: "Analyser is off. Turn it on for FFT and meters at the 120 Hz pump cadence.")
    static let offStateSymbol = "power"
    static let bitFloorSubtitle =
        String(localized: "Bit floors · 16 · 20 · 24")
    static let bitFloorSubtitleHelp =
        String(localized: "Theoretical LSB floors (−20·log₁₀(2^n) — exact dB stay in the engine). Dashed 16-bit line is always on when the Floor scale includes it. Left gutter: quiet unmarked 1–2 dB ticks with subtle 16 / 20 / 24 majors. Live Source Out grid keeps a slightly stronger mark.")
    static let holdHelp = String(localized: "Freeze the live traces for comparison. Meters keep moving. Channel switches resume.")
    static let resetHelp = String(localized: "Clear all-time max, clip counts, crest, and integrated loudness.")
    static let tallHelp = String(localized: "Hide the pickers and meters so the plot is taller. Spectrum stays as configured. Click again to show them.")

    static func tallToggle(on: Bool) -> (symbol: String, title: String) {
        on
            ? ("arrow.down.right.and.arrow.up.left", String(localized: "Show controls"))
            : ("arrow.up.left.and.arrow.down.right", String(localized: "Expand plot"))
    }

    static let csvHelp = String(localized: "Save frequency (Hz, linear) and power (dB) of every shown trace, one block per trace. If none have data, the Source lane is saved. Not the log-frequency display.")
    static let pngHelp = String(localized: "Save the current spectrum panel as PNG.")
    static let exportHelp = String(localized: "CSV: \(csvHelp)\nPNG: \(pngHelp)")
    static let holdSymbol = "pause.fill"
    static let resetSymbol = "arrow.counterclockwise"
    static let exportSymbol = "square.and.arrow.down"
    static let cursorHelp =
        String(localized: "Hover for Source / DSP / Hold / Δ at one Hz. Nyquist lines are Source (solid) and DSP (dashed). Shaded bands are the kernel.")
    static let channelChipHelp = String(localized: "Click to cycle: L+R → L → R → L&R (R underneath) → L−R (stereo difference)")
    static let metersHelp =
        String(localized: "Sample peak per channel is on the Source and DSP meters. The first slot is RMS, or LUFS when the meter is LUFS ML or SL. Gated integrated LUFS, crest, and clip counts for the Analyser Source. TP is the BS.1770-4 Annex 2 4× true peak. TP clip is intersample ≥ 0 dBFS. Sample clip is a full-scale sample.")

    static let nyquistHelp =
        String(localized: "Solid = Source Nyquist (Music). Dashed = DSP Nyquist (Source×L). A lane stops at its own Nyquist. The shaded band is Hold and real DSP images, not a copy of the passband.")
    static let deltaHelp =
        String(localized: "Signed dB. A minus B, whichever sides the menus pick. 0 = match. Positive means A has more energy than B.")
    static let zoomHelp =
        String(localized: "Drag on the plot to lock a range. Images is Source Nyquist→DSP Nyquist. Purple Hold is the Bypass staircase at Source×L. Double-click Full.")
    static let overlayHelp =
        String(localized: "Solid = \(CaptureChrome.GridVoteHop.hopTitle) packed grid (int16/int24), not float Source In. \(CaptureChrome.GridVoteHop.aliasRule) Teal = DSP Unshaped, before the quantizer (FIR-peak aligned while DSP is live). Green = DSP Shaped, the packed words after HP-TPDF+NS. Purple Hold is the Bypass ZOH. Indigo PEQ is Source after PEQ. Pink Solo Δ is Hold minus DSP Unshaped. Energy between the Nyquist lines is interpolator vs hold images.")
    static let kernelHelp =
        String(localized: "Shaded bands are the live kernel: passband, transition, Images (Source→DSP Nyquist), and NS pile at L≥4.")
    static let deltaPaneHelp =
        String(localized: "Available while DSP is live. Two menus: A minus B. Source, DSP Unshaped, DSP Shaped, Hold, or Compare. The main plot still overlays Source / DSP Unshaped / Hold when zoomed.")

    static func overlayLegendLine(
        _ chrome: SpectrumChrome,
        kernel: SpectrumKernelChrome,
        logHz: Double,
        mode: SpectrumMode
    ) -> String {
        // Trace names are left to the legend chips; this line only adds what they cannot show.
        var parts: [String] = []
        if chrome.dspLive {
            for band in SpectrumKernelBand.allCases {
                if band.bounds(
                    tapNyquist: chrome.tapNyquist,
                    dspNyquist: chrome.overlayNyquist,
                    passband: kernel.passband,
                    multiplier: kernel.multiplier
                ) != nil {
                    parts.append(band.pickerLabel)
                }
            }
        }
        let mismatch = SpectrumClockMismatch.resolve(logHz: logHz, tapRate: chrome.tapSampleRate)
        if mismatch.isMismatch { parts.append(mismatch.pickerLabel) }
        if chrome.combKind.isComb { parts.append(chrome.combKind.pickerLabel) }
        if chrome.lastStage != .off { parts.append(chrome.lastStage.pickerLabel) }
        if mode.zoom != .full {
            let range = mode.displayRange(tapNyquist: chrome.tapNyquist, dspNyquist: chrome.overlayNyquist)
            parts.append("\(hzLabel(range.lo))–\(hzLabel(range.hi))")
        }
        return parts.joined(separator: " · ")
    }

    static func metersLine(_ chrome: SpectrumChrome, metering: SpectrumMetering) -> String {
        let m = chrome.meters
        // Pad each field independently so signed values and separators stay aligned in monospaced text.
        let rows: [[(label: String, value: String, unit: String)]] = [
            [
                (metering.usesLUFS ? "LUFS" : "RMS", dbSlot(m.rmsDb), metering.usesLUFS ? "LUFS" : "dB"),
                ("TP", dbSlot(m.truePeakDb), "dBTP"),
                ("Integr", dbSlot(m.lufsIntegrated), "LUFS"),
            ],
            [
                ("Crest", dbSlot(m.crestDb), "dB"),
                ("Clip", slot("\(m.clipCount)", width: 6), ""),
                ("TP clip", slot("\(m.truePeakClipCount)", width: 6), ""),
            ],
        ]
        let labelWidths = (0..<3).map { max(rows[0][$0].label.count, rows[1][$0].label.count) }
        let unitWidths = (0..<3).map { max(rows[0][$0].unit.count, rows[1][$0].unit.count) }
        func cell(_ item: (label: String, value: String, unit: String), col: Int) -> String {
            leftSlot(item.label, width: labelWidths[col])
                + " " + item.value
                + " " + leftSlot(item.unit, width: unitWidths[col])
        }
        func line(_ row: [(label: String, value: String, unit: String)]) -> String {
            (0..<3).map { cell(row[$0], col: $0) }.joined(separator: "  ·  ")
        }
        return line(rows[0]) + "\n" + line(rows[1])
    }

    static func slot(_ text: String, width: Int) -> String {
        text.count >= width ? text : String(repeating: " ", count: width - text.count) + text
    }

    static func leftSlot(_ text: String, width: Int) -> String {
        text.count >= width ? text : text + String(repeating: " ", count: width - text.count)
    }

    static func dbSlot(_ db: Double) -> String {
        slot(dbLabel(db), width: 6)
    }

    static func noteLabel(_ hz: Double) -> String {
        QuantapCString.fill(16) { buf, cap in
            quantap_spectrum_note_label(hz, buf, cap)
        }
    }

    static func dbLabel(_ db: Double, digits: Int = 1) -> String {
        QuantapCString.fill(32) { buf, cap in
            quantap_spectrum_db_label(db, Int32(digits), buf, cap)
        }
    }

    static func plotAxisDbLabel(_ db: Double) -> String {
        QuantapCString.fill(32) { buf, cap in
            quantap_spectrum_plot_axis_db_label(db, buf, cap)
        }
    }

    static let plotAxisDbLabelWidth: CGFloat = 44

    static func hzLabel(_ hz: Double) -> String {
        QuantapCString.fill(16) { buf, cap in
            quantap_spectrum_hz_label(hz, buf, cap)
        }
    }
}

typealias SpectrumSourceOut = QuantapSpectrumSourceOut

extension QuantapSpectrumSourceOut: CaseIterable, Equatable {
    public static var allCases: [QuantapSpectrumSourceOut] {
        [.int16, .int24]
    }

    static let `default`: SpectrumSourceOut = .int24

    static func clampedBits(_ bits: Int) -> Int {
        Int(quantap_spectrum_source_out_clamped_bits(Int32(clamping: bits)))
    }

    static func clamped(_ bits: Int) -> SpectrumSourceOut {
        knownCase(clampedBits(bits)) ?? .default
    }

    var bits: Int {
        Int(rawValue)
    }

    var scale: Double {
        quantap_spectrum_source_out_scale(Int32(rawValue))
    }

    var minWord: Int32 {
        Int32(-scale)
    }

    var maxWord: Int32 {
        Int32(scale - 1)
    }

    private func paint() -> (picker: String, help: String) {
        QuantapCString.fillPair(16, 240) { p, pn, h, hn in
            quantap_spectrum_source_out_paint(Int32(rawValue), p, pn, h, hn)
        }
    }

    var pickerLabel: String {
        paint().picker
    }

    var chromeLabel: String {
        "\(CaptureChrome.GridVoteHop.hopTitle) · \(pickerLabel)"
    }

    var help: String {
        "\(CaptureChrome.GridVoteHop.hopTitle) \(paint().help) \(CaptureChrome.GridVoteHop.aliasRule)"
    }

    static func depth(
        kind: TapPayloadKind,
        confirmed: Bool,
        modified: Bool,
        musicBits: Int
    ) -> SpectrumSourceOut {
        clamped(CaptureChrome.nativeBits(kind: kind, confirmed: confirmed, modified: modified, musicBits: musicBits))
    }
}

typealias SpectrumDSPAlign = QuantapSpectrumDSPAlign

extension QuantapSpectrumDSPAlign: CaseIterable, Equatable {
    public static var allCases: [QuantapSpectrumDSPAlign] {
        [.tapNow, .firPeak]
    }

    static let `default`: SpectrumDSPAlign = .firPeak

    private func paint() -> (persist: String, help: String) {
        QuantapCString.fillPair(16, 160) { p, pn, h, hn in
            quantap_spectrum_dsp_align_paint(Int32(rawValue), p, pn, h, hn)
        }
    }

    var persistName: String {
        paint().persist
    }

    var help: String {
        paint().help
    }

    var usesHoldFeed: Bool {
        quantap_spectrum_dsp_align_uses_hold_feed(Int32(rawValue)) != 0
    }

    static func tapLane(dspLive: Bool, holdPublished: UInt64 = 0) -> SpectrumDSPAlign {
        let code = quantap_spectrum_dsp_align_tap_lane(dspLive ? 1 : 0, holdPublished)
        return SpectrumDSPAlign(rawValue: RawValue(code)) ?? .tapNow
    }

    static func dspHopFrames(tapHop: Int, multiplier: Int) -> Int {
        Int(quantap_spectrum_dsp_align_dsp_hop_frames(Int32(tapHop), Int32(multiplier)))
    }

    static func holdHopFrames(tapHop: Int) -> Int {
        Int(quantap_spectrum_dsp_align_hold_hop_frames(Int32(tapHop)))
    }

    static func clamped(_ raw: String) -> SpectrumDSPAlign {
        knownCase(Int(quantap_spectrum_dsp_align_parse(raw))) ?? .default
    }
}

/// Tracks the rolling minimum 5th-percentile Source spectrum level above digital/grid silence.
enum SpectrumRecordingFloor {
    static let nearFloorMarginDb: Double = 0.5
    static let contentPercentile: Double = 0.05
    static let dashOn = 4.0
    static let dashOff = 2.0
    static let markAlpha = 0.28
    static let captionPointSize = 8.0
    static let captionHeight = 11.0
    static let captionInset = 6.0
    static let captionWidth = 48.0
    static let captionGap = 1.0
    static let captionPrefix = "Res."
    static let ioProcWindowCount = 54
    static let ioProcFramesDefault = 4_096
    static let bitDepthMin = 1
    static let bitDepthMax = 32
    static let idleExcludeDb: Double = -.infinity

    static func windowSeconds(sampleRate: Double) -> Double {
        quantap_spectrum_recording_floor_window_seconds(sampleRate)
    }

    static var displayAverageSeconds: Double {
        windowSeconds(sampleRate: StreamFormat.cdRate)
    }

    static func excludeGridDb(gridBits: Int) -> Double {
        quantap_spectrum_recording_floor_exclude_grid_db(Int32(gridBits))
    }

    static func isFloorSlam(
        _ db: Double,
        gridExcludeDb: Double,
        silenceFloorDb: Double = SpectrumMode.floorDb
    ) -> Bool {
        quantap_spectrum_recording_floor_is_slam(db, gridExcludeDb, silenceFloorDb, nearFloorMarginDb) != 0
    }

    static func isFloorSlam(
        _ db: Double,
        gridBits: Int,
        silenceFloorDb: Double = SpectrumMode.floorDb
    ) -> Bool {
        isFloorSlam(db, gridExcludeDb: excludeGridDb(gridBits: gridBits), silenceFloorDb: silenceFloorDb)
    }

    static func levelDb(
        bins: [Float],
        gridBits: Int,
        silenceFloorDb: Double = SpectrumMode.floorDb
    ) -> Double? {
        levelDb(
            bins: bins,
            gridExcludeDb: excludeGridDb(gridBits: gridBits),
            silenceFloorDb: silenceFloorDb,
            percentile: contentPercentile
        )
    }

    static func levelDb(
        bins: [Float],
        gridExcludeDb: Double,
        silenceFloorDb: Double = SpectrumMode.floorDb,
        percentile: Double = contentPercentile
    ) -> Double? {
        guard !bins.isEmpty else { return nil }
        var level = 0.0
        let ok = bins.withUnsafeBufferPointer { buf in
            quantap_spectrum_recording_floor_level_db(
                buf.baseAddress,
                Int32(buf.count),
                gridExcludeDb,
                silenceFloorDb,
                nearFloorMarginDb,
                percentile,
                &level
            )
        }
        return ok != 0 ? level : nil
    }

    static func exactLevelDb(bits: Int) -> Double {
        quantap_spectrum_recording_floor_exact_level_db(Int32(bits))
    }

    static func levelDb(bits: Int) -> Double {
        quantap_spectrum_recording_floor_rounded_level_db(Int32(bits))
    }

    static func alignedBitDepth(levelDb: Double) -> Int? {
        var bits: Int32 = 0
        guard quantap_spectrum_recording_floor_aligned_bit_depth(levelDb, &bits) != 0 else {
            return nil
        }
        return Int(bits)
    }

    static func alignedLevelDb(_ levelDb: Double) -> Double {
        guard let bits = alignedBitDepth(levelDb: levelDb) else { return -.infinity }
        return Self.levelDb(bits: bits)
    }

    /// Suppresses the marker when the measured floor sits at or below the active integer grid LSB.
    static func isMeaningfulResidual(levelDb: Double, gridBits: Int) -> Bool {
        quantap_spectrum_recording_floor_is_meaningful(levelDb, Int32(gridBits)) != 0
    }

    static func displayLevelDb(_ levelDb: Double, gridBits: Int) -> Double {
        quantap_spectrum_recording_floor_display_level_db(levelDb, Int32(gridBits))
    }

    static func caption(levelDb: Double) -> String {
        if let bits = alignedBitDepth(levelDb: levelDb) {
            return "\(captionPrefix) \(bits)"
        }
        return captionPrefix
    }

    static func shows(levelDb: Double, floor: Double, ceiling: Double) -> Bool {
        quantap_spectrum_recording_floor_shows(levelDb, floor, ceiling) != 0
    }

    static func paintLevelDb(_ levelDb: Double) -> Double {
        alignedLevelDb(levelDb)
    }

    static func captionEdge(lineY: Double, plotMinY: Double, captionHeight: Double) -> SpectrumBitFloor.CaptionEdge {
        SpectrumBitFloor.captionEdge(lineY: lineY, plotMinY: plotMinY, captionHeight: captionHeight)
    }

    static func captionOriginY(lineY: Double, plotMinY: Double) -> Double {
        SpectrumBitFloor.captionOriginY(lineY: lineY, plotMinY: plotMinY, captionHeight: captionHeight, captionGap: captionGap)
    }
}
