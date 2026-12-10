import Foundation
@testable import Quantap

enum GridProveKind: String, Equatable, Sendable, CaseIterable {
    case none
    case keep
    case scrub
}

enum GridProveState: String, Equatable, Sendable, CaseIterable {
    case idle
    case proving
}

enum GridProveEvent: String, Equatable, Sendable, CaseIterable {
    case trackNotifyKeep
    case postLockUnmute
    case provenSame
    case provenClean
    case dropRehunt
    case clear
}

enum GridProveAction: String, Equatable, Sendable, CaseIterable {
    case none
    case armKeep
    case armScrub
    case release
    case wipeAndClear
    case clearOnly
}

enum GridProveMask {
    static func action(
        state: GridProveState,
        kind: GridProveKind,
        event: GridProveEvent
    ) -> GridProveAction {
        policyFromCode(quantap_grid_prove_mask_action(policyCode(state), policyCode(kind), policyCode(event)), unknown: .none)
    }

    static func nextState(
        state: GridProveState,
        action: GridProveAction
    ) -> GridProveState {
        policyFromCode(quantap_grid_prove_mask_next_state(policyCode(state), policyCode(action)), unknown: .idle)
    }

    static func nextKind(
        kind: GridProveKind,
        action: GridProveAction
    ) -> GridProveKind {
        policyFromCode(quantap_grid_prove_mask_next_kind(policyCode(kind), policyCode(action)), unknown: .none)
    }

    static func mayRehunt(state: GridProveState, kind: GridProveKind) -> Bool {
        quantap_grid_prove_mask_may_rehunt(policyCode(state), policyCode(kind)) != 0
    }

    static func shieldsRehunt(state: GridProveState, kind: GridProveKind) -> Bool {
        quantap_grid_prove_mask_shields_rehunt(policyCode(state), policyCode(kind)) != 0
    }

    static func mayUseGaplessPreFence(gaplessPreFence: Bool) -> Bool {
        quantap_grid_prove_mask_may_use_gapless_pre_fence(gaplessPreFence ? 1 : 0) != 0
    }

    static func maySkipGridResetOnArm(gaplessPreFence: Bool) -> Bool {
        quantap_grid_prove_mask_may_skip_grid_reset_on_arm(gaplessPreFence ? 1 : 0) != 0
    }

    /// Armed keep is idle+keep (playing with grace), so kind alone marks it.
    static func mayReleaseKeep(
        state: GridProveState,
        kind: GridProveKind
    ) -> Bool {
        quantap_grid_prove_mask_may_release_keep(policyCode(state), policyCode(kind)) != 0
    }
}

enum ProveAllowance {
    struct Dial: Equatable {
        let scrubUnits: Int
        let earlyReleaseUnits: Int
        let scrubFrames: Int
    }

    static func dial(at hz: Double) -> Dial {
        var raw = QuantapGridHuntProveAllowance()
        quantap_grid_hunt_prove_allowance(hz, &raw)
        return Dial(scrubUnits: Int(raw.scrubUnits), earlyReleaseUnits: Int(raw.earlyReleaseUnits), scrubFrames: Int(raw.scrubFrames))
    }
}

enum ScrubFreshWindow {
    static func isFreshClean(confirmWindows: Int, baselineConfirm: Int) -> Bool {
        quantap_scrub_fresh_window_is_fresh_clean(Int32(clamping: confirmWindows), Int32(clamping: baselineConfirm)) != 0
    }

    static func mayReleaseScrub(awaitFresh: Bool, freshCleanWindow: Bool) -> Bool {
        quantap_scrub_fresh_window_may_release_scrub(awaitFresh ? 1 : 0, freshCleanWindow ? 1 : 0) != 0
    }
}

enum KeepProveRate {
    static func cadenceOutsideBand(
        measuredHz: Double,
        lockedHz: Double,
        lost: Bool
    ) -> Bool {
        quantap_grid_hunt_measured_outside_lock_band(measuredHz, lost ? 1 : 0, lockedHz) != 0
    }

    /// Soft cadence outside-band alone is not wrong; hard residual or catalog change is.
    static func wrongRate(
        measuredHz: Double,
        lockedHz: Double,
        lost: Bool,
        hardResidual: Bool
    ) -> Bool {
        _ = lost // gaps are not punch; C++ file_hz ignores non-catalog / unread
        return quantap_grid_hunt_locked_rate_punch(measuredHz, lockedHz, hardResidual ? 1 : 0) != 0
    }
}

enum PendingWrongHzStep {
    static func shouldDrop(
        whyWrongHz: Bool,
        ownsLock: Bool,
        shieldUp: Bool,
        hardResidual: Bool,
        cadenceOutsideBand: Bool
    ) -> Bool {
        quantap_pending_wrong_hz_should_drop(
            whyWrongHz ? 1 : 0,
            ownsLock ? 1 : 0,
            shieldUp ? 1 : 0,
            hardResidual ? 1 : 0,
            cadenceOutsideBand ? 1 : 0
        ) != 0
    }
}
