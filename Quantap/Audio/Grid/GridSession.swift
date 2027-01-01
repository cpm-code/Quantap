import Foundation

enum GridSessionPhase: Equatable, Sendable, CaseIterable {
    case idle
    case hunting
    case handingOff
    case playing
    case held
}

typealias GridMixHuntState = GridSessionPhase

extension GridSessionPhase {
    var trackRatePhaseCode: Int32 {
        switch self {
        case .idle: Int32(quantapTrackRatePhaseIdle)
        case .hunting: Int32(quantapTrackRatePhaseHunting)
        case .handingOff: Int32(quantapTrackRatePhaseHandingOff)
        case .playing: Int32(quantapTrackRatePhasePlaying)
        case .held: Int32(quantapTrackRatePhaseHeld)
        }
    }
}

enum GridSession {
    static func ownsLockRate(_ phase: GridSessionPhase) -> Bool {
        quantap_grid_session_owns_lock_rate(policyCode(phase)) != 0
    }

    static func holdsEgressUntilProven(phase: GridSessionPhase) -> Bool {
        quantap_grid_session_holds_egress_until_proven(policyCode(phase)) != 0
    }

    static func holdsPipeReadyUSB(phase: GridSessionPhase, streaming: Bool) -> Bool {
        quantap_grid_session_holds_pipe_ready_usb(policyCode(phase), streaming ? 1 : 0) != 0
    }

    static func mayProgressAfterLock(phase: GridSessionPhase) -> Bool {
        quantap_grid_session_may_progress_after_lock(policyCode(phase)) != 0
    }

    static var huntOrderCount: Int {
        Int(quantap_grid_hunt_order_count())
    }

    static func huntOrderHz(_ index: Int) -> Double {
        quantap_grid_hunt_order_hz(Int32(index))
    }

    static var huntRates: [Double] {
        (0..<huntOrderCount).map { huntOrderHz($0) }
    }

    static var coldStartHz: Double {
        quantap_grid_hunt_cold_start_hz()
    }

    static func followMusicClockHz(
        state: GridMixHuntState,
        lockedHz: Double,
        candidateHz: Double,
        mixHz: Double
    ) -> Double {
        quantap_grid_hunt_follow_music_clock_hz(policyCode(state), lockedHz, candidateHz, mixHz)
    }
}
