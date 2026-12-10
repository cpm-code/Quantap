import Foundation
@testable import Quantap

/// Test-only maps for Control native-commit / mix-hunt unmute codes.
enum NativeCommitKind: Equatable, Sendable, CaseIterable {
    case unchanged
    case depthOnly
    case rateChanged

    init(cCode: Int32) {
        self = policyFromCode(cCode, unknown: .unchanged)
    }
}

/// Mix-Set already mute-wiped; this is the mix-already-at-target hold.
enum MixHuntUnmute {
    static func action(
        _ live: MixSwitchPlaybackAction,
        heldLocalDAC: Bool
    ) -> MixSwitchPlaybackAction {
        MixSwitchPlaybackAction(cCode: quantap_mix_hunt_unmute_action(policyCode(live), heldLocalDAC ? 1 : 0))
    }
}

enum NativeCommitAction: Equatable, Sendable, CaseIterable {
    case none
    case rebuildHandoff
    case reclockMix

    init(cCode: Int32) {
        self = policyFromCode(cCode, unknown: .none)
    }
}

enum NativeCommit {
    static func kind(previous: StreamFormat, next: StreamFormat) -> NativeCommitKind {
        let code = quantap_native_commit_kind(previous.sampleRate, pipeInt(previous.bitDepth), next.sampleRate, pipeInt(next.bitDepth))
        return NativeCommitKind(cCode: code)
    }

    static func action(
        kind: NativeCommitKind,
        packedMatches: Bool,
        tapInstalled _: Bool
    ) -> NativeCommitAction {
        let code = quantap_native_commit_action(policyCode(kind), packedMatches ? 1 : 0)
        return NativeCommitAction(cCode: code)
    }

    /// NativeCommit compares last log to this log; mix HAL can still be wrong.
    static func shouldReclockMix(
        kind: NativeCommitKind,
        nativeRate: Double,
        mixRate: Double
    ) -> Bool {
        quantap_native_commit_should_reclock(policyCode(kind), nativeRate, mixRate) != 0
    }
}
