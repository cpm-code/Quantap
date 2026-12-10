// Test-only door: production DACAUHALPolicy façades were removed.

import AudioToolbox
import CoreAudio
import Foundation
@testable import Quantap

enum DACAUHALRebuild: Equatable, Sendable, CaseIterable {
    case none
    case adoptInPlace
    case mintNewUnit
}

enum DACAUHALPolicy {
    static func volumeModeSwitch(
        wantInteger: Bool,
        haveInteger: Bool,
        unitLive: Bool,
        physicalNeedsRestamp: Bool = false
    ) -> DACAUHALRebuild {
        policyFromCode(
            quantap_dac_auhal_volume_mode_switch(
                wantInteger ? 1 : 0,
                haveInteger ? 1 : 0,
                unitLive ? 1 : 0,
                physicalNeedsRestamp ? 1 : 0
            ),
            unknown: .none
        )
    }

    static func volumeLatchRestartsClient(
        pipeChanged: Bool,
        retryAfterDecline: Bool
    ) -> Bool {
        quantap_dac_auhal_volume_latch_restarts_client(pipeChanged ? 1 : 0, retryAfterDecline ? 1 : 0) != 0
    }

    static func volumeLatchPlan(
        haveMatchPipe: Bool,
        haveDepth: Int,
        wantMatchPipe: Bool,
        wantDepth: Int,
        declined: Bool
    ) -> (pipeChanged: Bool, restartsClient: Bool) {
        let bits = quantap_dac_auhal_volume_latch_plan(
            haveMatchPipe ? 1 : 0,
            Int32(clamping: haveDepth),
            wantMatchPipe ? 1 : 0,
            Int32(clamping: wantDepth),
            declined ? 1 : 0
        )
        return (
            bits & Int32(quantapDACVolumeLatchPipeChanged) != 0,
            bits & Int32(quantapDACVolumeLatchRestartsClient) != 0
        )
    }

    static func integerRetryPlan(
        declined: Bool,
        haveInteger: Bool,
        clockMatched: Bool,
        clientRateMatched: Bool,
        declineRateHz: Double,
        currentRateHz: Double,
        phase: DACIOPhase,
        phaseTargetHz: Double,
        ringRate: Double,
        wantRate: Double
    ) -> (clearDecline: Bool, forceRestart: Bool, alignRing: Bool) {
        let bits = quantap_dac_auhal_integer_retry_plan(
            declined ? 1 : 0,
            haveInteger ? 1 : 0,
            clockMatched ? 1 : 0,
            clientRateMatched ? 1 : 0,
            declineRateHz,
            currentRateHz,
            policyCode(phase),
            phaseTargetHz,
            ringRate,
            wantRate
        )
        return (
            bits & Int32(quantapDACIntegerRetryClearDecline) != 0,
            bits & Int32(quantapDACIntegerRetryForceRestart) != 0,
            bits & Int32(quantapDACIntegerRetryAlignRing) != 0
        )
    }

    static func defersClientRestartForPipeRebuild(_ rebuildsPipe: Bool) -> Bool {
        quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(rebuildsPipe ? 1 : 0) != 0
    }

    static func skipsClockWriteWhenAlreadySet(_ already: Bool) -> Bool {
        quantap_dac_auhal_skips_clock_write_when_already_set(already ? 1 : 0) != 0
    }

    /// Nil physical width during USB shell rebuild must not force adoptInPlace.
    static func physicalNeedsRestamp(
        haveWidth: Int?,
        wantWidth: Int,
        clockAlreadySet: Bool
    ) -> Bool {
        if let have = haveWidth {
            return quantap_dac_auhal_physical_needs_restamp(1, Int32(have), Int32(wantWidth), clockAlreadySet ? 1 : 0) != 0
        }
        return quantap_dac_auhal_physical_needs_restamp(0, 0, Int32(wantWidth), clockAlreadySet ? 1 : 0) != 0
    }

    static func skipsAdoptStopWhenAlreadyRendering(
        clockMatched: Bool,
        ringMatches: Bool,
        clientRateMatched: Bool
    ) -> Bool {
        quantap_dac_auhal_skips_adopt_stop_when_already_rendering(clockMatched ? 1 : 0, ringMatches ? 1 : 0, clientRateMatched ? 1 : 0) != 0
    }

    static func adoptSkipStopPlan(
        mismatchedBefore: Bool,
        ringMatches: Bool,
        clientRate: Double,
        clockRate: Double
    ) -> Bool {
        quantap_dac_auhal_adopt_skip_stop_plan(mismatchedBefore ? 1 : 0, ringMatches ? 1 : 0, clientRate, clockRate) != 0
    }

    static func skipsPlayWhenAlreadyRendering(
        clockMatched: Bool,
        ringMatches: Bool,
        clientRateMatched: Bool
    ) -> Bool {
        quantap_dac_auhal_skips_play_when_already_rendering(clockMatched ? 1 : 0, ringMatches ? 1 : 0, clientRateMatched ? 1 : 0) != 0
    }

    /// Post-lock USB restamp must stay digitally silent until post-switch unmute.
    static func acceptsPCMAfterPlay(staySilent: Bool) -> Bool {
        quantap_dac_auhal_accepts_pcm_after_play(staySilent ? 1 : 0) != 0
    }

    static func mayParkSilentResume(
        parkedSilentKeepAUHAL: Bool,
        alreadySettledAtWant: Bool
    ) -> Bool {
        quantap_dac_auhal_may_park_silent_resume(parkedSilentKeepAUHAL ? 1 : 0, alreadySettledAtWant ? 1 : 0) != 0
    }

    static func allowsSoftReopenPlay(clientRateMatched: Bool) -> Bool {
        quantap_dac_auhal_allows_soft_reopen_play(clientRateMatched ? 1 : 0) != 0
    }

    enum SettledPlayAction: Equatable, Sendable, CaseIterable {
        case softReopen
        case openEgressOnly
        case fullAdopt
        case staySilent
    }

    static func settledPlayAction(
        isLive: Bool,
        clientRateMatched: Bool,
        phaseIsSettling: Bool,
        skipMixPendingFinal: Bool
    ) -> SettledPlayAction {
        policyFromCode(
            quantap_dac_auhal_settled_play_action(
                isLive ? 1 : 0,
                clientRateMatched ? 1 : 0,
                phaseIsSettling ? 1 : 0,
                skipMixPendingFinal ? 1 : 0
            ),
            unknown: .fullAdopt
        )
    }

    static func restoresWantedGainAfterStart(staySilent: Bool) -> Bool {
        quantap_dac_auhal_restores_wanted_gain_after_start(staySilent ? 1 : 0) != 0
    }

    static func skipsDeclinedUSBRestart(
        analogOwned: Bool,
        declined: Bool,
        haveInteger: Bool,
        physicalNeedsRestamp: Bool,
        declineRateHz: Double = 0,
        currentRateHz: Double = 0
    ) -> Bool {
        quantap_dac_auhal_skips_declined_usb_restart(
            analogOwned ? 1 : 0,
            declined ? 1 : 0,
            haveInteger ? 1 : 0,
            physicalNeedsRestamp ? 1 : 0,
            declineRateHz,
            currentRateHz
        ) != 0
    }

    static func clearsIntegerDecline(wasOwned: Bool, nowOwned: Bool) -> Bool {
        quantap_dac_auhal_clears_integer_decline(wasOwned ? 1 : 0, nowOwned ? 1 : 0) != 0
    }

    static func clearsIntegerDeclineOnReadyCommit() -> Bool {
        quantap_dac_auhal_clears_integer_decline_on_ready_commit() != 0
    }

    /// Refuse Stop/Start when clock+client already match egress R (reconfig click).
    static func forceIntegerRetryOnReady(
        declined: Bool,
        haveInteger: Bool,
        clockMatched: Bool = false,
        clientRateMatched: Bool = false,
        declineRateHz: Double = 0,
        currentRateHz: Double = 0,
        phase: DACIOPhase = .ready,
        phaseTargetHz: Double = 0
    ) -> Bool {
        quantap_dac_auhal_force_integer_retry(
            haveInteger ? 1 : 0,
            clockMatched ? 1 : 0,
            clientRateMatched ? 1 : 0,
            currentRateHz,
            policyCode(phase),
            phaseTargetHz
        ) != 0
    }

    static func forceIntegerRetryOnVolumeWire(
        declined: Bool,
        haveInteger: Bool,
        clockMatched: Bool = false,
        clientRateMatched: Bool = false,
        declineRateHz: Double = 0,
        currentRateHz: Double = 0,
        phase: DACIOPhase = .ready,
        phaseTargetHz: Double = 0
    ) -> Bool {
        forceIntegerRetryOnReady(
            declined: declined,
            haveInteger: haveInteger,
            clockMatched: clockMatched,
            clientRateMatched: clientRateMatched,
            declineRateHz: declineRateHz,
            currentRateHz: currentRateHz,
            phase: phase,
            phaseTargetHz: phaseTargetHz
        )
    }

    /// Do not record a decline when Wire/volume lands float because physical lags egress R.
    static func recordsIntegerDecline(
        wantedInteger: Bool,
        adoptedFloat: Bool,
        triedIntegerCandidates: Bool
    ) -> Bool {
        quantap_dac_auhal_records_integer_decline(wantedInteger ? 1 : 0, adoptedFloat ? 1 : 0, triedIntegerCandidates ? 1 : 0) != 0
    }

    static func integerDeclineChromeReason(status: OSStatus, rateHz: Double) -> String {
        let hz = rateHz >= StreamFormat.minRate ? String(format: "%.0f Hz", rateHz) : "unknown rate"
        if status == noErr {
            return "integer AUHAL declined at \(hz)"
        }
        return "integer AUHAL declined at \(hz) (HAL \(status))"
    }
}
