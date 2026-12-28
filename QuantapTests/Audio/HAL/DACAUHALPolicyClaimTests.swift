import AudioToolbox
import Foundation
@testable import Quantap
import Testing

// Test-only bridge: production DACAUHALPolicy façades were removed.

extension DACAUHALPolicy {
    static func initializeSucceeded(_ status: OSStatus) -> Bool {
        quantap_dac_auhal_initialize_succeeded(status) != 0
    }

    static func volumeModeMayRestampPhysical(dacIOLive: Bool) -> Bool {
        quantap_dac_auhal_volume_mode_may_restamp_physical(dacIOLive ? 1 : 0) != 0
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
