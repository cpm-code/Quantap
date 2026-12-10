@testable import Quantap
import XCTest

/// Matrix classifier — C++ `quantap_grid_hunt_disruption_locked_class` only (no app Swift policy).
final class GridHuntDisruptionPolicyTests: XCTestCase {
    private func lockedClass(
        packAtLock: Bool,
        cadenceOutside: Bool,
        playReady: Bool,
        preferredDisagrees: Bool,
        catalogWrongRatePunch: Bool = false
    ) -> Int {
        Int(
            quantap_grid_hunt_disruption_locked_class(
                packAtLock ? 1 : 0,
                cadenceOutside ? 1 : 0,
                playReady ? 1 : 0,
                preferredDisagrees ? 1 : 0,
                catalogWrongRatePunch ? 1 : 0
            )
        )
    }

    func testLockedClassMatchesMatrixTransientRow() {
        XCTAssertEqual(lockedClass(packAtLock: true, cadenceOutside: true, playReady: false, preferredDisagrees: false), 0)
    }

    func testLockedClassWrongClockWhenPackMissesLock() {
        XCTAssertEqual(lockedClass(packAtLock: false, cadenceOutside: false, playReady: false, preferredDisagrees: false), 1)
    }

    func testLockedClassWrongClockWhenPlayReadyAndCadenceOut() {
        XCTAssertEqual(lockedClass(packAtLock: true, cadenceOutside: true, playReady: true, preferredDisagrees: false), 1)
    }

    func testLockedClassWrongClockWhenPreferredDisagrees() {
        XCTAssertEqual(lockedClass(packAtLock: true, cadenceOutside: false, playReady: true, preferredDisagrees: true), 1)
    }
}

extension MixClockContractTests {
    func testLocalDACHoldCauseNoBoolSetter() {
        for cause in [LocalDACHoldCause.startHog, .keepProve] {
            var snap = CaptureChrome.default
            snap.holdCause = cause
            XCTAssertEqual(snap.holdCause, cause, "\(cause) must survive holdCause assign")
            XCTAssertTrue(snap.localDACHolding)
        }
    }

    /// Local DAC Play Physical: no Nominal in the same call.
    func testDACOutputClockNominalGatePeelContract() {
        XCTAssertTrue(LocalDACClock.defersNominalSetToAfterDeviceRateWait(wrotePhysical: true))
        XCTAssertFalse(LocalDACClock.defersNominalSetToAfterDeviceRateWait(wrotePhysical: false))
        XCTAssertFalse(
            LocalDACClock.maySetNominalInSameCallAsPhysicalWrite(
                wrotePhysical: true,
                currentNominal: StreamFormat.dvdRate,
                target: 96_000
            )
        )
        XCTAssertTrue(
            LocalDACClock.maySetNominalInSameCallAsPhysicalWrite(
                wrotePhysical: false,
                currentNominal: StreamFormat.dvdRate,
                target: 96_000
            )
        )
        XCTAssertFalse(LocalDACClock.maySetNominal(currentNominal: 96_000, target: 96_000))
        XCTAssertTrue(LocalDACClock.maySetNominal(currentNominal: StreamFormat.dvdRate, target: 96_000))
    }

    /// Stale Nominal Get after Physical settle: no second Set.
    func testDACOutputClockNominalGateSkipsAfterWaitWhenPhysicalAtWant() {
        XCTAssertFalse(
            LocalDACClock.maySetNominalAfterDeviceRateWait(
                currentNominal: StreamFormat.dvdRate,
                target: 96_000,
                physicalRate: 96_000
            )
        )
        XCTAssertTrue(
            LocalDACClock.maySetNominalAfterDeviceRateWait(
                currentNominal: StreamFormat.dvdRate,
                target: 96_000,
                physicalRate: nil
            )
        )
        XCTAssertFalse(LocalDACClock.maySetNominalAfterDeviceRateWait(currentNominal: 96_000, target: 96_000, physicalRate: 96_000))
    }
}
