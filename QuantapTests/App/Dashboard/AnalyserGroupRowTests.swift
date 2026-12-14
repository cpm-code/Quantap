import CoreGraphics
@testable import Quantap
import Testing

struct AnalyserGroupRowTests {
    struct WidthCase: Sendable {
        let available: CGFloat
        let ideals: [CGFloat]
        let growth: [CGFloat]
        let expected: [CGFloat]
    }

    private static let widthCases: [WidthCase] = [
        WidthCase(available: 1_100, ideals: [300, 280, 300], growth: [80, 80, 10], expected: [380, 360, 310].map { $0 + 50 / 3 }),
        WidthCase(available: 1_000, ideals: [300, 280, 300], growth: [80, 80, 10], expected: [355, 335, 310]),
        WidthCase(available: 640, ideals: [200, 200, 200], growth: [80, 80, 10], expected: [215, 215, 210]),
        WidthCase(available: 1_400, ideals: [300, 280, 300], growth: [.infinity, .infinity, 40], expected: [540, 520, 340]),
        WidthCase(available: 300, ideals: [200, 400], growth: [50, 50], expected: [100, 200]),
    ]

    @Test(arguments: widthCases)
    func widthsDistributeAvailableSpace(_ c: WidthCase) {
        let widths = AnalyserGroupRow.widths(available: c.available, ideals: c.ideals, growth: c.growth)
        assertWidths(widths, c.expected, accuracy: 0.001)
    }

    @Test func sumAlwaysMatchesAvailable() {
        for available in stride(from: CGFloat(500), through: 1_600, by: 37) {
            let widths = AnalyserGroupRow.widths(available: available, ideals: [310, 260, 295], growth: [80, 80, 40])
            #expect(abs((widths.reduce(0, +)) - max(available, 0)) <= 0.001)
        }
    }
}

private func assertWidths(
    _ lhs: [CGFloat], _ rhs: [CGFloat], accuracy: CGFloat, sourceLocation: SourceLocation = #_sourceLocation
) {
    #expect(lhs.count == rhs.count, sourceLocation: sourceLocation)
    for (left, right) in zip(lhs, rhs) {
        #expect(abs(left - right) <= accuracy, sourceLocation: sourceLocation)
    }
}
