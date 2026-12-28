@testable import Quantap
import Testing

@MainActor
struct DashboardListenMenuChromeTests {
    struct ListenCase: Sendable, CustomTestStringConvertible {
        var label: String
        var streaming: Bool
        var canStart: Bool
        var liveChain: LiveChainHealthFacts
        var firstRun: FirstRunFacts
        var blocked: String
        var expected: String

        var testDescription: String {
            label
        }
    }

    struct PickerCase: Sendable, CustomTestStringConvertible {
        var listedEmpty: Bool
        var selectedID: UInt32
        var monitor: String?
        var loopback: String?

        var testDescription: String {
            "empty=\(listedEmpty) selected=\(selectedID)"
        }
    }

    struct UnlistedCase: Sendable, CustomTestStringConvertible {
        var selectedID: UInt32
        var listedIDs: [UInt32]
        var keeps: Bool

        var testDescription: String {
            "selected=\(selectedID) listed=\(listedIDs)"
        }
    }

    struct LoopbackMatchCase: Sendable, CustomTestStringConvertible {
        var usesLocalDAC: Bool
        var monitorID: UInt32
        var loopbackID: UInt32
        var matches: Bool

        var testDescription: String {
            "dac=\(usesLocalDAC) monitor=\(monitorID) loop=\(loopbackID)"
        }
    }

    private nonisolated static let armedFirstRun = FirstRunFacts(
        hasLoopbackDriver: true,
        systemOutputIsLoopback: true,
        mic: .granted,
        musicRunning: true,
        tccMinted: true,
        tapInstalled: true,
        canStart: true,
        isStreaming: false,
        usesProcessTap: true,
        isPreview: false
    )

    private nonisolated static let incompleteFirstRun = FirstRunFacts(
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

    private nonisolated static let previewFirstRun = FirstRunFacts(
        hasLoopbackDriver: false,
        systemOutputIsLoopback: false,
        mic: .undetermined,
        musicRunning: false,
        tccMinted: false,
        tapInstalled: false,
        canStart: false,
        isStreaming: false,
        usesProcessTap: true,
        isPreview: true
    )

    private nonisolated static let idleLiveChain = LiveChainHealthFacts(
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

    private nonisolated static let streamingIncomplete = LiveChainHealthFacts(
        isStreaming: true,
        isPreview: false,
        phase: .playing,
        mic: .granted,
        tccMinted: false,
        tapInstalled: false,
        usesProcessTap: true,
        musicPlaying: true,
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

    private nonisolated static let streamingHealthy = LiveChainHealthFacts(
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
        usesHTTPOut: false,
        httpSinkIdle: false,
        reclockPhase: .ready,
        holdExpired: false
    )

    private nonisolated static let listenCases: [ListenCase] = [
        ListenCase(
            label: "idle first run incomplete",
            streaming: false,
            canStart: false,
            liveChain: idleLiveChain,
            firstRun: incompleteFirstRun,
            blocked: "Waiting for a remote renderer.",
            expected: FirstRunChecklist.help(for: .loopbackDriver, state: .todo)
        ),
        ListenCase(
            label: "idle armed start",
            streaming: false,
            canStart: true,
            liveChain: idleLiveChain,
            firstRun: armedFirstRun,
            blocked: "Waiting for a remote renderer.",
            expected: "Start Listen to the armed output (⌘↩)."
        ),
        ListenCase(
            label: "idle preview blocked renderer",
            streaming: false,
            canStart: false,
            liveChain: idleLiveChain,
            firstRun: previewFirstRun,
            blocked: "Waiting for a remote renderer.",
            expected: "Waiting for a remote renderer."
        ),
        ListenCase(
            label: "idle preview blocked monitor",
            streaming: false,
            canStart: false,
            liveChain: idleLiveChain,
            firstRun: previewFirstRun,
            blocked: "Waiting for a remote renderer and Local DAC monitor.",
            expected: "Waiting for a remote renderer and Local DAC monitor."
        ),
        ListenCase(
            label: "idle preview blocked local",
            streaming: false,
            canStart: false,
            liveChain: idleLiveChain,
            firstRun: previewFirstRun,
            blocked: "Waiting for a Local DAC or renderer.",
            expected: "Waiting for a Local DAC or renderer."
        ),
        ListenCase(
            label: "streaming incomplete chain",
            streaming: true,
            canStart: true,
            liveChain: streamingIncomplete,
            firstRun: armedFirstRun,
            blocked: "Waiting for a remote renderer.",
            expected: LiveChainHealthChecklist.help(for: .allowOnceHeld, state: .todo)
        ),
        ListenCase(
            label: "streaming boring chain",
            streaming: true,
            canStart: true,
            liveChain: streamingHealthy,
            firstRun: armedFirstRun,
            blocked: "Waiting for a remote renderer.",
            expected: "Stop Listen (⌘↩). Music monitoring stays up."
        ),
        ListenCase(
            label: "streaming preview",
            streaming: true,
            canStart: true,
            liveChain: LiveChainHealthFacts(
                isStreaming: true,
                isPreview: true,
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
                usesHTTPOut: false,
                httpSinkIdle: false,
                reclockPhase: .ready,
                holdExpired: false
            ),
            firstRun: armedFirstRun,
            blocked: "Waiting for a remote renderer.",
            expected: "Stop Listen (⌘↩). Music monitoring stays up."
        ),
    ]

    private nonisolated static let pickerCases: [PickerCase] = [
        PickerCase(listedEmpty: true, selectedID: 0, monitor: "No speakers or DAC found", loopback: "No loopback — install a 2-channel loopback driver"),
        PickerCase(listedEmpty: true, selectedID: 7, monitor: "No speakers or DAC found", loopback: "No loopback — install a 2-channel loopback driver"),
        PickerCase(listedEmpty: false, selectedID: 0, monitor: "Pick a Local DAC", loopback: "Pick a loopback"),
        PickerCase(listedEmpty: false, selectedID: 7, monitor: nil, loopback: nil),
    ]

    private nonisolated static let unlistedCases: [UnlistedCase] = [
        UnlistedCase(selectedID: 0, listedIDs: [], keeps: false),
        UnlistedCase(selectedID: 0, listedIDs: [7], keeps: false),
        UnlistedCase(selectedID: 7, listedIDs: [7], keeps: false),
        UnlistedCase(selectedID: 7, listedIDs: [7, 2], keeps: false),
        UnlistedCase(selectedID: 7, listedIDs: [1, 2], keeps: true),
        UnlistedCase(selectedID: 7, listedIDs: [], keeps: true),
    ]

    private nonisolated static let loopbackMatchCases: [LoopbackMatchCase] = {
        var rows: [LoopbackMatchCase] = []
        for usesLocalDAC in [false, true] {
            for monitorID: UInt32 in [0, 7] {
                for loopbackID: UInt32 in [0, 7, 8] {
                    rows.append(
                        LoopbackMatchCase(
                            usesLocalDAC: usesLocalDAC,
                            monitorID: monitorID,
                            loopbackID: loopbackID,
                            matches: usesLocalDAC && monitorID != 0 && monitorID == loopbackID
                        )
                    )
                }
            }
        }
        return rows
    }()

    @Test(arguments: listenCases)
    func listenHoverFollowsStreamingFirstRunAndBlocked(_ c: ListenCase) {
        #expect(
            ListenButtonChrome.hover(
                streaming: c.streaming,
                canStart: c.canStart,
                liveChain: c.liveChain,
                firstRun: c.firstRun,
                blocked: c.blocked
            ) == c.expected,
            "\(c.label)"
        )
    }

    @Test(arguments: pickerCases)
    func pickerPlaceholdersCoverEmptyAndUnselected(_ c: PickerCase) {
        #expect(DevicePickerChrome.monitorPlaceholder(listedEmpty: c.listedEmpty, selectedID: c.selectedID) == c.monitor)
        #expect(
            DevicePickerChrome.monitorPlaceholder(
                listedEmpty: c.listedEmpty,
                selectedID: c.selectedID,
                remoteMonitor: true
            ) == Self.remoteMonitorPlaceholder(listedEmpty: c.listedEmpty, selectedID: c.selectedID)
        )
        #expect(DevicePickerChrome.loopbackPlaceholder(listedEmpty: c.listedEmpty, selectedID: c.selectedID) == c.loopback)
    }

    @Test(arguments: unlistedCases)
    func pickerKeepsUnlistedSelectionOnlyWhenNamed(_ c: UnlistedCase) {
        #expect(DevicePickerChrome.keepsUnlistedSelection(selectedID: c.selectedID, listedIDs: c.listedIDs) == c.keeps)
    }

    @Test(arguments: loopbackMatchCases)
    func checklistMatchesLoopbackOnlyWhenDACArmedOnSameDevice(_ c: LoopbackMatchCase) {
        #expect(
            OutputSinkChrome.checklistMatchesLoopback(
                usesLocalDAC: c.usesLocalDAC,
                monitorID: c.monitorID,
                loopbackID: c.loopbackID
            ) == c.matches
        )
    }

    @Test(arguments: [false, true])
    func menuBarClientSymbolFollowsDACPresence(showsDAC: Bool) {
        #expect(
            OutputSinkChrome.menuBarClientSymbol(showsDAC: showsDAC)
                == (showsDAC ? DashboardSymbol.dac : DashboardSymbol.remoteRenderer)
        )
        #expect(
            SetupAudioEngineChrome.workgroupHelp(showsDAC: showsDAC)
                == (showsDAC
                    ? "Joins DSP worker threads to the Local DAC's CoreAudio workgroup so macOS keeps performance cores active even when Quantap is offscreen."
                    : "The Local DAC is not in the path. This join stays idle until a Local DAC or monitor is armed.")
        )
        #expect(
            SetupAudioEngineChrome.workgroupTitle(showsDAC: showsDAC)
                == (showsDAC ? "Join DAC audio workgroup" : "Join output audio workgroup")
        )
    }

    private nonisolated static func remoteMonitorPlaceholder(listedEmpty: Bool, selectedID: UInt32) -> String? {
        if listedEmpty { return "No Local DAC monitor found" }
        if selectedID == 0 { return "Pick a Local DAC monitor" }
        return nil
    }

    struct ClientToneCase: Sendable, CustomTestStringConvertible {
        var showsDAC: Bool
        var remoteSelected: Bool
        var client: MenuBarStatus.Client

        var testDescription: String {
            "dac=\(showsDAC) selected=\(remoteSelected) client=\(client)"
        }
    }

    struct AllGreenCase: Sendable, CustomTestStringConvertible {
        var showsDAC: Bool
        var grid: MenuBarStatus.Grid
        var rate: MenuBarStatus.Rate
        var client: MenuBarStatus.Client

        var testDescription: String {
            "dac=\(showsDAC) grid=\(grid) rate=\(rate) client=\(client)"
        }
    }

    struct AccessibilityCase: Sendable, CustomTestStringConvertible {
        var showsDAC: Bool
        var grid: MenuBarStatus.Grid
        var rate: MenuBarStatus.Rate
        var client: MenuBarStatus.Client
        var holdCause: LocalDACHoldCause
        var remoteSelected: Bool
        var rendererName: String
        var sampleRate: Double

        var testDescription: String {
            "dac=\(showsDAC) selected=\(remoteSelected) grid=\(grid) rate=\(rate) client=\(client) hold=\(holdCause) name=\(rendererName) hz=\(sampleRate)"
        }
    }

    private nonisolated static let clientToneCases: [ClientToneCase] = {
        var rows: [ClientToneCase] = []
        for showsDAC in [false, true] {
            for remoteSelected in [false, true] {
                for client in MenuBarStatus.Client.allCases {
                    rows.append(ClientToneCase(showsDAC: showsDAC, remoteSelected: remoteSelected, client: client))
                }
            }
        }
        return rows
    }()

    private nonisolated static let allGreenCases: [AllGreenCase] = {
        var rows: [AllGreenCase] = []
        for showsDAC in [false, true] {
            for grid in MenuBarStatus.Grid.allCases {
                for rate in MenuBarStatus.Rate.allCases {
                    for client in MenuBarStatus.Client.allCases {
                        rows.append(AllGreenCase(showsDAC: showsDAC, grid: grid, rate: rate, client: client))
                    }
                }
            }
        }
        return rows
    }()

    private nonisolated static let accessibilityCases: [AccessibilityCase] = {
        var rows: [AccessibilityCase] = []
        for showsDAC in [false, true] {
            for remoteSelected in showsDAC ? [true] : [false, true] {
                for grid in MenuBarStatus.Grid.allCases {
                    for rate in MenuBarStatus.Rate.allCases {
                        for client in MenuBarStatus.Client.allCases {
                            for holdCause in LocalDACHoldCause.allCases {
                                for rendererName in ["LSX", "  ", "", "Local DAC"] {
                                    for sampleRate in [96_000.0, 0.0] {
                                        rows.append(
                                            AccessibilityCase(
                                                showsDAC: showsDAC,
                                                grid: grid,
                                                rate: rate,
                                                client: client,
                                                holdCause: holdCause,
                                                remoteSelected: remoteSelected,
                                                rendererName: rendererName,
                                                sampleRate: sampleRate
                                            )
                                        )
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        return rows
    }()

    @Test(arguments: clientToneCases)
    func menuBarClientToneFollowsDACAndRemoteSelection(_ c: ClientToneCase) {
        let tone = OutputSinkChrome.menuBarClientTone(
            showsDAC: c.showsDAC,
            remoteSelected: c.remoteSelected,
            client: c.client
        )
        if c.showsDAC {
            #expect(tone == c.client.tone)
        } else {
            #expect(tone == (c.remoteSelected ? .green : .gray))
        }
    }

    @Test(arguments: allGreenCases)
    func menuBarAllGreenFollowsTopology(_ c: AllGreenCase) {
        let allGreen = OutputSinkChrome.menuBarAllGreen(
            showsDAC: c.showsDAC,
            grid: c.grid,
            rate: c.rate,
            client: c.client
        )
        if c.showsDAC {
            #expect(allGreen == MenuBarStatus.allGreen(grid: c.grid, rate: c.rate, client: c.client))
        } else {
            #expect(allGreen == (c.grid.tone == .green && c.rate.tone == .green))
        }
    }

    @Test(arguments: accessibilityCases)
    func menuBarAccessibilityNamesTheArmedSink(_ c: AccessibilityCase) {
        let line = OutputSinkChrome.menuBarAccessibility(
            grid: c.grid,
            rate: c.rate,
            sampleRate: c.sampleRate,
            client: c.client,
            holdCause: c.holdCause,
            showsDAC: c.showsDAC,
            remoteSelected: c.remoteSelected,
            rendererName: c.rendererName
        )
        let head = "\(c.grid.label(holdCause: c.holdCause)). \(c.rate.label(sampleRate: c.sampleRate))"
        if c.showsDAC {
            #expect(line == "\(head). \(c.client.label)")
        } else {
            let renderer = c.remoteSelected
                ? (OutputSinkChrome.named(c.rendererName) ?? "Remote renderer")
                : "Remote renderer"
            #expect(line == "\(head). \(renderer)")
        }
    }

    struct PanicMuteCase: Sendable, CustomTestStringConvertible {
        var showsDAC: Bool
        var showsRemote: Bool
        var expected: String
        var menuTitle: String

        var testDescription: String {
            "dac=\(showsDAC) remote=\(showsRemote)"
        }
    }

    private nonisolated static let panicMuteCases: [PanicMuteCase] = [
        PanicMuteCase(showsDAC: true, showsRemote: true, expected: "Mute the Local DAC and remote renderer (⌘.)", menuTitle: "Panic Mute Local DAC and remote renderer"),
        PanicMuteCase(showsDAC: true, showsRemote: false, expected: "Mute the Local DAC (⌘.)", menuTitle: "Panic Mute Local DAC"),
        PanicMuteCase(showsDAC: false, showsRemote: true, expected: "Mute the remote renderer (⌘.)", menuTitle: "Panic Mute remote renderer"),
        PanicMuteCase(showsDAC: false, showsRemote: false, expected: "Panic Mute (⌘.)", menuTitle: "Panic Mute"),
    ]

    @Test(arguments: panicMuteCases)
    func panicMuteHelpNamesTheArmedOutputs(_ c: PanicMuteCase) {
        #expect(PanicMuteChrome.help(showsDAC: c.showsDAC, showsRemote: c.showsRemote) == c.expected)
        #expect(PanicMuteChrome.menuTitle(showsDAC: c.showsDAC, showsRemote: c.showsRemote) == c.menuTitle)
    }

    @Test(arguments: ["", "   ", "\n", "  Streaming  ", "Idle", "Waiting for an output sink"])
    func statusLineTrimsAndDropsBlank(_ status: String) {
        let trimmed = status.trimmingCharacters(in: .whitespacesAndNewlines)
        #expect(DashboardStatusLine.text(status) == (trimmed.isEmpty ? nil : trimmed))
    }
}
