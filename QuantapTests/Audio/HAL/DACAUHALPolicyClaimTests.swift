import AudioToolbox
import Foundation
@testable import Quantap
import XCTest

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

    static func postStartPlan(staySilent: Bool) -> (restoreGain: Bool, reopenEgress: Bool) {
        let bits = quantap_dac_auhal_post_start_plan(staySilent ? 1 : 0)
        return (
            bits & Int32(quantapDACPostStartRestoreGain) != 0,
            bits & Int32(quantapDACPostStartReopenEgress) != 0
        )
    }

    static func parkSilentResumePlan(
        parkedSilentKeepAUHAL: Bool,
        alreadySettledAtWant: Bool,
        staySilent: Bool
    ) -> (resume: Bool, acceptPCM: Bool) {
        let bits = quantap_dac_auhal_park_silent_resume_plan(
            parkedSilentKeepAUHAL ? 1 : 0,
            alreadySettledAtWant ? 1 : 0,
            staySilent ? 1 : 0
        )
        return (
            bits & Int32(quantapDACParkResumeDo) != 0,
            bits & Int32(quantapDACParkResumeAcceptPCM) != 0
        )
    }

    enum AdoptUnitStop: Int {
        case skip = 0
        case softReady = 1
        case full = 2
    }

    static func adoptUnitStopPlan(
        isLive: Bool,
        hasUnit: Bool,
        wantClock: Bool,
        alreadyMatched: Bool
    ) -> AdoptUnitStop {
        let code = quantap_dac_auhal_adopt_unit_stop_plan(isLive ? 1 : 0, hasUnit ? 1 : 0, wantClock ? 1 : 0, alreadyMatched ? 1 : 0)
        return AdoptUnitStop(rawValue: Int(code)) ?? .full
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

final class DACAUHALPolicyClaimTests: XCTestCase {
    func testLiveRateKeepsARealClockAndFallsBackOtherwise() {
        XCTAssertEqual(LocalDACClock.liveRate(96_000, or: StreamFormat.cdRate), 96_000)
        XCTAssertEqual(LocalDACClock.liveRate(StreamFormat.cdRate, or: StreamFormat.dvdRate), StreamFormat.cdRate)
        XCTAssertEqual(LocalDACClock.liveRate(1_000, or: StreamFormat.cdRate), StreamFormat.cdRate)
        XCTAssertEqual(LocalDACClock.liveRate(.nan, or: StreamFormat.dvdRate), StreamFormat.dvdRate)
        XCTAssertEqual(LocalDACClock.liveRate(0, or: 0), 0)
    }

    func testPackedSampleRateUsesDSPOutputWhenDSPIsOn() {
        XCTAssertEqual(LocalDACClock.packedSampleRate(dspOn: true, dspOutputHz: 705_600, sourceHz: StreamFormat.cdRate), 705_600)
        XCTAssertEqual(
            LocalDACClock.packedSampleRate(dspOn: false, dspOutputHz: 705_600, sourceHz: StreamFormat.cdRate),
            StreamFormat.cdRate
        )
        XCTAssertEqual(LocalDACClock.packedSampleRate(dspOn: true, dspOutputHz: 0, sourceHz: StreamFormat.cdRate), StreamFormat.cdRate)
    }

    func testLaneRateLabelOnlyWhenPackedDiffersFromDevice() {
        XCTAssertEqual(
            LocalDACClock.laneRateLabel(laneHz: StreamFormat.cdRate, deviceHz: 705_600),
            StreamFormat.rateLabel(for: StreamFormat.cdRate)
        )
        XCTAssertNil(LocalDACClock.laneRateLabel(laneHz: 705_600, deviceHz: 705_600))
        XCTAssertNil(
            LocalDACClock.laneRateLabel(
                laneHz: LocalDACClock.packedSampleRate(
                    dspOn: true, dspOutputHz: 705_600, sourceHz: StreamFormat.cdRate
                ),
                deviceHz: 705_600
            )
        )
        XCTAssertNil(LocalDACClock.laneRateLabel(laneHz: StreamFormat.cdRate, deviceHz: 0))
    }
}
