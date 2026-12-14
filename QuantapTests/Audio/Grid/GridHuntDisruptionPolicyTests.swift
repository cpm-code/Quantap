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

    struct LockedClassCase: Sendable {
        let packAtLock: Bool
        let cadenceOutside: Bool
        let playReady: Bool
        let preferredDisagrees: Bool
        let expected: Int
    }

    private static let lockedClassCases: [LockedClassCase] = [
        LockedClassCase(packAtLock: true, cadenceOutside: true, playReady: false, preferredDisagrees: false, expected: 0),
        LockedClassCase(packAtLock: false, cadenceOutside: false, playReady: false, preferredDisagrees: false, expected: 1),
        LockedClassCase(packAtLock: true, cadenceOutside: true, playReady: true, preferredDisagrees: false, expected: 1),
        LockedClassCase(packAtLock: true, cadenceOutside: false, playReady: true, preferredDisagrees: true, expected: 1),
    ]

    @Test(arguments: lockedClassCases)
    func lockedClassMatchesMatrix(_ c: LockedClassCase) {
        #expect(lockedClass(
            packAtLock: c.packAtLock,
            cadenceOutside: c.cadenceOutside,
            playReady: c.playReady,
            preferredDisagrees: c.preferredDisagrees
        ) == c.expected)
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
