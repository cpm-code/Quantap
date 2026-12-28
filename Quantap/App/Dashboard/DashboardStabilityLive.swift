import SwiftUI

enum LiveChainHealthStep: Equatable, Hashable, CaseIterable, Sendable {
    case allowOnceHeld
    case ingestLive
    case tapSignal
    case tapGrid
    case clockJoin
    case outputLive
    case hopCalm
}

struct LiveChainHealthFacts: Equatable, Sendable {
    var isStreaming: Bool
    var isPreview: Bool
    var phase: SessionPhase
    var mic: CaptureRecordPermission
    var tccMinted: Bool
    var tapInstalled: Bool
    var usesProcessTap: Bool
    var musicPlaying: Bool
    var tapSilent: Bool
    var gridConfirmed: Bool
    var modified24: Bool
    var clockMatches: Bool
    var localDACHolding: Bool
    var usesHTTPOut: Bool
    var httpSinkIdle: Bool
    var reclockPhase: ReclockPhase
    var holdExpired: Bool
    var usesLocalDAC: Bool = true
    var usesLocalRenderer: Bool = false
    var remoteMode: Bool = false
}

enum LiveChainHealthChecklist {
    static let title = "Live chain"

    static func state(for step: LiveChainHealthStep, facts: LiveChainHealthFacts) -> LiveChainHealthStepState {
        if facts.isPreview { return .done }
        switch step {
        case .allowOnceHeld:
            return allowOnceState(facts)
        case .ingestLive:
            return ingestState(facts)
        case .tapSignal:
            return tapSignalState(facts)
        case .tapGrid:
            return tapGridState(facts)
        case .clockJoin:
            return clockJoinState(facts)
        case .outputLive:
            return outputLiveState(facts)
        case .hopCalm:
            return hopCalmState(facts)
        }
    }

    static func isComplete(_ facts: LiveChainHealthFacts) -> Bool {
        if facts.isPreview { return true }
        return LiveChainHealthStep.allCases.allSatisfy { state(for: $0, facts: facts) == .done }
    }

    static func shows(_ facts: LiveChainHealthFacts) -> Bool {
        !facts.isPreview && facts.isStreaming && !isComplete(facts)
    }

    static func nextIncomplete(_ facts: LiveChainHealthFacts) -> LiveChainHealthStep? {
        if isComplete(facts) { return nil }
        return LiveChainHealthStep.allCases.first { state(for: $0, facts: facts) != .done }
    }

    static func title(for step: LiveChainHealthStep) -> String {
        switch step {
        case .allowOnceHeld:
            "Permissions active"
        case .ingestLive:
            "Capture running"
        case .tapSignal:
            "Source has signal while Music plays"
        case .tapGrid:
            "Source is bit-perfect"
        case .clockJoin:
            "Sample rate matches track"
        case .outputLive:
            "Output live (DAC or HTTP)"
        case .hopCalm:
            "Rate switch settled"
        }
    }

    static func title(for step: LiveChainHealthStep, facts: LiveChainHealthFacts) -> String {
        guard step == .outputLive else { return title(for: step) }
        if facts.remoteMode {
            return facts.usesLocalDAC ? "Output live (renderer and Local DAC)" : "Output live (renderer)"
        }
        if facts.usesLocalRenderer { return "Output live (Local renderer)" }
        return "Output live (Local DAC)"
    }

    static func help(for step: LiveChainHealthStep, state: FirstRunStepState) -> String {
        help(
            for: step,
            state: state,
            facts: LiveChainHealthFacts(
                isStreaming: false,
                isPreview: false,
                phase: .idle,
                mic: .granted,
                tccMinted: false,
                tapInstalled: false,
                usesProcessTap: true,
                musicPlaying: false,
                tapSilent: false,
                gridConfirmed: false,
                modified24: false,
                clockMatches: false,
                localDACHolding: false,
                usesHTTPOut: false,
                httpSinkIdle: false,
                reclockPhase: .matching,
                holdExpired: false
            )
        )
    }

    static func help(for step: LiveChainHealthStep, state: FirstRunStepState, facts: LiveChainHealthFacts) -> String {
        switch (step, state) {
        case (.allowOnceHeld, .blocked):
            facts.usesLocalDAC
                ? "System Settings → Privacy & Security → Microphone → Quantap. A denied grant blocks Local DAC output."
                : "System Settings → Privacy & Security → Microphone → Quantap. A denied grant blocks capture."
        case (.allowOnceHeld, .waiting):
            "macOS prompts for System Audio Recording on the first Start. Click Allow once."
        case (.allowOnceHeld, _):
            "Microphone and System Audio Recording permissions are granted."
        case (.ingestLive, .blocked):
            "Capture failed. Check Source / Music, then press Start again."
        case (.ingestLive, .waiting):
            "Matching the new file sample rate. Waiting for Source audio clock before unmuting."
        case (.ingestLive, .todo):
            ingestTodoHelp(facts)
        case (.ingestLive, .done):
            "Ingest is running."
        case (.tapSignal, .blocked):
            "Source is digital zero while Music is playing. Check loopback / Source capture and that Music is not muted."
        case (.tapSignal, .waiting):
            "Music is paused or stopped — silence is expected. Play a track to begin."
        case (.tapSignal, .todo):
            "Start ingest, then play a track in Music."
        case (.tapSignal, .done):
            "Source is carrying audio."
        case (.tapGrid, .blocked):
            "Audio is modified (not bit-perfect). If DSP is off, check bit-depth widening (Always 24/32) and the source app's playback settings."
        case (.tapGrid, .waiting):
            "Waiting for Source 16-bit or 24-bit depth confirmation from the sliding grid window."
        case (.tapGrid, .todo):
            "Start ingest so the grid can verify bit depth."
        case (.tapGrid, .done):
            "On-grid bit-perfect quality."
        case (.clockJoin, .waiting):
            "Waiting for Source audio clock to match the track sample rate."
        case (.clockJoin, .todo):
            "Start ingest so the Source clock can lock to the track sample rate."
        case (.clockJoin, .blocked):
            "Source clock still disagrees with the track sample rate. Waiting for cadence to settle."
        case (.clockJoin, .done):
            "Source clock matches the requested track sample rate."
        case (.outputLive, .waiting):
            "Output muted while matching sample rate. Unmutes automatically once locked."
        case (.outputLive, .blocked):
            "HTTP path cannot advertise this rate/depth. Lower Max PCM, turn DSP off, or pick a format the renderer lists."
        case (.outputLive, .todo):
            outputLiveTodoHelp(facts)
        case (.outputLive, .done):
            outputLiveDoneHelp(facts)
        case (.hopCalm, .waiting):
            "Matching or reclocking after a sample-rate hop."
        case (.hopCalm, .todo):
            "Press Start to begin. Once a sample-rate switch settles, output unmutes automatically."
        case (.hopCalm, .blocked):
            "Rate hunt timed out without Source cadence. Check that Music is playing and loopback is System Default."
        case (.hopCalm, .done):
            "Rate hop complete and steady."
        }
    }

    static func summaryLine(_ facts: LiveChainHealthFacts) -> String? {
        guard shows(facts), let next = nextIncomplete(facts) else { return nil }
        let done = LiveChainHealthStep.allCases.filter { state(for: $0, facts: facts) == .done }.count
        let total = LiveChainHealthStep.allCases.count
        return "\(done)/\(total) — next: \(title(for: next, facts: facts))"
    }

    static func listenHover(_ facts: LiveChainHealthFacts, streaming: Bool) -> String? {
        guard streaming, shows(facts), let next = nextIncomplete(facts) else { return nil }
        return help(for: next, state: state(for: next, facts: facts), facts: facts)
    }

    static func ingestTodoHelp(_ facts: LiveChainHealthFacts) -> String {
        if facts.remoteMode {
            return facts.usesLocalDAC
                ? "Start ingest when a remote renderer and Local DAC monitor are armed."
                : "Start ingest when a remote renderer is armed."
        }
        if facts.usesLocalRenderer { return "Start ingest when the Local renderer is armed." }
        return "Start ingest when a Local DAC is armed."
    }

    static func outputLiveTodoHelp(_ facts: LiveChainHealthFacts) -> String {
        if facts.remoteMode {
            return facts.usesLocalDAC
                ? "Pick a remote renderer and arm the Local DAC monitor, then Start."
                : "Pick a remote renderer, then Start."
        }
        if facts.usesLocalRenderer { return "Arm the Local renderer, then Start." }
        return "Arm a Local DAC, then Start."
    }

    static func outputLiveDoneHelp(_ facts: LiveChainHealthFacts) -> String {
        if facts.remoteMode {
            return facts.usesLocalDAC
                ? "Output is live on the remote renderer and Local DAC monitor."
                : "Output is live on the remote renderer."
        }
        if facts.usesLocalRenderer { return "Output is live on the Local renderer." }
        return "Output is live on the Local DAC."
    }

    private static func allowOnceState(_ facts: LiveChainHealthFacts) -> LiveChainHealthStepState {
        switch facts.mic {
        case .denied: return .blocked
        case .undetermined: return .waiting
        case .granted: break
        }
        if !facts.usesProcessTap { return .done }
        if facts.tccMinted { return .done }
        if facts.tapInstalled { return .waiting }
        return .todo
    }

    private static func ingestState(_ facts: LiveChainHealthFacts) -> LiveChainHealthStepState {
        if facts.phase == .failed { return .blocked }
        if !facts.isStreaming { return .todo }
        if facts.phase == .preparing { return .waiting }
        return .done
    }

    private static func tapSignalState(_ facts: LiveChainHealthFacts) -> LiveChainHealthStepState {
        if !facts.isStreaming { return .todo }
        if !facts.musicPlaying { return .waiting }
        if facts.tapSilent { return .blocked }
        return .done
    }

    private static func tapGridState(_ facts: LiveChainHealthFacts) -> LiveChainHealthStepState {
        if !facts.isStreaming { return .todo }
        if facts.modified24 { return .blocked }
        if facts.gridConfirmed { return .done }
        return .waiting
    }

    private static func clockJoinState(_ facts: LiveChainHealthFacts) -> LiveChainHealthStepState {
        if !facts.isStreaming { return .todo }
        if facts.localDACHolding { return .waiting }
        if facts.clockMatches { return .done }
        if facts.musicPlaying { return .blocked }
        return .waiting
    }

    private static func outputLiveState(_ facts: LiveChainHealthFacts) -> LiveChainHealthStepState {
        if !facts.isStreaming { return .todo }
        if facts.usesHTTPOut {
            return facts.httpSinkIdle ? .blocked : .done
        }
        if facts.localDACHolding { return .waiting }
        return .done
    }

    private static func hopCalmState(_ facts: LiveChainHealthFacts) -> LiveChainHealthStepState {
        if !facts.isStreaming { return .todo }
        if facts.holdExpired { return .blocked }
        switch facts.reclockPhase {
        case .ready, .pipeRebuild:
            if facts.localDACHolding { return .waiting }
            return .done
        case .matching, .reclocking:
            return .waiting
        }
    }
}

enum FirstRunStep: Equatable, Hashable, CaseIterable, Sendable {
    case loopbackDriver
    case systemDefaultLoopback
    case microphone
    case musicOpen
    case systemAudioAllow
    case outputArmed
}

enum FirstRunChromeSurface: Equatable, Hashable, CaseIterable, Sendable {
    case mainInline
    case setupWindowChecklist
    case headerBadge
}

struct DSPCompareDelayVisualKey: Equatable, Sendable {
    // periphery:ignore - cache key compared via synthesized Equatable
    var target: DSPABCompareTarget
    var visual: DSPSincKernel.DelayVisualKey
}

struct DSPCompareDelayVisualSpec: Equatable, Sendable {
    var visual: DSPSincKernel.DelayVisual
    var taps: Int
}

enum FirstRunStepState: Equatable, Hashable, CaseIterable, Sendable {
    case done
    case todo
    case waiting
    case blocked

    var mark: String {
        switch self {
        case .done: "✓"
        case .todo: "○"
        case .waiting: "…"
        case .blocked: "✕"
        }
    }

    var markColor: Color {
        switch self {
        case .done: .green
        case .todo: .secondary
        case .waiting: .orange
        case .blocked: .red
        }
    }

    var accessibilityLabel: String {
        switch self {
        case .done: "done"
        case .todo: "to do"
        case .waiting: "waiting"
        case .blocked: "blocked"
        }
    }
}

typealias LiveChainHealthStepState = FirstRunStepState

enum LiveChainChromeSurface: Equatable, Hashable, CaseIterable, Sendable {
    case mainInline
    case setupWindowChecklist
    case headerBadge
}

enum QuantapSetupWindow {
    static let title = String(localized: "Setup")
    static let id = "quantap-setup"
}

enum SetupClearAction: Equatable, Hashable, CaseIterable, Sendable {
    case resetListeningDefaults
    case forgetThisDAC
    case forgetAllDACs
    case clearTrackSampleRateHistory
    case clearCurrentTrackSampleRate
}

enum SetupWindowSection: Equatable, Hashable, CaseIterable, Sendable {
    case firstListen
    case liveChain
    case settingsOverview
    case logging
    case liveValues
    case clearActions
}
