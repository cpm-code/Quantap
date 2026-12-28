import Foundation

enum GridSessionPhase: Equatable, Sendable, CaseIterable {
    case idle
    case hunting
    case handingOff
    case playing
    case held
}

typealias GridMixHuntState = GridSessionPhase

enum GridCadenceDuty: Equatable, Sendable, CaseIterable {
    case proveGate
    case packSafety
    case meterOnly
}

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
    /// Maps active lock phases (`.handingOff`, `.playing`) onto C++ Hunting so the listener keeps voting.
    static func cppHuntState(from phase: GridSessionPhase) -> Int32 {
        switch phase {
        case .idle: Int32(quantapGridHuntStateIdle)
        case .hunting, .handingOff, .playing: Int32(quantapGridHuntStateHunting)
        case .held: Int32(quantapGridHuntStateHeld)
        }
    }

    static func phase(fromCppState code: Int32) -> GridSessionPhase {
        switch Int(code) {
        case Int(quantapGridHuntStateIdle): .idle
        case Int(quantapGridHuntStateHunting): .hunting
        case Int(quantapGridHuntStateHeld): .held
        default: .idle
        }
    }

    static func ownsLockRate(_ phase: GridSessionPhase) -> Bool {
        quantap_grid_session_owns_lock_rate(policyCode(phase)) != 0
    }

    static func mayRehunt(phase: GridSessionPhase) -> Bool {
        quantap_grid_session_may_rehunt(policyCode(phase)) != 0
    }

    static func mayArmPendingKeepEgress(phase: GridSessionPhase) -> Bool {
        quantap_grid_session_may_arm_pending_keep_egress(policyCode(phase)) != 0
    }

    static func cadenceDuties(phase: GridSessionPhase) -> Set<GridCadenceDuty> {
        let bits = quantap_grid_session_cadence_duties(policyCode(phase))
        var duties: Set<GridCadenceDuty> = []
        if bits & Int32(quantapGridCadenceDutyProveGate) != 0 { duties.insert(.proveGate) }
        if bits & Int32(quantapGridCadenceDutyPackSafety) != 0 { duties.insert(.packSafety) }
        if bits & Int32(quantapGridCadenceDutyMeterOnly) != 0 { duties.insert(.meterOnly) }
        return duties
    }

    static func cadenceGatesProve(phase: GridSessionPhase) -> Bool {
        quantap_grid_session_cadence_gates_prove(policyCode(phase)) != 0
    }

    static func cadencePausesPack(
        phase: GridSessionPhase,
        cadenceAliveAtCandidate: Bool
    ) -> Bool {
        quantap_grid_session_cadence_pauses_pack(policyCode(phase), cadenceAliveAtCandidate ? 1 : 0) != 0
    }

    static func cadenceMayDecideKeepWipe(phase: GridSessionPhase) -> Bool {
        quantap_grid_session_cadence_may_decide_keep_wipe(policyCode(phase)) != 0
    }

    static func cadenceMayLeaveLock(phase _: GridSessionPhase) -> Bool {
        quantap_grid_session_cadence_may_leave_lock() != 0
    }

    static func softAlbumKeepIgnoresCadence(phase: GridSessionPhase) -> Bool {
        quantap_grid_session_soft_album_keep_ignores_cadence(policyCode(phase)) != 0
    }

    static func mayAdoptSeed(
        mode: GridPlayingMode,
        historyEnabled: Bool,
        gridBitPerfect: Bool = true
    ) -> Bool {
        quantap_grid_session_may_adopt_seed(policyCode(mode), historyEnabled ? 1 : 0, gridBitPerfect ? 1 : 0) != 0
    }

    static func holdsUntilLock(phase: GridSessionPhase) -> Bool {
        quantap_grid_session_holds_until_lock(policyCode(phase)) != 0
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

    static func classifyPlayingMode(
        silent: Bool,
        musicIO: Bool
    ) -> GridPlayingMode {
        policyFromCode(quantap_grid_session_classify_playing_mode(silent ? 1 : 0, musicIO ? 1 : 0), unknown: .proven)
    }

    static func transition(
        phase: GridSessionPhase,
        event: GridSessionEvent,
        sensors: GridSessionSensors
    ) -> GridSessionTransition {
        var outPhase: Int32 = 0
        var outMode: Int32 = 0
        var effects = [Int32](repeating: -1, count: Int(quantapGridSessionMaxEffects))
        let count = quantap_grid_session_transition(
            policyCode(phase),
            policyCode(event),
            policyCode(sensors.playingMode),
            sensors.packMatchesCandidate ? 1 : 0,
            sensors.hasTrustedSeed ? 1 : 0,
            sensors.seedMatchesLock ? 1 : 0,
            sensors.historyEnabled ? 1 : 0,
            sensors.gridBitPerfect ? 1 : 0,
            &outPhase,
            &outMode,
            &effects
        )
        let nextPhase: GridSessionPhase = policyFromCode(outPhase, unknown: phase)
        let nextMode: GridPlayingMode = policyFromCode(outMode, unknown: sensors.playingMode)
        var mapped: [GridSessionEffect] = []
        mapped.reserveCapacity(Int(count))
        for i in 0..<Int(count) where i < effects.count {
            let code = effects[i]
            if code < 0 { break }
            mapped.append(policyFromCode(code, unknown: .wait))
        }
        return GridSessionTransition(phase: nextPhase, playingMode: nextMode, effects: mapped)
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

    static var huntOrderFirstHz: Double {
        quantap_grid_hunt_order_first_hz()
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

    static func holdCause(state: GridMixHuntState) -> LocalDACHoldCause {
        LocalDACHoldCause(cCode: quantap_grid_mix_hunt_hold_cause(policyCode(state)))
    }
}
