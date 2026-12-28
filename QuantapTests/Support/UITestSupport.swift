@testable import Quantap
import SwiftUI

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

extension StageCardHeaderTrail.Kind {
    var sortIndex: Int {
        switch self {
        case .rateOrigin: 0
        case .extra: 1
        case .status: 2
        }
    }
}
