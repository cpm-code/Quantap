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

    @Test func dACSoftReopenRequiresMatchedClient() {
        #expect(DACIOPhaseMachine.mayRestartAUHAL(
            phase: .reopening, targetHz: StreamFormat.cdRate, wantHz: StreamFormat.cdRate,
            clientRateMatched: false, clockMatched: true, downstream: .present
        ), "DSP-off stamp clear → must StreamFormat adopt at Mix")
        #expect(DACIOPhaseMachine.mayEgress(.reopening, target: StreamFormat.cdRate, want: StreamFormat.cdRate, clientMatched: false), "egress must not coalesce away the one Mix adopt after stamp")
    }

    @Test func dACProgramEgressReopeningUnknownTargetAllowsMixAdopt() {
        #expect(DACIOPhaseMachine.mayEgress(.reopening, target: 0, want: StreamFormat.cdRate, clockMatched: false, clientMatched: false), "reopening + unknown target → allow Mix adopt")
        #expect(!(DACIOPhaseMachine.mayEgress(.settling, target: 0, want: StreamFormat.cdRate, clockMatched: false, clientMatched: false)), "Settling + unknown still coalesces")
        #expect(DACIOPhaseMachine.mayEgress(.reopening, target: StreamFormat.cdRate, want: StreamFormat.cdRate, clientMatched: false), "owned Mix + cleared client → still program")
    }

    @Test func dACOffStampClearedTargetProgramsMixWhenHALStillMixL() {
        #expect(DACIOPhaseMachine.clock(.reopening, target: 0, want: StreamFormat.cdRate, mixHz: StreamFormat.cdRate) == .program, "unknown lastProgrammed + Off Mix want → program")
        #expect(DACIOPhaseMachine.clock(.reopening, target: 705_600, want: StreamFormat.cdRate, mixHz: StreamFormat.cdRate) == .program, "lastProgrammed Mix×L + Off Mix want → program Mix")
        #expect(DACIOPhaseMachine.clock(.reopening, target: StreamFormat.cdRate, want: StreamFormat.cdRate, mixHz: StreamFormat.cdRate) == .skipReadyMatched, "false Mix ownership still skips — stamp must not claim this")
        #expect(DACIOPhaseMachine.mayEgress(.reopening, target: 705_600, want: StreamFormat.cdRate, clockMatched: false, clientMatched: false, mixHz: StreamFormat.cdRate), "Off stamp kept Mix×L lastProgrammed → egress may program Mix")
        #expect(!(DACIOPhaseMachine.shouldSkipMixPendingFinal(
            wantHz: StreamFormat.cdRate, mixHz: StreamFormat.cdRate, finalHz: 0, downstream: .present
        )))
        #expect(!(DACIOPhaseMachine.shouldSkipMixPendingFinal(
            wantHz: StreamFormat.cdRate, mixHz: StreamFormat.cdRate, finalHz: StreamFormat.cdRate, downstream: .present
        )), "Off final=Mix → program Mix")
    }

    @Test func dACLastProgrammedSurvivesDSPOffWhenAlreadyMix() {
        #expect(DACIOPhaseMachine.clock(.ready, target: StreamFormat.cdRate, want: StreamFormat.cdRate, matched: true, mixHz: StreamFormat.cdRate) == .skipReadyMatched, "DSP off, already Mix → no reprogram")
        #expect(DACIOPhaseMachine.clock(.ready, target: 705_600, want: 705_600, matched: true, mixHz: StreamFormat.cdRate, finalHz: 705_600) == .skipReadyMatched, "DSP on, already Mix×L → no reprogram")
        let lost = DACIOPhaseMachine.afterDownstreamLost()
        #expect(lost.targetHz == 0)
        #expect(lost.phase == .ready)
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
