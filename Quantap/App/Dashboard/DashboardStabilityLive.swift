import SwiftUI

enum LiveChainBoringStep: Equatable, Hashable, CaseIterable, Sendable {
    case allowOnceHeld
    case ingestLive
    case tapSignal
    case tapGrid
    case clockJoin
    case outputLive
    case hopCalm
}

struct LiveChainBoringFacts: Equatable, Sendable {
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
}

enum LiveChainBoringChecklist {
    static let title = "Live chain"

    static func state(for step: LiveChainBoringStep, facts: LiveChainBoringFacts) -> LiveChainBoringStepState {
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

    static func isComplete(_ facts: LiveChainBoringFacts) -> Bool {
        if facts.isPreview { return true }
        return LiveChainBoringStep.allCases.allSatisfy { state(for: $0, facts: facts) == .done }
    }

    static func shows(_ facts: LiveChainBoringFacts) -> Bool {
        !facts.isPreview && facts.isStreaming && !isComplete(facts)
    }

    static func nextIncomplete(_ facts: LiveChainBoringFacts) -> LiveChainBoringStep? {
        if isComplete(facts) { return nil }
        return LiveChainBoringStep.allCases.first { state(for: $0, facts: facts) != .done }
    }

    static func title(for step: LiveChainBoringStep) -> String {
        switch step {
        case .allowOnceHeld:
            "Allow-once held (no second sheet)"
        case .ingestLive:
            "Ingest live"
        case .tapSignal:
            "Source has signal while Music plays"
        case .tapGrid:
            "Source grid on grid"
        case .clockJoin:
            "Source clock joins the file"
        case .outputLive:
            "Output live (DAC or HTTP)"
        case .hopCalm:
            "Rate hop calm"
        }
    }

    static func help(for step: LiveChainBoringStep, state: FirstRunStepState) -> String {
        switch (step, state) {
        case (.allowOnceHeld, .blocked):
            "System Settings → Privacy & Security → Microphone → Quantap. A denied grant blocks Local DAC AUHAL."
        case (.allowOnceHeld, .waiting):
            "tccd prompts on the first Start of the Source aggregate, not Create. Allow once; never Destroy+Create or second Start. A mid-session sheet is usually a Debug rebuild under the live app (cdhash) — keep the running ad-hoc Quantap.app; do not rebuild Debug under a live session."
        case (.allowOnceHeld, _):
            "Microphone + System Audio Recording already Allowed. Skip, mix-rate, and Start/Stop must not mint again. Do not rebuild Debug under a live session."
        case (.ingestLive, .blocked):
            "Capture failed. Fix Source / Music, then Start again — do not Destroy+Create Source capture to “fix” Allow."
        case (.ingestLive, .waiting):
            "Matching a new file rate. Mix Get is not Source IO; wait for Source wall-clock before unmuting."
        case (.ingestLive, .todo):
            "Start ingest when Local DAC or a renderer is armed. First Start is the System Audio mint."
        case (.ingestLive, .done):
            "Ingest is on. Chrome paint stays snapshots — no HAL Get on the UI path."
        case (.tapSignal, .blocked):
            "Source is digital zero while Music is playing. Check loopback / Source capture and that Music is not muted."
        case (.tapSignal, .waiting):
            "Music is paused or stopped — silence is expected. Play a track; Source zeros alone are not a skip."
        case (.tapSignal, .todo):
            "Start ingest, then play Music. Playing is playerInfo — Quantap does not tell Music."
        case (.tapSignal, .done):
            "Source is carrying audio. Digital zeros in a full slice stay at unity; fade only on Source starve."
        case (.tapGrid, .blocked):
            "Grid reads modified (not bit-perfect). DSP on is the only intentional bit change; otherwise check Always-24 / pack depth."
        case (.tapGrid, .waiting):
            "Waiting for TAP 16 or 24 from the depth window. Start-hog 48 kHz must not dump a false on-grid — Mix Get ≠ Source IO."
        case (.tapGrid, .todo):
            "Start ingest so the grid can vote. Depth is LSByte vote, not the Music play log."
        case (.tapGrid, .done):
            "On-grid grid (bit-perfect quality when not Holding)."
        case (.clockJoin, .waiting):
            "Waiting for Source until Source wall-clock matches the file. Mix Get is not Source IO — do not grid-hunt from a 48 bounce."
        case (.clockJoin, .todo):
            "Start ingest. After Allow, rate change Sets mix NominalSampleRate only with gridHunt / userOverride authority — never from Start or the display timer."
        case (.clockJoin, .blocked):
            "Source clock still disagrees with the file while not Holding. Pack drops off-grid callbacks; wait for cadence or check Start hog."
        case (.clockJoin, .done):
            "Source clock matches the requested file rate. Same-clock 16↔24 is NativeCommit only — not mix HAL."
        case (.outputLive, .waiting):
            "Output muted for grid hunt / Start unmute gate. Wait for MixHuntReady — do not second-Start the Source aggregate."
        case (.outputLive, .blocked):
            "HTTP path cannot advertise this rate/depth (idle). Lower Max PCM, turn DSP off, or pick a format the renderer lists."
        case (.outputLive, .todo):
            "Arm Local DAC or a renderer, then Start. Software volume is the first-run default."
        case (.outputLive, .done):
            "Local DAC unmuted or HTTP serving. DSP / Always-24 / 16↔24 stay on the packed pipe — Source chrome must not say Reclocking."
        case (.hopCalm, .waiting):
            "Still matching or reclocking after a rate hop. pipeRebuild (DSP / Always-24 / 16↔24) is fine; stuck Reclocking on those hops is a defect."
        case (.hopCalm, .todo):
            "Start ingest. A calm hop leaves Holding cleared and reclock phase ready (or pipeRebuild)."
        case (.hopCalm, .blocked):
            "Hunt waited out without Source cadence. Held + Source never matched — check Start hog / grid-skip, not a second System Audio sheet."
        case (.hopCalm, .done):
            "Rate hop idle. MAJOR stays 0 until this strip stays green across playlist / Lossless hops."
        }
    }

    static func summaryLine(_ facts: LiveChainBoringFacts) -> String? {
        guard shows(facts), let next = nextIncomplete(facts) else { return nil }
        let done = LiveChainBoringStep.allCases.filter { state(for: $0, facts: facts) == .done }.count
        let total = LiveChainBoringStep.allCases.count
        return "\(done)/\(total) — next: \(title(for: next))"
    }

    static func listenHover(_ facts: LiveChainBoringFacts, streaming: Bool) -> String? {
        guard streaming, shows(facts), let next = nextIncomplete(facts) else { return nil }
        return help(for: next, state: state(for: next, facts: facts))
    }

    private static func allowOnceState(_ facts: LiveChainBoringFacts) -> LiveChainBoringStepState {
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

    private static func ingestState(_ facts: LiveChainBoringFacts) -> LiveChainBoringStepState {
        if facts.phase == .failed { return .blocked }
        if !facts.isStreaming { return .todo }
        if facts.phase == .preparing { return .waiting }
        return .done
    }

    private static func tapSignalState(_ facts: LiveChainBoringFacts) -> LiveChainBoringStepState {
        if !facts.isStreaming { return .todo }
        if !facts.musicPlaying { return .waiting }
        if facts.tapSilent { return .blocked }
        return .done
    }

    private static func tapGridState(_ facts: LiveChainBoringFacts) -> LiveChainBoringStepState {
        if !facts.isStreaming { return .todo }
        if facts.modified24 { return .blocked }
        if facts.gridConfirmed { return .done }
        return .waiting
    }

    private static func clockJoinState(_ facts: LiveChainBoringFacts) -> LiveChainBoringStepState {
        if !facts.isStreaming { return .todo }
        if facts.localDACHolding { return .waiting }
        if facts.clockMatches { return .done }
        if facts.musicPlaying { return .blocked }
        return .waiting
    }

    private static func outputLiveState(_ facts: LiveChainBoringFacts) -> LiveChainBoringStepState {
        if !facts.isStreaming { return .todo }
        if facts.usesHTTPOut {
            return facts.httpSinkIdle ? .blocked : .done
        }
        if facts.localDACHolding { return .waiting }
        return .done
    }

    private static func hopCalmState(_ facts: LiveChainBoringFacts) -> LiveChainBoringStepState {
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

typealias LiveChainBoringStepState = FirstRunStepState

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

enum SetupSettingsTopic: Equatable, Hashable, CaseIterable, Sendable {
    case listeningDefaults
    case localDAC
    case remoteRenderers
    case trackSampleRateHistory
    case gridHuntOrder
    case neverClear
}

enum SetupWindowSection: Equatable, Hashable, CaseIterable, Sendable {
    case firstListen
    case liveChain
    case settingsOverview
    case logging
    case liveValues
    case clearActions
}
