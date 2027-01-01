import Foundation
@testable import Quantap

enum DSPTapGrid: Int, Sendable, CaseIterable {
    case float = 0
    case int16 = 1
    case int24 = 2

    var hopWidth: HopWidth {
        switch self {
        case .float: .float32
        case .int16: .int16
        case .int24: .int24
        }
    }

    static func fromTapVote(
        modified24: Bool,
        isInt16: Bool,
        isInt24: Bool
    ) -> DSPTapGrid {
        TapHandoff.identified(modified: modified24, isInt16: isInt16, isInt24: isInt24).grid
    }
}

extension QuantapTapIdentify {
    var ingest: HopWidth {
        HopWidth.fromNative(ingestCode) ?? .float32
    }

    var grid: DSPTapGrid {
        DSPTapGrid(rawValue: Int(gridCode)) ?? .float
    }

    static let int16 = QuantapTapIdentify(
        ingestCode: Int32(quantapHopWidthInt16),
        gridCode: 1
    )
    static let int24 = QuantapTapIdentify(
        ingestCode: Int32(quantapHopWidthInt24),
        gridCode: 2
    )

    static func identified(
        modified: Bool,
        isInt16: Bool,
        isInt24: Bool
    ) -> QuantapTapIdentify {
        quantap_tap_identify(modified ? 1 : 0, isInt16 ? 1 : 0, isInt24 ? 1 : 0)
    }
}
