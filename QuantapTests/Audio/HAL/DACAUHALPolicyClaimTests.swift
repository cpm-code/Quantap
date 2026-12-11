import AudioToolbox
import Foundation
@testable import Quantap
import Testing

// Test-only door: production DACAUHALPolicy façades were removed.

extension DACAUHALPolicy {
    static func writesClockAfterUnitStopped(alreadyMatched: Bool) -> Bool {
        quantap_dac_auhal_writes_clock_after_unit_stopped(alreadyMatched ? 1 : 0) != 0
    }

    static func stopsWithoutUninitializeOnPlayRateChange(
        isLive: Bool,
        hasUnit: Bool,
        clockWrite: Bool
    ) -> Bool {
        quantap_dac_auhal_stops_without_uninitialize_on_play_rate_change(isLive ? 1 : 0, hasUnit ? 1 : 0, clockWrite ? 1 : 0) != 0
    }

    static func softReadyStopPlan(
        wantClock: Bool,
        alreadyMatched: Bool,
        isLive: Bool,
        hasUnit: Bool
    ) -> Bool {
        quantap_dac_auhal_soft_ready_stop_plan(wantClock ? 1 : 0, alreadyMatched ? 1 : 0, isLive ? 1 : 0, hasUnit ? 1 : 0) != 0
    }

    static func claimPlan(
        hasUnit: Bool,
        isLive: Bool,
        playWillFollow: Bool,
        parkedSilentKeepAUHAL: Bool,
        rateChanged: Bool
    ) -> (writesClock: Bool, stopsUnit: Bool) {
        let bits = quantap_dac_auhal_claim_plan(
            hasUnit ? 1 : 0,
            isLive ? 1 : 0,
            playWillFollow ? 1 : 0,
            parkedSilentKeepAUHAL ? 1 : 0,
            rateChanged ? 1 : 0
        )
        return (
            bits & Int32(quantapDACClaimWritesClock) != 0,
            bits & Int32(quantapDACClaimStopsUnit) != 0
        )
    }

    static func runsInitializeBeforeStartAfterStreamFormat(softReadyStop: Bool) -> Bool {
        quantap_dac_auhal_runs_initialize_before_start_after_stream_format() != 0
    }

    static func reopensEgressAfterAdoptStart(staySilent: Bool) -> Bool {
        quantap_dac_auhal_reopens_egress_after_adopt_start(staySilent ? 1 : 0) != 0
    }

    static func initializeSucceeded(_ status: OSStatus) -> Bool {
        quantap_dac_auhal_initialize_succeeded(status) != 0
    }

    static func claimDACWritesClock(
        hasUnit: Bool,
        isLive: Bool = true,
        playWillFollow: Bool = false,
        parkedSilentKeepAUHAL: Bool = false
    ) -> Bool {
        quantap_dac_auhal_claim_dac_writes_clock(
            hasUnit ? 1 : 0,
            isLive ? 1 : 0,
            playWillFollow ? 1 : 0,
            parkedSilentKeepAUHAL ? 1 : 0
        ) != 0
    }

    static func claimDACStopsUnit(
        rateChanged: Bool,
        writesClock: Bool
    ) -> Bool {
        quantap_dac_auhal_claim_dac_stops_unit(rateChanged ? 1 : 0, writesClock ? 1 : 0) != 0
    }

    static func volumeModeMayRestampPhysical(dacIOLive: Bool) -> Bool {
        quantap_dac_auhal_volume_mode_may_restamp_physical(dacIOLive ? 1 : 0) != 0
    }

    static func outputPlay(hasUnit: Bool, sameDevice: Bool) -> DACAUHALRebuild {
        policyFromCode(quantap_dac_auhal_output_play(hasUnit ? 1 : 0, sameDevice ? 1 : 0), unknown: .mintNewUnit)
    }

    static func loopbackStart(hasUnit: Bool) -> DACAUHALRebuild {
        policyFromCode(quantap_dac_auhal_loopback_start(hasUnit ? 1 : 0), unknown: .mintNewUnit)
    }
}

struct DACAUHALPolicyClaimTests {
    @Test func liveRateKeepsARealClockAndFallsBackOtherwise() {
        #expect(LocalDACClock.liveRate(96_000, or: StreamFormat.cdRate) == 96_000)
        #expect(LocalDACClock.liveRate(StreamFormat.cdRate, or: StreamFormat.dvdRate) == StreamFormat.cdRate)
        #expect(LocalDACClock.liveRate(1_000, or: StreamFormat.cdRate) == StreamFormat.cdRate)
        #expect(LocalDACClock.liveRate(.nan, or: StreamFormat.dvdRate) == StreamFormat.dvdRate)
        #expect(LocalDACClock.liveRate(0, or: 0) == 0)
    }

    @Test func packedSampleRateUsesDSPOutputWhenDSPIsOn() {
        #expect(LocalDACClock.packedSampleRate(dspOn: true, dspOutputHz: 705_600, sourceHz: StreamFormat.cdRate) == 705_600)
        #expect(LocalDACClock.packedSampleRate(dspOn: false, dspOutputHz: 705_600, sourceHz: StreamFormat.cdRate) == StreamFormat.cdRate)
        #expect(LocalDACClock.packedSampleRate(dspOn: true, dspOutputHz: 0, sourceHz: StreamFormat.cdRate) == StreamFormat.cdRate)
    }

    @Test func laneRateLabelOnlyWhenPackedDiffersFromDevice() {
        #expect(LocalDACClock.laneRateLabel(laneHz: StreamFormat.cdRate, deviceHz: 705_600) == StreamFormat.rateLabel(for: StreamFormat.cdRate))
        #expect(LocalDACClock.laneRateLabel(laneHz: 705_600, deviceHz: 705_600) == nil)
        #expect(LocalDACClock.laneRateLabel(
            laneHz: LocalDACClock.packedSampleRate(
                dspOn: true, dspOutputHz: 705_600, sourceHz: StreamFormat.cdRate
            ),
            deviceHz: 705_600
        ) == nil)
        #expect(LocalDACClock.laneRateLabel(laneHz: StreamFormat.cdRate, deviceHz: 0) == nil)
    }
}
