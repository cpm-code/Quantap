import Foundation

enum MenuBarStatus: Equatable, Sendable {
    enum Grid: String, Equatable, Sendable, CaseIterable {
        case idle
        case confirming
        case silent
        case holding
        case held
        case offUnitDyadic
        case bitPerfect

        var tone: CaptureChrome.Tone {
            switch self {
            case .holding, .held: .yellow
            case .offUnitDyadic: .orange
            case .bitPerfect: .green
            case .idle, .confirming, .silent: .gray
            }
        }

        var label: String {
            switch self {
            case .idle: "Grid idle"
            case .confirming: "Grid proving"
            case .silent: "Grid silent"
            case .holding: LocalDACHoldCause.mixHuntWait.menuBarLabel
            case .held: LocalDACHoldCause.waitExpired.menuBarLabel
            case .offUnitDyadic: "Not bit-perfect"
            case .bitPerfect: "Grid bit-perfect"
            }
        }

        func label(holdCause: LocalDACHoldCause) -> String {
            switch self {
            case .holding, .held:
                holdCause.isHolding ? holdCause.menuBarLabel : label
            default:
                label
            }
        }
    }

    enum Rate: String, Equatable, Sendable, CaseIterable {
        case unknown
        case capable
        case incapable

        var tone: CaptureChrome.Tone {
            switch self {
            case .capable: .green
            case .incapable: .blue
            case .unknown: .gray
            }
        }

        func label(sampleRate: Double) -> String {
            let live = sampleRate.isFinite && sampleRate >= StreamFormat.minRate
            let painted = live ? StreamFormat.rateLabel(for: sampleRate) : ""
            switch self {
            case .capable:
                return live && !painted.isEmpty ? "Renderer \(painted)" : "Renderer can take this rate"
            case .incapable:
                return live && !painted.isEmpty ? "Renderer has no \(painted)" : "Renderer cannot take this rate"
            case .unknown:
                return "Renderer rate unknown"
            }
        }
    }

    enum Client: String, Equatable, Sendable, CaseIterable {
        case idle
        case integer
        case float

        var tone: CaptureChrome.Tone {
            switch self {
            case .integer: .green
            case .float: .orange
            case .idle: .gray
            }
        }

        var label: String {
            switch self {
            case .integer: "DAC integer"
            case .float: "DAC float"
            case .idle: "DAC client idle"
            }
        }

        static func from(_ kind: DACHALClientKind, integerDeclined: Bool) -> Client {
            policyFromCode(
                quantap_capture_menu_client(
                    kind.isInteger ? 1 : 0,
                    kind.isIdle ? 1 : 0,
                    integerDeclined ? 1 : 0
                ),
                unknown: .float
            )
        }
    }

    static func grid(
        streaming: Bool,
        holdCause: LocalDACHoldCause,
        silent: Bool,
        modified24: Bool,
        slidingOn: Bool,
        scrubProving: Bool = false
    ) -> Grid {
        policyFromCode(
            quantap_capture_menu_grid(
                streaming ? 1 : 0,
                policyCode(holdCause),
                silent ? 1 : 0,
                modified24 ? 1 : 0,
                slidingOn ? 1 : 0,
                scrubProving ? 1 : 0
            ),
            unknown: .idle
        )
    }

    static func rate(sampleRate: Double, caps: RendererCapabilities) -> Rate {
        policyFromCode(
            quantap_capture_menu_rate(
                sampleRate,
                StreamFormat.minRate,
                caps.noSharedModes ? 1 : 0,
                caps.pcmRateOpen ? 1 : 0,
                caps.isUnknown ? 1 : 0,
                caps.containsRate(sampleRate) ? 1 : 0,
                (!caps.rates.isEmpty || !caps.modes.isEmpty) ? 1 : 0
            ),
            unknown: .unknown
        )
    }

    static func accessibilityLabel(
        grid: Grid,
        rate: Rate,
        sampleRate: Double,
        client: Client = .idle,
        holdCause: LocalDACHoldCause = .none
    ) -> String {
        "\(grid.label(holdCause: holdCause)). \(rate.label(sampleRate: sampleRate)). \(client.label)"
    }

    static func allGreen(grid: Grid, rate: Rate, client: Client) -> Bool {
        grid.tone == .green && rate.tone == .green && client.tone == .green
    }
}

enum ReclockPhase: Equatable, Sendable, CaseIterable {
    case matching
    case reclocking
    case pipeRebuild
    case ready

    var gateCode: Int32 {
        switch self {
        case .matching: Int32(quantapReclockMatching)
        case .reclocking: Int32(quantapReclockReclocking)
        case .pipeRebuild: Int32(quantapReclockPipeRebuild)
        case .ready: Int32(quantapReclockReady)
        }
    }

    init(gateCode: Int32) {
        switch gateCode {
        case Int32(quantapReclockReclocking): self = .reclocking
        case Int32(quantapReclockPipeRebuild): self = .pipeRebuild
        case Int32(quantapReclockReady): self = .ready
        default: self = .matching
        }
    }

    static func beginPipeRebuild(current: ReclockPhase) -> ReclockPhase {
        ReclockPhase(gateCode: quantap_reclock_begin_phase(current.gateCode))
    }

    var mutesDigitalGain: Bool {
        quantap_reclock_mutes_gain(gateCode) != 0
    }
}

enum LocalDACHoldCause: String, Equatable, Sendable, CaseIterable {
    case none
    case mixHuntWait
    case startHog
    case waitExpired
    case keepProve

    init(cCode: Int32) {
        self = policyFromCode(cCode, unknown: .none)
    }

    var isHolding: Bool {
        quantap_local_dac_hold_is_holding(policyCode(self)) != 0
    }

    var tapCardLabel: String? {
        switch self {
        case .none: nil
        case .waitExpired: "Held"
        case .mixHuntWait, .startHog, .keepProve: "Waiting for Source"
        }
    }

    var qualityHelp: String? {
        switch self {
        case .none:
            nil
        case .mixHuntWait:
            "Local DAC muted while matching the Source sample rate to the track."
        case .startHog:
            "Local DAC muted while the Source clock stabilizes after Start."
        case .waitExpired:
            "Local DAC stayed muted because the Source rate never locked. Restart capture or skip to the next track."
        case .keepProve:
            "Local DAC muted — proving next track still matches the locked Source rate. Wrong rate never reaches the DAC."
        }
    }

    var menuBarLabel: String {
        switch self {
        case .none:
            "Grid idle"
        case .mixHuntWait:
            "Waiting for Source — silent until Source matches the file"
        case .startHog:
            "Waiting for Source — Source still settling after Start"
        case .waitExpired:
            "Local DAC held — Source never matched; Stop/Start ingest or skip"
        case .keepProve:
            "Waiting for Source — proving next track rate before unmute"
        }
    }

    var playReason: String {
        switch self {
        case .none:
            ""
        case .mixHuntWait:
            "Local DAC is holding until Source matches the file — wait, then Play."
        case .startHog:
            "Local DAC is paused while the Source clock stabilizes after Start — wait a moment, then Play."
        case .waitExpired:
            "Local DAC stayed muted because the Source rate never locked. Restart capture or skip, then Play."
        case .keepProve:
            "Local DAC is holding while proving the next track still matches — wait, then Play."
        }
    }
}

enum TapPCMTraceWaiting: Equatable, Sendable, CaseIterable {
    case paused
    case tapZeros
    case waitingPCM
    case sourceFailed
    case sourceNotInstalled

    static func resolve(tapSilent: Bool, musicPlaying: Bool, state: CaptureState) -> Self {
        policyFromCode(
            quantap_capture_trace_waiting_resolve(
                tapSilent ? 1 : 0,
                musicPlaying ? 1 : 0,
                policyCode(CaptureChrome.stateKind(state))
            ),
            unknown: .waitingPCM
        )
    }

    static func line(tapSilent: Bool, musicPlaying: Bool, state: CaptureState) -> String {
        let kind = resolve(tapSilent: tapSilent, musicPlaying: musicPlaying, state: state)
        let failed: String = if case .failed(let message) = state {
            message
        } else {
            ""
        }
        return kind.line(failedMessage: failed)
    }

    func line(failedMessage: String = "") -> String {
        switch self {
        case .paused:
            return "Source paused — play Music"
        case .tapZeros:
            return "Source silent (digital zeros) — Music is playing with digital-zero PCM"
        case .waitingPCM:
            return "Waiting for Source PCM…"
        case .sourceFailed:
            let trimmed = failedMessage.trimmingCharacters(in: .whitespacesAndNewlines)
            return trimmed.isEmpty ? "Source failed" : "Source failed — \(trimmed)"
        case .sourceNotInstalled:
            return "Source not installed — open Music"
        }
    }
}
