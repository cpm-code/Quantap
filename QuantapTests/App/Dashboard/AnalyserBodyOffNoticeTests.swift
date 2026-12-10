@testable import Quantap
import XCTest

@MainActor
final class AnalyserBodyOffNoticeTests: XCTestCase {
    func testAnalyserBodyOffShowsANoticeNotAnEmptyPane() {
        XCTAssertEqual(AnalyserBody.resolve(runsFFT: true), .plot)
        guard case .notice(let notice) = AnalyserBody.resolve(runsFFT: false) else {
            return XCTFail("off must be a notice")
        }
        XCTAssertEqual(notice.text, SpectrumCopy.offStateHelp)
        XCTAssertEqual(notice.symbol, SpectrumCopy.offStateSymbol)
        XCTAssertTrue(notice.text.hasPrefix("Analyser is off."))
        XCTAssertTrue(notice.text.contains("120 Hz pump cadence"))
        XCTAssertFalse(notice.text.contains("120 Hz FFT"))
        XCTAssertFalse(notice.text.contains("TAP card"))
        XCTAssertEqual(notice.symbol, "power")
        XCTAssertFalse(notice.urgent)
    }
}
