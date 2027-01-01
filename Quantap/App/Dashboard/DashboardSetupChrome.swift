import SwiftUI

enum SetupWindowChrome {
    static func title(for section: SetupWindowSection) -> String {
        switch section {
        case .firstListen: FirstRunChecklist.title
        case .liveChain: LiveChainHealthChecklist.title
        case .settingsOverview: loc("Settings")
        case .logging: loc("Logging")
        case .liveValues: loc("Live")
        case .clearActions: loc("Reset & Forget")
        }
    }

    static func shows(
        _ section: SetupWindowSection,
        firstRunFacts: @autoclosure () -> FirstRunFacts,
        firstRunDismissed: @autoclosure () -> Bool,
        liveChainFacts: @autoclosure () -> LiveChainHealthFacts
    ) -> Bool {
        switch section {
        case .firstListen: FirstRunChrome.shows(.setupWindowChecklist, facts: firstRunFacts(), dismissed: firstRunDismissed())
        case .liveChain: LiveChainChrome.shows(.setupWindowChecklist, facts: liveChainFacts())
        case .settingsOverview, .logging, .liveValues, .clearActions: true
        }
    }
}

enum SetupLiveOverview {
    static func rows(_ facts: SetupLiveFacts) -> [(String, String)] {
        [
            (loc("Music"), facts.musicLabel),
            (loc("Source"), facts.tapLabel),
            (loc("Pipe"), facts.pipeLabel),
            (loc("DSP"), facts.dspLabel),
            (loc("Volume"), facts.volumeLabel),
            (loc("Output"), facts.outputModeLabel),
            (loc("Destination"), facts.destinationLabel),
            (loc("Loopback"), facts.loopbackLabel),
            (loc("Search order"), facts.huntOrderLabel),
            (loc("Streaming"), facts.streaming ? loc("On") : loc("Off")),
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
    static let neverClearTitle = loc("Never cleared here")
    static let neverClearCaption =
        loc("Capture device IDs, network renderer IDs, macOS permissions, and saved diagnostic logs.")
}

enum SetupAudioEngineChrome {
    static func workgroupTitle(showsDAC: Bool) -> String {
        showsDAC ? loc("Join DAC audio workgroup") : loc("Join output audio workgroup")
    }

    static func workgroupHelp(showsDAC: Bool) -> String {
        if showsDAC {
            return loc("Joins DSP worker threads to the Local DAC's CoreAudio workgroup so macOS keeps performance cores active even when Quantap is offscreen.")
        }
        return loc("The Local DAC is not in the path. This join stays idle until a Local DAC or monitor is armed.")
    }
}

enum SetupClearChrome {
    static let useHistoryTitle = loc("Use track sample-rate history")
    static let useHistoryHelp =
        loc("Remember each track's confirmed sample rate so future plays lock faster. When off, sample-rate detection always starts at 44.1 kHz. Off by default.")
    static let useHistoryLiveLabel = loc("Track-rate history")
    static let useHistoryDefault = TrackRateRace.historyEnabledDefault
    static let useAlbumBadgeTitle = loc("Hint hunt from album-page badges")
    static let useAlbumBadgeHelp =
        loc("When on, a public album-page Lossless or Hi-Res Lossless badge starts the grid hunt from those rates. The badge is a hint only. If those rates do not lock, or the lookup fails, the full hunt still runs. Default on.")
    static let useAlbumBadgeDefault = AlbumBadgeLookup.enabledDefault
    static let huntOrderTitle = loc("Sample-rate search order")
    static let huntOrderHelp =
        loc("Order in which Quantap tries sample rates when a track's rate is unknown. Default: 44.1 → 48 → 88.2 → 96 → 176.4 → 192 kHz.")
    static let huntOrderCustomTitle = loc("Custom search order")
    static let huntOrderCustomHelp =
        loc("Reorder the six sample rates with the arrows. Applies on the next track or rate change.")
    static let huntOrderResetTitle = loc("Reset to default order")
    static let huntOrderResetHelp =
        loc("Restore the default order: 44.1 → 48 → 88.2 → 96 → 176.4 → 192 kHz.")
    static let srcClearOutTitle = loc("Rate-lock timing")
    static let srcClearOutHelp =
        loc("Timing thresholds per sample-rate family (in 2048-frame audio blocks): silence wait before trying the next rate, clean blocks required to lock, tolerance for brief glitches, and track-change wait when audio never goes silent. Changes apply immediately.")

    static func title(for action: SetupClearAction) -> String {
        switch action {
        case .resetListeningDefaults: loc("Reset to defaults")
        case .forgetThisDAC: loc("Forget this DAC")
        case .forgetAllDACs: loc("Forget all DACs")
        case .clearTrackSampleRateHistory:
            SettingsManager.title(for: .clearTrackSampleRateHistory)
        case .clearCurrentTrackSampleRate:
            SettingsManager.title(for: .clearCurrentTrackSampleRate)
        }
    }

    static func help(for action: SetupClearAction) -> String {
        switch action {
        case .resetListeningDefaults:
            loc("Resets DSP, bit-depth, volume, and interface settings to defaults. Keeps audio permissions and capture setup intact.")
        case .forgetThisDAC:
            loc("Forgets saved format and volume settings for the selected Local DAC.")
        case .forgetAllDACs:
            loc("Forgets saved format and volume settings for all Local DACs.")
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

extension LiveChainHealthChecklist: SetupChecklistPolicy {
    typealias Step = LiveChainHealthStep
    typealias Facts = LiveChainHealthFacts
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
                    .accessibilityLabel(loc("\(P.title(for: step, facts: facts)), \(stepState.accessibilityLabel)"))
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
    static let title = loc("First Listen")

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
        case .loopbackDriver: loc("Install a 2-channel loopback driver")
        case .systemDefaultLoopback: loc("Set System Default output to that loopback")
        case .microphone: loc("Allow Microphone once")
        case .musicOpen: loc("Open Apple Music")
        case .systemAudioAllow: loc("Allow System Audio Recording once (Start)")
        case .outputArmed: loc("Arm a Local DAC")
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
            loc("Apple Music needs a 2-channel virtual loopback device (such as BlackHole 2ch) as System Default; built-in speakers lock to 48 kHz.")
        case (.systemDefaultLoopback, _):
            loc("System Settings → Sound → Output must be the loopback. Quantap restores the previous Default on quit.")
        case (.microphone, .blocked):
            facts.usesLocalDAC
                ? loc("System Settings → Privacy & Security → Microphone → Quantap. Denying this blocks direct Local DAC output.")
                : loc("System Settings → Privacy & Security → Microphone → Quantap.")
        case (.microphone, .waiting):
            facts.usesLocalDAC
                ? loc("macOS asks for Microphone access the first time you select a Local DAC. Click Allow once.")
                : loc("macOS may ask for Microphone access. Click Allow once.")
        case (.microphone, _):
            facts.usesLocalDAC
                ? loc("Direct Local DAC output requires Microphone permission. Allow it once when prompted.")
                : loc("Allow Microphone permission once when prompted.")
        case (.musicOpen, _):
            loc("Open Apple Music so Quantap can detect active playback and track sample rate.")
        case (.systemAudioAllow, .waiting):
            loc("macOS prompts for System Audio Recording on the first Start. Click Allow once.")
        case (.systemAudioAllow, _):
            loc("Enable Quantap in System Settings → Privacy & Security → Screen & System Audio Recording → System Audio Recording Only.")
        case (.outputArmed, _):
            outputArmedHelp(facts)
        }
    }

    static func summaryLine(_ facts: FirstRunFacts) -> String? {
        guard shows(facts), let next = nextIncomplete(facts) else { return nil }
        let done = FirstRunStep.allCases.filter { state(for: $0, facts: facts) == .done }.count
        return loc("\(done)/\(FirstRunStep.allCases.count) — next: \(title(for: next, facts: facts))")
    }

    static func listenHover(_ facts: FirstRunFacts, streaming: Bool) -> String? {
        if streaming { return nil }
        guard let next = nextIncomplete(facts) else { return nil }
        return help(for: next, state: state(for: next, facts: facts), facts: facts)
    }

    static func outputArmedTitle(_ facts: FirstRunFacts) -> String {
        if facts.remoteMode {
            return facts.usesLocalDAC
                ? loc("Pick a remote renderer and arm the Local DAC monitor")
                : loc("Pick a remote renderer")
        }
        if facts.usesLocalRenderer { return loc("Arm the Local renderer") }
        return loc("Arm a Local DAC")
    }

    static func outputArmedHelp(_ facts: FirstRunFacts) -> String {
        if facts.remoteMode {
            return facts.usesLocalDAC
                ? loc("Pick a remote renderer and arm the Local DAC monitor so Start can begin streaming.")
                : loc("Pick a remote renderer so Start can begin streaming.")
        }
        if facts.usesLocalRenderer {
            return loc("Arm the Local renderer so Start can begin streaming.")
        }
        return loc("Pick a Local DAC so Start can begin streaming.")
    }
}

enum SetupSettingsTab: String, CaseIterable, Identifiable, Sendable {
    case checklist
    case general
    case profiles
    case capture
    case logging
    case reset

    var id: String {
        rawValue
    }

    var title: String {
        switch self {
        case .checklist: loc("Checklist")
        case .general: loc("General")
        case .profiles: loc("Profiles")
        case .capture: loc("Capture")
        case .logging: loc("Logging")
        case .reset: loc("Reset")
        }
    }

    var systemImage: String {
        switch self {
        case .checklist: "checkmark.shield"
        case .general: "gearshape"
        case .profiles: DashboardSymbol.profiles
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

        var title: String {
            switch self {
            case .music: loc("Apple Music")
            case .route: loc("Audio Route")
            }
        }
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
            return Item(id: "lossless", group: .music, title: loc("Lossless audio"), detail: loc("Off"), status: .warn, hint: loc("Turn on Lossless in Music → Settings → Playback."))
        }
        if snapshot?.streamQuality == .highQuality {
            return Item(id: "lossless", group: .music, title: loc("Lossless audio"), detail: loc("High Quality AAC"), status: .warn, hint: loc("Set Streaming quality to Lossless or Hi-Res Lossless."))
        }
        if snapshot?.losslessEnabled == true {
            let q = snapshot?.streamQuality == .hiResLossless ? loc("Hi-Res Lossless") : loc("Lossless")
            return Item(id: "lossless", group: .music, title: loc("Lossless audio"), detail: q, status: .pass, hint: nil)
        }
        return Item(id: "lossless", group: .music, title: loc("Lossless audio"), detail: loc("Unknown"), status: .unverified, hint: loc("Open Music → Settings → Playback to confirm Lossless is on."))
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
                ? Item(id: id, group: .music, title: title, detail: loc("On"), status: .warn, hint: warnHint)
                : Item(id: id, group: .music, title: title, detail: loc("Off"), status: .pass, hint: nil)
        }
        return Item(id: id, group: .music, title: title, detail: loc("Unknown"), status: .unverified, hint: unverifiedHint)
    }

    private static func musicPlaybackItems(from snapshot: MusicPlaybackSnapshot?) -> [Item] {
        let atmosItem = switch snapshot?.atmos {
        case .off:
            Item(id: "atmos", group: .music, title: loc("Dolby Atmos"), detail: loc("Off"), status: .pass, hint: nil)
        case let mode?:
            Item(id: "atmos", group: .music, title: loc("Dolby Atmos"), detail: mode.label, status: .warn, hint: loc("Set Dolby Atmos to Off in Music → Settings → Playback."))
        case nil:
            Item(id: "atmos", group: .music, title: loc("Dolby Atmos"), detail: loc("Unknown"), status: .unverified, hint: loc("Open Music → Settings → Playback to confirm Dolby Atmos is Off."))
        }
        let eqItem = switch snapshot?.eqEnabled {
        case false:
            Item(id: "eq", group: .music, title: loc("Equalizer (EQ)"), detail: loc("Off"), status: .pass, hint: nil)
        case true:
            Item(id: "eq", group: .music, title: loc("Equalizer (EQ)"), detail: loc("On"), status: .warn, hint: loc("Turn off EQ in Music → Window → Equalizer (quit and reopen Music if it still shows On)."))
        case nil:
            Item(id: "eq", group: .music, title: loc("Equalizer (EQ)"), detail: loc("Unverified"), status: .unverified, hint: loc("Allow Automation (System Settings → Privacy & Security → Automation → Quantap → Music) or confirm EQ is off in Music → Window → Equalizer."))
        }
        let volumeItem = switch snapshot?.soundVolume {
        case 100:
            Item(id: "volume", group: .music, title: loc("Apple Music volume"), detail: "100%", status: .pass, hint: nil)
        case let vol?:
            Item(id: "volume", group: .music, title: loc("Apple Music volume"), detail: "\(vol)%", status: .warn, hint: loc("Set Apple Music volume to 100% (Quantap sets this automatically on Start when isolated)."))
        case nil:
            Item(id: "volume", group: .music, title: loc("Apple Music volume"), detail: loc("Unverified"), status: .unverified, hint: loc("Allow Automation (System Settings → Privacy & Security → Automation → Quantap → Music) or confirm Apple Music's slider is at 100%."))
        }
        return [
            losslessItem(from: snapshot),
            atmosItem,
            offFlagItem(
                id: "soundCheck",
                title: loc("Sound Check"),
                flag: snapshot?.soundCheck,
                warnHint: loc("Turn off Sound Check in Music → Settings → Playback."),
                unverifiedHint: loc("Open Music → Settings → Playback to confirm Sound Check is Off.")
            ),
            offFlagItem(
                id: "soundEnhancer",
                title: loc("Sound Enhancer"),
                flag: snapshot?.soundEnhancer,
                warnHint: loc("Turn off Sound Enhancer in Music → Settings → Playback."),
                unverifiedHint: loc("Open Music → Settings → Playback to confirm Sound Enhancer is Off.")
            ),
            offFlagItem(
                id: "transitions",
                title: loc("Song Transitions"),
                flag: snapshot?.transitions,
                warnHint: loc("Turn off Crossfade / AutoMix in Music → Settings → Playback."),
                unverifiedHint: loc("Open Music → Settings → Playback to confirm Song Transitions are Off.")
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
            Item(id: "loopback", group: .route, title: loc("Mix loopback"), detail: loopback, status: .pass, hint: nil)
        } else {
            Item(id: "loopback", group: .route, title: loc("Mix loopback"), detail: loc("None"), status: .warn, hint: loc("Install and select BlackHole 2ch as the Mix device."))
        }
        let output = OutputSinkChrome.named(outputName)
        let outputItem = if outputMatchesLoopback {
            Item(id: "output", group: .route, title: loc("Output"), detail: loc("Same as loopback"), status: .warn, hint: loc("Pick a different output from the loopback device."))
        } else if let output {
            Item(id: "output", group: .route, title: loc("Output"), detail: output, status: .pass, hint: nil)
        } else {
            Item(id: "output", group: .route, title: loc("Output"), detail: loc("None"), status: .warn, hint: loc("Arm the output Quantap should play to."))
        }
        return [loopbackItem, outputItem]
    }

    private static func summarize(items: [Item]) -> Summary {
        let warnCount = items.filter { $0.status == .warn }.count
        let unverifiedCount = items.filter { $0.status == .unverified }.count
        if warnCount > 0 {
            let title = warnCount == 1
                ? loc("1 setting needs attention")
                : loc("\(warnCount) settings need attention")
            return Summary(
                items: items,
                status: .warn,
                title: title,
                subtitle: loc("Fix the highlighted items for bit-perfect playback.")
            )
        }
        if unverifiedCount > 0 {
            let needsAutomation = items.contains { ($0.id == "eq" || $0.id == "volume") && $0.status == .unverified }
            let subtitle = needsAutomation
                ? loc("Allow Automation (System Settings → Privacy & Security → Automation → Quantap → Music) or verify unverified items manually.")
                : loc("Open Music → Settings → Playback to verify the remaining items manually.")
            return Summary(
                items: items,
                status: .unverified,
                title: loc("All readable settings clear (\(unverifiedCount) unverified)"),
                subtitle: subtitle
            )
        }
        return Summary(
            items: items,
            status: .pass,
            title: loc("All good — ready for bit-perfect playback"),
            subtitle: loc("Apple Music and audio routing are clear for bit-perfect Source capture.")
        )
    }
}

enum QuantapPasteboard {
    static func copy(_ text: String) {
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(text, forType: .string)
    }
}
