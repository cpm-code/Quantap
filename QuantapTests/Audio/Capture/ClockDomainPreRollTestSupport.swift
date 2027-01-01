import Foundation
@testable import Quantap

enum ClockDomainPreRoll {
    static let waitPollSeconds: TimeInterval = quantap_clock_domain_wait_poll_seconds()
    static let underrunStreakBeforeRebuffer = Int(quantap_clock_domain_underrun_streak())

    static func clockRate(_ sampleRate: Double) -> Double {
        quantap_clock_domain_clock_rate(sampleRate)
    }

    static func holdFrames(sampleRate: Double) -> Int {
        Int(quantap_play_hold_samples(sampleRate))
    }

    static func dacFrames(sampleRate: Double, ioProcFrames: Int) -> Int {
        Int(quantap_clock_domain_dac_frames(sampleRate, Int32(clamping: ioProcFrames)))
    }

    static func dacBytes(sampleRate: Double, bytesPerFrame: Int, ioProcFrames: Int) -> Int {
        Int(quantap_clock_domain_dac_bytes(
            sampleRate,
            Int32(clamping: bytesPerFrame),
            Int32(clamping: ioProcFrames)
        ))
    }

    static func waitAttempts(pollSeconds: TimeInterval = waitPollSeconds) -> Int {
        Int(quantap_clock_domain_wait_attempts(pollSeconds))
    }
}

extension FanoutPump {
    static var emptyPollFloorSeconds: TimeInterval {
        quantap_fanout_empty_poll_floor_seconds()
    }
}

extension MixHuntFade {
    static func inFrameCount() -> Int {
        Int(quantap_mix_hunt_fade_in_frames())
    }

    static func inAfterHoldFrameCount() -> Int {
        Int(quantap_mix_hunt_fade_in_after_hold_frames())
    }

    static let inFrames: Int = inFrameCount()
    static let inAfterHoldFrames: Int = inAfterHoldFrameCount()

    static func fadeInFrames(heldLocalDAC: Bool) -> Int {
        Int(quantap_mix_hunt_fade_in_for_hold(heldLocalDAC ? 1 : 0))
    }
}
