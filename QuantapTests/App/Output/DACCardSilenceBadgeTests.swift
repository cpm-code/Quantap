@testable import Quantap
import XCTest

final class DACCardSilenceBadgeTests: XCTestCase {
    func testStalledLabelSitsOnHeaderNotPackedHop() {
        let silence = (label: "stalled", help: "DSP produced no blocks.", tone: CaptureChrome.Tone.orange)
        let painted = StageStatusView.DACCardChrome.paint(silence: silence, exclusive: true, live: true)
        XCTAssertEqual(painted.status, "stalled")
        XCTAssertEqual(painted.help, "DSP produced no blocks.")
        XCTAssertNil(painted.packedSignal)
        let idle = StageStatusView.DACCardChrome.paint(silence: nil, exclusive: true, live: false)
        XCTAssertEqual(idle.status, "Exclusive")
        XCTAssertNil(idle.packedSignal)
    }
}
