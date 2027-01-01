@testable import Quantap
import SwiftUI
import Testing

extension DashboardStabilityTests {
    @Test func firstRunChromeSurfacesNeverFlashMainInline() {
        #expect(FirstRunChromeSurface.allCases == [.mainInline, .setupWindowChecklist, .headerBadge]); var facts = Self.firstRunFacts()
        // Parked: Setup / badge never paint First Listen.
        for dismissed in [false, true] {
            for surface in FirstRunChromeSurface.allCases {
                #expect(!(FirstRunChrome.shows(surface, facts: facts, dismissed: dismissed)), "parked First Listen must stay off surface=\(surface) dismissed=\(dismissed)")
            }
        }
        facts.isStreaming = true
        for surface in FirstRunChromeSurface.allCases {
            #expect(!(FirstRunChrome.shows(surface, facts: facts, dismissed: false)), "\(surface)")
        }
    }

    @Test func liveChainChromeSurfacesNeverFlashMainInline() {
        #expect(LiveChainChromeSurface.allCases == [.mainInline, .setupWindowChecklist, .headerBadge]); var facts = Self.liveChainFacts()
        #expect(!(LiveChainChrome.shows(.mainInline, facts: facts)), "mainInline must stay false while idle")
        #expect(!(LiveChainChrome.shows(.headerBadge, facts: facts))); #expect(!(LiveChainChrome.shows(.setupWindowChecklist, facts: facts)))

        facts = Self.liveChainFacts(isStreaming: true); #expect(LiveChainHealthChecklist.shows(facts), "policy still knows the chain is open")
        // Parked: Setup / badge never paint Live chain.
        for surface in LiveChainChromeSurface.allCases {
            #expect(!(LiveChainChrome.shows(surface, facts: facts)), "parked Live chain must stay off surface=\(surface)")
        }

        facts = Self.liveChainFacts(boring: true); #expect(LiveChainHealthChecklist.isComplete(facts))
        #expect(!(LiveChainChromeSurface.allCases.contains { LiveChainChrome.shows($0, facts: facts) }))

        facts = Self.liveChainFacts(isStreaming: true); facts.isPreview = true
        #expect(!(LiveChainChromeSurface.allCases.contains { LiveChainChrome.shows($0, facts: facts) }))
    }
}

extension DashboardStabilityTests {
    @Test func liveChainStepAndStateAreExhaustive() {
        #expect(LiveChainHealthStep.allCases == [
            .allowOnceHeld,
            .ingestLive,
            .tapSignal,
            .tapGrid,
            .clockJoin,
            .outputLive,
            .hopCalm,
        ])
        #expect(LiveChainHealthStepState.allCases == [.done, .todo, .waiting, .blocked])
        for step in LiveChainHealthStep.allCases {
            #expect(!(LiveChainHealthChecklist.title(for: step).isEmpty), "\(step)")
            for state in LiveChainHealthStepState.allCases {
                let help = LiveChainHealthChecklist.help(for: step, state: state)
                #expect(!(help.isEmpty), "\(step) \(state)")
            }
        }
        for state in LiveChainHealthStepState.allCases {
            #expect(!(state.mark.isEmpty), "\(state)")
        }
        #expect(LiveChainHealthChecklist.title == "Live chain")
        #expect(LiveChainHealthChecklist.title(for: .tapSignal) == "Source has signal while Music plays")
        #expect(LiveChainHealthChecklist.title(for: .tapGrid) == "Source is bit-perfect")
        #expect(LiveChainHealthChecklist.title(for: .clockJoin) == "Sample rate matches track")
        for step in LiveChainHealthStep.allCases {
            let title = LiveChainHealthChecklist.title(for: step)
            #expect(!(title.contains("TAP container")), "\(step): \(title)")
            if step == .tapGrid || step == .tapSignal {
                #expect(title.contains("Source"), "\(step): \(title)")
            }
        }
        for step in LiveChainHealthStep.allCases {
            for state in LiveChainHealthStepState.allCases {
                let help = LiveChainHealthChecklist.help(for: step, state: state)
                #expect(!(help.contains("TAP container")), "\(step) \(state)")
                #expect(!(help.contains("TAP IO")), "\(step) \(state): \(help)")
                #expect(!(help.contains("process tap")), "\(step) \(state): \(help)")
                #expect(!(help.contains("tap aggregate")), "\(step) \(state): \(help)")
            }
        }
        let allowWaiting = LiveChainHealthChecklist.help(for: .allowOnceHeld, state: .waiting)
        #expect(allowWaiting.contains("System Audio Recording"), "\(allowWaiting)")
        #expect(!(allowWaiting.contains("cdhash")), "\(allowWaiting)")
        #expect(!(allowWaiting.contains("Team-signed")), "\(allowWaiting)")
        #expect(!(allowWaiting.contains("Team ID")), "\(allowWaiting)")
        #expect(LiveChainHealthChecklist.help(for: .clockJoin, state: .waiting).contains("Source audio clock"))
        let clockJoinTodo = LiveChainHealthChecklist.help(for: .clockJoin, state: .todo)
        #expect(clockJoinTodo.contains("Source clock"), "\(clockJoinTodo)")
        #expect(!(clockJoinTodo.contains("NominalSampleRate")), "\(clockJoinTodo)")
        #expect(!(clockJoinTodo.contains("gridHunt")), "\(clockJoinTodo)")
        #expect(!(clockJoinTodo.contains("requestMixClock")), "\(clockJoinTodo)")
        #expect(LiveChainHealthChecklist.help(for: .hopCalm, state: .waiting).contains("sample-rate hop"))
        let tapGridWaiting = LiveChainHealthChecklist.help(for: .tapGrid, state: .waiting)
        #expect(tapGridWaiting.contains("16-bit or 24-bit"), "\(tapGridWaiting)")
        #expect(tapGridWaiting.contains("sliding grid window"), "\(tapGridWaiting)")
        #expect(!(tapGridWaiting.contains("2/2")), "\(tapGridWaiting)")
        let clockJoinWaiting = LiveChainHealthChecklist.help(for: .clockJoin, state: .waiting)
        #expect(clockJoinWaiting.contains("track sample rate"), "\(clockJoinWaiting)")
        #expect(!(clockJoinWaiting.contains("mix-hunt")), "\(clockJoinWaiting)")
        let outputWaiting = LiveChainHealthChecklist.help(for: .outputLive, state: .waiting)
        #expect(outputWaiting.contains("sample rate"), "\(outputWaiting)")
        #expect(!(outputWaiting.contains("mix hunt")), "\(outputWaiting)")
    }

    @Test func liveChainHiddenUntilStreamingAndIncomplete() {
        var facts = Self.liveChainFacts()
        #expect(!(LiveChainHealthChecklist.shows(facts)), "idle setup is First Listen, not this strip")
        #expect(!(LiveChainHealthChecklist.isComplete(facts)))
        facts.isStreaming = true
        #expect(LiveChainHealthChecklist.shows(facts))
        facts = Self.liveChainFacts(boring: true)
        #expect(LiveChainHealthChecklist.isComplete(facts))
        #expect(!(LiveChainHealthChecklist.shows(facts)))
        facts.isPreview = true
        facts.isStreaming = false
        for step in LiveChainHealthStep.allCases {
            #expect(LiveChainHealthChecklist.state(for: step, facts: facts) == .done, "\(step)")
        }
        #expect(LiveChainHealthChecklist.isComplete(facts))
        #expect(!(LiveChainHealthChecklist.shows(facts)))
    }

    @Test func liveChainAllowOnceAndIngestBranches() {
        var facts = Self.liveChainFacts(isStreaming: true)
        for permission in CaptureRecordPermission.allCases {
            facts.mic = permission
            facts.tccMinted = false
            facts.tapInstalled = false
            let want: LiveChainHealthStepState = switch permission {
            case .granted: .todo
            case .undetermined: .waiting
            case .denied: .blocked
            }
            #expect(LiveChainHealthChecklist.state(for: .allowOnceHeld, facts: facts) == want, "\(permission)")
        }
        facts.mic = .granted
        facts.usesProcessTap = false
        #expect(LiveChainHealthChecklist.state(for: .allowOnceHeld, facts: facts) == .done)
        facts.usesProcessTap = true
        facts.tapInstalled = true
        #expect(LiveChainHealthChecklist.state(for: .allowOnceHeld, facts: facts) == .waiting)
        facts.tccMinted = true
        #expect(LiveChainHealthChecklist.state(for: .allowOnceHeld, facts: facts) == .done)

        facts = Self.liveChainFacts()
        #expect(LiveChainHealthChecklist.state(for: .ingestLive, facts: facts) == .todo)
        facts.isStreaming = true
        facts.phase = .preparing
        #expect(LiveChainHealthChecklist.state(for: .ingestLive, facts: facts) == .waiting)
        facts.phase = .playing
        #expect(LiveChainHealthChecklist.state(for: .ingestLive, facts: facts) == .done)
        facts.phase = .failed
        #expect(LiveChainHealthChecklist.state(for: .ingestLive, facts: facts) == .blocked)
        facts.isStreaming = false
        #expect(LiveChainHealthChecklist.state(for: .ingestLive, facts: facts) == .blocked)
    }

    @Test func liveChainTapSilentVsGridCartesian() {
        var facts = Self.liveChainFacts(isStreaming: true, musicPlaying: false, tapSilent: true)
        #expect(LiveChainHealthChecklist.state(for: .tapSignal, facts: facts) == .waiting)
        facts.musicPlaying = true
        #expect(LiveChainHealthChecklist.state(for: .tapSignal, facts: facts) == .blocked)
        facts.tapSilent = false
        #expect(LiveChainHealthChecklist.state(for: .tapSignal, facts: facts) == .done)
        facts.isStreaming = false
        #expect(LiveChainHealthChecklist.state(for: .tapSignal, facts: facts) == .todo)

        facts = Self.liveChainFacts(isStreaming: true)
        #expect(LiveChainHealthChecklist.state(for: .tapGrid, facts: facts) == .waiting)
        facts.gridConfirmed = true
        #expect(LiveChainHealthChecklist.state(for: .tapGrid, facts: facts) == .done)
        facts.modified24 = true
        #expect(LiveChainHealthChecklist.state(for: .tapGrid, facts: facts) == .blocked)
        facts.gridConfirmed = false
        #expect(LiveChainHealthChecklist.state(for: .tapGrid, facts: facts) == .blocked)
        facts.isStreaming = false
        facts.modified24 = false
        #expect(LiveChainHealthChecklist.state(for: .tapGrid, facts: facts) == .todo)
    }

    @Test func liveChainClockJoinUsesHoldingEveryCase() {
        var facts = Self.liveChainFacts(isStreaming: true)
        #expect(LiveChainHealthChecklist.state(for: .clockJoin, facts: facts) == .waiting)
        facts.clockMatches = true
        #expect(LiveChainHealthChecklist.state(for: .clockJoin, facts: facts) == .done)
        facts.localDACHolding = true
        #expect(LiveChainHealthChecklist.state(for: .clockJoin, facts: facts) == .waiting)
        facts.localDACHolding = false
        facts.clockMatches = false
        facts.musicPlaying = true
        #expect(LiveChainHealthChecklist.state(for: .clockJoin, facts: facts) == .blocked)
        facts.musicPlaying = false
        #expect(LiveChainHealthChecklist.state(for: .clockJoin, facts: facts) == .waiting)
        facts.isStreaming = false
        #expect(LiveChainHealthChecklist.state(for: .clockJoin, facts: facts) == .todo)
    }

    @Test func liveChainOutputLocalDACVsHTTP() {
        var facts = Self.liveChainFacts(isStreaming: true, usesHTTPOut: false)
        #expect(LiveChainHealthChecklist.state(for: .outputLive, facts: facts) == .done)
        facts.localDACHolding = true
        #expect(LiveChainHealthChecklist.state(for: .outputLive, facts: facts) == .waiting)
        facts.usesHTTPOut = true
        facts.httpSinkIdle = false
        #expect(LiveChainHealthChecklist.state(for: .outputLive, facts: facts) == .done, "HTTP serving wins over Local DAC hold on the remote path")
        facts.httpSinkIdle = true
        #expect(LiveChainHealthChecklist.state(for: .outputLive, facts: facts) == .blocked)
        facts.isStreaming = false
        #expect(LiveChainHealthChecklist.state(for: .outputLive, facts: facts) == .todo)
    }

    @Test func liveChainHopCalmWaitExpiredAndReclockPhase() {
        var facts = Self.liveChainFacts(isStreaming: true, reclockPhase: .ready)
        #expect(LiveChainHealthChecklist.state(for: .hopCalm, facts: facts) == .done)
        facts.reclockPhase = .pipeRebuild
        #expect(LiveChainHealthChecklist.state(for: .hopCalm, facts: facts) == .done)
        facts.localDACHolding = true
        #expect(LiveChainHealthChecklist.state(for: .hopCalm, facts: facts) == .waiting)
        for phase in [ReclockPhase.matching, .reclocking] as [ReclockPhase] {
            facts.reclockPhase = phase
            facts.localDACHolding = false
            #expect(LiveChainHealthChecklist.state(for: .hopCalm, facts: facts) == .waiting, "\(phase)")
        }
        facts.holdExpired = true
        facts.reclockPhase = .ready
        #expect(LiveChainHealthChecklist.state(for: .hopCalm, facts: facts) == .blocked)
        facts.holdExpired = false
        facts.isStreaming = false
        #expect(LiveChainHealthChecklist.state(for: .hopCalm, facts: facts) == .todo)
        for phase in ReclockPhase.allCases {
            facts = Self.liveChainFacts(isStreaming: true, reclockPhase: phase)
            let state = LiveChainHealthChecklist.state(for: .hopCalm, facts: facts)
            #expect(!(LiveChainHealthChecklist.help(for: .hopCalm, state: state).isEmpty), "\(phase)")
        }
    }

    @Test func liveChainSummaryNextAndChromeWiring() {
        var facts = Self.liveChainFacts(isStreaming: true)
        #expect(LiveChainHealthChecklist.nextIncomplete(facts) == .allowOnceHeld)
        let doneWhileOpen = LiveChainHealthStep.allCases.filter {
            LiveChainHealthChecklist.state(for: $0, facts: facts) == .done
        }.count
        #expect(LiveChainHealthChecklist.summaryLine(facts) == "\(doneWhileOpen)/7 — next: Permissions active")
        #expect(doneWhileOpen > 0, "ingest + Local DAC path can already be green")
        #expect(LiveChainHealthChecklist.listenHover(facts, streaming: false) == nil)
        let hover = LiveChainHealthChecklist.listenHover(facts, streaming: true)
        #expect(hover == LiveChainHealthChecklist.help(for: .allowOnceHeld, state: .todo))

        facts = Self.liveChainFacts(boring: true)
        #expect(LiveChainHealthChecklist.isComplete(facts))
        #expect(LiveChainHealthChecklist.nextIncomplete(facts) == nil)
        #expect(LiveChainHealthChecklist.summaryLine(facts) == nil)
        #expect(LiveChainHealthChecklist.listenHover(facts, streaming: true) == nil)

        facts = Self.liveChainFacts(boring: true)
        facts.isStreaming = true
        facts.musicPlaying = true
        facts.tapSilent = true
        #expect(LiveChainHealthChecklist.nextIncomplete(facts) == .tapSignal)
        #expect(LiveChainHealthChecklist.summaryLine(facts) == "6/7 — next: Source has signal while Music plays")
    }

    @Test func sessionChromeCadenceSplitsAudioAndNonAudioTicks() {
        #expect(SessionChromeCadence.audioVisualHertz == 120)
        #expect(SessionChromeCadence.graphicsTickHertz == 60)
        #expect(SessionChromeCadence.fillBarHertz == 30)
        #expect(SessionChromeCadence.chromeTickHertz == 2)
        #expect(abs((SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: true)) - 0.5) <= 1e-12)
        #expect(SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: false) == 1.0)
        #expect(SessionChromeCadence.policyTickSeconds(streamingOrMonitoring: true) == 0.5)
        #expect(SessionChromeCadence.policyTickSeconds(streamingOrMonitoring: false) == 1.0)
        #expect(SessionChromeCadence.policyTickSeconds(streamingOrMonitoring: true) == SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: true))
        #expect(SessionChromeCadence.policyTickSeconds(streamingOrMonitoring: false) == SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: false))
    }

    @Test func sessionChromeCadenceRoundsDisplayedPlaces() {
        #expect(abs((SessionChromeCadence.rounded(1.25, places: 1)) - 1.3) <= 1e-12)
        #expect(abs((SessionChromeCadence.rounded(-1.25, places: 1)) - -1.3) <= 1e-12)
        #expect(abs((SessionChromeCadence.rounded(1.234, places: 2)) - 1.23) <= 1e-12)
        #expect(abs((SessionChromeCadence.rounded(12.5, places: 0)) - 13) <= 1e-12)
        #expect(abs((SessionChromeCadence.rounded(12.5, places: -3)) - 13) <= 1e-12)
        #expect(abs((SessionChromeCadence.rounded(Float(1.25), places: 1)) - 1.3) <= 1e-5)
        #expect(SessionChromeCadence.rounded(Double.nan, places: 2).isNaN)
        #expect(SessionChromeCadence.rounded(Double.infinity, places: 2) == .infinity)
    }

    @Test @MainActor func displayTimerCadenceSwitchesBetweenIdleAndLive() {
        let session = StreamSession(preview: .idle)
        defer { session.displayTimer?.invalidate() }
        session.analyser.startDisplayTimer()
        let idleTimer = session.displayTimer
        #expect(idleTimer != nil)
        #expect(idleTimer?.timeInterval == 1.0)
        #expect(session.analyser.displayTimerLive == false)

        // Calling updateDisplayTimerCadence without a state change preserves the existing timer.
        _ = session.analyser.updateDisplayTimerCadence()
        #expect(session.displayTimer === idleTimer)

        // Flipping isStreaming switches the display timer to 0.5 s (2 Hz).
        session.setIsStreaming(true)
        let liveTimer = session.displayTimer
        #expect(liveTimer != nil)
        #expect(liveTimer !== idleTimer)
        #expect(abs((liveTimer?.timeInterval ?? 0) - 0.5) <= 1e-12)
        #expect(session.analyser.displayTimerLive == true)

        session.setIsStreaming(false)
        #expect(session.displayTimer?.timeInterval == 1.0)
        #expect(session.analyser.displayTimerLive == false)
    }
}

extension DashboardStabilityTests {
    static func liveChainFacts(
        isStreaming: Bool = false,
        isPreview: Bool = false,
        phase: SessionPhase = .idle,
        mic: CaptureRecordPermission = .granted,
        tccMinted: Bool = false,
        tapInstalled: Bool = false,
        usesProcessTap: Bool = true,
        musicPlaying: Bool = false,
        tapSilent: Bool = false,
        gridConfirmed: Bool = false,
        modified24: Bool = false,
        clockMatches: Bool = false,
        localDACHolding: Bool = false,
        usesHTTPOut: Bool = false,
        httpSinkIdle: Bool = false,
        reclockPhase: ReclockPhase = .matching,
        holdExpired: Bool = false,
        boring: Bool = false
    ) -> LiveChainHealthFacts {
        if boring {
            return LiveChainHealthFacts(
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
        }
        return LiveChainHealthFacts(
            isStreaming: isStreaming,
            isPreview: isPreview,
            phase: phase,
            mic: mic,
            tccMinted: tccMinted,
            tapInstalled: tapInstalled,
            usesProcessTap: usesProcessTap,
            musicPlaying: musicPlaying,
            tapSilent: tapSilent,
            gridConfirmed: gridConfirmed,
            modified24: modified24,
            clockMatches: clockMatches,
            localDACHolding: localDACHolding,
            usesHTTPOut: usesHTTPOut,
            httpSinkIdle: httpSinkIdle,
            reclockPhase: reclockPhase,
            holdExpired: holdExpired
        )
    }

    static func firstRunFacts(
        hasLoopbackDriver: Bool = false,
        systemOutputIsLoopback: Bool = false,
        mic: CaptureRecordPermission = .undetermined,
        musicRunning: Bool = false,
        tccMinted: Bool = false,
        tapInstalled: Bool = false,
        canStart: Bool = false,
        isStreaming: Bool = false,
        usesProcessTap: Bool = true,
        isPreview: Bool = false
    ) -> FirstRunFacts {
        FirstRunFacts(
            hasLoopbackDriver: hasLoopbackDriver,
            systemOutputIsLoopback: systemOutputIsLoopback,
            mic: mic,
            musicRunning: musicRunning,
            tccMinted: tccMinted,
            tapInstalled: tapInstalled,
            canStart: canStart,
            isStreaming: isStreaming,
            usesProcessTap: usesProcessTap,
            isPreview: isPreview
        )
    }
}

extension DashboardStabilityTests {
    struct LiveSinkTopology: Sendable, CustomTestStringConvertible {
        var label: String
        var remote: Bool
        var monitor: Bool
        var selectRenderer: Bool
        var localRenderer: Bool
        var leftoverLocalDAC: Bool = false
        var destination: String
        var sinkHop: String
        var volumeHop: String?
        var armed: Bool
        var pathSinkExclusive: String?
        var pathSinkShared: String?

        var testDescription: String {
            label
        }
    }

    private nonisolated static let liveSinkTopologies: [LiveSinkTopology] = [
        LiveSinkTopology(
            label: "local DAC",
            remote: false,
            monitor: true,
            selectRenderer: false,
            localRenderer: false,
            destination: "KA3",
            sinkHop: "DAC · KA3",
            volumeHop: nil,
            armed: true,
            pathSinkExclusive: "DAC exclusive",
            pathSinkShared: "DAC shared"
        ),
        LiveSinkTopology(
            label: "local renderer",
            remote: false,
            monitor: true,
            selectRenderer: false,
            localRenderer: true,
            destination: "Local renderer · KA3",
            sinkHop: "DAC · KA3",
            volumeHop: nil,
            armed: true,
            pathSinkExclusive: "Local renderer · DAC exclusive",
            pathSinkShared: "Local renderer · DAC shared"
        ),
        LiveSinkTopology(
            label: "renderer only",
            remote: true,
            monitor: false,
            selectRenderer: true,
            localRenderer: false,
            destination: "LSX",
            sinkHop: "Renderer · LSX",
            volumeHop: "Renderer",
            armed: true,
            pathSinkExclusive: "LSX",
            pathSinkShared: "LSX"
        ),
        LiveSinkTopology(
            label: "renderer only unselected",
            remote: true,
            monitor: false,
            selectRenderer: false,
            localRenderer: false,
            destination: "Remote renderer",
            sinkHop: "—",
            volumeHop: "Renderer",
            armed: false,
            pathSinkExclusive: "Remote renderer",
            pathSinkShared: "Remote renderer"
        ),
        LiveSinkTopology(
            label: "renderer and monitor",
            remote: true,
            monitor: true,
            selectRenderer: true,
            localRenderer: false,
            destination: "LSX · KA3",
            sinkHop: "LSX · DAC · KA3",
            volumeHop: nil,
            armed: true,
            pathSinkExclusive: "LSX · DAC exclusive",
            pathSinkShared: "LSX · DAC shared"
        ),
        LiveSinkTopology(
            label: "monitor without renderer",
            remote: true,
            monitor: true,
            selectRenderer: false,
            localRenderer: false,
            destination: "Remote renderer · KA3",
            sinkHop: "Remote renderer · DAC · KA3",
            volumeHop: nil,
            armed: false,
            pathSinkExclusive: "Remote renderer · DAC exclusive",
            pathSinkShared: "Remote renderer · DAC shared"
        ),
        LiveSinkTopology(
            label: "renderer only leftover Local DAC",
            remote: true,
            monitor: false,
            selectRenderer: false,
            localRenderer: false,
            leftoverLocalDAC: true,
            destination: "Remote renderer",
            sinkHop: "—",
            volumeHop: "Renderer",
            armed: false,
            pathSinkExclusive: "Remote renderer",
            pathSinkShared: "Remote renderer"
        ),
        LiveSinkTopology(
            label: "monitor leftover Local DAC",
            remote: true,
            monitor: true,
            selectRenderer: false,
            localRenderer: false,
            leftoverLocalDAC: true,
            destination: "Remote renderer · KA3",
            sinkHop: "Remote renderer · DAC · KA3",
            volumeHop: nil,
            armed: false,
            pathSinkExclusive: "Remote renderer · DAC exclusive",
            pathSinkShared: "Remote renderer · DAC shared"
        ),
    ]

    @Test(arguments: liveSinkTopologies)
    @MainActor
    func liveSignalPathUsesTheArmedSink(_ topology: LiveSinkTopology) throws {
        let session = StreamSession(preview: .idle)
        if topology.localRenderer {
            session.lan.setOutputModeState(.localRenderer)
            session.lan.setSelectedRenderer(.localRenderer)
        } else if topology.remote {
            session.lan.setOutputModeState(.remoteRenderer)
            session.lan.setLANMonitorEnabledState(topology.monitor)
            session.devices.setSelectedMonitorID(topology.monitor ? 42 : 0)
            if topology.selectRenderer {
                try session.lan.setSelectedRenderer(DLNARenderer(
                    name: "LSX",
                    location: #require(URL(string: "http://192.168.1.9:9000/desc.xml")),
                    controlURL: URL(string: "http://192.168.1.9:9000/AVTransport/ctrl"),
                    connectionManagerURL: nil,
                    renderingControlURL: URL(string: "http://192.168.1.9:9000/RenderingControl/ctrl"),
                    kind: .remoteRenderer
                ))
            } else if topology.leftoverLocalDAC {
                session.lan.setSelectedRenderer(.localDAC)
            } else {
                session.lan.setSelectedRenderer(nil)
            }
        }
        if topology.monitor {
            if session.devices.selectedMonitorID == 0 {
                session.devices.setSelectedMonitorID(42)
            }
            session.devices.monitorOutputName = "KA3"
        }
        let facts = session.outputSinkFacts
        #expect(session.showsDAC == topology.monitor, "\(topology.label)")
        #expect(OutputSinkChrome.destinationLabel(facts) == topology.destination, "\(topology.label)")
        #expect(session.setupLiveFacts.destinationLabel == topology.destination, "\(topology.label)")
        #expect(
            OutputSinkChrome.httpOutRendererRow(facts) == (
                topology.localRenderer
                    ? (OutputSinkChrome.named(facts.rendererName) ?? "Local renderer")
                    : topology.remote
                    ? (topology.selectRenderer ? "LSX" : "None selected")
                    : "—"
            ),
            "\(topology.label)"
        )
        #expect(OutputSinkChrome.sinkArmed(facts) == topology.armed, "\(topology.label)")
        let sink = session.signalPathSnapshot.hopsList.first { $0.hopID == .sink }
        #expect(sink?.detailText == topology.sinkHop, "\(topology.label)")
        let volume = session.signalPathSnapshot.hopsList.first { $0.hopID == .volume }
        if let volumeHop = topology.volumeHop {
            #expect(volume?.detailText == volumeHop, "\(topology.label)")
            #expect(volume?.tone != Int32(quantapSignalPathToneAmber), "\(topology.label)")
        } else {
            #expect(OutputSinkChrome.volumeHopDetail(usesLocalDAC: session.showsDAC) == nil, "\(topology.label)")
        }
        #expect(
            OutputSinkChrome.diagnosticsPathSink(facts: facts, dacExclusive: true) == topology.pathSinkExclusive,
            "\(topology.label)"
        )
        #expect(
            OutputSinkChrome.diagnosticsPathSink(facts: facts, dacExclusive: false) == topology.pathSinkShared,
            "\(topology.label)"
        )
        let report = DiagnosticsSummaryReport.build(session: session)
        #expect(report.contains(OutputSinkChrome.diagnosticsOutputLine(
            facts: facts,
            integerClient: session.devices.dacHALClientKind.isInteger,
            hardwareVolume: session.volume.usesHardwareVolume,
            exclusive: session.devices.dacExclusive
        )), "\(topology.label)")
        #expect(OutputSinkChrome.checklistMatchesLoopback(
            usesLocalDAC: session.usesLocalDAC,
            monitorID: session.devices.selectedMonitorID,
            loopbackID: session.devices.selectedLoopbackID
        ) == (
            session.usesLocalDAC
                && session.devices.selectedMonitorID != 0
                && session.devices.selectedMonitorID == session.devices.selectedLoopbackID
        ), "\(topology.label)")
    }

    @Test
    @MainActor
    func musicDisplayKeepsConfirmedDepthWhenPlayDepthIsHeldAt24() {
        let session = StreamSession(preview: .idle)
        let held = StreamFormat(sampleRate: 44_100, bitDepth: 24, channels: 2)
        session.inputFormat = held
        let confirmed = session.musicSourceDisplayFormat(held, confirmBits: 16)
        #expect(confirmed.bitDepth == 16)
        let unknown = session.musicSourceDisplayFormat(held, confirmBits: 0)
        #expect(unknown.bitDepth == 16)
        let later = session.musicSourceDisplayFormat(
            StreamFormat(sampleRate: 44_100, bitDepth: 0, channels: 2),
            confirmBits: 0
        )
        #expect(later.bitDepth == 16)
    }

    @Test
    @MainActor
    func musicConfirmedDepthClearsOnStopAndSourceSwitch() async {
        let session = StreamSession(preview: .idle)
        let held24 = StreamFormat(sampleRate: 44_100, bitDepth: 24, channels: 2)
        session.inputFormat = held24
        #expect(session.musicSourceDisplayFormat(held24, confirmBits: 16).bitDepth == 16)
        #expect(session.music.lastConfirmedMusicBits == 16)

        await session.output.stopStreaming()
        #expect(session.music.lastConfirmedMusicBits == 0)
        #expect(session.musicSourceDisplayFormat(held24, confirmBits: 0).bitDepth == 24)

        #expect(session.musicSourceDisplayFormat(held24, confirmBits: 16).bitDepth == 16)
        session.output.noteStreamingStopped()
        #expect(session.music.lastConfirmedMusicBits == 0)

        #expect(session.musicSourceDisplayFormat(held24, confirmBits: 16).bitDepth == 16)
        session.playbackEngine.switchSource(to: .localFiles)
        #expect(session.music.lastConfirmedMusicBits == 0)
        session.playbackEngine.switchSource(to: .appleMusic)
        #expect(session.music.lastConfirmedMusicBits == 0)
        #expect(session.musicSourceDisplayFormat(held24, confirmBits: 0).bitDepth == 24)
    }
}
