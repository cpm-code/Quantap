import Dispatch
import Foundation

struct SpectrumMode: Equatable, Sendable {
    var window: SpectrumWindow
    var slope: SpectrumSlope
    var smoothing: SpectrumSmoothing
    var averaging: SpectrumAveraging
    var channel: SpectrumChannel
    var secondary: SpectrumSecondary
    var metering: SpectrumMetering
    var plotFloor: SpectrumPlotFloor
    var zoom: SpectrumZoom
    var zoomLoHz: Double
    var zoomHiHz: Double
    var hold: Bool
    var legend: SpectrumLegend
    var deltaLegend: SpectrumDeltaLegend
    var deltaA: SpectrumDeltaEnd
    var deltaB: SpectrumDeltaEnd

    static let `default` = SpectrumMode(
        window: .default,
        slope: .default,
        smoothing: .default,
        averaging: .default,
        channel: .default,
        secondary: .default,
        metering: .default,
        plotFloor: .default,
        zoom: .default,
        zoomLoHz: 20,
        zoomHiHz: 20_000,
        hold: false,
        legend: .default,
        deltaLegend: .default,
        deltaA: .source,
        deltaB: .source
    )

    static let minDisplayHz: Double = 20
    static let floorDb: Double = -120
    static let peakHoldSeconds: Double = 1.7
    static let lufsOffsetDb: Double = -0.691

    func plotFloorDb(gridBits: Int) -> Double {
        SpectrumPlotFloor.resolvedFloorDb(plotFloor: plotFloor, metering: metering, gridBits: gridBits)
    }

    func clamped() -> SpectrumMode {
        var next = self
        next.window = SpectrumWindow.clamped(window.persistName)
        next.slope = SpectrumSlope.clamped(slope.persistName)
        next.smoothing = SpectrumSmoothing.clamped(smoothing.persistName)
        next.averaging = SpectrumAveraging.clamped(averaging.persistName)
        next.channel = SpectrumChannel.clamped(channel.persistName)
        next.secondary = SpectrumSecondary.clamped(secondary.persistName)
        next.metering = SpectrumMetering.clamped(metering.persistName)
        next.plotFloor = SpectrumPlotFloor.clamped(plotFloor.persistName)
        next.zoom = SpectrumZoom.clamped(zoom.rawValue)
        if !zoomLoHz.isFinite || zoomLoHz <= 0 { next.zoomLoHz = Self.minDisplayHz }
        if !zoomHiHz.isFinite || zoomHiHz <= next.zoomLoHz { next.zoomHiHz = next.zoomLoHz * 2 }
        next.legend = SpectrumLegend.clamped(stored: legend.stored)
        next.deltaLegend = SpectrumDeltaLegend.clamped(stored: deltaLegend.stored)
        next.deltaA = SpectrumDeltaEnd.clamped(deltaA.rawValue)
        next.deltaB = SpectrumDeltaEnd.clamped(deltaB.rawValue)
        // The Peak and channel chips are the controls: the Peak and underlay traces follow their knobs.
        if next.legend.shows(.peak) != (next.secondary != .none) {
            next.legend = next.legend.toggled(.peak)
        }
        if next.legend.shows(.underlay) != next.channel.drawsUnderlay {
            next.legend = next.legend.toggled(.underlay)
        }
        return next
    }

    /// Peak chip click: Off → Peak (1.7 s hold) → Max → Off.
    func cyclingPeak() -> SpectrumMode {
        let all = SpectrumSecondary.allCases
        let i = all.firstIndex(of: secondary) ?? 0
        var next = self
        next.secondary = all[(i + 1) % all.count]
        return next.clamped()
    }

    /// Chip label: the Peak chip names its mode when on ("Peak" / "Max").
    func chipLabel(_ item: SpectrumLegendItem) -> String {
        item == .peak && secondary != .none ? secondary.pickerLabel : item.pickerLabel
    }

    func shows(_ item: SpectrumLegendItem) -> Bool {
        legend.shows(item)
    }

    func showsDelta(_ item: SpectrumDeltaMark) -> Bool {
        deltaLegend.shows(item)
    }

    func displayRange(tapNyquist: Double, dspNyquist: Double) -> (lo: Double, hi: Double) {
        zoom.bounds(tapNyquist: tapNyquist, dspNyquist: dspNyquist, customLo: zoomLoHz, customHi: zoomHiHz)
    }
}

typealias SpectrumLegendItem = QuantapSpectrumLegendItem

extension QuantapSpectrumLegendItem: CaseIterable, Equatable, Hashable {
    public static var allCases: [QuantapSpectrumLegendItem] {
        [.tap, .dsp, .shaped, .bypassHold, .tone, .soloDelta, .peak, .underlay, .kernel, .nyquist]
    }

    private func legendPaint() -> SpectrumPolicyLensPaint.ColorStrings {
        SpectrumPolicyLensPaint.colorStrings(persistLen: 16, labelLen: 16, helpLen: 160, code: Int32(rawValue)) { code, p, pn, l, ln, h, hn, r, g, b in
            quantap_spectrum_legend_item_paint(code, p, pn, l, ln, h, hn, r, g, b)
        }
    }

    var overlayTrace: SpectrumOverlayTrace? {
        switch self {
        case .tap: .tap
        case .dsp: .dsp
        case .shaped: .shaped
        case .bypassHold: .bypassHold
        case .tone: .tone
        case .soloDelta: .soloDelta
        default: nil
        }
    }

    var pickerLabel: String {
        overlayTrace?.pickerLabel ?? legendPaint().label
    }

    var help: String {
        if let overlayTrace { return overlayTrace.help }
        if self == .kernel { return SpectrumCopy.kernelHelp }
        if self == .nyquist { return SpectrumCopy.nyquistHelp }
        return legendPaint().help
    }

    var swatch: (r: Double, g: Double, b: Double) {
        let p = legendPaint()
        return (p.r, p.g, p.b)
    }
}

struct SpectrumLegend: Equatable, Sendable {
    var hiddenBits: UInt32
    static let `default` = SpectrumLegend(hidden: [
        .dsp, .shaped, .bypassHold, .tone, .soloDelta, .peak, .underlay,
    ])

    init(hidden: Set<SpectrumLegendItem> = []) {
        hiddenBits = hidden.reduce(UInt32(0)) { $0 | (UInt32(1) << UInt32($1.rawValue)) }
    }

    func shows(_ item: SpectrumLegendItem) -> Bool {
        quantap_spectrum_legend_shows(hiddenBits, Int32(item.rawValue)) != 0
    }

    func toggled(_ item: SpectrumLegendItem) -> SpectrumLegend {
        var next = self
        next.hiddenBits = quantap_spectrum_legend_toggled(hiddenBits, Int32(item.rawValue))
        return next
    }

    var stored: String {
        QuantapCString.fill(128) { quantap_spectrum_legend_stored(hiddenBits, $0, $1) }
    }

    static func clamped(stored: String) -> SpectrumLegend {
        var next = SpectrumLegend()
        next.hiddenBits = quantap_spectrum_legend_parse_stored(stored)
        return next
    }
}

typealias SpectrumDeltaMark = QuantapSpectrumDeltaMark

extension QuantapSpectrumDeltaMark: CaseIterable, Equatable, Hashable {
    public static var allCases: [QuantapSpectrumDeltaMark] {
        [.above, .below, .nyquist]
    }

    private func deltaMarkPaint() -> SpectrumPolicyLensPaint.ColorStrings {
        SpectrumPolicyLensPaint.colorStrings(persistLen: 16, labelLen: 16, helpLen: 160, code: Int32(rawValue)) { code, p, pn, l, ln, h, hn, r, g, b in
            quantap_spectrum_delta_mark_paint(code, p, pn, l, ln, h, hn, r, g, b)
        }
    }

    var pickerLabel: String {
        deltaMarkPaint().label
    }

    var help: String {
        deltaMarkPaint().help
    }

    var swatch: (r: Double, g: Double, b: Double) {
        let p = deltaMarkPaint()
        return (p.r, p.g, p.b)
    }
}

struct SpectrumDeltaLegend: Equatable, Sendable {
    var hiddenBits: UInt32
    static let `default` = SpectrumDeltaLegend()

    init(hidden: Set<SpectrumDeltaMark> = []) {
        hiddenBits = hidden.reduce(UInt32(0)) { $0 | (UInt32(1) << UInt32($1.rawValue)) }
    }

    func shows(_ item: SpectrumDeltaMark) -> Bool {
        quantap_spectrum_delta_legend_shows(hiddenBits, Int32(item.rawValue)) != 0
    }

    func toggled(_ item: SpectrumDeltaMark) -> SpectrumDeltaLegend {
        var next = self
        next.hiddenBits = quantap_spectrum_delta_legend_toggled(hiddenBits, Int32(item.rawValue))
        return next
    }

    var stored: String {
        QuantapCString.fill(48) { quantap_spectrum_delta_legend_stored(hiddenBits, $0, $1) }
    }

    static func clamped(stored: String) -> SpectrumDeltaLegend {
        var next = SpectrumDeltaLegend()
        next.hiddenBits = quantap_spectrum_delta_legend_parse_stored(stored)
        return next
    }
}

struct SpectrumKernelChrome: Equatable, Sendable {
    var passband: DSPPassband
    var multiplier: Int
    var allowImaging: Bool
    static let off = SpectrumKernelChrome(passband: .default, multiplier: 1, allowImaging: false)
}

enum SpectrumPanelBadge {
    static var reservedTitles: [String] {
        SpectrumDeltaEnd.allCases.flatMap { a in
            SpectrumDeltaEnd.allCases.map { b in SpectrumDeltaEnd.title(a: a, b: b) }
        }
    }

    static func liveEnable(_ chrome: SpectrumChrome) -> SpectrumEnable {
        SpectrumEnable.fromToggle(chrome.dspLive)
    }

    static func resolve(_ chrome: SpectrumChrome) -> String? {
        resolve(enable: liveEnable(chrome), dspLive: chrome.dspLive, title: chrome.deltaTitle)
    }

    static func resolve(enable: SpectrumEnable, deltaKind: SpectrumDeltaKind) -> String? {
        guard enable.runsFFT, deltaKind.isLive else { return nil }
        return deltaKind.paneTitle
    }

    static func resolve(enable: SpectrumEnable, dspLive: Bool, title: String) -> String? {
        guard enable.runsFFT, dspLive, !title.isEmpty else { return nil }
        return title
    }
}

struct SpectrumCursorReadout: Equatable, Sendable {
    var hz: Double
    var tapDb: Double
    var dspDb: Double
    var holdDb: Double
    var toneDb: Double
    var soloDb: Double
    var shapedDb: Double
    var deltaDb: Double

    static let silent = SpectrumCursorReadout(
        hz: 0,
        tapDb: -.infinity,
        dspDb: -.infinity,
        holdDb: -.infinity,
        toneDb: -.infinity,
        soloDb: -.infinity,
        shapedDb: -.infinity,
        deltaDb: -.infinity
    )

    func label(showTone: Bool, showSolo: Bool, showShaped: Bool = false) -> String {
        let db = SpectrumCopy.dbSlot
        let hzPart = "\(SpectrumCopy.slot(SpectrumCopy.hzLabel(hz), width: 5))  "
            + SpectrumCopy.slot(SpectrumCopy.noteLabel(hz), width: 4)
        var parts = [
            "Source \(db(tapDb))",
            "\(SpectrumOverlayTrace.dsp.pickerLabel) \(db(dspDb))",
            "Hold \(db(holdDb))",
            "Δ \(db(deltaDb))",
        ]
        if showTone { parts.insert("PEQ \(db(toneDb))", at: 1) }
        if showSolo { parts.append("Solo \(db(soloDb))") }
        if showShaped { parts.append("\(SpectrumOverlayTrace.shaped.pickerLabel) \(db(shapedDb))") }
        return hzPart + "  " + parts.joined(separator: "  ")
    }

    static func from(hz: Double, frame: SpectrumFrame) -> SpectrumCursorReadout {
        func db(_ lane: SpectrumLane) -> Double {
            SpectrumLaneDb.interpolateDb(hz: hz, bins: lane.db, sampleRate: lane.sampleRate, fftSize: lane.fftSize)
        }
        return SpectrumCursorReadout(
            hz: hz,
            tapDb: db(frame.tap),
            dspDb: db(frame.dsp),
            holdDb: db(frame.bypassHold),
            toneDb: db(frame.tone),
            soloDb: db(frame.soloDelta),
            shapedDb: db(frame.shaped),
            deltaDb: db(frame.delta)
        )
    }
}

enum SpectrumLaneDb {
    static func interpolateDb(hz: Double, bins: [Float], sampleRate: Double, fftSize: Int) -> Double {
        bins.withUnsafeBufferPointer { buf in
            guard let base = buf.baseAddress else { return -.infinity }
            return quantap_spectrum_interpolate_db(hz, base, Int32(buf.count), sampleRate, Int32(fftSize))
        }
    }
}

enum SpectrumPaintMath {
    static func paintFlatMagnitudeDb(
        magnitude: [Double], sampleRate: Double, fftSize: Int,
        slopeDbPerOctave: Double, floorDb: Double = SpectrumMode.floorDb
    ) -> [Float] {
        let n = magnitude.count
        guard n > 0 else { return [] }
        var out = [Float](repeating: Float(floorDb), count: n)
        let wrote = magnitude.withUnsafeBufferPointer { mag in
            out.withUnsafeMutableBufferPointer { db in
                quantap_spectrum_paint_flat_magnitude_db(
                    mag.baseAddress, Int32(n), sampleRate, Int32(fftSize),
                    slopeDbPerOctave, floorDb, db.baseAddress, Int32(n)
                )
            }
        }
        return wrote == n ? out : []
    }
}
