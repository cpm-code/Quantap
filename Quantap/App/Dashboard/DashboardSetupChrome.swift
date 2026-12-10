import SwiftUI

enum SetupWindowChrome {
    static func title(for section: SetupWindowSection) -> String {
        switch section {
        case .firstListen: FirstRunChecklist.title
        case .liveChain: LiveChainBoringChecklist.title
        case .settingsOverview: "Settings"
        case .logging: "Logging"
        case .liveValues: "Live"
        case .clearActions: "Reset & Forget"
        }
    }

    static func help(for section: SetupWindowSection) -> String? {
        switch section {
        case .liveChain:
            "Source → pack → Local DAC / HTTP is calm when every step is green. No HAL write or second Start to “fix” a sheet. MAJOR stays 0 until this stays boring."
        case .logging:
            "Quiet is errors and health pressure. General is the shipped default and still gives a lead on issues. Debug adds verbose lines only for the areas you tick, so you can isolate a path without the rest."
        case .firstListen, .settingsOverview, .liveValues, .clearActions:
            nil
        }
    }

    static func shows(
        _ section: SetupWindowSection,
        firstRunFacts: FirstRunFacts,
        firstRunDismissed: Bool,
        liveChainFacts: LiveChainBoringFacts
    ) -> Bool {
        switch section {
        case .firstListen: FirstRunChrome.shows(.setupWindowChecklist, facts: firstRunFacts, dismissed: firstRunDismissed)
        case .liveChain: LiveChainChrome.shows(.setupWindowChecklist, facts: liveChainFacts)
        case .settingsOverview, .logging, .liveValues, .clearActions: true
        }
    }
}

enum SetupLiveOverview {
    static let title = "Live"

    static func rows(_ facts: SetupLiveFacts) -> [(String, String)] {
        [
            ("Music", facts.musicLabel),
            ("Source", facts.tapLabel),
            ("Pipe", facts.pipeLabel),
            ("DSP", facts.dspLabel),
            ("Volume", facts.volumeLabel),
            ("Local DAC", facts.dacLabel),
            ("Output", facts.outputModeLabel),
            ("Loopback", facts.loopbackLabel),
            ("Hunt order", facts.huntOrderLabel),
            ("Ingest", facts.streaming ? "On" : "Off"),
        ]
    }
}

struct SetupLiveFacts: Equatable, Sendable {
    var musicLabel: String
    var tapLabel: String
    var pipeLabel: String
    var dspLabel: String
    var volumeLabel: String
    var dacLabel: String
    var outputModeLabel: String
    var loopbackLabel: String
    var huntOrderLabel: String
    var streaming: Bool
}

enum SetupSettingsOverview {
    static let title = "Settings"

    static func title(for topic: SetupSettingsTopic) -> String {
        switch topic {
        case .listeningDefaults: "Listening defaults"
        case .localDAC: "Local DAC memory"
        case .remoteRenderers: "Remote renderer profiles"
        case .trackSampleRateHistory: "Track sample-rate history"
        case .gridHuntOrder: "Grid hunt order"
        case .neverClear: "Never cleared here"
        }
    }

    static func caption(for topic: SetupSettingsTopic) -> String {
        switch topic {
        case .listeningDefaults:
            "DSP, Wire/Handoff/Always-24, volume globals, spectrum/chrome, dashboard layout, last Music rate."
        case .localDAC:
            "Per-UID endpoint and USB/software volume picks. Forget one DAC or all."
        case .remoteRenderers:
            "LAN renderer profiles and last profile key."
        case .trackSampleRateHistory:
            "Toggle use of Application Support track-rate.sqlite (default off). Clear all, or forget the current track so hunt parks cold at 44.1."
        case .gridHuntOrder:
            "Try-order for mix-hunt initial park (no seed) and steps after a reject. Production default is 44.1 → 48 → 88.2 → 96 → 176.4 → 192. Not Music catalog."
        case .neverClear:
            "Source-capture UUID / aggregate UID, UPnP UUIDs, Allow-once OS grants, diagnostic case files."
        }
    }
}

enum SetupClearChrome {
    static let useHistoryTitle = "Use track sample-rate history"
    static let useHistoryHelp =
        "When on, grid hunt parks from remembered hunt-order rates and locks write back to track-rate.sqlite. When off, parks cold at 44.1 like an empty DB; forget and clear still work. Default off."
    static let useHistoryLiveLabel = "Track-rate history"
    static let useHistoryDefault = TrackRateRace.historyEnabledDefault
    static let huntOrderTitle = "Grid hunt order"
    static let huntOrderHelp =
        "Order mix-hunt parks (no seed) and steps after a reject. Production default: 44.1 → 48 → 88.2 → 96 → 176.4 → 192. Custom reorder — no mix HAL write."
    static let huntOrderCustomTitle = "Custom hunt order"
    static let huntOrderCustomHelp =
        "Reorder the six grid hunt rates with the arrows. Applies on the next park or hunt step."
    static let huntOrderResetTitle = "Reset hunt order to production"
    static let huntOrderResetHelp =
        "Restore the ship default ladder: 44.1 → 48 → 88.2 → 96 → 176.4 → 192."
    static let srcClearOutTitle = "IOProc allowances"
    static let srcClearOutHelp =
        "Four dials per rate family (44.1/48, 88.2/96, 176.4/192), counted in 2048-frame IOProcs. Wait before the next rate after silence, clean IOProcs to lock, the scrub allowance, and the no-gap track-change wait when energy never drops. 16-bit and 24-bit lock on that same clean count. Wait/Clean/Scrub floors (= defaults) 2/2/2, 4/2/4, and 8/4/8; no-gap wait floors 4/8/16 — cannot go below. Play lead covers the scrub dial plus the fade-out. The milliseconds differ at the two rates in a family. No rebuild."

    static func title(for action: SetupClearAction) -> String {
        switch action {
        case .resetListeningDefaults: "Reset to defaults"
        case .forgetThisDAC: "Forget this DAC"
        case .forgetAllDACs: "Forget all DACs"
        case .clearTrackSampleRateHistory:
            SettingsManager.title(for: .clearTrackSampleRateHistory)
        case .clearCurrentTrackSampleRate:
            SettingsManager.title(for: .clearCurrentTrackSampleRate)
        }
    }

    static func help(for action: SetupClearAction) -> String {
        switch action {
        case .resetListeningDefaults:
            "Clears listening prefs (DSP, Wire/Handoff, volume globals, chrome). Does not Destroy Source capture or revoke System Audio."
        case .forgetThisDAC:
            "Drops endpoint and volume-mode memory for the selected Local DAC UID."
        case .forgetAllDACs:
            "Clears every Local DAC endpoint and volume-mode row."
        case .clearTrackSampleRateHistory:
            SettingsManager.help(for: .clearTrackSampleRateHistory)
        case .clearCurrentTrackSampleRate:
            SettingsManager.help(for: .clearCurrentTrackSampleRate)
        }
    }

    static func isEnabled(
        _ action: SetupClearAction,
        clearAPIReady: Bool,
        hasMonitorUID: Bool,
        hasTrackIdentity: Bool
    ) -> Bool {
        guard clearAPIReady else { return false }
        return switch action {
        case .resetListeningDefaults, .forgetAllDACs, .clearTrackSampleRateHistory: true
        case .forgetThisDAC: hasMonitorUID
        case .clearCurrentTrackSampleRate: hasTrackIdentity
        }
    }

    static func unavailableHelp(clearAPIReady: Bool) -> String? {
        clearAPIReady ? nil : "Reset and Forget need SettingsManager in this window."
    }
}

enum SettingsManagerChrome {
    static let title = "Settings"
    static let overview =
        "Toggle track sample-rate history, reset listening prefs, forget stored Local DAC / remote endpoints, clear track sample-rate history, or forget this track's sample rate. System Audio and Microphone grants stay with macOS."

    static func liveLines(_ facts: SettingsLiveFacts) -> [String] {
        let orDash = { (s: String?) in (s?.isEmpty == false) ? s! : "—" }
        let dac = (facts.dacName?.isEmpty == false && facts.dacName != "—") ? facts.dacName! : "—"
        return [
            "Output  \(facts.outputModeLabel)",
            "Music  \(orDash(facts.musicLabel))",
            "Source  \(orDash(facts.tapLabel))",
            "Wire  \(facts.wireLabel)",
            "Handoff  \(facts.handoffLabel)",
            "Always-24  \(facts.always24 ? "On" : "Off")",
            "Always-32  \(facts.always32 ? "On" : "Off")",
            "\(SetupClearChrome.useHistoryLiveLabel)  \(facts.useTrackSampleRateHistory ? "On" : "Off")",
            facts.dspEnabled ? "DSP  On · \(facts.dspMultiplierLabel)" : "DSP  Off",
            "Volume  \(facts.volumeModeLabel) · \(facts.volumePercent)%",
            "DAC  \(dac)",
        ]
    }

    static func canForgetCurrentDAC(_ facts: SettingsLiveFacts) -> Bool {
        facts.dacUID?.isEmpty == false
    }

    static func canForgetCurrentRemote(_ facts: SettingsLiveFacts) -> Bool {
        facts.remoteProfileKey?.isEmpty == false
    }

    static func canForgetCurrentTrackRate(_ facts: SettingsLiveFacts) -> Bool {
        facts.hasTrackIdentity
    }
}

protocol SetupChecklistPolicy {
    associatedtype Step: CaseIterable & Hashable & Sendable
    associatedtype Facts: Sendable
    static var title: String { get }
    static func summaryLine(_ facts: Facts) -> String?
    static func state(for step: Step, facts: Facts) -> FirstRunStepState
    static func title(for step: Step) -> String
    static func help(for step: Step, state: FirstRunStepState) -> String
}

extension FirstRunChecklist: SetupChecklistPolicy {
    typealias Step = FirstRunStep
    typealias Facts = FirstRunFacts
}

extension LiveChainBoringChecklist: SetupChecklistPolicy {
    typealias Step = LiveChainBoringStep
    typealias Facts = LiveChainBoringFacts
}

struct SetupChecklistView<P: SetupChecklistPolicy>: View {
    var facts: P.Facts
    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            if let summary = P.summaryLine(facts) {
                Text(summary)
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            VStack(alignment: .leading, spacing: 4) {
                ForEach(Array(P.Step.allCases), id: \.self) { step in
                    let stepState = P.state(for: step, facts: facts)
                    HStack(alignment: .firstTextBaseline, spacing: 8) {
                        Text(stepState.mark)
                            .font(.caption.monospaced())
                            .foregroundStyle(stepState.markColor)
                            .frame(width: 14, alignment: .center)
                        Text(P.title(for: step))
                            .font(.caption)
                            .foregroundStyle(stepState == .done ? .secondary : .primary)
                    }
                    .infoHover(
                        P.help(for: step, state: stepState),
                        title: P.title(for: step)
                    )
                    .accessibilityElement(children: .combine)
                    .accessibilityLabel("\(P.title(for: step)), \(stepState.accessibilityLabel)")
                }
            }
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 10)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background {
            QuantapChromeFill(cornerRadius: QuantapChrome.Radius.setupBlock)
        }
        .accessibilityElement(children: .contain)
        .accessibilityLabel(P.title)
    }
}

struct SettingsLiveFacts: Equatable, Sendable {
    var musicLabel: String?
    var tapLabel: String?
    var wireLabel: String
    var handoffLabel: String
    var always24: Bool
    var always32: Bool
    var useTrackSampleRateHistory: Bool
    var dspEnabled: Bool
    var dspMultiplierLabel: String
    var volumeModeLabel: String
    var volumePercent: Int
    var dacName: String?
    var dacUID: String?
    var outputModeLabel: String
    var remoteProfileKey: String?
    var hasTrackIdentity: Bool
}

enum FirstRunChecklist {
    static let title = "First Listen"

    static func state(for step: FirstRunStep, facts: FirstRunFacts) -> FirstRunStepState {
        if facts.isPreview || facts.isStreaming { return .done }
        switch step {
        case .loopbackDriver:
            return facts.hasLoopbackDriver ? .done : .todo
        case .systemDefaultLoopback:
            if !facts.hasLoopbackDriver { return .todo }
            return facts.systemOutputIsLoopback ? .done : .todo
        case .microphone:
            switch facts.mic {
            case .granted: return .done
            case .undetermined: return .waiting
            case .denied: return .blocked
            }
        case .musicOpen:
            return facts.musicRunning ? .done : .todo
        case .systemAudioAllow:
            if !facts.usesProcessTap { return .done }
            if facts.tccMinted { return .done }
            if facts.tapInstalled { return .waiting }
            return .todo
        case .outputArmed:
            return facts.canStart ? .done : .todo
        }
    }

    static func isComplete(_ facts: FirstRunFacts) -> Bool {
        facts.isPreview || facts.isStreaming || FirstRunStep.allCases.allSatisfy { state(for: $0, facts: facts) == .done }
    }

    static func shows(_ facts: FirstRunFacts) -> Bool {
        !isComplete(facts)
    }

    static func nextIncomplete(_ facts: FirstRunFacts) -> FirstRunStep? {
        if isComplete(facts) { return nil }
        return FirstRunStep.allCases.first { state(for: $0, facts: facts) != .done }
    }

    static func title(for step: FirstRunStep) -> String {
        switch step {
        case .loopbackDriver: "Install a 2-channel loopback driver"
        case .systemDefaultLoopback: "Set System Default output to that loopback"
        case .microphone: "Allow Microphone once"
        case .musicOpen: "Open Apple Music"
        case .systemAudioAllow: "Allow System Audio Recording once (Start)"
        case .outputArmed: "Arm Local DAC or a renderer"
        }
    }

    static func help(for step: FirstRunStep, state: FirstRunStepState) -> String {
        switch (step, state) {
        case (.loopbackDriver, _):
            "Music needs a 2-channel loopback mix dump (for example BlackHole 2ch). Speakers as System Default snap to 48 kHz."
        case (.systemDefaultLoopback, _):
            "System Settings → Sound → Output must be the loopback. Quantap restores the previous Default on quit."
        case (.microphone, .blocked):
            "System Settings → Privacy & Security → Microphone → Quantap. A denied grant blocks Local DAC AUHAL."
        case (.microphone, .waiting):
            "macOS prompts on first Local DAC pin. Allow once while idle — skip and rate changes must not mint again."
        case (.microphone, _):
            "Local DAC AUHAL needs Microphone. Allow once; do not remint on Start/Stop or volume."
        case (.musicOpen, _):
            "Playing is playerInfo — Quantap does not tell Music. Open Music so Source capture has a Music PID."
        case (.systemAudioAllow, .waiting):
            "tccd prompts on the first Start of the Source aggregate, not Create. Allow once; never Destroy+Create or second Start to “fix” a sheet."
        case (.systemAudioAllow, _):
            "System Audio Recording (not Screen Recording). First Start mints the client — Allow once while Quantap is idle if you can."
        case (.outputArmed, _):
            "Pick Local DAC, Local renderer, or Remote renderer so Start can open ingest."
        }
    }

    static func summaryLine(_ facts: FirstRunFacts) -> String? {
        guard shows(facts), let next = nextIncomplete(facts) else { return nil }
        let done = FirstRunStep.allCases.filter { state(for: $0, facts: facts) == .done }.count
        return "\(done)/\(FirstRunStep.allCases.count) — next: \(title(for: next))"
    }

    static func listenHover(_ facts: FirstRunFacts, streaming: Bool) -> String? {
        if streaming { return nil }
        guard let next = nextIncomplete(facts) else { return nil }
        return help(for: next, state: state(for: next, facts: facts))
    }
}
