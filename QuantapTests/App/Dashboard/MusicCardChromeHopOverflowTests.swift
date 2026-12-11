@testable import Quantap
import Testing

@MainActor
struct MusicCardChromeHopOverflowTests {
    @Test func dashboardMinWidthHidesHTTPKeepsDSP() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .httpTx, .httpRx, .dac]
        let hide = HopCardOverflow.hideMask(totalWidth: 800, present: present, userCollapsed: [], musicHugWidth: 260)
        #expect(hide == [.httpTx, .httpRx, .dsp, .tap])
    }

    @Test func wideRowHidesNothing() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .httpTx, .httpRx, .dac]
        let hide = HopCardOverflow.hideMask(totalWidth: 1_520, present: present, userCollapsed: [], musicHugWidth: 260)
        #expect(hide.isEmpty)
    }

    @Test func userCollapsedBitsAreNotReported() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .httpTx, .httpRx, .dac]
        let hide = HopCardOverflow.hideMask(totalWidth: 800, present: present, userCollapsed: [.httpTx, .httpRx], musicHugWidth: 260)
        #expect(hide == [.dsp, .tap])
        #expect(hide.isDisjoint(with: [.httpTx, .httpRx]))
    }

    @Test func zeroWidthHidesNothing() {
        let hide = HopCardOverflow.hideMask(totalWidth: 0, present: [.music, .tap, .dsp], userCollapsed: [], musicHugWidth: 260)
        #expect(hide.isEmpty)
    }

    @Test func toggleDoesNotPersistOverflowHide() {
        let session = StreamSession(preview: .idle)
        session.hopCards.overflowHiddenHopCards = [.httpRx]
        session.hopCards.toggleHopCardCollapsed(.httpRx)
        #expect(!(session.hopCards.collapsedHopCards.contains(.httpRx)))
        #expect(session.hopCards.isHopCardLayoutCollapsed(.httpRx))
    }

    @Test func narrowerRowHidesHTTPAndDSPKeepsTapAndDAC() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .httpTx, .httpRx, .dac]
        let hide = HopCardOverflow.hideMask(totalWidth: 640, present: present, userCollapsed: [], musicHugWidth: 260)
        #expect(hide == [.httpTx, .httpRx, .dsp, .tap, .dac])
    }

    @Test func dashboardInnerWidthHidesDSPKeepsSourceAndDAC() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .dac]
        #expect(HopCardOverflow.hideMask(totalWidth: 880, present: present, userCollapsed: [], musicHugWidth: 260) == [.dsp])
        #expect(HopCardOverflow.hideMask(totalWidth: 760, present: present, userCollapsed: [], musicHugWidth: 260) == [.dsp, .tap])
    }

    @Test func hiddenDSPLeavesRowSoSourceFitsAt640() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .dac]
        let hide = HopCardOverflow.hideMask(totalWidth: 640, present: present, userCollapsed: [], musicHugWidth: 260)
        #expect(hide == [.dsp, .tap])
    }
}
