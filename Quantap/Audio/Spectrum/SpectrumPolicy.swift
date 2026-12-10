import Foundation

typealias SpectrumSlope = QuantapSpectrumSlope

extension QuantapSpectrumSlope: CaseIterable, Equatable, SpectrumKnobPersisted {
    public static var allCases: [QuantapSpectrumSlope] {
        [.none, .pink]
    }

    static let `default`: QuantapSpectrumSlope = .none

    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) {
        quantap_spectrum_slope_paint(code, out)
    }

    static func spectrumKnobParse(_ raw: String) -> Int32 {
        quantap_spectrum_slope_parse(raw)
    }

    var dbPerOctave: Double {
        spectrumKnobPainted.numeric
    }
}

typealias SpectrumAveraging = QuantapSpectrumAveraging

extension QuantapSpectrumAveraging: CaseIterable, Equatable, SpectrumKnobPersisted {
    public static var allCases: [QuantapSpectrumAveraging] {
        [.none, .fast, .slow, .infinite]
    }

    static let `default`: QuantapSpectrumAveraging = .none

    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) {
        quantap_spectrum_averaging_paint(code, out)
    }

    static func spectrumKnobParse(_ raw: String) -> Int32 {
        quantap_spectrum_averaging_parse(raw)
    }

    var alpha: Double {
        spectrumKnobPainted.numeric
    }

    var isInfinite: Bool {
        spectrumKnobPainted.flagA != 0
    }
}

typealias SpectrumPlotFloor = QuantapSpectrumPlotFloor

extension QuantapSpectrumPlotFloor: CaseIterable, Equatable, SpectrumKnobPersisted {
    public static var allCases: [QuantapSpectrumPlotFloor] {
        [.auto, .dbfs110]
    }

    static let `default`: QuantapSpectrumPlotFloor = .auto

    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) {
        quantap_spectrum_plot_floor_paint(code, out)
    }

    static func spectrumKnobParse(_ raw: String) -> Int32 {
        quantap_spectrum_plot_floor_parse(raw)
    }

    static let dbfsCardFloorDb: Double = -110
    static var deepFloorDb: Double {
        SpectrumBitFloor.levelDb24
    }

    static func resolvedFloorDb(
        plotFloor: SpectrumPlotFloor,
        metering: SpectrumMetering,
        gridBits: Int
    ) -> Double {
        quantap_spectrum_plot_floor_resolved(Int32(plotFloor.rawValue), metering == .dbfs ? 1 : 0, metering.floorDb, Int32(gridBits))
    }
}

typealias SpectrumEnable = QuantapSpectrumEnable

extension QuantapSpectrumEnable: CaseIterable, Equatable, SpectrumKnobPersisted {
    public static var allCases: [QuantapSpectrumEnable] {
        [.off, .on]
    }

    static let `default`: QuantapSpectrumEnable = .off

    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) {
        quantap_spectrum_enable_paint(code, out)
    }

    static func spectrumKnobParse(_ raw: String) -> Int32 {
        quantap_spectrum_enable_parse(raw)
    }

    var runsFFT: Bool {
        quantap_spectrum_enable_runs_fft(self == .on ? 1 : 0) != 0
    }

    var armsFeeds: Bool {
        runsFFT
    }

    static func fromToggle(_ on: Bool) -> SpectrumEnable {
        on ? .on : .off
    }
}

enum SpectrumPolicyKnobs {
    typealias PaintFn = (Int32, UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) -> Void
    static func decodeField<T>(_ field: T) -> String {
        quantapBridgedFixedCString(field)
    }

    static func painted(code: Int32, _ paint: PaintFn) -> QuantapSpectrumKnobPaint {
        var out = QuantapSpectrumKnobPaint()
        paint(code, &out)
        return out
    }
}

protocol SpectrumKnobLabeled: RawRepresentable where RawValue == Int32 {
    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?)
}

extension SpectrumKnobLabeled {
    var spectrumKnobPainted: QuantapSpectrumKnobPaint {
        SpectrumPolicyKnobs.painted(code: rawValue, Self.spectrumKnobPaint)
    }

    var pickerLabel: String {
        SpectrumPolicyKnobs.decodeField(spectrumKnobPainted.pickerLabelBuf)
    }

    var help: String {
        SpectrumPolicyKnobs.decodeField(spectrumKnobPainted.helpBuf)
    }
}

protocol SpectrumKnobPersisted: SpectrumKnobLabeled, BridgedParseableEnum {
    static func spectrumKnobParse(_ raw: String) -> Int32
}

extension SpectrumKnobPersisted {
    static func bridgedParse(_ raw: String) -> Int32 {
        spectrumKnobParse(raw)
    }

    var persistName: String {
        SpectrumPolicyKnobs.decodeField(spectrumKnobPainted.persistBuf)
    }
}

enum SpectrumPolicyLensPaint {
    typealias ColorStrings = (persist: String, label: String, help: String, r: Double, g: Double, b: Double)

    typealias ColorTriplePaintFn = (
        Int32,
        UnsafeMutablePointer<CChar>?, Int32,
        UnsafeMutablePointer<CChar>?, Int32,
        UnsafeMutablePointer<CChar>?, Int32,
        UnsafeMutablePointer<Double>?,
        UnsafeMutablePointer<Double>?,
        UnsafeMutablePointer<Double>?
    ) -> Void

    static func colorStrings(
        persistLen: Int,
        labelLen: Int,
        helpLen: Int,
        code: Int32,
        paint: ColorTriplePaintFn
    ) -> ColorStrings {
        var r = 0.0, g = 0.0, b = 0.0
        let (persist, label, help) = QuantapCString.fillTriple(persistLen, labelLen, helpLen) { p, pn, l, ln, h, hn in
            paint(code, p, pn, l, ln, h, hn, &r, &g, &b)
        }
        return (persist, label, help, r, g, b)
    }
}
