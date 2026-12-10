@testable import Quantap
import XCTest

/// Park seed resolution — Swift `GridSession.parkCandidateHz` wraps C++ `quantap_grid_hunt_start_hz`.
/// Walk mask / next candidate / play-window caps live in native-cpp-tests.
final class GridHuntParkWalkTests: XCTestCase {
    override func setUp() {
        super.setUp()
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
    }

    override func tearDown() {
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        super.tearDown()
    }

    func testNoSeedParksWalkFirst() {
        XCTAssertEqual(
            GridSession.parkCandidateHz(
                preselectedHz: nil,
                forceColdStart: false,
                dbSeedHz: nil,
                tapNativeHz: 0
            ),
            StreamFormat.cdRate
        )
    }

    func testDbSeedParksThatHuntRate() {
        XCTAssertEqual(
            GridSession.parkCandidateHz(
                preselectedHz: nil,
                forceColdStart: false,
                dbSeedHz: 96_000,
                tapNativeHz: StreamFormat.cdRate
            ),
            96_000,
            "trusted DB seed wins over TAP native"
        )
    }

    func testTapNativeDoesNotSeedWhenNoDb() {
        XCTAssertEqual(
            GridSession.parkCandidateHz(
                preselectedHz: nil,
                forceColdStart: false,
                dbSeedHz: nil,
                tapNativeHz: 192_000
            ),
            StreamFormat.cdRate,
            "tap native is untrusted and must not seed the hunt"
        )
    }

    func testOffGridSeedFallsBackToWalkFirst() {
        XCTAssertEqual(
            GridSession.parkCandidateHz(
                preselectedHz: nil,
                forceColdStart: false,
                dbSeedHz: 12_000,
                tapNativeHz: 134_000
            ),
            StreamFormat.cdRate
        )
    }

    func testForceColdStartIgnoresSeeds() {
        XCTAssertEqual(
            GridSession.parkCandidateHz(
                preselectedHz: nil,
                forceColdStart: true,
                dbSeedHz: 96_000,
                tapNativeHz: 192_000
            ),
            StreamFormat.cdRate,
            "drop→rehunt parks gHuntOrder[0]"
        )
    }

    func testPreselectedBypassesSeedResolve() {
        XCTAssertEqual(
            GridSession.parkCandidateHz(
                preselectedHz: 88_200,
                forceColdStart: true,
                dbSeedHz: 96_000,
                tapNativeHz: 192_000
            ),
            88_200,
            "monitoring Start preselected wins even with forceColdStart"
        )
    }

    func testCustomHuntOrderParkUsesGHuntOrder0() {
        XCTAssertTrue(GridHuntOrder.apply(preset: .hiResLadder, custom: GridHuntOrder.productionRates))
        XCTAssertEqual(GridSession.parkCandidateHz(preselectedHz: nil, forceColdStart: false, dbSeedHz: nil, tapNativeHz: 0), 88_200)
    }

    func testDescendingForceColdParksWalkFirst() {
        XCTAssertTrue(GridHuntOrder.apply(preset: .descending, custom: GridHuntOrder.productionRates))
        XCTAssertEqual(
            GridSession.parkCandidateHz(
                preselectedHz: nil,
                forceColdStart: true,
                dbSeedHz: StreamFormat.cdRate,
                tapNativeHz: StreamFormat.dvdRate
            ),
            192_000
        )
    }
}
