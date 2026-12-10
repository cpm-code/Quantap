import AudioToolbox
import CoreAudio
import Foundation

protocol SpectrumPaintableEnum: RawRepresentable, CaseIterable, Equatable where RawValue: BinaryInteger {
    static var `default`: Self { get }
    static var paintCaps: (Int, Int, Int) { get }
    static func paint(
        _ code: Int32,
        _ p: UnsafeMutablePointer<CChar>, _ pn: Int32,
        _ l: UnsafeMutablePointer<CChar>, _ ln: Int32,
        _ h: UnsafeMutablePointer<CChar>, _ hn: Int32
    )
}

extension SpectrumPaintableEnum {
    private func paintTriple() -> (persist: String, label: String, help: String) {
        let (a, b, c) = Self.paintCaps
        return QuantapCString.fillTriple(a, b, c) { p, pn, l, ln, h, hn in
            Self.paint(Int32(rawValue), p, pn, l, ln, h, hn)
        }
    }

    var persistName: String {
        paintTriple().persist
    }

    var pickerLabel: String {
        paintTriple().label
    }

    var help: String {
        paintTriple().help
    }
}

typealias SpectrumKernelBand = QuantapSpectrumKernelBand

extension QuantapSpectrumKernelBand: SpectrumPaintableEnum, BridgedParseableEnum {
    public static var allCases: [QuantapSpectrumKernelBand] {
        [.passband, .transition, .images, .ultrasonic]
    }

    static let `default`: SpectrumKernelBand = .passband
    static let paintCaps = (16, 16, 200)
    static func paint(
        _ code: Int32,
        _ p: UnsafeMutablePointer<CChar>, _ pn: Int32,
        _ l: UnsafeMutablePointer<CChar>, _ ln: Int32,
        _ h: UnsafeMutablePointer<CChar>, _ hn: Int32
    ) {
        quantap_spectrum_kernel_band_paint(code, p, pn, l, ln, h, hn)
    }

    static func bridgedParse(_ raw: String) -> Int32 {
        quantap_spectrum_kernel_band_parse(raw)
    }

    func bounds(
        tapNyquist: Double,
        dspNyquist: Double,
        passband: DSPPassband,
        multiplier: Int
    ) -> (lo: Double, hi: Double)? {
        var lo = 0.0, hi = 0.0
        let ok = quantap_spectrum_kernel_band_bounds(
            Int32(rawValue), tapNyquist, dspNyquist, passband.nyquistFraction,
            Int32(multiplier), Int32(DSPLastStage.noiseShapeAtMultiplier),
            SpectrumMode.minDisplayHz, &lo, &hi
        )
        return ok != 0 ? (lo, hi) : nil
    }
}

typealias SpectrumClockMismatch = QuantapSpectrumClockMismatch

extension QuantapSpectrumClockMismatch: SpectrumPaintableEnum, BridgedParseableEnum {
    public static var allCases: [QuantapSpectrumClockMismatch] {
        [.match, .logAboveTap, .tapAboveLog, .unknown]
    }

    static let `default`: SpectrumClockMismatch = .unknown
    static let paintCaps = (16, 24, 160)
    static func paint(
        _ code: Int32,
        _ p: UnsafeMutablePointer<CChar>, _ pn: Int32,
        _ l: UnsafeMutablePointer<CChar>, _ ln: Int32,
        _ h: UnsafeMutablePointer<CChar>, _ hn: Int32
    ) {
        quantap_spectrum_clock_mismatch_paint(code, p, pn, l, ln, h, hn)
    }

    var isMismatch: Bool {
        quantap_spectrum_clock_mismatch_is_mismatch(Int32(rawValue)) != 0
    }

    static func resolve(logHz: Double, tapRate: Double) -> SpectrumClockMismatch {
        let code = quantap_spectrum_clock_mismatch_resolve(
            StreamFormat.isLiveRate(logHz) ? 1 : 0,
            StreamFormat.isLiveRate(tapRate) ? 1 : 0,
            LocalDACClock.rateMatches(logHz, tapRate) ? 1 : 0,
            logHz > tapRate ? 1 : 0
        )
        return SpectrumClockMismatch(rawValue: RawValue(code)) ?? .unknown
    }

    static func bridgedParse(_ raw: String) -> Int32 {
        quantap_spectrum_clock_mismatch_parse(raw)
    }
}

typealias SpectrumCombKind = QuantapSpectrumCombKind

extension QuantapSpectrumCombKind: SpectrumPaintableEnum {
    public static var allCases: [QuantapSpectrumCombKind] {
        [.none, .comb]
    }

    static let `default`: SpectrumCombKind = .none
    static let paintCaps = (16, 16, 160)
    static func paint(
        _ code: Int32,
        _ p: UnsafeMutablePointer<CChar>, _ pn: Int32,
        _ l: UnsafeMutablePointer<CChar>, _ ln: Int32,
        _ h: UnsafeMutablePointer<CChar>, _ hn: Int32
    ) {
        quantap_spectrum_comb_kind_paint(code, p, pn, l, ln, h, hn)
    }

    static let minPeakDb: Float = -40
    static let prominenceDb: Float = 6

    var isComb: Bool {
        self == .comb
    }

    static func clamped(_ raw: String) -> SpectrumCombKind {
        raw == "comb" ? .comb : (raw == "none" ? .none : .default)
    }

    static func detect(bins: [Float], sampleRate: Double, fftSize: Int) -> SpectrumCombKind {
        guard bins.count > 8, sampleRate >= StreamFormat.minRate, fftSize > 0 else { return .none }
        return bins.withUnsafeBufferPointer { buf in
            guard let base = buf.baseAddress else { return SpectrumCombKind.none }
            return quantap_spectrum_comb_detect(base, Int32(bins.count), sampleRate, Int32(fftSize)) != 0
                ? .comb
                : .none
        }
    }
}

typealias SpectrumLastStageView = QuantapSpectrumLastStageView

extension QuantapSpectrumLastStageView: SpectrumPaintableEnum, BridgedParseableEnum {
    public static var allCases: [QuantapSpectrumLastStageView] {
        [.off, .hpTPDF, .hpTPDFShaped]
    }

    static let `default`: SpectrumLastStageView = .off
    static let paintCaps = (16, 16, 160)
    static func paint(
        _ code: Int32,
        _ p: UnsafeMutablePointer<CChar>, _ pn: Int32,
        _ l: UnsafeMutablePointer<CChar>, _ ln: Int32,
        _ h: UnsafeMutablePointer<CChar>, _ hn: Int32
    ) {
        quantap_spectrum_last_stage_view_paint(code, p, pn, l, ln, h, hn)
    }

    var showsNoiseShaping: Bool {
        quantap_spectrum_last_stage_view_shows_noise_shaping(Int32(rawValue)) != 0
    }

    static func resolve(dspLive: Bool, multiplier: Int) -> SpectrumLastStageView {
        guard dspLive, multiplier >= 1 else { return .off }
        switch DSPLastStage.dither(multiplier: multiplier) {
        case .hpTPDFShaped:
            return SpectrumLastStageView(rawValue: RawValue(quantap_spectrum_last_stage_view_resolve(1, 1))) ?? .hpTPDFShaped
        case .hpTPDF:
            return SpectrumLastStageView(rawValue: RawValue(quantap_spectrum_last_stage_view_resolve(1, 0))) ?? .hpTPDF
        default:
            return .off
        }
    }

    static func bridgedParse(_ raw: String) -> Int32 {
        quantap_spectrum_last_stage_view_parse(raw)
    }
}

enum DACSilentSwitchTransaction: Equatable, Sendable {
    static var settlesDeviceRateBeforeResume: Bool {
        quantap_dac_silent_switch_settles_device_rate_before_resume() != 0
    }

    static func includesPipeRestamp(dacIOLive: Bool) -> Bool {
        quantap_dac_auhal_volume_mode_may_restamp_physical(dacIOLive ? 1 : 0) != 0
    }
}

enum DACVolumeHandoff: Equatable, Sendable {
    case none
    case softwareToHardware
    case hardwareToSoftware

    static func from(wasLive: Bool, nowLive: Bool) -> DACVolumeHandoff {
        switch Int(quantap_dac_volume_handoff(wasLive ? 1 : 0, nowLive ? 1 : 0)) {
        case quantapDACVolumeHandoffSoftwareToHardware: .softwareToHardware
        case quantapDACVolumeHandoffHardwareToSoftware: .hardwareToSoftware
        default: .none
        }
    }
}
