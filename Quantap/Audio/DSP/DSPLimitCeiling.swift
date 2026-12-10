import Foundation

enum DSPLimitCeiling: String, CaseIterable, Codable, Sendable, Identifiable, Hashable {
    case tight
    case standard
    case dacMargin

    static let `default`: DSPLimitCeiling = .standard

    var id: String {
        rawValue
    }

    var db: Double {
        switch self {
        case .tight: -0.05
        case .standard: -0.1
        case .dacMargin: -0.3
        }
    }

    var pickerLabel: String {
        switch self {
        case .tight: "−0.05 dBFS"
        case .standard: "−0.1 dBFS"
        case .dacMargin: "−0.3 dBFS"
        }
    }

    var shortPickerLabel: String {
        switch self {
        case .tight: "−0.05"
        case .standard: "−0.1"
        case .dacMargin: "−0.3"
        }
    }

    var whatItIs: String {
        "True-peak ceiling after the interpolator. Peaks are read on a grid of at least 1.4 MHz (16× at 88.2 / 96 kHz, 8× at 176.4 / 192, 4× at 352.8 / 384, 2× at 705.6 / 768) with 4 ms look-ahead; the gain never exceeds what any sample needs."
    }

    static func clamped(_ raw: Double?) -> DSPLimitCeiling {
        guard let raw else { return .default }
        switch Int(quantap_dsp_limit_ceiling_clamp(raw)) {
        case quantapDSPLimitCeilingTight: return .tight
        case quantapDSPLimitCeilingDACMargin: return .dacMargin
        default: return .standard
        }
    }
}
