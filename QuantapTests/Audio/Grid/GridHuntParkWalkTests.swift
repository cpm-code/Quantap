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

    @Test func noSeedParksWalkFirst() {
        #expect(GridSession.parkCandidateHz(
            preselectedHz: nil,
            forceColdStart: false,
            dbSeedHz: nil,
            tapNativeHz: 0
        ) == StreamFormat.cdRate)
    }

    @Test func dbSeedParksThatHuntRate() {
        #expect(GridSession.parkCandidateHz(
            preselectedHz: nil,
            forceColdStart: false,
            dbSeedHz: 96_000,
            tapNativeHz: StreamFormat.cdRate
        ) == 96_000, "trusted DB seed wins over TAP native")
    }

    @Test func tapNativeDoesNotSeedWhenNoDb() {
        #expect(GridSession.parkCandidateHz(
            preselectedHz: nil,
            forceColdStart: false,
            dbSeedHz: nil,
            tapNativeHz: 192_000
        ) == StreamFormat.cdRate, "tap native is untrusted and must not seed the hunt")
    }

    @Test func offGridSeedFallsBackToWalkFirst() {
        #expect(GridSession.parkCandidateHz(
            preselectedHz: nil,
            forceColdStart: false,
            dbSeedHz: 12_000,
            tapNativeHz: 134_000
        ) == StreamFormat.cdRate)
    }

    @Test func forceColdStartIgnoresSeeds() {
        #expect(GridSession.parkCandidateHz(
            preselectedHz: nil,
            forceColdStart: true,
            dbSeedHz: 96_000,
            tapNativeHz: 192_000
        ) == StreamFormat.cdRate, "drop→rehunt parks gHuntOrder[0]")
    }

    @Test func preselectedBypassesSeedResolve() {
        #expect(GridSession.parkCandidateHz(
            preselectedHz: 88_200,
            forceColdStart: true,
            dbSeedHz: 96_000,
            tapNativeHz: 192_000
        ) == 88_200, "monitoring Start preselected wins even with forceColdStart")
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
