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

    static func shows(
        _ section: SetupWindowSection,
        firstRunFacts: @autoclosure () -> FirstRunFacts,
        firstRunDismissed: @autoclosure () -> Bool,
        liveChainFacts: @autoclosure () -> LiveChainBoringFacts
    ) -> Bool {
        switch section {
        case .firstListen: FirstRunChrome.shows(.setupWindowChecklist, facts: firstRunFacts(), dismissed: firstRunDismissed())
        case .liveChain: LiveChainChrome.shows(.setupWindowChecklist, facts: liveChainFacts())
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
            ("Output", facts.outputModeLabel),
            ("Destination", facts.destinationLabel),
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
    var destinationLabel: String
    var outputModeLabel: String
    var loopbackLabel: String
    var huntOrderLabel: String
    var streaming: Bool
}

enum SetupSettingsOverview {
    static let neverClearTitle = "Never cleared here"
    static let neverClearCaption =
        "Source-capture UUID / aggregate UID, UPnP UUIDs, Allow-once OS grants, diagnostic case files."
}

enum SetupAudioEngineChrome {
    static func workgroupTitle(showsDAC: Bool) -> String {
        showsDAC ? "Join DAC audio workgroup" : "Join output audio workgroup"
    }

    static func workgroupHelp(showsDAC: Bool) -> String {
        if showsDAC {
            return "Joins DSP worker threads to the Local DAC's CoreAudio workgroup so macOS keeps performance cores active even when Quantap is offscreen."
        }
        return "The Local DAC is not in the path. This join stays idle until a Local DAC or monitor is armed."
    }
}

enum SetupClearChrome {
    static let useHistoryTitle = "Use track sample-rate history"
    static let useHistoryHelp =
        "When on, grid hunt parks from remembered hunt-order rates and locks write back to track-rate.sqlite. When off, parks cold at 44.1 like an empty DB; forget and clear still work. Default off."
    static let useHistoryLiveLabel = "Track-rate history"
    static let useHistoryDefault = TrackRateRace.historyEnabledDefault
    static let useAlbumBadgeTitle = "Hint hunt from album-page badges"
    static let useAlbumBadgeHelp =
        "When on, a public album-page Lossless or Hi-Res Lossless badge starts the grid hunt from those rates. The badge is a hint only. If those rates do not lock, or the lookup fails, the full hunt still runs. Default on."
    static let useAlbumBadgeDefault = AlbumBadgeLookup.enabledDefault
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
        hasMonitorUID: Bool,
        hasTrackIdentity: Bool
    ) -> Bool {
        switch action {
        case .resetListeningDefaults, .forgetAllDACs, .clearTrackSampleRateHistory: true
        case .forgetThisDAC: hasMonitorUID
        case .clearCurrentTrackSampleRate: hasTrackIdentity
        }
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
    static func title(for step: Step, facts: Facts) -> String
    static func help(for step: Step, state: FirstRunStepState, facts: Facts) -> String
}

extension SetupChecklistPolicy {
    static func title(for step: Step, facts: Facts) -> String {
        title(for: step)
    }

    static func help(for step: Step, state: FirstRunStepState, facts: Facts) -> String {
        help(for: step, state: state)
    }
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
                        Text(P.title(for: step, facts: facts))
                            .font(.caption)
                            .foregroundStyle(stepState == .done ? .secondary : .primary)
                    }
                    .infoHover(
                        P.help(for: step, state: stepState, facts: facts),
                        title: P.title(for: step, facts: facts)
                    )
                    .accessibilityElement(children: .combine)
                    .accessibilityLabel("\(P.title(for: step, facts: facts)), \(stepState.accessibilityLabel)")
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
        case .outputArmed: "Arm a Local DAC"
        }
    }

    static func title(for step: FirstRunStep, facts: FirstRunFacts) -> String {
        step == .outputArmed ? outputArmedTitle(facts) : title(for: step)
    }

    static func help(for step: FirstRunStep, state: FirstRunStepState) -> String {
        help(
            for: step,
            state: state,
            facts: FirstRunFacts(
                hasLoopbackDriver: false,
                systemOutputIsLoopback: false,
                mic: .undetermined,
                musicRunning: false,
                tccMinted: false,
                tapInstalled: false,
                canStart: false,
                isStreaming: false,
                usesProcessTap: true,
                isPreview: false
            )
        )
    }

    static func help(for step: FirstRunStep, state: FirstRunStepState, facts: FirstRunFacts) -> String {
        switch (step, state) {
        case (.loopbackDriver, _):
            "Music needs a 2-channel loopback mix dump (for example BlackHole 2ch). Speakers as System Default snap to 48 kHz."
        case (.systemDefaultLoopback, _):
            "System Settings → Sound → Output must be the loopback. Quantap restores the previous Default on quit."
        case (.microphone, .blocked):
            facts.usesLocalDAC
                ? "System Settings → Privacy & Security → Microphone → Quantap. A denied grant blocks Local DAC AUHAL."
                : "System Settings → Privacy & Security → Microphone → Quantap."
        case (.microphone, .waiting):
            facts.usesLocalDAC
                ? "macOS prompts on first Local DAC pin. Allow once while idle — skip and rate changes must not mint again."
                : "macOS may prompt for Microphone. Allow once while idle — skip and rate changes must not mint again."
        case (.microphone, _):
            facts.usesLocalDAC
                ? "Local DAC AUHAL needs Microphone. Allow once; do not remint on Start/Stop or volume."
                : "Allow Microphone once; do not remint on Start/Stop or volume."
        case (.musicOpen, _):
            "Open Apple Music so Quantap can detect active playback and track sample rate."
        case (.systemAudioAllow, .waiting):
            "macOS prompts for System Audio Recording on the first Start. Click Allow once."
        case (.systemAudioAllow, _):
            "Enable Quantap in System Settings → Privacy & Security → Screen & System Audio Recording → System Audio Recording Only."
        case (.outputArmed, _):
            outputArmedHelp(facts)
        }
    }

    static func summaryLine(_ facts: FirstRunFacts) -> String? {
        guard shows(facts), let next = nextIncomplete(facts) else { return nil }
        let done = FirstRunStep.allCases.filter { state(for: $0, facts: facts) == .done }.count
        return "\(done)/\(FirstRunStep.allCases.count) — next: \(title(for: next, facts: facts))"
    }

    static func listenHover(_ facts: FirstRunFacts, streaming: Bool) -> String? {
        if streaming { return nil }
        guard let next = nextIncomplete(facts) else { return nil }
        return help(for: next, state: state(for: next, facts: facts), facts: facts)
    }

    static func outputArmedTitle(_ facts: FirstRunFacts) -> String {
        if facts.remoteMode {
            return facts.usesLocalDAC
                ? "Pick a remote renderer and arm the Local DAC monitor"
                : "Pick a remote renderer"
        }
        if facts.usesLocalRenderer { return "Arm the Local renderer" }
        return "Arm a Local DAC"
    }

    static func outputArmedHelp(_ facts: FirstRunFacts) -> String {
        if facts.remoteMode {
            return facts.usesLocalDAC
                ? "Pick a remote renderer and arm the Local DAC monitor so Start can open ingest."
                : "Pick a remote renderer so Start can open ingest."
        }
        if facts.usesLocalRenderer {
            return "Arm the Local renderer so Start can open ingest."
        }
        return "Pick a Local DAC so Start can open ingest."
    }
}

enum SetupSettingsTab: String, CaseIterable, Identifiable, Sendable {
    case checklist
    case general
    case capture
    case logging
    case reset

    var id: String {
        rawValue
    }

    var title: String {
        switch self {
        case .checklist: "Checklist"
        case .general: "General"
        case .capture: "Capture"
        case .logging: "Logging"
        case .reset: "Reset"
        }
    }

    var systemImage: String {
        switch self {
        case .checklist: "checkmark.shield"
        case .general: "gearshape"
        case .capture: "waveform"
        case .logging: "doc.text.magnifyingglass"
        case .reset: "arrow.counterclockwise"
        }
    }
}

enum BitPerfectChecklist {
    enum Status: Equatable, Sendable {
        case pass
        case warn
        case unverified
    }

    enum Group: String, CaseIterable, Sendable {
        case music = "Apple Music"
        case route = "Audio Route"
    }

    struct Item: Identifiable, Equatable, Sendable {
        var id: String
        var group: Group
        var title: String
        var detail: String
        var status: Status
        var hint: String?
    }

    struct Summary: Equatable, Sendable {
        var items: [Item]
        var status: Status
        var title: String
        var subtitle: String
    }

    static func evaluate(
        snapshot: MusicPlaybackSnapshot?,
        loopbackName: String,
        outputName: String,
        outputMatchesLoopback: Bool
    ) -> Summary {
        let items = musicPlaybackItems(from: snapshot)
            + routeItems(
                loopbackName: loopbackName,
                outputName: outputName,
                outputMatchesLoopback: outputMatchesLoopback
            )
        return summarize(items: items)
    }

    private static func losslessItem(from snapshot: MusicPlaybackSnapshot?) -> Item {
        if snapshot?.losslessEnabled == false {
            return Item(id: "lossless", group: .music, title: "Lossless audio", detail: "Off", status: .warn, hint: "Turn on Lossless in Music → Settings → Playback.")
        }
        if snapshot?.streamQuality == .highQuality {
            return Item(id: "lossless", group: .music, title: "Lossless audio", detail: "High Quality AAC", status: .warn, hint: "Set Streaming quality to Lossless or Hi-Res Lossless.")
        }
        if snapshot?.losslessEnabled == true {
            let q = snapshot?.streamQuality == .hiResLossless ? "Hi-Res Lossless" : "Lossless"
            return Item(id: "lossless", group: .music, title: "Lossless audio", detail: q, status: .pass, hint: nil)
        }
        return Item(id: "lossless", group: .music, title: "Lossless audio", detail: "Unknown", status: .unverified, hint: "Open Music → Settings → Playback to confirm Lossless is on.")
    }

    private static func offFlagItem(
        id: String,
        title: String,
        flag: Bool?,
        warnHint: String,
        unverifiedHint: String
    ) -> Item {
        if let flag {
            return flag
                ? Item(id: id, group: .music, title: title, detail: "On", status: .warn, hint: warnHint)
                : Item(id: id, group: .music, title: title, detail: "Off", status: .pass, hint: nil)
        }
        return Item(id: id, group: .music, title: title, detail: "Unknown", status: .unverified, hint: unverifiedHint)
    }

    private static func musicPlaybackItems(from snapshot: MusicPlaybackSnapshot?) -> [Item] {
        let atmosItem = switch snapshot?.atmos {
        case .off:
            Item(id: "atmos", group: .music, title: "Dolby Atmos", detail: "Off", status: .pass, hint: nil)
        case let mode?:
            Item(id: "atmos", group: .music, title: "Dolby Atmos", detail: mode.label, status: .warn, hint: "Set Dolby Atmos to Off in Music → Settings → Playback.")
        case nil:
            Item(id: "atmos", group: .music, title: "Dolby Atmos", detail: "Unknown", status: .unverified, hint: "Open Music → Settings → Playback to confirm Dolby Atmos is Off.")
        }
        let eqItem = switch snapshot?.eqEnabled {
        case false:
            Item(id: "eq", group: .music, title: "Equalizer (EQ)", detail: "Off", status: .pass, hint: nil)
        case true:
            Item(id: "eq", group: .music, title: "Equalizer (EQ)", detail: "On", status: .warn, hint: "Turn off EQ in Music → Window → Equalizer (quit and reopen Music if it still shows On).")
        case nil:
            Item(id: "eq", group: .music, title: "Equalizer (EQ)", detail: "Unverified", status: .unverified, hint: "Allow Automation (System Settings → Privacy & Security → Automation → Quantap → Music) or confirm EQ is off in Music → Window → Equalizer.")
        }
        let volumeItem = switch snapshot?.soundVolume {
        case 100:
            Item(id: "volume", group: .music, title: "Apple Music volume", detail: "100%", status: .pass, hint: nil)
        case let vol?:
            Item(id: "volume", group: .music, title: "Apple Music volume", detail: "\(vol)%", status: .warn, hint: "Set Apple Music volume to 100% (Quantap sets this automatically on Start when isolated).")
        case nil:
            Item(id: "volume", group: .music, title: "Apple Music volume", detail: "Unverified", status: .unverified, hint: "Allow Automation (System Settings → Privacy & Security → Automation → Quantap → Music) or confirm Apple Music's slider is at 100%.")
        }
        return [
            losslessItem(from: snapshot),
            atmosItem,
            offFlagItem(
                id: "soundCheck",
                title: "Sound Check",
                flag: snapshot?.soundCheck,
                warnHint: "Turn off Sound Check in Music → Settings → Playback.",
                unverifiedHint: "Open Music → Settings → Playback to confirm Sound Check is Off."
            ),
            offFlagItem(
                id: "soundEnhancer",
                title: "Sound Enhancer",
                flag: snapshot?.soundEnhancer,
                warnHint: "Turn off Sound Enhancer in Music → Settings → Playback.",
                unverifiedHint: "Open Music → Settings → Playback to confirm Sound Enhancer is Off."
            ),
            offFlagItem(
                id: "transitions",
                title: "Song Transitions",
                flag: snapshot?.transitions,
                warnHint: "Turn off Crossfade / AutoMix in Music → Settings → Playback.",
                unverifiedHint: "Open Music → Settings → Playback to confirm Song Transitions are Off."
            ),
            eqItem,
            volumeItem,
        ]
    }

    private static func routeItems(
        loopbackName: String,
        outputName: String,
        outputMatchesLoopback: Bool
    ) -> [Item] {
        let loopback = OutputSinkChrome.named(loopbackName)
        let loopbackItem = if let loopback {
            Item(id: "loopback", group: .route, title: "Mix loopback", detail: loopback, status: .pass, hint: nil)
        } else {
            Item(id: "loopback", group: .route, title: "Mix loopback", detail: "None", status: .warn, hint: "Install and select BlackHole 2ch as the Mix device.")
        }
        let output = OutputSinkChrome.named(outputName)
        let outputItem = if outputMatchesLoopback {
            Item(id: "output", group: .route, title: "Output", detail: "Same as loopback", status: .warn, hint: "Pick a different output from the loopback device.")
        } else if let output {
            Item(id: "output", group: .route, title: "Output", detail: output, status: .pass, hint: nil)
        } else {
            Item(id: "output", group: .route, title: "Output", detail: "None", status: .warn, hint: "Arm the output Quantap should play to.")
        }
        return [loopbackItem, outputItem]
    }

    private static func summarize(items: [Item]) -> Summary {
        let warnCount = items.filter { $0.status == .warn }.count
        let unverifiedCount = items.filter { $0.status == .unverified }.count
        if warnCount > 0 {
            let plural = warnCount == 1 ? "" : "s"
            let verb = warnCount == 1 ? "needs" : "need"
            return Summary(
                items: items,
                status: .warn,
                title: "\(warnCount) setting\(plural) \(verb) attention",
                subtitle: "Fix the highlighted items for bit-perfect playback."
            )
        }
        if unverifiedCount > 0 {
            let needsAutomation = items.contains { ($0.id == "eq" || $0.id == "volume") && $0.status == .unverified }
            let subtitle = needsAutomation
                ? "Allow Automation (System Settings → Privacy & Security → Automation → Quantap → Music) or verify unverified items manually."
                : "Open Music → Settings → Playback to verify the remaining items manually."
            return Summary(
                items: items,
                status: .unverified,
                title: "All readable settings clear (\(unverifiedCount) unverified)",
                subtitle: subtitle
            )
        }
        return Summary(
            items: items,
            status: .pass,
            title: "All good — ready for bit-perfect playback",
            subtitle: "Apple Music and audio routing are clear for bit-perfect Source capture."
        )
    }
}

enum QuantapPasteboard {
    static func copy(_ text: String) {
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(text, forType: .string)
    }
}
