@testable import Quantap
import Testing

/// Matrix classifier — C++ `quantap_grid_hunt_disruption_locked_class` only (no app Swift policy).
struct GridHuntDisruptionPolicyTests {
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

    @Test func lockedClassMatchesMatrixTransientRow() {
        #expect(lockedClass(packAtLock: true, cadenceOutside: true, playReady: false, preferredDisagrees: false) == 0)
    }

    @Test func lockedClassWrongClockWhenPackMissesLock() {
        #expect(lockedClass(packAtLock: false, cadenceOutside: false, playReady: false, preferredDisagrees: false) == 1)
    }

    @Test func lockedClassWrongClockWhenPlayReadyAndCadenceOut() {
        #expect(lockedClass(packAtLock: true, cadenceOutside: true, playReady: true, preferredDisagrees: false) == 1)
    }

    @Test func lockedClassWrongClockWhenPreferredDisagrees() {
        #expect(lockedClass(packAtLock: true, cadenceOutside: false, playReady: true, preferredDisagrees: true) == 1)
    }
}

extension MixClockContractTests {
    @Test func localDACHoldCauseNoBoolSetter() {
        for cause in [LocalDACHoldCause.startHog, .keepProve] {
            var snap = CaptureChrome.default
            snap.holdCause = cause
            #expect(snap.holdCause == cause, "\(cause) must survive holdCause assign")
            #expect(snap.localDACHolding)
        }
    }

    /// Local DAC Play Physical: no Nominal in the same call.
    @Test func dACOutputClockNominalGatePeelContract() {
        #expect(LocalDACClock.defersNominalSetToAfterDeviceRateWait(wrotePhysical: true))
        #expect(!(LocalDACClock.defersNominalSetToAfterDeviceRateWait(wrotePhysical: false)))
        #expect(!(LocalDACClock.maySetNominalInSameCallAsPhysicalWrite(
            wrotePhysical: true,
            currentNominal: StreamFormat.dvdRate,
            target: 96_000
        )))
        #expect(LocalDACClock.maySetNominalInSameCallAsPhysicalWrite(
            wrotePhysical: false,
            currentNominal: StreamFormat.dvdRate,
            target: 96_000
        ))
        #expect(!(LocalDACClock.maySetNominal(currentNominal: 96_000, target: 96_000)))
        #expect(LocalDACClock.maySetNominal(currentNominal: StreamFormat.dvdRate, target: 96_000))
    }

    /// Stale Nominal Get after Physical settle: no second Set.
    @Test func dACOutputClockNominalGateSkipsAfterWaitWhenPhysicalAtWant() {
        #expect(!(LocalDACClock.maySetNominalAfterDeviceRateWait(
            currentNominal: StreamFormat.dvdRate,
            target: 96_000,
            physicalRate: 96_000
        )))
        #expect(LocalDACClock.maySetNominalAfterDeviceRateWait(
            currentNominal: StreamFormat.dvdRate,
            target: 96_000,
            physicalRate: nil
        ))
        #expect(!(LocalDACClock.maySetNominalAfterDeviceRateWait(currentNominal: 96_000, target: 96_000, physicalRate: 96_000)))
    }
}
