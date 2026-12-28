import Foundation

typealias SpectrumSlope = QuantapSpectrumSlope

extension QuantapSpectrumSlope: CaseIterable, Equatable, SpectrumParameterPersisted {
    public static var allCases: [QuantapSpectrumSlope] {
        [.none, .pink]
    }

    static let `default`: QuantapSpectrumSlope = .none

    static func spectrumParameterPresentation(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumParameterPresentation>?) {
        quantap_spectrum_slope_presentation(code, out)
    }

    static func spectrumParameterParse(_ raw: String) -> Int32 {
        quantap_spectrum_slope_parse(raw)
    }

    var dbPerOctave: Double {
        spectrumParameterPresented.numeric
    }
}

typealias SpectrumAveraging = QuantapSpectrumAveraging

extension QuantapSpectrumAveraging: CaseIterable, Equatable, SpectrumParameterPersisted {
    public static var allCases: [QuantapSpectrumAveraging] {
        [.none, .fast, .slow, .infinite]
    }

    static let `default`: QuantapSpectrumAveraging = .none

    static func spectrumParameterPresentation(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumParameterPresentation>?) {
        quantap_spectrum_averaging_presentation(code, out)
    }

    static func spectrumParameterParse(_ raw: String) -> Int32 {
        quantap_spectrum_averaging_parse(raw)
    }

    var alpha: Double {
        spectrumParameterPresented.numeric
    }

    var isInfinite: Bool {
        spectrumParameterPresented.flagA != 0
    }
}

typealias SpectrumPlotFloor = QuantapSpectrumPlotFloor

extension QuantapSpectrumPlotFloor: CaseIterable, Equatable, SpectrumParameterPersisted {
    public static var allCases: [QuantapSpectrumPlotFloor] {
        [.auto, .dbfs110]
    }

    static let `default`: QuantapSpectrumPlotFloor = .auto

    static func spectrumParameterPresentation(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumParameterPresentation>?) {
        quantap_spectrum_plot_floor_presentation(code, out)
    }

    static func spectrumParameterParse(_ raw: String) -> Int32 {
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

extension QuantapSpectrumEnable: CaseIterable, Equatable, SpectrumParameterPersisted {
    public static var allCases: [QuantapSpectrumEnable] {
        [.off, .on]
    }

    static let `default`: QuantapSpectrumEnable = .off

    static func spectrumParameterPresentation(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumParameterPresentation>?) {
        quantap_spectrum_enable_presentation(code, out)
    }

    static func spectrumParameterParse(_ raw: String) -> Int32 {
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

enum SpectrumPolicyParameters {
    typealias PaintFn = (Int32, UnsafeMutablePointer<QuantapSpectrumParameterPresentation>?) -> Void

    static func painted(code: Int32, _ paint: PaintFn) -> QuantapSpectrumParameterPresentation {
        var out = QuantapSpectrumParameterPresentation()
        paint(code, &out)
        return out
    }
}

protocol SpectrumParameterLabeled: RawRepresentable where RawValue == Int32 {
    static func spectrumParameterPresentation(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumParameterPresentation>?)
}

extension SpectrumParameterLabeled {
    var spectrumParameterPresented: QuantapSpectrumParameterPresentation {
        SpectrumPolicyParameters.painted(code: rawValue, Self.spectrumParameterPresentation)
    }

    var pickerLabel: String {
        quantapBridgedFixedCString(spectrumParameterPresented.pickerLabelBuf)
    }

    var help: String {
        quantapBridgedFixedCString(spectrumParameterPresented.helpBuf)
    }
}

protocol SpectrumParameterPersisted: SpectrumParameterLabeled, BridgedParseableEnum {
    static func spectrumParameterParse(_ raw: String) -> Int32
}

extension SpectrumParameterPersisted {
    static func bridgedParse(_ raw: String) -> Int32 {
        spectrumParameterParse(raw)
    }

    var persistName: String {
        quantapBridgedFixedCString(spectrumParameterPresented.persistBuf)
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
