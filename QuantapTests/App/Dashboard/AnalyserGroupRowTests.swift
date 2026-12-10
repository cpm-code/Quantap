import CoreGraphics
@testable import Quantap
import XCTest

final class AnalyserGroupRowTests: XCTestCase {
    func testSpareWidthWaterFillsToEachGrowthBeforeSpreading() {
        // Plot (third) can grow only 10; the rest goes to the pickers, none absorbs it all.
        let widths = AnalyserGroupRow.widths(available: 1_100, ideals: [300, 280, 300], growth: [80, 80, 10])
        assertWidths(widths, [380, 360, 310].map { $0 + 50 / 3 }, accuracy: 0.001)
    }

    func testCappedGroupLeavesItsShareToTheOthers() {
        let widths = AnalyserGroupRow.widths(available: 1_000, ideals: [300, 280, 300], growth: [80, 80, 10])
        assertWidths(widths, [355, 335, 310], accuracy: 0.001)
    }

    func testPartialSpareGoesEvenlyToGroupsThatCanGrow() {
        let widths = AnalyserGroupRow.widths(available: 640, ideals: [200, 200, 200], growth: [80, 80, 10])
        assertWidths(widths, [215, 215, 210], accuracy: 0.001)
    }

    func testUnboundedGroupsShareWhatPlotCannotUse() {
        let widths = AnalyserGroupRow.widths(available: 1_400, ideals: [300, 280, 300], growth: [.infinity, .infinity, 40])
        assertWidths(widths, [540, 520, 340], accuracy: 0.001)
    }

    func testShortOfIdealsShrinksInProportion() {
        let widths = AnalyserGroupRow.widths(available: 300, ideals: [200, 400], growth: [50, 50])
        assertWidths(widths, [100, 200], accuracy: 0.001)
    }

    func testSumAlwaysMatchesAvailable() {
        for available in stride(from: CGFloat(500), through: 1_600, by: 37) {
            let widths = AnalyserGroupRow.widths(available: available, ideals: [310, 260, 295], growth: [80, 80, 40])
            XCTAssertEqual(widths.reduce(0, +), max(available, 0), accuracy: 0.001)
        }
    }
}

private func assertWidths(
    _ lhs: [CGFloat], _ rhs: [CGFloat], accuracy: CGFloat, file: StaticString = #filePath, line: UInt = #line
) {
    XCTAssertEqual(lhs.count, rhs.count, file: file, line: line)
    for (left, right) in zip(lhs, rhs) {
        XCTAssertEqual(left, right, accuracy: accuracy, file: file, line: line)
    }
}
