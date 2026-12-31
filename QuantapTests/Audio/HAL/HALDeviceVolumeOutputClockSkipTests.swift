import AudioToolbox
import CoreAudio
@testable import Quantap
import Testing

extension HALDeviceVolumeTests {
    @Test func deadlineTransportSnapshotEquatableSkip() {
        let base = DeadlineTransportSnapshot(
            sampleRate: StreamFormat.cdRate,
            bytesPerFrame: 8,
            clientIsFloat: 0,
            containerBytes: 4
        )
        #expect(base == base)
        var rate = base
        rate.sampleRate = 96_000
        #expect(base != rate)
        var bpf = base
        bpf.bytesPerFrame = 4
        #expect(base != bpf)
        var isFloat = base
        isFloat.clientIsFloat = 1
        #expect(base != isFloat)
        var container = base
        container.containerBytes = 8
        #expect(base != container)
    }

    @Test func dACOutputClockNominalGateDefersNominalAfterPhysicalWrite() {
        #expect(LocalDACClock.defersNominalSetToAfterDeviceRateWait(wrotePhysical: true))
    }

    @Test func dACOutputClockNominalGateMaySetOnlyWhenPostSettleGetMismatchesWant() {
        #expect(!(LocalDACClock.maySetNominal(currentNominal: StreamFormat.cdRate, target: StreamFormat.cdRate)))
        #expect(!(LocalDACClock.maySetNominal(currentNominal: 44_100.4, target: StreamFormat.cdRate)))
        #expect(LocalDACClock.maySetNominal(currentNominal: StreamFormat.dvdRate, target: StreamFormat.cdRate))
        #expect(LocalDACClock.maySetNominal(currentNominal: nil, target: StreamFormat.cdRate))
    }
}

extension HALDeviceVolumeTests {
    @Test func uSBSoftwareAdoptsIntegerClientInPlace() {
        #expect(!(DACAUHALPolicy.volumeModeMayRestampPhysical(dacIOLive: true)))
        #expect(DACAUHALPolicy.volumeModeMayRestampPhysical(dacIOLive: false))
        #expect(DACSilentSwitchTransaction.settlesDeviceRateBeforeResume)
        #expect(!(DACSilentSwitchTransaction.includesPipeRestamp(dacIOLive: true)))
        #expect(DACSilentSwitchTransaction.includesPipeRestamp(dacIOLive: false))
        #expect(!(AllowOnce.permits(.localDACAudioComponentInstanceNew, during: .volumeModeSwitch, snapshot: .afterAllow)))
    }
}
