@testable import Quantap
import SwiftUI

@MainActor
enum DashboardScrollLayout {
    nonisolated static let expandSlack: CGFloat = 8_192
    nonisolated static let heightChangeDuration: TimeInterval = 0.24

    static var hostSlack: CGFloat = 0
    static var applySize: (() -> Void)?
    static var scheduleSize: (() -> Void)?
    private static var slackGeneration = 0

    static func resetForTests() {
        slackGeneration += 1
        hostSlack = 0
        applySize = nil
        scheduleSize = nil
    }

    static func prepareHeightChange() {
        slackGeneration += 1
        hostSlack = expandSlack
        applySize?()
    }

    static func hostHeight(content: CGFloat) -> CGFloat {
        max(ceil(content), 1) + max(hostSlack, 0)
    }

    static func clipOriginY(current: CGFloat, documentHeight: CGFloat, viewport: CGFloat) -> CGFloat {
        let extra = documentHeight - viewport
        if extra <= 0.5 { return 0 }
        return min(max(current, 0), extra)
    }
}

extension DashboardPanelID {
    static var dspNested: [DashboardPanelID] {
        [.tone, .loudness, .crossfeed, .interpolator, .abCompare, .dspOutput]
    }

    static var outputsNested: [DashboardPanelID] {
        [.remoteRenderers]
    }

    static var diagnosticsNested: [DashboardPanelID] {
        [
            .diagCapture, .diagChrome, .diagBitExact, .diagTrace,
            .diagLogging, .tapProbe,
        ]
    }

    static var analyserNested: [DashboardPanelID] {
        [.analyserCompare]
    }
}

extension MusicCardArtChrome.CoverPlacement {
    var centersInBody: Bool {
        self == .center
    }
}

extension MusicCardArtChrome {
    static var usesAspectFit: Bool {
        contentMode == .fit
    }

    static var forbidsHardCrop: Bool {
        contentMode != .fill
    }

    static func fitsWithinMax(imageSize: CGSize, maxSide: CGFloat = Self.maxSide) -> Bool {
        let fitted = size(imageSize: imageSize, maxSide: maxSide)
        guard maxSide > 0 else { return fitted == .zero }
        return fitted.width <= maxSide + 0.001 && fitted.height <= maxSide + 0.001
    }

    static func artSmallerThanBodySlot(artSize: CGSize, bodySide: CGFloat = bodySlotSide) -> Bool {
        guard bodySide > 0 else { return false }
        let w = artSize.width
        let h = artSize.height
        guard w.isFinite, h.isFinite, w >= 0, h >= 0 else { return false }
        return w + 0.001 < bodySide || h + 0.001 < bodySide
    }
}

extension QuantapChrome.Symbol {
    static let cardHeader: CGFloat = 12
    static let panel: CGFloat = 13
    static let statusBadge: CGFloat = 11
}

extension StageCardHeaderTrail.Kind {
    var sortIndex: Int {
        switch self {
        case .rateOrigin: 0
        case .extra: 1
        case .status: 2
        }
    }
}

extension DashboardReserve {
    static let bitExactBannerMinHeight: CGFloat = 14
}
