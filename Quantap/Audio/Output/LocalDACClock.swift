import CoreAudio
import Foundation

enum LocalDACClock {
    static func shouldStopForDeviceChange(
        bound: AudioObjectID,
        want: AudioObjectID,
        isLiveOrExclusive: Bool
    ) -> Bool {
        quantap_local_dac_should_stop_for_device_change(bound, want, isLiveOrExclusive ? 1 : 0) != 0
    }

    static func rateMatches(_ a: Double, _ b: Double) -> Bool {
        quantap_hal_rate_matches(a, b) != 0
    }

    static func packedSampleRate(dspOn: Bool, dspOutputHz: Double, sourceHz: Double) -> Double {
        quantap_local_dac_packed_sample_rate(dspOn ? 1 : 0, dspOutputHz, sourceHz)
    }

    static func laneRateLabel(laneHz: Double, deviceHz: Double) -> String? {
        guard quantap_local_dac_shows_lane_rate(laneHz, deviceHz) != 0 else { return nil }
        return StreamFormat.rateLabel(for: laneHz)
    }

    static func pipeBitDepth(_ bitDepth: Int) -> Int {
        Int(quantap_local_dac_pipe_bit_depth(Int32(bitDepth)))
    }

    static func ringChannels(_ channels: Int) -> Int {
        Int(quantap_local_dac_ring_channels(Int32(channels)))
    }

    static func liveRate(_ rate: Double, or fallback: Double) -> Double {
        quantap_pcm_live_rate_or(rate, fallback)
    }

    static func defersNominalSetToAfterDeviceRateWait(wrotePhysical: Bool) -> Bool {
        quantap_usb_defers_nominal_set_after_physical_write(wrotePhysical ? 1 : 0) != 0
    }

    static func maySetNominal(currentNominal: Double?, target: Double) -> Bool {
        quantap_usb_may_set_nominal(currentNominal == nil ? 0 : 1, currentNominal ?? 0, target) != 0
    }

    static func maySetNominalAfterDeviceRateWait(
        currentNominal: Double?,
        target: Double,
        physicalRate: Double?
    ) -> Bool {
        quantap_usb_may_set_nominal_after_device_rate_wait(
            currentNominal == nil ? 0 : 1,
            currentNominal ?? 0,
            target,
            physicalRate == nil ? 0 : 1,
            physicalRate ?? 0
        ) != 0
    }

    static func maySetNominalInSameCallAsPhysicalWrite(
        wrotePhysical: Bool,
        currentNominal: Double?,
        target: Double
    ) -> Bool {
        quantap_usb_may_set_nominal_in_same_call_as_physical_write(
            wrotePhysical ? 1 : 0,
            currentNominal == nil ? 0 : 1,
            currentNominal ?? 0,
            target
        ) != 0
    }
}
