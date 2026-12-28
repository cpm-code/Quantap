import Foundation
import Observation

@MainActor
@Observable
final class SessionHopCardModel {
    @ObservationIgnored weak var session: StreamSession?

    static let defaultHiddenStageMeters: Set<LiveMeterHop> = [.dsp, .tap]

    var hiddenStageMeters: Set<LiveMeterHop> = defaultHiddenStageMeters
    var collapsedHopCards: Set<HopCardSlot> = []
    var overflowHiddenHopCards: Set<HopCardSlot> = []
}

extension SessionHopCardModel {
    func isStageMeterEnabled(_ hop: LiveMeterHop) -> Bool {
        !hiddenStageMeters.contains(hop)
    }

    func toggleStageMeter(_ hop: LiveMeterHop) {
        var next = hiddenStageMeters
        if next.contains(hop) {
            next.remove(hop)
        } else {
            next.insert(hop)
        }
        hiddenStageMeters = next
        if let session, !session.isPreview {
            AppSettingsStore.defaults.set(next.map(\.rawValue).sorted(), forKey: StreamSession.hiddenStageMetersKey)
        }
    }

    func isHopCardCollapsed(_ slot: HopCardSlot) -> Bool {
        collapsedHopCards.contains(slot)
    }

    func isHopCardLayoutCollapsed(_ slot: HopCardSlot) -> Bool {
        isHopCardCollapsed(slot) || overflowHiddenHopCards.contains(slot)
    }

    func toggleHopCardCollapsed(_ slot: HopCardSlot) {
        var next = collapsedHopCards
        if next.contains(slot) {
            next.remove(slot)
        } else if overflowHiddenHopCards.contains(slot) {
            return
        } else {
            next.insert(slot)
        }
        collapsedHopCards = next
        if let session, !session.isPreview {
            AppSettingsStore.defaults.set(HopCardSlot.encode(next), forKey: StreamSession.collapsedHopCardsKey)
        }
    }
}
