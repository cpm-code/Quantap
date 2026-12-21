@testable import Quantap
import Testing

@MainActor
struct DashboardInteractiveGateTests {
    struct NudgeGateCase: Sendable, CustomTestStringConvertible {
        var showsDAC: Bool
        var showsRemote: Bool
        var remoteLoaded: Bool
        var diagnosticHold: Bool
        var enabled: Bool

        var testDescription: String {
            "dac=\(showsDAC) remote=\(showsRemote) loaded=\(remoteLoaded) hold=\(diagnosticHold)"
        }
    }

    struct ArrowCase: Sendable, CustomTestStringConvertible {
        var showsDAC: Bool
        var showsRemote: Bool
        var remoteLoaded: Bool
        var diagnosticHold: Bool
        var window: VolumeArrowKeyWindow
        var step: Int?

        var testDescription: String {
            "dac=\(showsDAC) remote=\(showsRemote) loaded=\(remoteLoaded) hold=\(diagnosticHold) \(window)"
        }
    }

    struct LoopbackCase: Sendable, CustomTestStringConvertible {
        var usesLoopback: Bool
        var tapMinted: Bool
        var ioStartArmed: Bool

        var testDescription: String {
            "loopback=\(usesLoopback) minted=\(tapMinted) armed=\(ioStartArmed)"
        }
    }

    struct DSPBodyCase: Sendable, CustomTestStringConvertible {
        var enabled: Bool
        var diagnosticHold: Bool
        var autoOff: String?
        var block: DSPEnableBlock?
        var notice: DSPSectionNotice?

        var testDescription: String {
            "on=\(enabled) hold=\(diagnosticHold) auto=\(autoOff ?? "nil") block=\(String(describing: block))"
        }
    }

    struct RoutineLineCase: Sendable, CustomTestStringConvertible {
        var status: String
        var facts: OutputSinkChrome.Facts
        var line: String?

        var testDescription: String {
            status.isEmpty ? "<empty>" : status
        }
    }

    private nonisolated static let nudgeGateCases: [NudgeGateCase] = [
        NudgeGateCase(showsDAC: true, showsRemote: false, remoteLoaded: false, diagnosticHold: false, enabled: true),
        NudgeGateCase(showsDAC: true, showsRemote: true, remoteLoaded: false, diagnosticHold: false, enabled: true),
        NudgeGateCase(showsDAC: false, showsRemote: true, remoteLoaded: true, diagnosticHold: false, enabled: true),
        NudgeGateCase(showsDAC: false, showsRemote: true, remoteLoaded: false, diagnosticHold: false, enabled: false),
        NudgeGateCase(showsDAC: false, showsRemote: false, remoteLoaded: true, diagnosticHold: false, enabled: false),
        NudgeGateCase(showsDAC: true, showsRemote: false, remoteLoaded: true, diagnosticHold: true, enabled: false),
        NudgeGateCase(showsDAC: false, showsRemote: true, remoteLoaded: true, diagnosticHold: true, enabled: false),
        NudgeGateCase(showsDAC: true, showsRemote: true, remoteLoaded: true, diagnosticHold: true, enabled: false),
    ]

    private nonisolated static let arrowCases: [ArrowCase] = [
        ArrowCase(showsDAC: false, showsRemote: true, remoteLoaded: false, diagnosticHold: false, window: .dashboard, step: nil),
        ArrowCase(showsDAC: false, showsRemote: true, remoteLoaded: true, diagnosticHold: false, window: .dashboard, step: -1),
        ArrowCase(showsDAC: false, showsRemote: true, remoteLoaded: true, diagnosticHold: false, window: .setup, step: -1),
        ArrowCase(showsDAC: false, showsRemote: true, remoteLoaded: true, diagnosticHold: false, window: .menuBar, step: -1),
        ArrowCase(showsDAC: false, showsRemote: true, remoteLoaded: true, diagnosticHold: false, window: .notes, step: nil),
        ArrowCase(showsDAC: true, showsRemote: false, remoteLoaded: false, diagnosticHold: false, window: .dashboard, step: -1),
        ArrowCase(showsDAC: true, showsRemote: true, remoteLoaded: false, diagnosticHold: false, window: .other, step: -1),
        ArrowCase(showsDAC: true, showsRemote: false, remoteLoaded: true, diagnosticHold: true, window: .dashboard, step: nil),
        ArrowCase(showsDAC: false, showsRemote: true, remoteLoaded: true, diagnosticHold: true, window: .setup, step: nil),
        ArrowCase(showsDAC: false, showsRemote: false, remoteLoaded: true, diagnosticHold: false, window: .dashboard, step: nil),
    ]

    private nonisolated static let loopbackCases: [LoopbackCase] = [
        LoopbackCase(usesLoopback: false, tapMinted: false, ioStartArmed: false),
        LoopbackCase(usesLoopback: false, tapMinted: false, ioStartArmed: true),
        LoopbackCase(usesLoopback: false, tapMinted: true, ioStartArmed: false),
        LoopbackCase(usesLoopback: false, tapMinted: true, ioStartArmed: true),
        LoopbackCase(usesLoopback: true, tapMinted: false, ioStartArmed: false),
        LoopbackCase(usesLoopback: true, tapMinted: true, ioStartArmed: true),
    ]

    private nonisolated static let dspBodyCases: [DSPBodyCase] = [
        DSPBodyCase(enabled: true, diagnosticHold: true, autoOff: nil, block: nil, notice: .diagnosticHold),
        DSPBodyCase(enabled: false, diagnosticHold: true, autoOff: "ceiling", block: .pointless, notice: .diagnosticHold),
        DSPBodyCase(enabled: true, diagnosticHold: false, autoOff: nil, block: nil, notice: nil),
        DSPBodyCase(enabled: false, diagnosticHold: false, autoOff: "  ceiling  ", block: nil, notice: .autoOff("ceiling")),
        DSPBodyCase(enabled: false, diagnosticHold: false, autoOff: "   ", block: .pointless, notice: .blocked(DSPEnableGate.reason(.pointless))),
        DSPBodyCase(enabled: false, diagnosticHold: false, autoOff: nil, block: nil, notice: .off),
    ]

    private nonisolated static func facts(
        usesLocalDAC: Bool,
        usesLocalRenderer: Bool = false,
        remoteMode: Bool = false,
        remoteSelected: Bool = false,
        rendererName: String = "",
        monitorName: String = "KA3"
    ) -> OutputSinkChrome.Facts {
        OutputSinkChrome.Facts(
            usesLocalDAC: usesLocalDAC,
            usesLocalRenderer: usesLocalRenderer,
            remoteMode: remoteMode,
            remoteSelected: remoteSelected,
            rendererName: rendererName,
            monitorName: monitorName,
            monitorArmed: usesLocalDAC
        )
    }

    private nonisolated static let routineLineCases: [RoutineLineCase] = [
        RoutineLineCase(status: "", facts: facts(usesLocalDAC: true), line: nil),
        RoutineLineCase(status: "   ", facts: facts(usesLocalDAC: true), line: nil),
        RoutineLineCase(
            status: "Idle — start Music and pick a renderer",
            facts: facts(usesLocalDAC: true),
            line: "Idle — start Music and pick a Local DAC"
        ),
        RoutineLineCase(
            status: "Idle — leftover",
            facts: facts(usesLocalDAC: false, remoteMode: true, remoteSelected: true, rendererName: "LSX"),
            line: "Idle — start Music and pick a remote renderer"
        ),
        RoutineLineCase(
            status: "Idle — leftover",
            facts: facts(usesLocalDAC: true, remoteMode: true, remoteSelected: true, rendererName: "LSX"),
            line: "Idle — start Music, pick a remote renderer, and arm the Local DAC monitor"
        ),
        RoutineLineCase(
            status: "Idle — leftover",
            facts: facts(usesLocalDAC: true, usesLocalRenderer: true, rendererName: "Quantap"),
            line: "Idle — start Music and arm the Local renderer"
        ),
        RoutineLineCase(
            status: "Monitoring Music — Start streams to Local DAC",
            facts: facts(usesLocalDAC: true),
            line: "Monitoring Music — Start streams to KA3"
        ),
        RoutineLineCase(
            status: "Monitoring Music — Start streams to leftover",
            facts: facts(usesLocalDAC: false, remoteMode: true, remoteSelected: true, rendererName: "LSX"),
            line: "Monitoring Music — Start streams to LSX"
        ),
        RoutineLineCase(
            status: "Streaming — Music → BlackHole → Local DAC Speakers",
            facts: facts(usesLocalDAC: true),
            line: "Streaming — Music → BlackHole → Local DAC Speakers"
        ),
        RoutineLineCase(
            status: "Waiting for an output sink",
            facts: facts(usesLocalDAC: true),
            line: nil
        ),
        RoutineLineCase(
            status: "Start failed: no device",
            facts: facts(usesLocalDAC: true),
            line: nil
        ),
        RoutineLineCase(
            status: "Opening Local DAC…",
            facts: facts(usesLocalDAC: true),
            line: nil
        ),
    ]

    @Test(arguments: nudgeGateCases)
    func volumeNudgeFollowsLoadAndBitExactHold(_ c: NudgeGateCase) {
        #expect(
            BitExactChrome.volumeNudgeEnabled(
                showsDAC: c.showsDAC,
                showsRemote: c.showsRemote,
                remoteLoaded: c.remoteLoaded,
                diagnosticHold: c.diagnosticHold
            ) == c.enabled
        )
        #expect(BitExactChrome.locksInteractiveSettings(c.diagnosticHold) == c.diagnosticHold)
        #expect(
            BitExactChrome.panicMuteEnabled(
                showsVolume: c.showsDAC || c.showsRemote,
                diagnosticHold: c.diagnosticHold
            ) == ((c.showsDAC || c.showsRemote) && !c.diagnosticHold)
        )
    }

    @Test(arguments: arrowCases)
    func volumeArrowsWaitForRemoteLoadAndBitExactHold(_ c: ArrowCase) {
        #expect(
            VolumeArrowKeyGate.binds(
                showsDAC: c.showsDAC,
                showsRemote: c.showsRemote,
                remoteLoaded: c.remoteLoaded,
                diagnosticHold: c.diagnosticHold,
                window: c.window
            ) == (c.step != nil)
        )
        #expect(
            VolumeArrowKeyGate.step(
                keyCode: VolumeArrowKeyGate.downKeyCode,
                flags: [],
                typing: false,
                showsDAC: c.showsDAC,
                window: c.window,
                menuTracking: false,
                showsRemote: c.showsRemote,
                remoteLoaded: c.remoteLoaded,
                diagnosticHold: c.diagnosticHold
            ) == c.step
        )
    }

    @Test(arguments: loopbackCases)
    func loopbackPickerFollowsMixDumpLock(_ c: LoopbackCase) {
        let enabled = LoopbackPickerChrome.enabled(
            usesLoopback: c.usesLoopback,
            tapMinted: c.tapMinted,
            ioStartArmed: c.ioStartArmed
        )
        let mayMove = MixDumpHAL.mayRememberLoopback(tapMinted: c.tapMinted, ioStartArmed: c.ioStartArmed)
        #expect(enabled == (c.usesLoopback || mayMove))
        #expect(LoopbackPickerChrome.help(enabled: true, routeCaption: "Loopback route") == "Loopback route")
        #expect(LoopbackPickerChrome.help(enabled: false, routeCaption: "Loopback route") == LoopbackPickerChrome.lockedHelp)
    }

    @Test(arguments: dspBodyCases)
    func dspSectionBodyPrefersDiagnosticHold(_ c: DSPBodyCase) {
        let body = DSPSectionBody.resolve(
            enabled: c.enabled,
            block: c.block,
            autoOff: c.autoOff,
            diagnosticHold: c.diagnosticHold
        )
        if let notice = c.notice {
            #expect(body == .notice(notice))
        } else {
            #expect(body == .controls)
        }
        #expect(DSPSectionBody.toggleDisabled(allowed: true, enabled: c.enabled, diagnosticHold: c.diagnosticHold) == c.diagnosticHold)
        #expect(DSPSectionBody.toggleDisabled(allowed: false, enabled: c.enabled, diagnosticHold: c.diagnosticHold) == c.diagnosticHold)
        #expect(BitExactChrome.dspControlsLive(dspOn: c.enabled, diagnosticHold: c.diagnosticHold) == (c.enabled && !c.diagnosticHold))
        #expect(BitExactChrome.abEnabled(canAB: c.enabled, diagnosticHold: c.diagnosticHold) == (c.enabled && !c.diagnosticHold))
        #expect(BitExactChrome.abEnabled(canAB: false, diagnosticHold: c.diagnosticHold) == false)
    }

    @Test(arguments: routineLineCases)
    func dashboardShowsRoutineStartAndStatusLines(_ c: RoutineLineCase) {
        #expect(DashboardStatusLine.dashboardRoutineLine(c.status, facts: c.facts) == c.line, "\(c.status)")
        if let line = c.line {
            #expect(DashboardStatusLine.badgeLabel(c.status, facts: c.facts) == nil)
            #expect(DashboardStatusLine.presented(c.status, facts: c.facts) == line)
        }
    }

    @Test(arguments: [
        (true, true, true),
        (true, false, false),
        (false, true, false),
        (false, false, false),
    ])
    func combinedModeOffersRendererNudge(showsDAC: Bool, showsRemote: Bool, shows: Bool) {
        #expect(ListenVolumeCommandChrome.showsRendererNudge(showsDAC: showsDAC, showsRemote: showsRemote) == shows)
    }

    @Test(arguments: [
        (false, 40, false, false),
        (true, 40, true, true),
        (true, 100, true, false),
        (true, 0, true, true),
        (false, 100, false, false),
    ])
    func rendererNudgeWaitsForLoadAndCap(loaded: Bool, percent: Int, quieter: Bool, louder: Bool) {
        #expect(ListenVolumeCommandChrome.rendererNudgeEnabled(loaded: loaded) == quieter)
        #expect(ListenVolumeCommandChrome.rendererLouderEnabled(loaded: loaded, percent: percent) == louder)
    }

    @Test func bitExactLockHelpIsStable() {
        #expect(BitExactChrome.lockHelp == "Locked while bit tests run.")
        #expect(LoopbackPickerChrome.lockedHelp == "The loopback device is locked once System Audio Recording permission is active.")
    }
}
