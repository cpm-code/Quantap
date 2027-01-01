import Foundation
@testable import Quantap

enum GridCadenceDuty: Equatable, Sendable, CaseIterable {
    case proveGate
    case packSafety
    case meterOnly
}

struct GridSessionSensors: Equatable, Sendable {
    var hasTrustedSeed: Bool = false
    var seedMatchesLock: Bool = false
    var packMatchesCandidate: Bool = true
    var historyEnabled: Bool = true
    var gridBitPerfect: Bool = true
    var playingMode: GridPlayingMode = .proven
}

struct GridSessionTransition: Equatable, Sendable {
    var phase: GridSessionPhase
    var playingMode: GridPlayingMode
    var effects: [GridSessionEffect]
}

enum GridHardLeaveAfterCommit: Equatable, Sendable {
    case park(coldStart: Bool, preselectedHz: Double?)
}

extension GridSession {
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

    static func startHz(dbHz: Double?, lastLockedHz: Double? = nil) -> Double {
        quantap_grid_hunt_park_start_hz(dbHz ?? 0, dbHz != nil ? 1 : 0, lastLockedHz ?? 0, lastLockedHz != nil ? 1 : 0)
    }

    static func parkCandidateHz(
        preselectedHz: Double?,
        forceColdStart: Bool,
        dbSeedHz: Double?,
        tapNativeHz _: Double
    ) -> Double {
        quantap_grid_hunt_park_candidate_hz(
            preselectedHz ?? 0,
            preselectedHz != nil ? 1 : 0,
            forceColdStart ? 1 : 0,
            dbSeedHz ?? 0,
            dbSeedHz != nil ? 1 : 0
        )
    }

    static func shouldListenOnSensorPublish(
        confirm16: Int,
        confirm24: Int,
        modified24: Bool,
        silent: Bool
    ) -> Bool {
        quantap_grid_hunt_should_listen_on_sensor_publish(Int32(confirm16), Int32(confirm24), modified24 ? 1 : 0, silent ? 1 : 0) != 0
    }

    static func holdingChromeWhileHunting(
        state: GridMixHuntState,
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        slidingOn: Bool,
        slidingOff: Bool,
        slidingBuilding: Bool,
        silent: Bool = false
    ) -> (holdCause: LocalDACHoldCause, showsBitPerfect: Bool, quality: String) {
        let tap = TapHopChromeSnapshot(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: state,
            musicPlaying: true,
            silent: silent,
            slidingOn: slidingOn,
            slidingOff: slidingOff,
            slidingBuilding: slidingBuilding
        )
        let cause = holdCause(state: state)
        return (
            cause,
            MixHuntChrome.showsBitPerfect(tap),
            MixHuntChrome.qualityLabel(tap)
        )
    }

    static func shouldEnterOnTapData(
        hasTapData: Bool,
        state: GridMixHuntState
    ) -> Bool {
        quantap_grid_hunt_should_enter_on_tap_data(hasTapData ? 1 : 0, policyCode(state)) != 0
    }

    static func mayDriveHunt(followsMusic: Bool) -> Bool {
        quantap_grid_hunt_may_drive_hunt(followsMusic ? 1 : 0) != 0
    }

    static func preservesMonitoringHuntOnStop(state: GridMixHuntState) -> Bool {
        quantap_grid_hunt_preserves_monitoring_hunt_on_stop(policyCode(state)) != 0
    }

    enum StartParkSkip: String, Equatable, Sendable, CaseIterable {
        case none
        case preserveLock
        case preserveHunt
    }

    static func monitoringStartParkHz(
        state: GridMixHuntState,
        lockedHz: Double,
        candidateHz: Double,
        mixHz: Double,
        followsMusic: Bool,
        armed: Bool,
        aliveWindows: Int
    ) -> Double? {
        let hz = quantap_monitoring_start_park_hz(
            policyCode(state),
            lockedHz,
            candidateHz,
            mixHz,
            followsMusic ? 1 : 0,
            armed ? 1 : 0,
            Int32(aliveWindows)
        )
        return hz >= StreamFormat.minRate ? hz : nil
    }

    static func startParkSkip(
        state: GridMixHuntState,
        parkHz: Double,
        lockedHz: Double,
        candidateHz: Double,
        mixHz: Double,
        followsMusic: Bool,
        armed: Bool,
        aliveWindows: Int
    ) -> StartParkSkip {
        policyFromCode(
            quantap_start_park_skip(
                policyCode(state),
                parkHz,
                lockedHz,
                candidateHz,
                mixHz,
                followsMusic ? 1 : 0,
                armed ? 1 : 0,
                Int32(aliveWindows)
            ),
            unknown: .none
        )
    }

    static func shouldCancelForUserOverride(state: GridMixHuntState) -> Bool {
        quantap_grid_hunt_should_cancel_for_user_override(policyCode(state)) != 0
    }
}
