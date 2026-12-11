import AudioToolbox
import CoreAudio
@testable import Quantap
import Testing

extension HALDeviceVolumeTests {
    @Test func deadlineTransportSnapshotEquatableSkip() {
        let base = DeadlineTransportSnapshot(
            ring: nil,
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bytesPerFrame: 8,
            clientIsFloat: 0,
            containerBytes: 4,
            bits: 32,
            alignedHigh: 1,
            live: 1,
            egressAccepting: 1,
            usbPassthrough: 0
        )
        #expect(base == base)
        var rate = base
        rate.sampleRate = 96_000
        #expect(base != rate)
        var live = base
        live.live = 0
        #expect(base != live)
        var usb = base
        usb.usbPassthrough = 1
        #expect(base != usb)
        var bits = base
        bits.bits = 24
        #expect(base != bits)
    }

    @Test func dACSoftReopenRequiresMatchedClient() {
        #expect(DACAUHALPolicy.allowsSoftReopenPlay(clientRateMatched: true), "matched client may soft reopen")
        #expect(!(DACAUHALPolicy.allowsSoftReopenPlay(clientRateMatched: false)), "cleared/mismatched client must full StreamFormat adopt")
        #expect(DACIOPhaseMachine.mayRestartAUHAL(
            phase: .reopening, targetHz: StreamFormat.cdRate, wantHz: StreamFormat.cdRate,
            clientRateMatched: false, clockMatched: true, downstream: .present
        ), "DSP-off stamp clear → must StreamFormat adopt at Mix")
        #expect(DACIOPhaseMachine.mayEgress(.reopening, target: StreamFormat.cdRate, want: StreamFormat.cdRate, clientMatched: false), "egress must not coalesce away the one Mix adopt after stamp")
    }

    @Test func dACSettledPlayActionNeverOpensEgressWithClearedClient() {
        #expect(DACAUHALPolicy.settledPlayAction(
            isLive: false, clientRateMatched: true,
            phaseIsSettling: false, skipMixPendingFinal: false
        ) == .softReopen, "matched + stopped → soft reopen")
        #expect(DACAUHALPolicy.settledPlayAction(
            isLive: true, clientRateMatched: true,
            phaseIsSettling: false, skipMixPendingFinal: false
        ) == .openEgressOnly, "matched + live → open egress")
        #expect(DACAUHALPolicy.settledPlayAction(
            isLive: false, clientRateMatched: false,
            phaseIsSettling: false, skipMixPendingFinal: false
        ) == .fullAdopt, "cleared client → full StreamFormat adopt (not open egress)")
        #expect(DACAUHALPolicy.settledPlayAction(
            isLive: false, clientRateMatched: false,
            phaseIsSettling: true, skipMixPendingFinal: false
        ) == .staySilent, "Settling + cleared client → stay silent (no second Stop·Start)")
        #expect(DACAUHALPolicy.settledPlayAction(
            isLive: false, clientRateMatched: false,
            phaseIsSettling: false, skipMixPendingFinal: true
        ) == .staySilent, "skipMix + cleared client → stay silent (no Mix USB)")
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
        #expect(DACAUHALPolicy.settledPlayAction(
            isLive: false, clientRateMatched: false,
            phaseIsSettling: false, skipMixPendingFinal: false
        ) == .fullAdopt, "Off cleared client → fullAdopt Mix (not staySilent)")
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
    @Test func physicalNeedsRestampIgnoresNilWidthDuringShellRebuild() {
        let want = 32
        #expect(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: nil, wantWidth: want, clockAlreadySet: false
        ) == false, "nil Get during RebuildControlList must not treat Optional!=Int as mismatch")
        #expect(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: nil, wantWidth: want, clockAlreadySet: true
        ) == false, "post-restamp restore: clock already written — nil Get must not second Set")
        #expect(DACAUHALPolicy.physicalNeedsRestamp(haveWidth: want, wantWidth: want, clockAlreadySet: true) == false)
        #expect(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: want, wantWidth: want, clockAlreadySet: false
        ) == true, "known matching width with wrong clock still restamps")
        #expect(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: 24, wantWidth: want, clockAlreadySet: true
        ) == true, "known width mismatch restamps even when Nominal already matches")
        #expect(DACAUHALPolicy.physicalNeedsRestamp(haveWidth: 24, wantWidth: want, clockAlreadySet: false) == true)
        let absentWidth: Int? = nil
        let nilWidthForcesLegacy = (absentWidth != Optional(want))
        #expect(nilWidthForcesLegacy, "document the Optional!=Int trap")
        #expect(nilWidthForcesLegacy != DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: nil, wantWidth: want, clockAlreadySet: true
        ))
    }

    @Test func adoptExistingWritesClockOnlyAfterUnitStopped() {
        #expect(DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: false) == true, "mismatched Get after Stop+Uninitialize must write Nominal/physical")
        #expect(DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: true) == false, "matched Get after Stop+Uninitialize must not Set the clock again")
        #expect(DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: true) == !DACAUHALPolicy.skipsClockWriteWhenAlreadySet(true))
        #expect(DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: false) == !DACAUHALPolicy.skipsClockWriteWhenAlreadySet(false))
    }

    @Test func claimDACDefersClockWriteWhileUnitHeld() {
        struct Row {
            var hasUnit: Bool
            var isLive: Bool
            var write: Bool
            var label: String
        }
        let rows: [Row] = [
            Row(hasUnit: false, isLive: false, write: true, label: "cold idle no unit"),
            Row(hasUnit: false, isLive: true, write: true, label: "live no unit (mint path)"),
            Row(hasUnit: true, isLive: false, write: true, label: "idle held unit after Stop"),
            Row(hasUnit: true, isLive: true, write: false, label: "live held unit defers"),
        ]
        #expect(rows.count == 4, "2×2 hasUnit × isLive")
        var seenWrite = false
        var seenDefer = false
        for row in rows {
            let got = DACAUHALPolicy.claimDACWritesClock(hasUnit: row.hasUnit, isLive: row.isLive)
            #expect(got == row.write, "\(row.label)")
            if row.write { seenWrite = true } else { seenDefer = true }
        }
        #expect(seenWrite)
        #expect(seenDefer)
        #expect(DACAUHALPolicy.claimDACWritesClock(hasUnit: true) == false, "live/hogged HALOutput default: claimDAC Stop+Uninitialize only — play adopt writes clock")
        #expect(DACAUHALPolicy.claimDACWritesClock(hasUnit: false) == true, "idle claim with no unit may Set Nominal/physical after mute")
        #expect(DACAUHALPolicy.claimDACWritesClock(hasUnit: true, isLive: false), "post-Stop hog: idle DSP arm must Set — else pipe follows and USB/chrome reverts")
        #expect(!(DACAUHALPolicy.claimDACWritesClock(hasUnit: true, isLive: true)
                && DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: false)))
        #expect(DACAUHALPolicy.claimDACWritesClock(
            hasUnit: true, isLive: false, parkedSilentKeepAUHAL: true
        ), "park-silent keep-AUHAL must idle-write like post-Stop (#41)")
        #expect(DACAUHALPolicy.claimDACWritesClock(
            hasUnit: true, isLive: true, parkedSilentKeepAUHAL: true
        ), "parked flag wins over isLive for idle DSP arm")
        #expect(DACAUHALPolicy.claimDACWritesClock(hasUnit: false, isLive: true)
            && DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: false))
        #expect(!(DACAUHALPolicy.claimDACWritesClock(hasUnit: false, isLive: false)
                && DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: true)))
    }

    @Test func uSBSoftwareAdoptsIntegerClientInPlace() {
        #expect(DACAUHALPolicy.volumeModeSwitch(wantInteger: false, haveInteger: true, unitLive: true) == .adoptInPlace)
        #expect(DACAUHALPolicy.volumeModeSwitch(wantInteger: true, haveInteger: false, unitLive: true) == .adoptInPlace)
        #expect(DACAUHALPolicy.volumeModeSwitch(wantInteger: true, haveInteger: true, unitLive: true) == .none)
        #expect(DACAUHALPolicy.volumeModeSwitch(
            wantInteger: false,
            haveInteger: false,
            unitLive: true,
            physicalNeedsRestamp: true
        ) == .adoptInPlace)
        #expect(DACAUHALPolicy.volumeModeSwitch(wantInteger: false, haveInteger: true, unitLive: false) == .none)
        #expect(!(DACAUHALPolicy.volumeModeMayRestampPhysical(dacIOLive: true)))
        #expect(DACAUHALPolicy.volumeModeMayRestampPhysical(dacIOLive: false))
        #expect(quantap_dac_silent_switch_always_resume_accepting() != 0)
        #expect(DACSilentSwitchTransaction.settlesDeviceRateBeforeResume)
        #expect(quantap_dac_adopt_mutes_before_stop() != 0)
        #expect(quantap_dac_adopt_settles_device_rate_before_start() != 0)
        #expect(abs(quantap_dac_adopt_device_rate_settle_seconds() - 1.5) <= 0.01)
        #expect(quantap_dac_adopt_restores_playback_after_start(1) != 0)
        #expect(quantap_dac_adopt_restores_playback_after_start(0) == 0)
        #expect(quantap_dac_adopt_nests_integer_retry_inside_silent_switch() != 0)
        #expect(quantap_dac_adopt_fades_software_gain_on_silent_resume() != 0)
        #expect(quantap_dac_adopt_skips_restamp_when_clock_matched() != 0)
        #expect(quantap_dac_adopt_heals_feature_unit_only_after_clock_write() != 0)
        #expect(!(DACAUHALPolicy.forceIntegerRetryOnReady(
            declined: true,
            haveInteger: false,
            clockMatched: true,
            clientRateMatched: true,
            declineRateHz: StreamFormat.cdRate,
            currentRateHz: StreamFormat.cdRate
        )))
        #expect(!(DACAUHALPolicy.forceIntegerRetryOnReady(
            declined: false,
            haveInteger: false,
            clockMatched: true,
            clientRateMatched: true,
            declineRateHz: 0,
            currentRateHz: StreamFormat.cdRate
        )))
        #expect(!(DACAUHALPolicy.forceIntegerRetryOnReady(
            declined: true,
            haveInteger: false,
            clockMatched: true,
            clientRateMatched: true,
            declineRateHz: StreamFormat.cdRate,
            currentRateHz: 96_000
        )))
        #expect(DACAUHALPolicy.forceIntegerRetryOnReady(
            declined: true,
            haveInteger: false,
            clockMatched: true,
            clientRateMatched: false,
            declineRateHz: StreamFormat.cdRate,
            currentRateHz: 96_000
        ))
        #expect(!(DACAUHALPolicy.forceIntegerRetryOnReady(
            declined: true,
            haveInteger: false,
            clockMatched: false,
            clientRateMatched: false,
            declineRateHz: 0,
            currentRateHz: 96_000,
            phase: .settling,
            phaseTargetHz: 96_000
        )))
        #expect(DACAUHALPolicy.forceIntegerRetryOnReady(
            declined: false,
            haveInteger: false,
            clockMatched: false,
            clientRateMatched: false,
            declineRateHz: 0,
            currentRateHz: StreamFormat.cdRate
        ))
        #expect(!(DACAUHALPolicy.forceIntegerRetryOnReady(
            declined: false,
            haveInteger: true,
            clockMatched: true,
            clientRateMatched: true,
            declineRateHz: 0,
            currentRateHz: StreamFormat.cdRate
        )))
        #expect(!(DACSilentSwitchTransaction.includesPipeRestamp(dacIOLive: true)))
        #expect(DACSilentSwitchTransaction.includesPipeRestamp(dacIOLive: false))
        #expect(!(AllowOnce.permits(.localDACAudioComponentInstanceNew, during: .volumeModeSwitch, snapshot: .afterAllow)))
    }
}
