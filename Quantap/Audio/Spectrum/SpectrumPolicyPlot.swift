import Dispatch
import Foundation

enum PlotLineStroke {
    struct Run: Equatable {
        var x0: Double
        var y0: Double
        var x1: Double
        var y1: Double
    }

    static let minLength = 0.5

    /// Insets `raw` inside `[lo, hi]` so rules on the plot boundary are not clipped away.
    static func inside(_ raw: Double, lo: Double, hi: Double, inset: Double = 1) -> Double? {
        guard raw.isFinite, lo.isFinite, hi.isFinite, inset.isFinite, inset >= 0, hi - lo > inset * 2 else { return nil }
        return min(hi - inset, max(lo + inset, raw))
    }

    static func runs(
        x0: Double,
        y0: Double,
        x1: Double,
        y1: Double,
        dashOn: Double = 0,
        dashOff: Double = 0
    ) -> [Run] {
        runs(points: [(x0, y0), (x1, y1)], dashOn: dashOn, dashOff: dashOff)
    }

    /// Carries dash phase across vertices so corners do not restart the dash pattern.
    static func runs(
        points: [(x: Double, y: Double)],
        dashOn: Double = 0,
        dashOff: Double = 0
    ) -> [Run] {
        guard points.count > 1 else { return [] }
        var segs: [(x0: Double, y0: Double, x1: Double, y1: Double, len: Double)] = []
        segs.reserveCapacity(points.count - 1)
        for i in 1..<points.count {
            let a = points[i - 1]
            let b = points[i]
            guard a.x.isFinite, a.y.isFinite, b.x.isFinite, b.y.isFinite else { continue }
            let dx = b.x - a.x
            let dy = b.y - a.y
            let len = (dx * dx + dy * dy).squareRoot()
            guard len >= minLength else { continue }
            segs.append((a.x, a.y, b.x, b.y, len))
        }
        guard !segs.isEmpty else { return [] }
        guard dashOn.isFinite, dashOff.isFinite, dashOn > 0, dashOff > 0 else {
            return segs.map { Run(x0: $0.x0, y0: $0.y0, x1: $0.x1, y1: $0.y1) }
        }
        var out: [Run] = []
        var drawing = true
        var remainSlot = dashOn
        for seg in segs {
            var traveled = 0.0
            while traveled < seg.len - 1e-9 {
                let piece = min(remainSlot, seg.len - traveled)
                if drawing, piece >= minLength {
                    let t0 = traveled / seg.len
                    let t1 = (traveled + piece) / seg.len
                    let dx = seg.x1 - seg.x0
                    let dy = seg.y1 - seg.y0
                    out.append(Run(
                        x0: seg.x0 + dx * t0,
                        y0: seg.y0 + dy * t0,
                        x1: seg.x0 + dx * t1,
                        y1: seg.y0 + dy * t1
                    ))
                }
                traveled += piece
                remainSlot -= piece
                if remainSlot <= 1e-9 {
                    drawing.toggle()
                    remainSlot = drawing ? dashOn : dashOff
                }
            }
        }
        return out
    }
}

enum SpectrumPlotPaint {
    static let minPlotExtent = 8.0
    static let plotLeadingInset: CGFloat = 48
    static let plotTrailingInset: CGFloat = 16
    static let spectrumVerticalInset: CGFloat = 22
    static let deltaVerticalInset: CGFloat = 16
    static let spectrumHeight: CGFloat = 200
    static let spectrumTallHeight: CGFloat = 280
    static let deltaHeight: CGFloat = 96

    static func plotContentRect(
        boundsWidth: Double,
        boundsHeight: Double,
        verticalInset: Double
    ) -> (x: Double, y: Double, width: Double, height: Double) {
        let leading = Double(plotLeadingInset)
        let trailing = Double(plotTrailingInset)
        let v = verticalInset.isFinite ? max(verticalInset, 0) : 0
        let width = max(0, boundsWidth - leading - trailing)
        let height = max(0, boundsHeight - 2 * v)
        return (leading, v, width, height)
    }

    static func verticalInset(isDelta: Bool) -> CGFloat {
        isDelta ? deltaVerticalInset : spectrumVerticalInset
    }

    static func intrinsicHeight(isDelta: Bool, tall: Bool) -> CGFloat {
        if isDelta { return deltaHeight }
        return tall ? spectrumTallHeight : spectrumHeight
    }

    static func preferredFrameHertz(screenMaximum: Int, choice: DisplayPaintRate = .auto) -> Float {
        quantap_spectrum_plot_preferred_frame_hertz(Int32(screenMaximum), SpectrumPumpCadence.fft.hertz, choice.rawValue)
    }

    static func shouldPaint(panelExpanded: Bool, windowVisible: Bool) -> Bool {
        quantap_spectrum_plot_should_paint(panelExpanded ? 1 : 0, windowVisible ? 1 : 0) != 0
    }

    static func linkPaused(appHidden: Bool, allowsPaint: Bool, anyPlotVisible: Bool) -> Bool {
        quantap_spectrum_plot_link_paused(appHidden ? 1 : 0, allowsPaint ? 1 : 0, anyPlotVisible ? 1 : 0) != 0
    }

    static func intervalIsUncapped(_ interval: Double, preferredHertz: Double) -> Bool {
        quantap_display_link_interval_is_uncapped(interval, preferredHertz) != 0
    }

    static func displayLinkCallbackAction(onScreen: Bool) -> Int {
        Int(quantap_display_link_callback_action(onScreen ? 1 : 0))
    }

    static func displayLinkFallbackHertz(preferredHertz: Double) -> Double {
        quantap_display_link_fallback_hertz(preferredHertz)
    }

    static func displayClockSource(onScreen: Bool) -> Int {
        Int(quantap_display_clock_source(onScreen ? 1 : 0))
    }

    static func displayClockStopReason(appHidden: Bool, allowsPaint: Bool, onScreen: Bool) -> Int {
        Int(quantap_display_clock_stop_reason(
            appHidden ? 1 : 0,
            allowsPaint ? 1 : 0,
            onScreen ? 1 : 0
        ))
    }

    static func noteDisplayClockSourceChange(
        previous: Int,
        next: Int,
        preferredHertz: Double,
        stopReason: Int
    ) {
        quantap_display_clock_note_source_change(Int32(previous), Int32(next), preferredHertz)
        quantap_display_clock_note_vsync_stop(Int32(previous), Int32(next), Int32(stopReason))
    }

    static func notePresentStall(
        previousTarget: Double,
        target: Double,
        workSeconds: Double,
        preferredHertz: Double,
        viewCount: Int,
        nowSeconds: Double
    ) {
        _ = quantap_spectrum_present_note_stall(previousTarget, target, workSeconds, preferredHertz, Int32(viewCount), nowSeconds)
    }

    static func startDisplayVsyncWait(
        existing: UnsafeMutableRawPointer?,
        displayID: UInt32,
        preferredHertz: Double,
        tick: QuantapDisplayVsyncTickFn?,
        context: UnsafeMutableRawPointer?
    ) -> UnsafeMutableRawPointer? {
        quantap_display_vsync_wait_start(existing, displayID, preferredHertz, tick, context)
    }

    static func stopDisplayVsyncWait(_ wait: UnsafeMutableRawPointer?) {
        quantap_display_vsync_wait_stop(wait)
    }

    static func presentsOnMeterVsync() -> Bool {
        quantap_spectrum_plot_presents_on_meter_vsync() != 0
    }

    static func shouldRedrawOnUnpause(wasPaused: Bool, paused: Bool) -> Bool {
        quantap_spectrum_plot_should_redraw_on_unpause(wasPaused ? 1 : 0, paused ? 1 : 0) != 0
    }

    static func defersChromeRevealAfterPresent(metalTraces: Bool) -> Bool {
        quantap_spectrum_plot_defers_chrome_reveal_after_present(metalTraces ? 1 : 0) != 0
    }

    static func backgroundNeedsRedraw(
        paintedDSPLive: Bool,
        paintedTapNyquist: Double,
        paintedOverlayNyquist: Double,
        paintedSourceOutBits: Int,
        chromeDSPLive: Bool,
        chromeTapNyquist: Double,
        chromeOverlayNyquist: Double,
        chromeSourceOutBits: Int
    ) -> Bool {
        quantap_spectrum_plot_background_needs_redraw(
            paintedDSPLive ? 1 : 0,
            paintedTapNyquist,
            paintedOverlayNyquist,
            Int32(paintedSourceOutBits),
            chromeDSPLive ? 1 : 0,
            chromeTapNyquist,
            chromeOverlayNyquist,
            Int32(chromeSourceOutBits)
        ) != 0
    }

    static func needsLayoutPaint(
        boundsWidth: Double,
        boundsHeight: Double,
        paintedWidth: Double,
        paintedHeight: Double,
        plotWidth: Double,
        plotHeight: Double
    ) -> Bool {
        quantap_spectrum_plot_needs_layout_paint(
            boundsWidth,
            boundsHeight,
            paintedWidth,
            paintedHeight,
            plotWidth,
            plotHeight,
            minPlotExtent
        ) != 0
    }
}

enum SpectrumZoom: String, CaseIterable, Equatable, Sendable {
    case full
    case bass
    case lowMid
    case highMid
    case air
    case images
    case custom

    static let `default`: SpectrumZoom = .full

    var pickerLabel: String {
        switch self {
        case .full: "Full"
        case .bass: "Bass"
        case .lowMid: "Low-mid"
        case .highMid: "High-mid"
        case .air: "Air"
        case .images: "Images"
        case .custom: "Lock"
        }
    }

    var help: String {
        switch self {
        case .full: "20 Hz to DSP Nyquist (Source Nyquist if DSP is off). Drag on the plot to lock Source vs DSP vs Hold."
        case .bass: "20–250 Hz."
        case .lowMid: "250 Hz–2 kHz."
        case .highMid: "2–8 kHz."
        case .air: "8 kHz to Source Nyquist."
        case .images: "Source Nyquist to DSP Nyquist. Interpolator images vs Hold ZOH images live here. Empty while DSP is off."
        case .custom: "Drag-locked range. Source / DSP / Hold stay overlaid. Double-click the plot to return to Full."
        }
    }

    static func clamped(_ raw: String) -> SpectrumZoom {
        SpectrumZoom(rawValue: raw) ?? .default
    }

    func bounds(
        tapNyquist: Double,
        dspNyquist: Double,
        customLo: Double,
        customHi: Double
    ) -> (lo: Double, hi: Double) {
        let floor = SpectrumMode.minDisplayHz
        let tapN = tapNyquist.isFinite && tapNyquist > floor ? tapNyquist : floor * 2
        let dspN = dspNyquist.isFinite && dspNyquist > tapN ? dspNyquist : tapN
        switch self {
        case .full:
            return (floor, max(dspN, tapN))
        case .bass:
            return (floor, 250)
        case .lowMid:
            return (250, 2_000)
        case .highMid:
            return (2_000, 8_000)
        case .air:
            return (8_000, max(tapN, 8_000 * 1.01))
        case .images:
            let lo = tapN
            return (lo, max(dspN, lo * 1.5))
        case .custom:
            var lo = customLo.isFinite && customLo > 0 ? customLo : floor
            var hi = customHi.isFinite && customHi > lo ? customHi : lo * 2
            lo = max(floor, lo)
            if hi <= lo { hi = lo * 1.5 }
            return (lo, hi)
        }
    }
}
