@testable import Quantap
import Testing

@MainActor
struct MusicCardChromeHopOverflowTests {
    struct HideMaskCase: Sendable {
        let totalWidth: CGFloat
        let present: Set<HopCardSlot>
        let userCollapsed: Set<HopCardSlot>
        let expected: Set<HopCardSlot>
    }

    private nonisolated static let allHops: Set<HopCardSlot> = [.music, .tap, .dsp, .httpTx, .httpRx, .dac]
    private nonisolated static let dacOnlyHops: Set<HopCardSlot> = [.music, .tap, .dsp, .dac]

    private nonisolated static let hideMaskCases: [HideMaskCase] = [
        HideMaskCase(totalWidth: 800, present: allHops, userCollapsed: [], expected: [.httpTx, .httpRx, .dsp, .tap]),
        HideMaskCase(totalWidth: 1_520, present: allHops, userCollapsed: [], expected: []),
        HideMaskCase(totalWidth: 800, present: allHops, userCollapsed: [.httpTx, .httpRx], expected: [.dsp, .tap]),
        HideMaskCase(totalWidth: 0, present: [.music, .tap, .dsp], userCollapsed: [], expected: []),
        HideMaskCase(totalWidth: 640, present: allHops, userCollapsed: [], expected: [.httpTx, .httpRx, .dsp, .tap, .dac]),
        HideMaskCase(totalWidth: 880, present: dacOnlyHops, userCollapsed: [], expected: [.dsp]),
        HideMaskCase(totalWidth: 760, present: dacOnlyHops, userCollapsed: [], expected: [.dsp, .tap]),
        HideMaskCase(totalWidth: 640, present: dacOnlyHops, userCollapsed: [], expected: [.dsp, .tap]),
    ]

    @Test(arguments: hideMaskCases)
    func hideMaskMatchesWidthAndCollapsedRules(_ c: HideMaskCase) {
        let hide = HopCardOverflow.hideMask(
            totalWidth: c.totalWidth,
            present: c.present,
            userCollapsed: c.userCollapsed,
            musicHugWidth: 260
        )
        #expect(hide == c.expected)
        #expect(hide.isDisjoint(with: c.userCollapsed))
    }

    @Test func toggleDoesNotPersistOverflowHide() {
        let session = StreamSession(preview: .idle)
        session.hopCards.overflowHiddenHopCards = [.httpRx]
        session.hopCards.toggleHopCardCollapsed(.httpRx)
        #expect(!(session.hopCards.collapsedHopCards.contains(.httpRx)))
        #expect(session.hopCards.isHopCardLayoutCollapsed(.httpRx))
    }
}
