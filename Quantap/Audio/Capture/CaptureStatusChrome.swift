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
            policyFromCode(quantap_capture_menu_grid_tone(policyCode(self)), unknown: .gray)
        }

        var label: String {
            if self == .holding || self == .held {
                return (self == .held ? LocalDACHoldCause.waitExpired : .mixHuntWait).menuBarLabel
            }
            let code = switch self {
            case .idle: Int32(quantapCaptureMenuGridIdle)
            case .confirming: Int32(quantapCaptureMenuGridConfirming)
            case .silent: Int32(quantapCaptureMenuGridSilent)
            case .holding, .held: Int32(quantapCaptureMenuGridHolding)
            case .offUnitDyadic: Int32(quantapCaptureMenuGridOffUnitDyadic)
            case .bitPerfect: Int32(quantapCaptureMenuGridBitPerfect)
            }
            return CaptureChromePaint.cString(cap: 48) { buf, cap in
                quantap_capture_menu_grid_label(code, buf, cap)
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
            policyFromCode(quantap_capture_menu_rate_tone(policyCode(self)), unknown: .gray)
        }

        func label(sampleRate: Double) -> String {
            let live = sampleRate >= StreamFormat.minRate
            let painted = live ? StreamFormat.rateLabel(for: sampleRate) : ""
            return painted.withCString { label in
                CaptureChromePaint.cString(cap: 64) { buf, cap in
                    quantap_capture_menu_rate_label(policyCode(self), label, live ? 1 : 0, buf, cap)
                }
            }
        }
    }

    enum Client: String, Equatable, Sendable, CaseIterable {
        case idle
        case integer
        case float

        var tone: CaptureChrome.Tone {
            policyFromCode(quantap_capture_menu_client_tone(policyCode(self)), unknown: .gray)
        }

        var label: String {
            CaptureChromePaint.cString(cap: 32) { buf, cap in
                quantap_capture_menu_client_label(policyCode(self), buf, cap)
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

    fileprivate var paintCode: Int32 {
        switch self {
        case .none: Int32(quantapCaptureHoldNone)
        case .mixHuntWait: Int32(quantapCaptureHoldMixHuntWait)
        case .startHog: Int32(quantapCaptureHoldStartHog)
        case .waitExpired: Int32(quantapCaptureHoldWaitExpired)
        case .keepProve: Int32(quantapCaptureHoldKeepProve)
        }
    }

    init(cCode: Int32) {
        self = policyFromCode(cCode, unknown: .none)
    }

    var isHolding: Bool {
        quantap_local_dac_hold_is_holding(policyCode(self)) != 0
    }

    var tapCardLabel: String? {
        guard self != .none else { return nil }
        let text = CaptureChromePaint.cString(cap: 48) { buf, cap in
            quantap_capture_hold_tap_card_label(paintCode, buf, cap)
        }
        return text.isEmpty ? nil : text
    }

    var qualityHelp: String? {
        guard self != .none else { return nil }
        let text = CaptureChromePaint.cString(cap: 196) { buf, cap in
            quantap_capture_hold_quality_help(paintCode, buf, cap)
        }
        return text.isEmpty ? nil : text
    }

    var menuBarLabel: String {
        CaptureChromePaint.cString(cap: 96) { buf, cap in
            quantap_capture_hold_menu_bar_label(paintCode, buf, cap)
        }
    }

    var playReason: String {
        CaptureChromePaint.cString(cap: 128) { buf, cap in
            quantap_capture_hold_play_reason(paintCode, buf, cap)
        }
    }
}

enum TapCardHuntLabel: Equatable, Sendable, CaseIterable {
    case holding
    case reclocking
    case matching

    var rawValue: String {
        let code = switch self {
        case .holding: Int32(quantapCaptureTapCardHolding)
        case .reclocking: Int32(quantapCaptureTapCardReclocking)
        case .matching: Int32(quantapCaptureTapCardMatching)
        }
        return CaptureChromePaint.cString(cap: 32) { buf, cap in
            quantap_capture_tap_card_hunt_label(code, buf, cap)
        }
    }

    static func resolve(
        streaming: Bool,
        phase: ReclockPhase,
        holdCause: LocalDACHoldCause = .none
    ) -> TapCardHuntLabel? {
        let code = quantap_capture_tap_card_hunt_resolve(streaming ? 1 : 0, phase.gateCode, holdCause.isHolding ? 1 : 0)
        if code < 0 { return nil }
        return policyFromCode(code, unknown: .holding)
    }

    static func forcesYellow(streaming: Bool, holdCause: LocalDACHoldCause) -> Bool {
        streaming && holdCause.isHolding
    }

    static func forcesOrange(
        streaming: Bool,
        phase: ReclockPhase,
        holdCause: LocalDACHoldCause = .none
    ) -> Bool {
        streaming && !holdCause.isHolding && phase == .reclocking
    }
}

enum TapPCMTraceWaiting: Equatable, Sendable, CaseIterable {
    case paused
    case tapZeros
    case waitingPCM
    case sourceFailed
    case sourceNotInstalled

    fileprivate var paintCode: Int32 {
        switch self {
        case .paused: Int32(quantapCaptureTracePaused)
        case .tapZeros: Int32(quantapCaptureTraceTapZeros)
        case .waitingPCM: Int32(quantapCaptureTraceWaitingPCM)
        case .sourceFailed: Int32(quantapCaptureTraceSourceFailed)
        case .sourceNotInstalled: Int32(quantapCaptureTraceSourceNotInstalled)
        }
    }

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
        CaptureChromePaint.cString(cap: 196) { buf, cap in
            if case .sourceFailed = self {
                failedLine(failedMessage, buf, cap)
            } else {
                plainLine(buf, cap)
            }
        }
    }

    private func failedLine(_ message: String, _ buf: UnsafeMutablePointer<CChar>, _ cap: Int32) {
        message.withCString { cstr in
            _ = quantap_capture_tap_trace_line_failed(paintCode, cstr, buf, cap)
        }
    }

    private func plainLine(_ buf: UnsafeMutablePointer<CChar>, _ cap: Int32) {
        quantap_capture_tap_trace_line(paintCode, buf, cap)
    }
}
