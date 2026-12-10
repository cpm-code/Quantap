@testable import Quantap
import XCTest

@MainActor
final class MusicCardChromeHopOverflowTests: XCTestCase {
    func testDashboardMinWidthHidesHTTPKeepsDSP() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .httpTx, .httpRx, .dac]
        let hide = HopCardOverflow.hideMask(totalWidth: 800, present: present, userCollapsed: [], musicHugWidth: 260)
        XCTAssertEqual(hide, [.httpTx, .httpRx, .dsp, .tap])
    }

    func testWideRowHidesNothing() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .httpTx, .httpRx, .dac]
        let hide = HopCardOverflow.hideMask(totalWidth: 1_520, present: present, userCollapsed: [], musicHugWidth: 260)
        XCTAssertTrue(hide.isEmpty)
    }

    func testUserCollapsedBitsAreNotReported() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .httpTx, .httpRx, .dac]
        let hide = HopCardOverflow.hideMask(totalWidth: 800, present: present, userCollapsed: [.httpTx, .httpRx], musicHugWidth: 260)
        XCTAssertEqual(hide, [.dsp, .tap])
        XCTAssertTrue(hide.isDisjoint(with: [.httpTx, .httpRx]))
    }

    func testZeroWidthHidesNothing() {
        let hide = HopCardOverflow.hideMask(totalWidth: 0, present: [.music, .tap, .dsp], userCollapsed: [], musicHugWidth: 260)
        XCTAssertTrue(hide.isEmpty)
    }

    func testToggleDoesNotPersistOverflowHide() {
        let session = StreamSession(preview: .idle)
        session.hopCards.overflowHiddenHopCards = [.httpRx]
        session.hopCards.toggleHopCardCollapsed(.httpRx)
        XCTAssertFalse(session.hopCards.collapsedHopCards.contains(.httpRx))
        XCTAssertTrue(session.hopCards.isHopCardLayoutCollapsed(.httpRx))
    }

    func testNarrowerRowHidesHTTPAndDSPKeepsTapAndDAC() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .httpTx, .httpRx, .dac]
        let hide = HopCardOverflow.hideMask(totalWidth: 640, present: present, userCollapsed: [], musicHugWidth: 260)
        XCTAssertEqual(hide, [.httpTx, .httpRx, .dsp, .tap, .dac])
    }

    func testDashboardInnerWidthHidesDSPKeepsSourceAndDAC() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .dac]
        XCTAssertEqual(
            HopCardOverflow.hideMask(totalWidth: 880, present: present, userCollapsed: [], musicHugWidth: 260),
            [.dsp]
        )
        XCTAssertEqual(
            HopCardOverflow.hideMask(totalWidth: 760, present: present, userCollapsed: [], musicHugWidth: 260),
            [.dsp, .tap]
        )
    }

    func testHiddenDSPLeavesRowSoSourceFitsAt640() {
        let present: Set<HopCardSlot> = [.music, .tap, .dsp, .dac]
        let hide = HopCardOverflow.hideMask(totalWidth: 640, present: present, userCollapsed: [], musicHugWidth: 260)
        XCTAssertEqual(hide, [.dsp, .tap])
    }
}
