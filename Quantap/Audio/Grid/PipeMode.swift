import Foundation

enum PipeModeState: String, Equatable, Sendable, CaseIterable {
    case mixReady
    case mixTimesLReady
    case transitioningOff
    case transitioningOn

    var isReady: Bool {
        switch self {
        case .mixReady, .mixTimesLReady: true
        case .transitioningOff, .transitioningOn: false
        }
    }

    var isDSPOnReady: Bool {
        self == .mixTimesLReady
    }

    var logName: String {
        rawValue
    }
}

enum PipeModeTarget: String, Equatable, Sendable, CaseIterable {
    case mix
    case mixTimesL

    var readyState: PipeModeState {
        switch self {
        case .mix: .mixReady
        case .mixTimesL: .mixTimesLReady
        }
    }

    var transitioningState: PipeModeState {
        switch self {
        case .mix: .transitioningOff
        case .mixTimesL: .transitioningOn
        }
    }

    var wantsDSPOn: Bool {
        self == .mixTimesL
    }
}

enum PipeTopologyHop: String, Equatable, Sendable, CaseIterable {
    case tapPack
    case dspOrNoop
    case egressPack
    case fanOut
}

enum RemoteProfileDSPIntent: Equatable, Sendable {
    case keep
    case on
    case off(showProfileNotice: Bool)

    static func resolve(
        profileEnabled: Bool,
        allowed: Bool,
        sessionOn: Bool
    ) -> RemoteProfileDSPIntent {
        var show = Int32(0)
        let code = quantap_remote_profile_dsp_intent_resolve(profileEnabled ? 1 : 0, allowed ? 1 : 0, sessionOn ? 1 : 0, &show)
        switch Int(code) {
        case Int(quantapRemoteProfileDSPIntentOn): return .on
        case Int(quantapRemoteProfileDSPIntentOff):
            return .off(showProfileNotice: show != 0)
        default: return .keep
        }
    }

    var pipeTarget: PipeModeTarget? {
        switch self {
        case .keep: nil
        case .on: .mixTimesL
        case .off: .mix
        }
    }

    static let adoptPersist = false
    static let menuPersist = true
}

enum DSPIntentTruth {
    static func persistedWantOn(
        userChoseOff: Bool,
        global: Bool?,
        uidEnabled: Bool?
    ) -> Bool {
        quantap_dsp_intent_persisted_want_on(
            userChoseOff ? 1 : 0,
            global == nil ? 0 : 1,
            (global ?? false) ? 1 : 0,
            uidEnabled == nil ? 0 : 1,
            (uidEnabled ?? false) ? 1 : 0
        ) != 0
    }

    static func uidNeedsHeal(
        userChoseOff: Bool,
        globalOff: Bool,
        uidEnabled: Bool?
    ) -> Bool {
        quantap_dsp_intent_uid_needs_heal(
            userChoseOff ? 1 : 0,
            globalOff ? 1 : 0,
            uidEnabled == nil ? 0 : 1,
            (uidEnabled ?? false) ? 1 : 0
        ) != 0
    }

    static func readyMirrorsMatch(sessionOn: Bool, pipeMode: PipeModeState) -> Bool {
        quantap_dsp_intent_ready_mirrors_match(sessionOn ? 1 : 0, pipeMode.isReady ? 1 : 0, pipeMode.isDSPOnReady ? 1 : 0) != 0
    }

    static let captureIsDownstreamMirror = true
}

enum PipeModeReadyHandoff {
    enum Step: String, CaseIterable, Equatable, Sendable {
        case waitSourceRate
        case configure
        case waitDACReadyHeld
        case playZeroWipeOpen
    }

    static let steps: [Step] = Step.allCases

    static func sourceRateConfirmed(
        ownsLockRate: Bool,
        lockedHz: Double,
        cadenceMatchesLocked: Bool
    ) -> Bool {
        quantap_pipe_mode_source_rate_confirmed(ownsLockRate ? 1 : 0, lockedHz) != 0
    }

    static func mayConfigureOn(sourceConfirmed: Bool) -> Bool {
        quantap_pipe_mode_may_configure_on(sourceConfirmed ? 1 : 0) != 0
    }

    static func mayConfigureWithoutSource(streaming: Bool) -> Bool {
        quantap_pipe_mode_may_configure_without_source(streaming ? 1 : 0) != 0
    }

    static func armsSessionBeforeSourceConfirm(
        turningOn: Bool,
        streaming: Bool,
        preview: Bool
    ) -> Bool {
        quantap_pipe_mode_arms_session_before_source_confirm(turningOn ? 1 : 0, streaming ? 1 : 0, preview ? 1 : 0) != 0
    }

    static func mayOpen(dacReady: Bool, playZeroWipeDone: Bool) -> Bool {
        quantap_pipe_mode_may_open(dacReady ? 1 : 0, playZeroWipeDone ? 1 : 0) != 0
    }

    static func mayPerform(
        _ step: Step,
        completed: Set<Step>,
        sourceConfirmed: Bool = false,
        dacReady: Bool = false
    ) -> Bool {
        var mask: UInt32 = 0
        for s in completed {
            mask |= UInt32(1) << UInt32(policyCode(s))
        }
        return quantap_pipe_mode_may_perform(policyCode(step), mask, sourceConfirmed ? 1 : 0, dacReady ? 1 : 0) != 0
    }
}

enum PipeModeEgress {
    static func rate(mixHz: Double, multiplier L: Int, target: PipeModeTarget) -> Double {
        quantap_pipe_mode_egress_rate(mixHz, Int32(L), target.wantsDSPOn ? 1 : 0)
    }

    static func ratesMatch(_ a: Double, _ b: Double) -> Bool {
        quantap_pipe_mode_rates_match(a, b) != 0
    }

    static func allMatch(pack: Double, ring: Double, usb: Double, client: Double) -> Bool {
        quantap_pipe_mode_all_match(pack, ring, usb, client) != 0
    }

    static func shouldAssertReadyQuad(usb: Double, client: Double) -> Bool {
        quantap_pipe_mode_should_assert_ready_quad(usb, client) != 0
    }

    @discardableResult
    static func debugFailUnlessAllMatch(
        pack: Double,
        ring: Double,
        usb: Double,
        client: Double,
        trap: Bool = true
    ) -> Bool {
        let ok = allMatch(pack: pack, ring: ring, usb: usb, client: client)
        #if DEBUG
        if trap, !ok, !isDSPRateHop(pack: pack, ring: ring, usb: usb, client: client) {
            assertionFailure("PipeModeEgress.allMatch pack=\(pack) ring=\(ring) usb=\(usb) client=\(client)")
        }
        #endif
        return ok
    }

    /// Pack/ring agree and USB/client agree, and the two pairs are the file rate and Mix×L.
    /// That is a DSP toggle still moving the speaker, not a broken ready quad.
    static func isDSPRateHop(pack: Double, ring: Double, usb: Double, client: Double) -> Bool {
        quantap_pipe_mode_is_dsp_rate_hop(pack, ring, usb, client) != 0
    }

    static func programmedTripleMatches(clock: Double, client: Double, ring: Double) -> Bool {
        quantap_pipe_mode_programmed_triple_matches(clock, client, ring) != 0
    }

    static func mayRequestConfirmAdoptEgress(pipeReady: Bool, holdsUntilLock: Bool) -> Bool {
        quantap_pipe_mode_may_request_confirm_adopt_egress(pipeReady ? 1 : 0, holdsUntilLock ? 1 : 0) != 0
    }

    static func mayProgramPipeReadyUSB(holdsUntilLock: Bool) -> Bool {
        quantap_pipe_mode_may_program_pipe_ready_usb(holdsUntilLock ? 1 : 0) != 0
    }

    static func mayRestorePlaybackAfterPipeModeReady(
        holdsUntilLock: Bool,
        postLockScrubPending: Bool
    ) -> Bool {
        quantap_pipe_mode_may_restore_playback_after_ready(holdsUntilLock ? 1 : 0, postLockScrubPending ? 1 : 0) != 0
    }

    static func ignoresDuplicatePipeModeClick(
        wantOn: Bool,
        pipeMode: PipeModeState
    ) -> Bool {
        quantap_pipe_mode_ignores_duplicate_click(wantOn ? 1 : 0, pipeMode.nativePipeModeCode) != 0
    }
}

extension PipeModeState {
    var nativePipeModeCode: Int32 {
        Int32(quantap_pipe_mode_code_from_product(
            Int32(PipeModeState.allCases.firstIndex(of: self) ?? 0)
        ))
    }

    init(nativePipeModeCode code: Int32) {
        let ordinal = Int(quantap_pipe_mode_product_from_code(code))
        let cases = PipeModeState.allCases
        self = cases.indices.contains(ordinal) ? cases[ordinal] : .mixReady
    }
}
