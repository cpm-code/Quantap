import AppKit
import SwiftUI

@MainActor
enum PlotNSLabel {
    private static let leftParagraph: NSParagraphStyle = {
        let style = NSMutableParagraphStyle()
        style.alignment = .left
        return style
    }()

    private static let centerParagraph: NSParagraphStyle = {
        let style = NSMutableParagraphStyle()
        style.alignment = .center
        return style
    }()

    private static let rightParagraph: NSParagraphStyle = {
        let style = NSMutableParagraphStyle()
        style.alignment = .right
        return style
    }()

    static func monospacedFont(size: CGFloat, weight: NSFont.Weight = .medium) -> NSFont {
        NSFont.monospacedSystemFont(ofSize: size, weight: weight)
    }

    static func paragraphStyle(for align: NSTextAlignment) -> NSParagraphStyle {
        switch align {
        case .center: centerParagraph
        case .right: rightParagraph
        default: leftParagraph
        }
    }

    static func draw(
        _ text: String,
        in rect: CGRect,
        size: CGFloat,
        weight: NSFont.Weight = .medium,
        color: NSColor,
        align: NSTextAlignment = .left
    ) {
        let attributes: [NSAttributedString.Key: Any] = [
            .font: monospacedFont(size: size, weight: weight),
            .foregroundColor: color,
            .paragraphStyle: paragraphStyle(for: align),
        ]
        (text as NSString).draw(in: rect, withAttributes: attributes)
    }
}

enum LevelMeterScale {
    struct Window: Equatable {
        var floor: Double
        var ceiling: Double = 0
        var marks: [Double]
        var labelled: Set<Double>
    }

    static let minDB: Double = -60
    static let marks: [Double] = [0, -6, -12, -24, -36, -48, -60]
    static let labelled: Set<Double> = [0, -12, -24, -36, -48, -60]
    static let full = Window(floor: minDB, marks: marks, labelled: labelled)
    static let zoomChoiceWidth: CGFloat = 16
    static let zoomLead: CGFloat = zoomChoiceWidth * 2
    static let labelWidth: CGFloat = 12
    static let valueWidth: CGFloat = 56
    static let compactValueWidth: CGFloat = 36
    static let spacing: CGFloat = 8
    static let compactSpacing: CGFloat = 4

    static func display(_ preset: MeterScalePreset, span: LevelMeterZoomSpan) -> Window {
        if preset == .peak, span == .full { return full }
        let shown = preset.displayWindow(span)
        return Window(floor: shown.floor, ceiling: shown.ceiling, marks: shown.marks, labelled: Set(shown.marks))
    }

    static func db(from level: Float) -> Double {
        quantap_vu_gpu_db(level)
    }

    static func x(db: Double, width: CGFloat, floor: Double, ceiling: Double = 0) -> CGFloat {
        CGFloat(Double(width) * quantap_vu_gpu_fraction(db, floor, ceiling))
    }

    private static let negativeTenthsLabels: [String] = (0...600).map { tenths in
        tenths == 0 ? "0.0" : String(format: "-%.1f", Double(tenths) / 10.0)
    }

    static func label(_ db: Double) -> String {
        guard db.isFinite else { return "−∞" }
        if abs(db) < 0.05 { return negativeTenthsLabels[0] }
        if db < 0, db >= -60.0 {
            let idx = Int((-db * 10.0).rounded())
            if idx >= 0, idx < negativeTenthsLabels.count {
                return negativeTenthsLabels[idx]
            }
        }
        return String(format: "%.1f", db)
    }

    static func tickLabel(_ mark: Double) -> String {
        String(Int(mark.rounded()))
    }
}

@MainActor
enum LevelMeterZoom {
    struct ResolvedScale {
        let preset: MeterScalePreset
        let span: LevelMeterZoomSpan
        let window: LevelMeterScale.Window
        let sortedLabeled: [Double]
        let drawOrder: [Double]
        let tickWidths: [Double: CGFloat]
    }

    static let didChange = Notification.Name("quantap.levelMeter.zoom")
    static var span: LevelMeterZoomSpan = .full
    private static var cachedScale: ResolvedScale?

    static var resolved: ResolvedScale {
        let preset = LevelMeterPresetChoice.preset
        if let cached = cachedScale, cached.preset == preset, cached.span == span {
            return cached
        }
        let window = LevelMeterScale.display(preset, span: span)
        let sorted = window.marks.filter { window.labelled.contains($0) }.sorted()
        var order: [Double] = []
        if let floor = sorted.first { order.append(floor) }
        if let top = sorted.last, top != sorted.first { order.append(top) }
        order.append(contentsOf: sorted.dropFirst().dropLast())
        let font = NSFont.userFixedPitchFont(ofSize: 9) ?? NSFont(name: "Menlo", size: 9)
        var widths: [Double: CGFloat] = [:]
        for mark in sorted {
            let label = LevelMeterScale.tickLabel(mark)
            let measured: CGFloat = if let font {
                (label as NSString).size(withAttributes: [.font: font]).width
            } else {
                CGFloat(label.count) * 6
            }
            widths[mark] = ceil(measured) + 2
        }
        let result = ResolvedScale(
            preset: preset,
            span: span,
            window: window,
            sortedLabeled: sorted,
            drawOrder: order,
            tickWidths: widths
        )
        cachedScale = result
        return result
    }

    static var window: LevelMeterScale.Window {
        resolved.window
    }

    static func invalidateCache() {
        cachedScale = nil
    }

    static func select(_ span: LevelMeterZoomSpan) {
        self.span = self.span == span ? .full : span
        cachedScale = nil
        NotificationCenter.default.post(name: didChange, object: nil)
    }
}

@MainActor
enum LevelMeterPresetChoice {
    static let didChange = Notification.Name("quantap.levelMeter.preset")
    static var preset: MeterScalePreset = .peak
    static func select(_ preset: MeterScalePreset) {
        guard preset != self.preset else { return }
        self.preset = preset
        LevelMeterZoom.invalidateCache()
        NotificationCenter.default.post(name: didChange, object: nil)
    }
}

typealias MeterScalePreset = QuantapMeterScalePreset

extension QuantapMeterScalePreset: CaseIterable {
    public static var allCases: [QuantapMeterScalePreset] {
        [.peak, .deep24, .k14, .lufs]
    }

    fileprivate func paint() -> QuantapMeterScalePresentation {
        var out = QuantapMeterScalePresentation()
        quantap_meter_scale_preset_presentation(Int32(rawValue), &out)
        return out
    }

    var persistName: String {
        quantapBridgedFixedCString(paint().persistBuf)
    }

    var floor: Double {
        paint().floor
    }

    var ceiling: Double {
        paint().ceiling
    }

    var reference: Double? {
        paint().hasReference != 0 ? paint().reference : nil
    }

    var menuTitle: String {
        quantapBridgedFixedCString(paint().menuTitleBuf)
    }

    var caption: String {
        quantapBridgedFixedCString(paint().captionBuf)
    }

    var help: String {
        quantapBridgedFixedCString(paint().helpBuf)
    }

    func displayWindow(_ span: LevelMeterZoomSpan) -> MeterDisplayWindow {
        let ceiling = ceiling
        if let loud = span.loudSpan {
            let floor = ceiling - loud
            if floor > self.floor {
                let mid = ceiling - loud / 2
                return MeterDisplayWindow(floor: floor, ceiling: ceiling, marks: [ceiling, mid, floor])
            }
        }
        var marks = [floor, ceiling]
        if let reference {
            marks.append(reference)
        }
        return MeterDisplayWindow(floor: floor, ceiling: ceiling, marks: marks)
    }
}

typealias LevelMeterZoomSpan = QuantapLevelMeterZoomSpan

extension QuantapLevelMeterZoomSpan: Equatable {
    static let choices: [LevelMeterZoomSpan] = [.db12, .db24]

    fileprivate func paint() -> QuantapMeterScalePresentation {
        var out = QuantapMeterScalePresentation()
        quantap_level_meter_zoom_span_presentation(Int32(rawValue), &out)
        return out
    }

    var loudSpan: Double? {
        paint().hasLoudSpan != 0 ? paint().loudSpan : nil
    }

    var label: String {
        quantapBridgedFixedCString(paint().labelBuf)
    }
}
