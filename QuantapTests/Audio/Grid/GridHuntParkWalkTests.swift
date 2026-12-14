@testable import Quantap
import Testing

/// Park seed resolution — Swift `GridSession.parkCandidateHz` wraps C++ `quantap_grid_hunt_start_hz`.
/// Walk mask / next candidate / play-window caps live in native-cpp-tests.
final class GridHuntParkWalkTests {
    init() {
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
    }

    deinit {
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
    }

    struct ParkCase: Sendable {
        let preselectedHz: Double?
        let forceColdStart: Bool
        let dbSeedHz: Double?
        let tapNativeHz: Double
        let expected: Double
    }

    private static let parkCases: [ParkCase] = [
        ParkCase(preselectedHz: nil, forceColdStart: false, dbSeedHz: nil, tapNativeHz: 0, expected: StreamFormat.cdRate),
        ParkCase(preselectedHz: nil, forceColdStart: false, dbSeedHz: 96_000, tapNativeHz: StreamFormat.cdRate, expected: 96_000),
        ParkCase(preselectedHz: nil, forceColdStart: false, dbSeedHz: nil, tapNativeHz: 192_000, expected: StreamFormat.cdRate),
        ParkCase(preselectedHz: nil, forceColdStart: false, dbSeedHz: 12_000, tapNativeHz: 134_000, expected: StreamFormat.cdRate),
        ParkCase(preselectedHz: nil, forceColdStart: true, dbSeedHz: 96_000, tapNativeHz: 192_000, expected: StreamFormat.cdRate),
        ParkCase(preselectedHz: 88_200, forceColdStart: true, dbSeedHz: 96_000, tapNativeHz: 192_000, expected: 88_200),
    ]

    @Test(arguments: parkCases)
    func parkCandidateResolution(_ c: ParkCase) {
        #expect(GridSession.parkCandidateHz(
            preselectedHz: c.preselectedHz,
            forceColdStart: c.forceColdStart,
            dbSeedHz: c.dbSeedHz,
            tapNativeHz: c.tapNativeHz
        ) == c.expected)
    }

    @Test func customHuntOrderParkUsesGHuntOrder0() {
        #expect(GridHuntOrder.apply(preset: .hiResLadder, custom: GridHuntOrder.productionRates))
        #expect(GridSession.parkCandidateHz(preselectedHz: nil, forceColdStart: false, dbSeedHz: nil, tapNativeHz: 0) == 88_200)
    }

    @Test func descendingForceColdParksWalkFirst() {
        #expect(GridHuntOrder.apply(preset: .descending, custom: GridHuntOrder.productionRates))
        #expect(GridSession.parkCandidateHz(
            preselectedHz: nil,
            forceColdStart: true,
            dbSeedHz: StreamFormat.cdRate,
            tapNativeHz: StreamFormat.dvdRate
        ) == 192_000)
    }
}
