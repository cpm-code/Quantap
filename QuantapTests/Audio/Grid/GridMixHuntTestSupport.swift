import Foundation
@testable import Quantap

enum GridMixHunt {
    static var huntRates: [Double] {
        (0..<Int(quantap_grid_hunt_order_count())).map {
            quantap_grid_hunt_order_hz(Int32($0))
        }
    }

    static var coldStartHz: Double {
        quantap_grid_hunt_cold_start_hz()
    }

    static var huntOrderFirstHz: Double {
        quantap_grid_hunt_order_first_hz()
    }

    static var cadenceHopsPerWindow: Int {
        Int(quantapGridHuntCadenceHopsPerWindow)
    }

    static func lockConfirmNeeded(
        packHz: Double,
        packBits: Int = 0,
        candidateHz: Double,
        candidateBits: Int = 0
    ) -> Int {
        Int(quantap_grid_hunt_lock_confirm_needed(candidateHz))
    }

    /// Gapless = already locked + same-rate → `keepLock`; early-go applies only while hunting.
    static func packMatchEarlyGoApplies(state: GridMixHuntState) -> Bool {
        quantap_grid_hunt_pack_match_early_go_applies(policyCode(state)) != 0
    }

    static func packMatchLockConfirmNeeded(candidateHz: Double) -> Int {
        let hz = candidateHz >= StreamFormat.minRate
            ? StreamFormat.sanitizedRate(candidateHz)
            : StreamFormat.minRate
        return lockConfirmNeeded(packHz: hz, candidateHz: hz)
    }

    static var packLagLockConfirmNeeded: Int {
        max(2, AudioFormatAnalyzer.confirmWindows)
    }

    static func cadenceWindowSeconds(candidateHz: Double) -> TimeInterval {
        quantap_grid_hunt_cadence_window_seconds(candidateHz)
    }

    static func proveWallSeconds(
        candidateHz: Double,
        packHz: Double = 0,
        packBits: Int = 0,
        candidateBits: Int = 0
    ) -> TimeInterval {
        let need = lockConfirmNeeded(packHz: packHz, packBits: packBits, candidateHz: candidateHz, candidateBits: candidateBits)
        return cadenceWindowSeconds(candidateHz: candidateHz) * Double(max(need, 1))
    }

    /// Chrome / time budget only; hunting steps without locked Off→Step preroll.
    static func slidingOffDwellWindows(candidateHz: Double) -> Int {
        Int(quantap_grid_hunt_sliding_off_dwell_windows(candidateHz))
    }

    static var cadenceWindowSamples: Int {
        Int(quantapGridHuntCadenceWindowSamples)
    }

    static func cadenceWindowSamples(liveHz: Double) -> Int {
        Int(quantap_grid_depth_window_frames(liveHz))
    }

    static func hasTapData(_ cadence: TapCadenceSnapshot) -> Bool {
        quantap_grid_hunt_has_tap_data(cadence.measuredHz, cadence.lost ? 1 : 0) != 0
    }

    /// Timeout must not walk mix Nominal while TAP is silent or lost.
    static func isDelivering(
        _ cadence: TapCadenceSnapshot,
        silent: Bool
    ) -> Bool {
        quantap_grid_hunt_is_delivering(cadence.measuredHz, cadence.lost ? 1 : 0, silent ? 1 : 0) != 0
    }

    static func isAliveWindow(
        cadence: TapCadenceSnapshot,
        candidateHz: Double,
        silent: Bool
    ) -> Bool {
        quantap_grid_hunt_is_alive_window(cadence.measuredHz, cadence.lost ? 1 : 0, silent ? 1 : 0, candidateHz) != 0
    }

    static func advanceAliveWindow(
        previous: Int,
        lastSeenSeq: UInt64,
        cadenceSeq: UInt64,
        cadence: TapCadenceSnapshot,
        candidateHz: Double,
        silent: Bool
    ) -> (count: Int, seenSeq: UInt64) {
        let adv = quantap_grid_hunt_advance_alive_window(
            Int32(previous),
            lastSeenSeq,
            cadenceSeq,
            cadence.measuredHz,
            cadence.lost ? 1 : 0,
            silent ? 1 : 0,
            candidateHz
        )
        return (Int(adv.count), adv.seenSeq)
    }

    static func nextAliveWindowCount(
        previous: Int,
        cadence: TapCadenceSnapshot,
        candidateHz: Double,
        silent: Bool
    ) -> Int {
        advanceAliveWindow(
            previous: previous,
            lastSeenSeq: 0,
            cadenceSeq: 1,
            cadence: cadence,
            candidateHz: candidateHz,
            silent: silent
        ).count
    }

    static func shouldResumeFromHeld(
        state: GridMixHuntState,
        cadence: TapCadenceSnapshot,
        silent: Bool
    ) -> Bool {
        quantap_grid_hunt_should_resume_from_held(policyCode(state), cadence.measuredHz, cadence.lost ? 1 : 0, silent ? 1 : 0) != 0
    }

    static func rateMaskInsert(_ mask: UInt32, hz: Double) -> UInt32 {
        quantap_grid_hunt_mask_insert(mask, hz)
    }

    static func nextCandidate(after rejectedHz: Double, tried: [Double]) -> Double? {
        var mask: UInt32 = 0
        for hz in tried {
            mask = rateMaskInsert(mask, hz: hz)
        }
        let next = quantap_grid_hunt_next_candidate(rejectedHz, mask)
        return next >= StreamFormat.minRate ? next : nil
    }

    /// FFI wrapper for tests only; live play/step is `on_window`.
    static func mayPlay(
        candidateHz: Double,
        cadence: TapCadenceSnapshot,
        slidingOn: Bool,
        silent: Bool,
        gridMayAbsorb: Bool,
        dedupedSameRateRepark: Bool = false,
        depthFoldedBits: Int = 0
    ) -> Bool {
        quantap_grid_hunt_may_play(
            candidateHz,
            cadence.measuredHz,
            cadence.lost ? 1 : 0,
            slidingOn ? 1 : 0,
            silent ? 1 : 0,
            gridMayAbsorb ? 1 : 0,
            Int32(depthFoldedBits)
        ) != 0
    }

    static func huntMayAbsorb(
        cadence: TapCadenceSnapshot,
        candidateHz: Double,
        packHz: Double
    ) -> Bool {
        quantap_grid_hunt_may_absorb(cadence.measuredHz, cadence.lost ? 1 : 0, candidateHz, packHz) != 0
    }

    static func isPauseOrSilent(silent: Bool, musicIO: Bool) -> Bool {
        quantap_grid_hunt_is_pause_or_silent(silent ? 1 : 0, musicIO ? 1 : 0) != 0
    }

    /// Hard keep after a sticky gate opens only when Music is feeding.
    static func mayOpenKeepEgress(musicIO: Bool, silent: Bool) -> Bool {
        quantap_grid_hunt_may_open_keep_egress(silent ? 1 : 0, musicIO ? 1 : 0) != 0
    }

    static func playingMode(
        silent: Bool,
        musicIO: Bool
    ) -> GridPlayingMode {
        GridSession.classifyPlayingMode(
            silent: silent,
            musicIO: musicIO
        )
    }

    static func isAliveAtCandidate(cadence: TapCadenceSnapshot, candidateHz: Double) -> Bool {
        quantap_grid_hunt_is_alive_at_candidate(cadence.measuredHz, cadence.lost ? 1 : 0, candidateHz) != 0
    }

    static func holdCause(state: GridMixHuntState) -> LocalDACHoldCause {
        LocalDACHoldCause(cCode: quantap_grid_mix_hunt_hold_cause(policyCode(state)))
    }

    static func skipPlayReason(
        cadence: TapCadenceSnapshot,
        silent: Bool,
        candidateHz: Double,
        gridMayAbsorb: Bool,
        musicIO: Bool = true,
        offGrid: Bool = false
    ) -> GridMixHuntSkipReason? {
        let why = quantap_grid_hunt_skip_why(
            cadence.measuredHz,
            silent ? 1 : 0,
            candidateHz,
            gridMayAbsorb ? 1 : 0,
            musicIO ? 1 : 0,
            offGrid ? 1 : 0
        )
        switch why {
        case Int32(quantapGridHuntWhyNone): return nil
        case Int32(quantapGridHuntWhySilent): return .silent
        case Int32(quantapGridHuntWhyDark): return .dark
        case Int32(quantapGridHuntWhyWrongHz): return .wrongHz
        case Int32(quantapGridHuntWhyHogPark): return .hogPark
        case Int32(quantapGridHuntWhyGridOff): return .gridOff
        case Int32(quantapGridHuntWhyMusicIdle): return .musicIdle
        default: return nil
        }
    }

    static func shouldLogSkipPlay(
        state: GridMixHuntState,
        candidateHz: Double,
        mayPlay: Bool
    ) -> Bool {
        quantap_grid_hunt_should_log_skip_play(policyCode(state), candidateHz, mayPlay ? 1 : 0) != 0
    }

    static var probeThrottleNs: UInt64 {
        quantap_grid_hunt_probe_throttle_ns()
    }

    /// Locked idle (`mayPlay`) skips the heartbeat.
    static func logFingerprint(
        for decision: QuantapGridHuntDecision
    ) -> QuantapGridHuntLogFingerprint {
        var out = QuantapGridHuntLogFingerprint()
        var d = decision
        quantap_grid_hunt_log_fingerprint(&out, &d)
        return out
    }
}
