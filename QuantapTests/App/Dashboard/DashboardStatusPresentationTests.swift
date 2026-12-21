@testable import Quantap
import Testing

@MainActor
struct DashboardStatusPresentationTests {
    struct Topology: Sendable, CustomTestStringConvertible {
        var label: String
        var facts: OutputSinkChrome.Facts
        var idle: String
        var waiting: String
        var sink: String
        var outputArmedTitle: String
        var outputArmedHelp: String
        var ingestTodo: String
        var outputLiveTitle: String
        var outputLiveTodo: String
        var outputLiveDone: String
        var httpIn: String
        var firstRun: FirstRunFacts
        var liveChain: LiveChainBoringFacts

        var testDescription: String {
            label
        }
    }

    struct StatusCase: Sendable, CustomTestStringConvertible {
        var label: String
        var raw: String
        var topology: String
        var presented: String
        var badge: String?

        var testDescription: String {
            label
        }
    }

    struct NamedChromeCase: Sendable, CustomTestStringConvertible {
        var raw: String
        var remoteRow: String
        var autoOff: String
        var mute: String
        var unmute: String

        var testDescription: String {
            raw.isEmpty ? "<empty>" : raw
        }
    }

    private nonisolated static func facts(
        usesLocalDAC: Bool,
        usesLocalRenderer: Bool = false,
        remoteMode: Bool = false,
        remoteSelected: Bool = false,
        rendererName: String = "",
        monitorName: String = "KA3",
        monitorArmed: Bool = true
    ) -> OutputSinkChrome.Facts {
        OutputSinkChrome.Facts(
            usesLocalDAC: usesLocalDAC,
            usesLocalRenderer: usesLocalRenderer,
            remoteMode: remoteMode,
            remoteSelected: remoteSelected,
            rendererName: rendererName,
            monitorName: monitorName,
            monitorArmed: monitorArmed
        )
    }

    private nonisolated static func firstRun(
        usesLocalDAC: Bool,
        usesLocalRenderer: Bool = false,
        remoteMode: Bool = false
    ) -> FirstRunFacts {
        FirstRunFacts(
            hasLoopbackDriver: true,
            systemOutputIsLoopback: true,
            mic: .granted,
            musicRunning: true,
            tccMinted: true,
            tapInstalled: true,
            canStart: false,
            isStreaming: false,
            usesProcessTap: true,
            isPreview: false,
            usesLocalDAC: usesLocalDAC,
            usesLocalRenderer: usesLocalRenderer,
            remoteMode: remoteMode
        )
    }

    private nonisolated static func liveChain(
        usesLocalDAC: Bool,
        usesLocalRenderer: Bool = false,
        remoteMode: Bool = false
    ) -> LiveChainBoringFacts {
        LiveChainBoringFacts(
            isStreaming: true,
            isPreview: false,
            phase: .playing,
            mic: .granted,
            tccMinted: true,
            tapInstalled: true,
            usesProcessTap: true,
            musicPlaying: true,
            tapSilent: false,
            gridConfirmed: true,
            modified24: false,
            clockMatches: true,
            localDACHolding: false,
            usesHTTPOut: remoteMode || usesLocalRenderer,
            httpSinkIdle: false,
            reclockPhase: .ready,
            holdExpired: false,
            usesLocalDAC: usesLocalDAC,
            usesLocalRenderer: usesLocalRenderer,
            remoteMode: remoteMode
        )
    }

    private nonisolated static let topologies: [Topology] = [
        Topology(
            label: "local DAC",
            facts: facts(usesLocalDAC: true),
            idle: "Idle — start Music and pick a Local DAC",
            waiting: "Waiting for a Local DAC or renderer.",
            sink: "KA3",
            outputArmedTitle: "Arm a Local DAC",
            outputArmedHelp: "Pick a Local DAC so Start can begin streaming.",
            ingestTodo: "Start ingest when a Local DAC is armed.",
            outputLiveTitle: "Output live (Local DAC)",
            outputLiveTodo: "Arm a Local DAC, then Start.",
            outputLiveDone: "Output is live on the Local DAC.",
            httpIn: "None selected",
            firstRun: firstRun(usesLocalDAC: true),
            liveChain: liveChain(usesLocalDAC: true)
        ),
        Topology(
            label: "local DAC unnamed",
            facts: facts(usesLocalDAC: true, monitorName: "—", monitorArmed: false),
            idle: "Idle — start Music and pick a Local DAC",
            waiting: "Waiting for a Local DAC or renderer.",
            sink: "output",
            outputArmedTitle: "Arm a Local DAC",
            outputArmedHelp: "Pick a Local DAC so Start can begin streaming.",
            ingestTodo: "Start ingest when a Local DAC is armed.",
            outputLiveTitle: "Output live (Local DAC)",
            outputLiveTodo: "Arm a Local DAC, then Start.",
            outputLiveDone: "Output is live on the Local DAC.",
            httpIn: "None selected",
            firstRun: firstRun(usesLocalDAC: true),
            liveChain: liveChain(usesLocalDAC: true)
        ),
        Topology(
            label: "local renderer",
            facts: facts(usesLocalDAC: true, usesLocalRenderer: true, rendererName: "Quantap"),
            idle: "Idle — start Music and arm the Local renderer",
            waiting: "Waiting for a Local DAC or renderer.",
            sink: "Local renderer · KA3",
            outputArmedTitle: "Arm the Local renderer",
            outputArmedHelp: "Arm the Local renderer so Start can begin streaming.",
            ingestTodo: "Start ingest when the Local renderer is armed.",
            outputLiveTitle: "Output live (Local renderer)",
            outputLiveTodo: "Arm the Local renderer, then Start.",
            outputLiveDone: "Output is live on the Local renderer.",
            httpIn: "Quantap",
            firstRun: firstRun(usesLocalDAC: true, usesLocalRenderer: true),
            liveChain: liveChain(usesLocalDAC: true, usesLocalRenderer: true)
        ),
        Topology(
            label: "renderer-only selected",
            facts: facts(
                usesLocalDAC: false,
                remoteMode: true,
                remoteSelected: true,
                rendererName: "LSX",
                monitorArmed: false
            ),
            idle: "Idle — start Music and pick a remote renderer",
            waiting: "Waiting for a remote renderer.",
            sink: "LSX",
            outputArmedTitle: "Pick a remote renderer",
            outputArmedHelp: "Pick a remote renderer so Start can begin streaming.",
            ingestTodo: "Start ingest when a remote renderer is armed.",
            outputLiveTitle: "Output live (renderer)",
            outputLiveTodo: "Pick a remote renderer, then Start.",
            outputLiveDone: "Output is live on the remote renderer.",
            httpIn: "LSX",
            firstRun: firstRun(usesLocalDAC: false, remoteMode: true),
            liveChain: liveChain(usesLocalDAC: false, remoteMode: true)
        ),
        Topology(
            label: "renderer-only leftover Local DAC",
            facts: facts(
                usesLocalDAC: false,
                remoteMode: true,
                remoteSelected: false,
                rendererName: "Local DAC",
                monitorArmed: false
            ),
            idle: "Idle — start Music and pick a remote renderer",
            waiting: "Waiting for a remote renderer.",
            sink: "Remote renderer",
            outputArmedTitle: "Pick a remote renderer",
            outputArmedHelp: "Pick a remote renderer so Start can begin streaming.",
            ingestTodo: "Start ingest when a remote renderer is armed.",
            outputLiveTitle: "Output live (renderer)",
            outputLiveTodo: "Pick a remote renderer, then Start.",
            outputLiveDone: "Output is live on the remote renderer.",
            httpIn: "None selected",
            firstRun: firstRun(usesLocalDAC: false, remoteMode: true),
            liveChain: liveChain(usesLocalDAC: false, remoteMode: true)
        ),
        Topology(
            label: "renderer-only unnamed",
            facts: facts(
                usesLocalDAC: false,
                remoteMode: true,
                remoteSelected: true,
                rendererName: "—",
                monitorArmed: false
            ),
            idle: "Idle — start Music and pick a remote renderer",
            waiting: "Waiting for a remote renderer.",
            sink: "Remote renderer",
            outputArmedTitle: "Pick a remote renderer",
            outputArmedHelp: "Pick a remote renderer so Start can begin streaming.",
            ingestTodo: "Start ingest when a remote renderer is armed.",
            outputLiveTitle: "Output live (renderer)",
            outputLiveTodo: "Pick a remote renderer, then Start.",
            outputLiveDone: "Output is live on the remote renderer.",
            httpIn: "None selected",
            firstRun: firstRun(usesLocalDAC: false, remoteMode: true),
            liveChain: liveChain(usesLocalDAC: false, remoteMode: true)
        ),
        Topology(
            label: "remote plus monitor",
            facts: facts(
                usesLocalDAC: true,
                remoteMode: true,
                remoteSelected: true,
                rendererName: "LSX"
            ),
            idle: "Idle — start Music, pick a remote renderer, and arm the Local DAC monitor",
            waiting: "Waiting for a remote renderer and Local DAC monitor.",
            sink: "LSX · KA3",
            outputArmedTitle: "Pick a remote renderer and arm the Local DAC monitor",
            outputArmedHelp: "Pick a remote renderer and arm the Local DAC monitor so Start can begin streaming.",
            ingestTodo: "Start ingest when a remote renderer and Local DAC monitor are armed.",
            outputLiveTitle: "Output live (renderer and Local DAC)",
            outputLiveTodo: "Pick a remote renderer and arm the Local DAC monitor, then Start.",
            outputLiveDone: "Output is live on the remote renderer and Local DAC monitor.",
            httpIn: "LSX",
            firstRun: firstRun(usesLocalDAC: true, remoteMode: true),
            liveChain: liveChain(usesLocalDAC: true, remoteMode: true)
        ),
        Topology(
            label: "remote plus monitor unselected",
            facts: facts(
                usesLocalDAC: true,
                remoteMode: true,
                remoteSelected: false,
                rendererName: "Local DAC"
            ),
            idle: "Idle — start Music, pick a remote renderer, and arm the Local DAC monitor",
            waiting: "Waiting for a remote renderer and Local DAC monitor.",
            sink: "Remote renderer · KA3",
            outputArmedTitle: "Pick a remote renderer and arm the Local DAC monitor",
            outputArmedHelp: "Pick a remote renderer and arm the Local DAC monitor so Start can begin streaming.",
            ingestTodo: "Start ingest when a remote renderer and Local DAC monitor are armed.",
            outputLiveTitle: "Output live (renderer and Local DAC)",
            outputLiveTodo: "Pick a remote renderer and arm the Local DAC monitor, then Start.",
            outputLiveDone: "Output is live on the remote renderer and Local DAC monitor.",
            httpIn: "None selected",
            firstRun: firstRun(usesLocalDAC: true, remoteMode: true),
            liveChain: liveChain(usesLocalDAC: true, remoteMode: true)
        ),
    ]

    private nonisolated static let namedChromeCases: [NamedChromeCase] = [
        NamedChromeCase(raw: "LSX", remoteRow: "LSX", autoOff: "LSX profile has DSP off.", mute: "Mute LSX", unmute: "Unmute LSX"),
        NamedChromeCase(raw: "  KA3  ", remoteRow: "KA3", autoOff: "KA3 profile has DSP off.", mute: "Mute KA3", unmute: "Unmute KA3"),
        NamedChromeCase(raw: "", remoteRow: "Remote renderer", autoOff: "This renderer profile has DSP off.", mute: "Mute Local DAC", unmute: "Unmute Local DAC"),
        NamedChromeCase(raw: "—", remoteRow: "Remote renderer", autoOff: "This renderer profile has DSP off.", mute: "Mute Local DAC", unmute: "Unmute Local DAC"),
        NamedChromeCase(raw: "  —  ", remoteRow: "Remote renderer", autoOff: "This renderer profile has DSP off.", mute: "Mute Local DAC", unmute: "Unmute Local DAC"),
    ]

    @Test(arguments: topologies)
    func startCopyFollowsEachTopology(_ t: Topology) {
        #expect(DashboardStatusLine.idleLine(t.facts) == t.idle, "\(t.label)")
        #expect(DashboardStatusLine.sinkPhrase(t.facts) == t.sink, "\(t.label)")
        #expect(OutputSinkChrome.startBlockedHover(facts: t.facts) == t.waiting, "\(t.label)")
        #expect(FirstRunChecklist.outputArmedTitle(t.firstRun) == t.outputArmedTitle, "\(t.label)")
        #expect(FirstRunChecklist.outputArmedHelp(t.firstRun) == t.outputArmedHelp, "\(t.label)")
        #expect(FirstRunChecklist.title(for: .outputArmed, facts: t.firstRun) == t.outputArmedTitle, "\(t.label)")
        #expect(FirstRunChecklist.help(for: .outputArmed, state: .todo, facts: t.firstRun) == t.outputArmedHelp, "\(t.label)")
        #expect(LiveChainBoringChecklist.ingestTodoHelp(t.liveChain) == t.ingestTodo, "\(t.label)")
        #expect(LiveChainBoringChecklist.title(for: .outputLive, facts: t.liveChain) == t.outputLiveTitle, "\(t.label)")
        #expect(LiveChainBoringChecklist.outputLiveTodoHelp(t.liveChain) == t.outputLiveTodo, "\(t.label)")
        #expect(LiveChainBoringChecklist.outputLiveDoneHelp(t.liveChain) == t.outputLiveDone, "\(t.label)")
        #expect(LiveChainBoringChecklist.help(for: .ingestLive, state: .todo, facts: t.liveChain) == t.ingestTodo, "\(t.label)")
        #expect(LiveChainBoringChecklist.help(for: .outputLive, state: .todo, facts: t.liveChain) == t.outputLiveTodo, "\(t.label)")
        var armed = t.firstRun
        armed.canStart = false
        #expect(FirstRunChecklist.summaryLine(armed)?.contains(t.outputArmedTitle) == true, "\(t.label)")
        let micBlocked = FirstRunChecklist.help(for: .microphone, state: .blocked, facts: t.firstRun)
        let liveBlocked = LiveChainBoringChecklist.help(for: .allowOnceHeld, state: .blocked, facts: t.liveChain)
        if t.facts.usesLocalDAC {
            #expect(micBlocked.contains("direct Local DAC output"), "\(t.label)")
            #expect(liveBlocked.contains("Local DAC output"), "\(t.label)")
        } else {
            #expect(!(micBlocked.contains("Local DAC")), "\(t.label): \(micBlocked)")
            #expect(!(liveBlocked.contains("Local DAC")), "\(t.label): \(liveBlocked)")
        }
    }

    @Test(arguments: topologies)
    func presentedStatusRewritesDestinationLines(_ t: Topology) {
        let cases: [(String, String, String?, DashboardStatusLine.Tone)] = [
            ("Idle — start Music and pick a renderer", t.idle, nil, .routine),
            ("Monitoring Music — Start streams to Local DAC", "Monitoring Music — Start streams to \(t.sink)", nil, .routine),
            ("Opening Local DAC…", "Opening \(t.sink)…", "Opening \(t.sink)…", .attention),
            ("Switching output — Local DAC", "Switching output — \(t.sink)", "Switching output — \(t.sink)", .attention),
            ("Waiting for an output sink", t.waiting, t.waiting, .attention),
            ("Waiting for Media Renderer or DAC…", t.waiting, t.waiting, .attention),
            ("Waiting for Music — Local DAC armed", "Waiting for Music — \(t.sink) armed", "Waiting for Music — \(t.sink) armed", .attention),
            ("Waiting for Loopback — Local DAC armed", "Waiting for Loopback — \(t.sink) armed", "Waiting for Loopback — \(t.sink) armed", .attention),
            ("Renderer error", "Renderer error", "Renderer error", .failure),
            ("", "", nil, .routine),
        ]
        for (raw, presented, badge, tone) in cases {
            if raw.isEmpty {
                #expect(DashboardStatusLine.presented(raw, facts: t.facts) == nil, "\(t.label)")
                #expect(DashboardStatusLine.badgeLabel(raw, facts: t.facts) == nil, "\(t.label)")
                continue
            }
            #expect(DashboardStatusLine.presented(raw, facts: t.facts) == presented, "\(t.label): \(raw)")
            #expect(DashboardStatusLine.badgeLabel(raw, facts: t.facts) == badge, "\(t.label): \(raw)")
            #expect(DashboardStatusLine.tone(presented) == tone, "\(t.label): \(raw)")
        }
        let unnamedLoopback = DashboardStatusLine.presented(
            "Streaming — Music → — → Local DAC KA3",
            facts: t.facts
        )
        if t.facts.remoteMode || t.facts.usesLocalRenderer {
            #expect(unnamedLoopback == "Streaming — Music → loopback → \(t.sink)", "\(t.label)")
        } else if OutputSinkChrome.named(t.facts.monitorName) == nil {
            #expect(unnamedLoopback == "Streaming — Music → loopback → Local DAC", "\(t.label)")
        } else {
            #expect(unnamedLoopback == "Streaming — Music → loopback → Local DAC KA3", "\(t.label)")
        }
        let exclusive = DashboardStatusLine.presented(
            "Streaming 24-bit/44.1 kHz — Music muted, DMR exclusive —",
            facts: t.facts
        )
        let exclusiveName = OutputSinkChrome.named(t.facts.monitorName) ?? "Local DAC"
        #expect(exclusive == "Streaming 24-bit/44.1 kHz — Music muted, DMR exclusive \(exclusiveName)", "\(t.label)")
        let streaming = "Streaming 24-bit/44.1 kHz → Local DAC"
        let presentedStreaming = DashboardStatusLine.presented(streaming, facts: t.facts)
        if t.facts.remoteMode || t.facts.usesLocalRenderer {
            #expect(presentedStreaming == "Streaming 24-bit/44.1 kHz → \(t.sink)", "\(t.label)")
        } else if OutputSinkChrome.named(t.facts.monitorName) == nil {
            #expect(presentedStreaming == "Streaming 24-bit/44.1 kHz → Local DAC", "\(t.label)")
        } else {
            #expect(presentedStreaming == streaming, "\(t.label)")
        }
        #expect(DashboardStatusBadge.label(presentedStreaming ?? "") == nil, "\(t.label)")
        let failed = DashboardStatusLine.presented("Local DAC failed on — — check Local DAC", facts: t.facts)
        let failedName = OutputSinkChrome.named(t.facts.monitorName) ?? "the Local DAC"
        #expect(failed == "Local DAC failed on \(failedName) — check Local DAC", "\(t.label)")
        #expect(DashboardStatusLine.badgeLabel("Local DAC failed on — — check Local DAC", facts: t.facts) == failed, "\(t.label)")
    }

    @Test(arguments: topologies)
    func httpRowsAndMonitorHelpFollowFacts(_ t: Topology) {
        #expect(OutputSinkChrome.httpInRendererRow(t.facts) == t.httpIn, "\(t.label)")
        #expect(
            OutputSinkChrome.httpOutMissingRemoteLabel(facts: t.facts, remoteListEmpty: true)
                == (t.facts.remoteMode && !t.facts.remoteSelected ? "No remote renderer" : nil),
            "\(t.label)"
        )
        #expect(
            OutputSinkChrome.httpOutMissingRemoteLabel(facts: t.facts, remoteListEmpty: false)
                == (t.facts.remoteMode && !t.facts.remoteSelected ? "Pick remote renderer" : nil),
            "\(t.label)"
        )
        let monitorHelp = OutputSinkChrome.localMonitorToggleHelp(t.facts)
        if t.facts.monitorArmed, let name = OutputSinkChrome.named(t.facts.monitorName) {
            #expect(monitorHelp == "Play the remote stream on \(name).", "\(t.label)")
        } else {
            #expect(monitorHelp == "Pick a Local DAC to monitor the remote stream.", "\(t.label)")
        }
        #expect(BitExactDiagnosticsChrome.heading(showsDAC: t.facts.usesLocalDAC) == (t.facts.usesLocalDAC ? "To the DAC" : "Needs a Local DAC"), "\(t.label)")
        #expect(BitExactDiagnosticsChrome.pathCaption(showsDAC: t.facts.usesLocalDAC) == (t.facts.usesLocalDAC ? nil : "Bit-exact Play needs the Local DAC in the path."), "\(t.label)")
        #expect(
            LocalMonitorChrome.pickerTitle(remoteMode: t.facts.remoteMode, usesLocalDAC: t.facts.usesLocalDAC)
                == (t.facts.remoteMode && t.facts.usesLocalDAC ? "Local monitor" : "Local DAC"),
            "\(t.label)"
        )
        #expect(
            DSPEndpointChrome.fallbackTitle(t.facts) == Self.expectedDSPTitle(t.facts),
            "\(t.label)"
        )
    }

    @Test(arguments: namedChromeCases)
    func unnamedLabelsDropDashAndBlank(_ c: NamedChromeCase) {
        #expect(OutputSinkChrome.remoteRendererRowName(c.raw) == c.remoteRow)
        #expect(DSPAutoOffNotice.profile(renderer: c.raw).text == c.autoOff)
        #expect(VolumeRowChrome.muteHelp(muted: false, deviceName: c.raw) == c.mute)
        #expect(VolumeRowChrome.muteHelp(muted: true, deviceName: c.raw) == c.unmute)
        #expect(UnknownDACUSBWarning.dontWarnAgainLabel(deviceName: c.raw) == (
            OutputSinkChrome.named(c.raw).map { "Don't warn again for \($0)" } ?? "Don't warn again for this DAC"
        ))
    }

    @Test func bitPerfectLoopbackTreatsDashAsNone() {
        let clean = MusicPlaybackSnapshot.mockLossless100
        for loopback in ["", "—", "  —  ", "  "] {
            let summary = BitPerfectChecklist.evaluate(
                snapshot: clean,
                loopbackName: loopback,
                outputName: "KA3",
                outputMatchesLoopback: false
            )
            #expect(summary.items.first(where: { $0.id == "loopback" })?.detail == "None", "\(loopback)")
            #expect(summary.items.first(where: { $0.id == "loopback" })?.status == .warn, "\(loopback)")
        }
        let named = BitPerfectChecklist.evaluate(
            snapshot: clean,
            loopbackName: "  BlackHole 2ch  ",
            outputName: "KA3",
            outputMatchesLoopback: false
        )
        #expect(named.items.first(where: { $0.id == "loopback" })?.detail == "BlackHole 2ch")
        #expect(named.items.first(where: { $0.id == "output" })?.title == "Output")
    }

    struct LoudnessCase: Sendable, CustomTestStringConvertible {
        var dspOn: Bool
        var showsDAC: Bool
        var enabled: Bool
        var help: String
        var testDescription: String {
            "dsp=\(dspOn) dac=\(showsDAC)"
        }
    }

    struct ListedMonitorCase: Sendable, CustomTestStringConvertible {
        var picker: String
        var name: String
        var unmeasured: Bool
        var expected: String
        var testDescription: String {
            "\(name) unmeasured=\(unmeasured)"
        }
    }

    struct MenuBarSummaryCase: Sendable, CustomTestStringConvertible {
        var labels: [String]
        var destination: String
        var expected: String
        var testDescription: String {
            labels.isEmpty ? "empty \(destination)" : labels.joined(separator: ",")
        }
    }

    private nonisolated static let loudnessCases: [LoudnessCase] = [
        LoudnessCase(dspOn: true, showsDAC: true, enabled: true, help: "Low-volume Fletcher–Munson compensation (ISO 226:2023). Gently restores bass and upper treble as you turn volume down below your reference level, with peak-safe negative headroom."),
        LoudnessCase(dspOn: true, showsDAC: false, enabled: false, help: "Equal-Loudness follows Local DAC volume. The Local DAC is not in the path."),
        LoudnessCase(dspOn: false, showsDAC: true, enabled: false, help: "Low-volume Fletcher–Munson compensation (ISO 226:2023). Gently restores bass and upper treble as you turn volume down below your reference level, with peak-safe negative headroom."),
        LoudnessCase(dspOn: false, showsDAC: false, enabled: false, help: "Equal-Loudness follows Local DAC volume. The Local DAC is not in the path."),
    ]

    private nonisolated static let listedMonitorCases: [ListedMonitorCase] = [
        ListedMonitorCase(picker: "KA3 · up to 192 kHz", name: "KA3", unmeasured: false, expected: "KA3 · up to 192 kHz"),
        ListedMonitorCase(picker: "KA3 · up to 192 kHz", name: "KA3", unmeasured: true, expected: "KA3 · up to 192 kHz · unmeasured"),
        ListedMonitorCase(picker: "— · up to 48 kHz", name: "—", unmeasured: false, expected: "—"),
        ListedMonitorCase(picker: "— · up to 48 kHz", name: "—", unmeasured: true, expected: "— · unmeasured"),
        ListedMonitorCase(picker: "", name: "", unmeasured: false, expected: "—"),
        ListedMonitorCase(picker: "  Speakers  ", name: "  Speakers  ", unmeasured: false, expected: "Speakers"),
    ]

    private nonisolated static let menuBarSummaryCases: [MenuBarSummaryCase] = [
        MenuBarSummaryCase(labels: [], destination: "KA3", expected: "KA3"),
        MenuBarSummaryCase(labels: [], destination: "—", expected: "Idle"),
        MenuBarSummaryCase(labels: [], destination: "Remote renderer", expected: "Remote renderer"),
        MenuBarSummaryCase(labels: ["Source", "DAC · KA3"], destination: "KA3", expected: "Source · DAC · KA3"),
    ]

    @Test(arguments: loudnessCases)
    func loudnessChromeFollowsDACPresence(_ c: LoudnessCase) {
        #expect(LoudnessChrome.toggleEnabled(dspOn: c.dspOn, showsDAC: c.showsDAC) == c.enabled)
        #expect(LoudnessChrome.toggleHelp(showsDAC: c.showsDAC) == c.help)
        #expect(DACBumpChrome.toggleEnabled(showsDAC: c.showsDAC) == c.showsDAC)
        #expect(DSPOutputDepth.sinkOffCopy(showsDAC: c.showsDAC) == (c.showsDAC ? "16-bit sink — DSP off" : "16-bit renderer — DSP off"))
        if c.showsDAC {
            #expect(DACBumpChrome.help(showsDAC: true) == UnitVolumeDACBump.help)
            #expect(LoudnessChrome.idleCopy(dspOn: c.dspOn, showsDAC: true) == (
                c.dspOn
                    ? "ISO 226:2023 low-volume Fletcher–Munson compensation is off."
                    : "Turn DSP on to enable ISO 226 Equal-Loudness."
            ))
        } else {
            #expect(DACBumpChrome.help(showsDAC: false) == "DAC volume bump needs the Local DAC in the path.")
            #expect(LoudnessChrome.idleCopy(dspOn: c.dspOn, showsDAC: false) == "Equal-Loudness needs Local DAC volume. The Local DAC is not in the path.")
        }
    }

    @Test(arguments: listedMonitorCases)
    func listedMonitorLabelDropsUnnamedDevices(_ c: ListedMonitorCase) {
        #expect(
            DevicePickerChrome.listedMonitorLabel(
                pickerLabel: c.picker,
                deviceName: c.name,
                unmeasured: c.unmeasured
            ) == c.expected
        )
    }

    @Test(arguments: menuBarSummaryCases)
    func menuBarSummaryUsesDestinationWhenHopsAreEmpty(_ c: MenuBarSummaryCase) {
        #expect(MenuBarSignalSummaryChrome.summary(labels: c.labels, destination: c.destination) == c.expected)
    }

    private nonisolated static func expectedDSPTitle(_ facts: OutputSinkChrome.Facts) -> String {
        let dest = OutputSinkChrome.destinationLabel(facts)
        if dest != "—" { return dest }
        if facts.remoteMode { return "Remote renderer" }
        if facts.usesLocalRenderer { return "Local renderer" }
        return "Local DAC"
    }

    struct DSPTitleCase: Sendable, CustomTestStringConvertible {
        var label: String
        var facts: OutputSinkChrome.Facts
        var ownerLabel: String
        var generation: UInt64
        var ownersUnknown: Bool
        var expected: String
        var testDescription: String {
            label
        }
    }

    struct DSPCaptionCase: Sendable, CustomTestStringConvertible {
        var label: String
        var facts: OutputSinkChrome.Facts
        var capsUnknown: Bool
        var dspAllowed: Bool
        var ratesEmpty: Bool
        var pcmRateOpen: Bool
        var expected: String
        var testDescription: String {
            label
        }
    }

    struct MonitorChromeCase: Sendable, CustomTestStringConvertible {
        var remoteMode: Bool
        var usesLocalDAC: Bool
        var testDescription: String {
            "remote=\(remoteMode) dac=\(usesLocalDAC)"
        }
    }

    private nonisolated static let dspTitleCases: [DSPTitleCase] = [
        DSPTitleCase(label: "ceiling combined", facts: facts(usesLocalDAC: true, remoteMode: true, remoteSelected: true, rendererName: "LSX"), ownerLabel: "KA3 ∩ LSX", generation: 2, ownersUnknown: false, expected: "KA3 ∩ LSX"),
        DSPTitleCase(label: "ceiling dash owner", facts: facts(usesLocalDAC: true, monitorName: "—"), ownerLabel: "—", generation: 2, ownersUnknown: false, expected: "Local DAC"),
        DSPTitleCase(label: "ceiling dash remote piece", facts: facts(usesLocalDAC: false, remoteMode: true, remoteSelected: true, rendererName: "—", monitorArmed: false), ownerLabel: "KA3 ∩ —", generation: 2, ownersUnknown: false, expected: "Remote renderer"),
        DSPTitleCase(label: "unknown owners", facts: facts(usesLocalDAC: true), ownerLabel: "KA3", generation: 2, ownersUnknown: true, expected: "KA3"),
        DSPTitleCase(label: "generation zero unnamed", facts: facts(usesLocalDAC: true, monitorName: "—", monitorArmed: false), ownerLabel: "—", generation: 0, ownersUnknown: true, expected: "Local DAC"),
        DSPTitleCase(label: "renderer only leftover", facts: facts(usesLocalDAC: false, remoteMode: true, remoteSelected: false, rendererName: "Local DAC", monitorArmed: false), ownerLabel: "Local DAC", generation: 0, ownersUnknown: true, expected: "Remote renderer"),
    ]

    private nonisolated static let dspCaptionCases: [DSPCaptionCase] = [
        DSPCaptionCase(label: "renderer unknown caps", facts: facts(usesLocalDAC: false, remoteMode: true, remoteSelected: true, rendererName: "LSX", monitorArmed: false), capsUnknown: true, dspAllowed: true, ratesEmpty: true, pcmRateOpen: false, expected: "LSX has not listed PCM rates yet (GetProtocolInfo). DSP is not locked to the renderer yet."),
        DSPCaptionCase(label: "monitor unknown caps", facts: facts(usesLocalDAC: true, remoteMode: true, remoteSelected: true, rendererName: "LSX"), capsUnknown: true, dspAllowed: true, ratesEmpty: true, pcmRateOpen: false, expected: "LSX · KA3 has not listed PCM rates yet (GetProtocolInfo). DSP is not locked to the renderer and Local DAC yet."),
        DSPCaptionCase(label: "local 16-bit", facts: facts(usesLocalDAC: true), capsUnknown: false, dspAllowed: false, ratesEmpty: false, pcmRateOpen: false, expected: "KA3 · 16-bit. DSP needs 24-bit at the source rate."),
        DSPCaptionCase(label: "open pcm", facts: facts(usesLocalDAC: true), capsUnknown: false, dspAllowed: true, ratesEmpty: false, pcmRateOpen: true, expected: "KA3 · 24-bit. Set max PCM rate; Auto stays 1× until then."),
        DSPCaptionCase(label: "ready", facts: facts(usesLocalDAC: true), capsUnknown: false, dspAllowed: true, ratesEmpty: false, pcmRateOpen: false, expected: ""),
    ]

    private nonisolated static let monitorChromeCases: [MonitorChromeCase] = [
        MonitorChromeCase(remoteMode: false, usesLocalDAC: true),
        MonitorChromeCase(remoteMode: false, usesLocalDAC: false),
        MonitorChromeCase(remoteMode: true, usesLocalDAC: true),
        MonitorChromeCase(remoteMode: true, usesLocalDAC: false),
    ]

    @Test(arguments: dspTitleCases)
    func dspEndpointTitleDropsDashOwners(_ c: DSPTitleCase) {
        #expect(
            DSPEndpointChrome.title(
                facts: c.facts,
                ownerLabel: c.ownerLabel,
                generation: c.generation,
                ownersUnknown: c.ownersUnknown
            ) == c.expected,
            "\(c.label)"
        )
    }

    @Test(arguments: dspCaptionCases)
    func dspEndpointCaptionFollowsTopology(_ c: DSPCaptionCase) {
        let name = DSPEndpointChrome.fallbackTitle(c.facts)
        #expect(
            DSPEndpointChrome.caption(
                facts: c.facts,
                name: name,
                capsUnknown: c.capsUnknown,
                dspAllowed: c.dspAllowed,
                capsDetail: c.dspAllowed ? "24-bit" : "16-bit",
                ratesEmpty: c.ratesEmpty,
                pcmRateOpen: c.pcmRateOpen
            ) == c.expected,
            "\(c.label)"
        )
        #expect(
            DSPEndpointChrome.toggleHelp(blocked: !c.dspAllowed, accepts24: c.dspAllowed, name: name, maxRateLabel: "48 kHz")
                == (c.dspAllowed
                    ? "Upsample by an integer multiple (2×, 4×, etc.) in 24- or 32-bit. Off passes audio through unchanged."
                    : "Needs 24-bit at the source rate. \(name) is 16-bit only."),
            "\(c.label)"
        )
        #expect(
            DSPEndpointChrome.toggleHelp(blocked: true, accepts24: true, name: name, maxRateLabel: "48 kHz")
                == "Needs 24-bit at the source rate on \(name). Max 48 kHz cannot take that.",
            "\(c.label)"
        )
    }

    @Test(arguments: monitorChromeCases)
    func localMonitorChromeFollowsRemoteMonitor(_ c: MonitorChromeCase) {
        let monitor = c.remoteMode && c.usesLocalDAC
        #expect(LocalMonitorChrome.pickerTitle(remoteMode: c.remoteMode, usesLocalDAC: c.usesLocalDAC) == (monitor ? "Local monitor" : "Local DAC"))
        #expect(
            LocalMonitorChrome.pickerHelp(remoteMode: c.remoteMode, usesLocalDAC: c.usesLocalDAC)
                == (monitor
                    ? "Monitor the remote stream on speakers, a DAC, or headphones."
                    : "Local speakers, DAC, or headphones.")
        )
        #expect(LocalMonitorChrome.volumeAccessibility(remoteMode: c.remoteMode) == (c.remoteMode ? "Local monitor volume" : "Local DAC volume"))
        #expect(LocalMonitorChrome.balanceAccessibility(remoteMode: c.remoteMode) == (c.remoteMode ? "Local monitor balance" : "Local DAC balance"))
        #expect(
            LocalMonitorChrome.syncHelp(remoteMode: c.remoteMode)
                == (c.remoteMode
                    ? "Adds delay to Local DAC monitor output to align audio with external displays or AirPlay/LAN speakers."
                    : "Adds delay to Local DAC output to align audio with external displays or AirPlay/LAN speakers.")
        )
        #expect(
            LocalMonitorChrome.syncOffsetHelp(remoteMode: c.remoteMode)
                == (c.remoteMode
                    ? "Adjusts Local DAC monitor delay in 10 ms steps (0–2000 ms)."
                    : "Adjusts Local DAC delay in 10 ms steps (0–2000 ms).")
        )
    }
}
