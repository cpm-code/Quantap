import Foundation
@testable import Quantap

enum ClockDomainUnderrunAction: Equatable, Sendable, CaseIterable {
    case none
    case fadeToZero
}

enum ClockDomainLeftoverDropAction: Equatable, Sendable, CaseIterable {
    case none
    case discard
}

enum ClockDomainUnderrun {
    static var outFrames: Int {
        MixHuntFade.outFrames
    }

    static var inFrames: Int {
        MixHuntFade.inFrames
    }

    static func fadeFrames(seconds: TimeInterval, sampleRate: Double) -> Int {
        Int(quantap_clock_domain_fade_frames(seconds, sampleRate))
    }

    static func fadeOutFrames(sampleRate _: Double) -> Int {
        outFrames
    }

    static func fadeInFrames(sampleRate _: Double) -> Int {
        inFrames
    }

    static func action(
        gotFrames: Int,
        wantFrames: Int,
        streak: Int,
        preRollMet: Bool
    ) -> ClockDomainUnderrunAction {
        let code = quantap_clock_domain_underrun_action(
            Int32(clamping: gotFrames),
            Int32(clamping: wantFrames),
            Int32(clamping: streak),
            preRollMet ? 1 : 0
        )
        return code == 0 ? .none : .fadeToZero
    }

    static func shouldTaperLeftover(
        gotFrames: Int,
        wantFrames: Int,
        preRollMet: Bool
    ) -> Bool {
        quantap_clock_domain_should_taper(Int32(clamping: gotFrames), Int32(clamping: wantFrames), preRollMet ? 1 : 0) != 0
    }

    static func fadeApplyFrames(gotFrames: Int, wantFrames: Int) -> Int {
        Int(quantap_clock_domain_fade_apply_frames(
            Int32(clamping: gotFrames),
            Int32(clamping: wantFrames)
        ))
    }

    static func isPackedSilence(bytes: UnsafeRawPointer?, count: Int) -> Bool {
        quantap_clock_domain_packed_silence(bytes, Int32(clamping: count)) != 0
    }

    /// Callback does not take `queueLock`; readers keep their own copy.
    static func lockMissGainEnd(
        action: ClockDomainUnderrunAction,
        gainStart: Float
    ) -> Float {
        quantap_clock_domain_lock_miss_gain(policyCode(action), gainStart)
    }

    static func leftoverDiscardAfterResumeSeconds(sampleRate: Double) -> TimeInterval {
        PCMRingBuffer.dspLiveSeconds(tapRate: ClockDomainPreRoll.clockRate(sampleRate))
    }

    static func leftoverDiscardAfterResumeFrames(sampleRate: Double) -> Int {
        Int(quantap_clock_domain_leftover_frames(sampleRate))
    }

    static func leftoverDrop(
        gapFading: Bool,
        gain: Float,
        discardedAfterResumeFrames: Int,
        sampleRate: Double
    ) -> ClockDomainLeftoverDropAction {
        quantap_clock_domain_leftover_drop(gapFading ? 1 : 0, gain, Int32(clamping: discardedAfterResumeFrames), sampleRate) == 0 ? .none : .discard
    }

    static let fadeInHoldSeconds: TimeInterval = 0

    static func fadeInHoldFrames(sampleRate: Double) -> Int {
        Int(quantap_clock_domain_fade_in_hold_frames(sampleRate))
    }

    static func mayFadeInAfterGap(
        gotFullSlice: Bool,
        packedSilent: Bool,
        egressAccepting: Bool,
        gapFading: Bool,
        fullFrames: Int,
        sampleRate: Double,
        discardingLeftover: Bool = false
    ) -> Bool {
        quantap_clock_domain_may_fade_in(
            gotFullSlice ? 1 : 0,
            packedSilent ? 1 : 0,
            egressAccepting ? 1 : 0,
            gapFading ? 1 : 0,
            Int32(clamping: fullFrames),
            sampleRate,
            discardingLeftover ? 1 : 0
        ) != 0
    }
}

/// `frames`/`bytes` follow `quantap_play_hold_samples`; do not size soft-keep windows with `fadeFrames`.
enum KeepProveDelay {
    static let fadeFrames: Int = MixHuntFade.inAfterHoldFrames

    static func frames(sampleRate: Double, ioProcFrames: Int = 512) -> Int {
        _ = ioProcFrames
        return ClockDomainPreRoll.holdFrames(sampleRate: sampleRate)
    }

    static func bytes(sampleRate: Double, bytesPerFrame: Int, ioProcFrames: Int = 512) -> Int {
        max(0, frames(sampleRate: sampleRate, ioProcFrames: ioProcFrames))
            * max(bytesPerFrame, 1)
    }
}
