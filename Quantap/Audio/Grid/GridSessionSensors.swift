import AudioToolbox
import AVFoundation
import CoreAudio
import Foundation

struct GridSessionSensors: Equatable, Sendable {
    var hasTrustedSeed: Bool = false
    var seedMatchesLock: Bool = false
    var packMatchesCandidate: Bool = true
    var historyEnabled: Bool = true
    var gridClean: Bool = true
    var gridBitPerfect: Bool = true
    var playingMode: GridPlayingMode = .proven
}

extension GridSession {
    static func startHz(dbHz: Double?, lastLockedHz: Double? = nil) -> Double {
        quantap_grid_hunt_park_start_hz(dbHz ?? 0, dbHz != nil ? 1 : 0, lastLockedHz ?? 0, lastLockedHz != nil ? 1 : 0)
    }

    static func parkCandidateHz(
        preselectedHz: Double?,
        forceColdStart: Bool,
        dbSeedHz: Double?,
        tapNativeHz: Double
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

    static func followMusicClockHz(
        state: GridMixHuntState,
        lockedHz: Double,
        candidateHz: Double,
        mixHz: Double
    ) -> Double {
        quantap_grid_hunt_follow_music_clock_hz(policyCode(state), lockedHz, candidateHz, mixHz)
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

struct GridSessionTransition: Equatable, Sendable {
    var phase: GridSessionPhase
    var playingMode: GridPlayingMode
    var effects: [GridSessionEffect]

    static func stay(
        _ phase: GridSessionPhase,
        mode: GridPlayingMode = .proven,
        _ effects: GridSessionEffect...
    ) -> GridSessionTransition {
        GridSessionTransition(phase: phase, playingMode: mode, effects: Array(effects))
    }
}

enum GridHardLeaveAfterCommit: Equatable, Sendable {
    case none
    case park(coldStart: Bool, preselectedHz: Double?)
    case huntStep(to: Double, epoch: UInt64)
}

extension GridHardLeaveAfterCommit {
    static func decode(job: QuantapHardLeaveAfterCommitJob) -> GridHardLeaveAfterCommit {
        switch job.kind {
        case Int32(quantapHardLeaveAfterPark):
            let hz: Double? = job.parkHasPreselected != 0 ? job.parkPreselectedHz : nil
            return .park(coldStart: job.parkColdStart != 0, preselectedHz: hz)
        case Int32(quantapHardLeaveAfterHuntStep):
            return .huntStep(to: job.stepHz, epoch: job.stepEpoch)
        default:
            return .none
        }
    }
}

enum HardLeaveEffect {
    struct KeepProveArmPlan: Equatable {
        let logReason: String
        let armReason: String
        let afterCommit: GridHardLeaveAfterCommit
    }

    static func keepProveArmPlan(from apply: QuantapKeepProveApply) -> KeepProveArmPlan {
        let why =
            switch apply.logWhy {
            case Int32(quantapKeepProveLeaveLogWrongRate): "wrong-rate"
            case Int32(quantapKeepProveLeaveLogKeepWall): "keep-wall"
            default: "keep-unproven"
            }
        let leavePreferredHz: Double? = apply.hasPreselectedHz != 0 ? apply.preselectedHz : nil
        let preferredNote: String = {
            guard let hz = leavePreferredHz else { return "" }
            return String(format: " preferred=%.0f", hz)
        }()
        let dirtyNote = apply.dirtyCold != 0 ? " dirty=1" : ""
        let detail = "why=\(why)\(preferredNote)\(dirtyNote)"
        return KeepProveArmPlan(
            logReason: "keep-prove leave — \(detail)",
            armReason: "grid-hunt leave \(detail)",
            afterCommit: .park(coldStart: apply.dirtyCold != 0, preselectedHz: leavePreferredHz)
        )
    }

    static let scrubWrongRateArmPlan = KeepProveArmPlan(
        logReason: "scrub-seek leave — why=wrong-rate",
        armReason: "grid-hunt leave why=wrong-rate",
        afterCommit: .park(coldStart: true, preselectedHz: nil)
    )
}
