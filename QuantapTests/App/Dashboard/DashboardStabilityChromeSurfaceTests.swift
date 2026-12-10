@testable import Quantap
import SwiftUI
import XCTest

extension DashboardStabilityTests {
    func testFirstRunChromeSurfacesNeverFlashMainInline() {
        XCTAssertEqual(FirstRunChromeSurface.allCases, [.mainInline, .setupWindowChecklist, .headerBadge]); var facts = Self.firstRunFacts()
        // Parked: Setup / badge never paint First Listen.
        for dismissed in [false, true] {
            for surface in FirstRunChromeSurface.allCases {
                XCTAssertFalse(
                    FirstRunChrome.shows(surface, facts: facts, dismissed: dismissed),
                    "parked First Listen must stay off surface=\(surface) dismissed=\(dismissed)"
                )
            }
        }
        facts.isStreaming = true
        for surface in FirstRunChromeSurface.allCases {
            XCTAssertFalse(FirstRunChrome.shows(surface, facts: facts, dismissed: false), "\(surface)")
        }
    }

    func testLiveChainChromeSurfacesNeverFlashMainInline() {
        XCTAssertEqual(LiveChainChromeSurface.allCases, [.mainInline, .setupWindowChecklist, .headerBadge]); var facts = Self.liveChainFacts()
        XCTAssertFalse(LiveChainChrome.shows(.mainInline, facts: facts), "mainInline must stay false while idle")
        XCTAssertFalse(LiveChainChrome.shows(.headerBadge, facts: facts)); XCTAssertFalse(LiveChainChrome.shows(.setupWindowChecklist, facts: facts))

        facts = Self.liveChainFacts(isStreaming: true); XCTAssertTrue(LiveChainBoringChecklist.shows(facts), "policy still knows the chain is open")
        // Parked: Setup / badge never paint Live chain.
        for surface in LiveChainChromeSurface.allCases {
            XCTAssertFalse(LiveChainChrome.shows(surface, facts: facts), "parked Live chain must stay off surface=\(surface)")
        }

        facts = Self.liveChainFacts(boring: true); XCTAssertTrue(LiveChainBoringChecklist.isComplete(facts))
        XCTAssertFalse(LiveChainChromeSurface.allCases.contains { LiveChainChrome.shows($0, facts: facts) })

        facts = Self.liveChainFacts(isStreaming: true); facts.isPreview = true
        XCTAssertFalse(LiveChainChromeSurface.allCases.contains { LiveChainChrome.shows($0, facts: facts) })
    }
}

extension DashboardStabilityTests {
    func testLiveChainStepAndStateAreExhaustive() {
        XCTAssertEqual(
            LiveChainBoringStep.allCases,
            [
                .allowOnceHeld,
                .ingestLive,
                .tapSignal,
                .tapGrid,
                .clockJoin,
                .outputLive,
                .hopCalm,
            ]
        )
        XCTAssertEqual(LiveChainBoringStepState.allCases, [.done, .todo, .waiting, .blocked])
        for step in LiveChainBoringStep.allCases {
            XCTAssertFalse(LiveChainBoringChecklist.title(for: step).isEmpty, "\(step)")
            for state in LiveChainBoringStepState.allCases {
                let help = LiveChainBoringChecklist.help(for: step, state: state)
                XCTAssertFalse(help.isEmpty, "\(step) \(state)")
            }
        }
        for state in LiveChainBoringStepState.allCases {
            XCTAssertFalse(state.mark.isEmpty, "\(state)")
        }
        XCTAssertEqual(LiveChainBoringChecklist.title, "Live chain")
        XCTAssertEqual(LiveChainBoringChecklist.title(for: .tapSignal), "Source has signal while Music plays")
        XCTAssertEqual(LiveChainBoringChecklist.title(for: .tapGrid), "Source grid on grid")
        XCTAssertEqual(LiveChainBoringChecklist.title(for: .clockJoin), "Source clock joins the file")
        for step in LiveChainBoringStep.allCases {
            let title = LiveChainBoringChecklist.title(for: step)
            XCTAssertFalse(title.contains("TAP container"), "\(step): \(title)")
            if step == .tapGrid || step == .clockJoin || step == .tapSignal {
                XCTAssertTrue(title.contains("Source"), "\(step): \(title)")
            }
        }
        for step in LiveChainBoringStep.allCases {
            for state in LiveChainBoringStepState.allCases {
                let help = LiveChainBoringChecklist.help(for: step, state: state)
                XCTAssertFalse(help.contains("TAP container"), "\(step) \(state)")
                XCTAssertFalse(help.contains("TAP IO"), "\(step) \(state): \(help)")
                XCTAssertFalse(help.contains("process tap"), "\(step) \(state): \(help)")
                XCTAssertFalse(help.contains("tap aggregate"), "\(step) \(state): \(help)")
            }
        }
        let allowWaiting = LiveChainBoringChecklist.help(for: .allowOnceHeld, state: .waiting)
        XCTAssertTrue(allowWaiting.contains("Source aggregate"), allowWaiting)
        XCTAssertTrue(allowWaiting.contains("cdhash"), allowWaiting)
        XCTAssertTrue(allowWaiting.contains("ad-hoc"), allowWaiting)
        XCTAssertFalse(allowWaiting.contains("Team-signed"), allowWaiting)
        XCTAssertFalse(allowWaiting.contains("Team ID"), allowWaiting)
        XCTAssertTrue(LiveChainBoringChecklist.help(for: .clockJoin, state: .waiting).contains("Mix Get is not Source IO"))
        let clockJoinTodo = LiveChainBoringChecklist.help(for: .clockJoin, state: .todo)
        XCTAssertTrue(clockJoinTodo.contains("NominalSampleRate"), clockJoinTodo)
        XCTAssertTrue(clockJoinTodo.contains("gridHunt"), clockJoinTodo)
        XCTAssertTrue(clockJoinTodo.contains("userOverride"), clockJoinTodo)
        XCTAssertFalse(clockJoinTodo.contains("requestMixClock"), clockJoinTodo)
        XCTAssertTrue(LiveChainBoringChecklist.help(for: .hopCalm, state: .waiting).contains("pipeRebuild"))
        let tapGridWaiting = LiveChainBoringChecklist.help(for: .tapGrid, state: .waiting)
        XCTAssertTrue(tapGridWaiting.contains("16 or 24"), tapGridWaiting)
        XCTAssertTrue(tapGridWaiting.contains("depth window"), tapGridWaiting)
        XCTAssertFalse(tapGridWaiting.contains("2/2"), tapGridWaiting)
        let clockJoinWaiting = LiveChainBoringChecklist.help(for: .clockJoin, state: .waiting)
        XCTAssertTrue(clockJoinWaiting.contains("grid-hunt"), clockJoinWaiting)
        XCTAssertFalse(clockJoinWaiting.contains("mix-hunt"), clockJoinWaiting)
        let outputWaiting = LiveChainBoringChecklist.help(for: .outputLive, state: .waiting)
        XCTAssertTrue(outputWaiting.contains("grid hunt"), outputWaiting)
        XCTAssertFalse(outputWaiting.contains("mix hunt"), outputWaiting)
    }

    func testLiveChainHiddenUntilStreamingAndIncomplete() {
        var facts = Self.liveChainFacts()
        XCTAssertFalse(LiveChainBoringChecklist.shows(facts), "idle setup is First Listen, not this strip")
        XCTAssertFalse(LiveChainBoringChecklist.isComplete(facts))
        facts.isStreaming = true
        XCTAssertTrue(LiveChainBoringChecklist.shows(facts))
        facts = Self.liveChainFacts(boring: true)
        XCTAssertTrue(LiveChainBoringChecklist.isComplete(facts))
        XCTAssertFalse(LiveChainBoringChecklist.shows(facts))
        facts.isPreview = true
        facts.isStreaming = false
        for step in LiveChainBoringStep.allCases {
            XCTAssertEqual(LiveChainBoringChecklist.state(for: step, facts: facts), .done, "\(step)")
        }
        XCTAssertTrue(LiveChainBoringChecklist.isComplete(facts))
        XCTAssertFalse(LiveChainBoringChecklist.shows(facts))
    }

    func testLiveChainAllowOnceAndIngestBranches() {
        var facts = Self.liveChainFacts(isStreaming: true)
        for permission in CaptureRecordPermission.allCases {
            facts.mic = permission
            facts.tccMinted = false
            facts.tapInstalled = false
            let want: LiveChainBoringStepState = switch permission {
            case .granted: .todo
            case .undetermined: .waiting
            case .denied: .blocked
            }
            XCTAssertEqual(LiveChainBoringChecklist.state(for: .allowOnceHeld, facts: facts), want, "\(permission)")
        }
        facts.mic = .granted
        facts.usesProcessTap = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .allowOnceHeld, facts: facts), .done)
        facts.usesProcessTap = true
        facts.tapInstalled = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .allowOnceHeld, facts: facts), .waiting)
        facts.tccMinted = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .allowOnceHeld, facts: facts), .done)

        facts = Self.liveChainFacts()
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .ingestLive, facts: facts), .todo)
        facts.isStreaming = true
        facts.phase = .preparing
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .ingestLive, facts: facts), .waiting)
        facts.phase = .playing
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .ingestLive, facts: facts), .done)
        facts.phase = .failed
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .ingestLive, facts: facts), .blocked)
        facts.isStreaming = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .ingestLive, facts: facts), .blocked)
    }

    func testLiveChainTapSilentVsGridCartesian() {
        var facts = Self.liveChainFacts(isStreaming: true, musicPlaying: false, tapSilent: true)
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .tapSignal, facts: facts), .waiting)
        facts.musicPlaying = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .tapSignal, facts: facts), .blocked)
        facts.tapSilent = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .tapSignal, facts: facts), .done)
        facts.isStreaming = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .tapSignal, facts: facts), .todo)

        facts = Self.liveChainFacts(isStreaming: true)
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .tapGrid, facts: facts), .waiting)
        facts.gridConfirmed = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .tapGrid, facts: facts), .done)
        facts.modified24 = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .tapGrid, facts: facts), .blocked)
        facts.gridConfirmed = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .tapGrid, facts: facts), .blocked)
        facts.isStreaming = false
        facts.modified24 = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .tapGrid, facts: facts), .todo)
    }

    func testLiveChainClockJoinUsesHoldingEveryCase() {
        var facts = Self.liveChainFacts(isStreaming: true)
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .clockJoin, facts: facts), .waiting)
        facts.clockMatches = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .clockJoin, facts: facts), .done)
        facts.localDACHolding = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .clockJoin, facts: facts), .waiting)
        facts.localDACHolding = false
        facts.clockMatches = false
        facts.musicPlaying = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .clockJoin, facts: facts), .blocked)
        facts.musicPlaying = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .clockJoin, facts: facts), .waiting)
        facts.isStreaming = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .clockJoin, facts: facts), .todo)
    }

    func testLiveChainOutputLocalDACVsHTTP() {
        var facts = Self.liveChainFacts(isStreaming: true, usesHTTPOut: false)
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .outputLive, facts: facts), .done)
        facts.localDACHolding = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .outputLive, facts: facts), .waiting)
        facts.usesHTTPOut = true
        facts.httpSinkIdle = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .outputLive, facts: facts), .done,
                       "HTTP serving wins over Local DAC hold on the remote path")
        facts.httpSinkIdle = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .outputLive, facts: facts), .blocked)
        facts.isStreaming = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .outputLive, facts: facts), .todo)
    }

    func testLiveChainHopCalmWaitExpiredAndReclockPhase() {
        var facts = Self.liveChainFacts(isStreaming: true, reclockPhase: .ready)
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .hopCalm, facts: facts), .done)
        facts.reclockPhase = .pipeRebuild
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .hopCalm, facts: facts), .done)
        facts.localDACHolding = true
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .hopCalm, facts: facts), .waiting)
        for phase in [ReclockPhase.matching, .reclocking] as [ReclockPhase] {
            facts.reclockPhase = phase
            facts.localDACHolding = false
            XCTAssertEqual(LiveChainBoringChecklist.state(for: .hopCalm, facts: facts), .waiting, "\(phase)")
        }
        facts.holdExpired = true
        facts.reclockPhase = .ready
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .hopCalm, facts: facts), .blocked)
        facts.holdExpired = false
        facts.isStreaming = false
        XCTAssertEqual(LiveChainBoringChecklist.state(for: .hopCalm, facts: facts), .todo)
        for phase in ReclockPhase.allCases {
            facts = Self.liveChainFacts(isStreaming: true, reclockPhase: phase)
            let state = LiveChainBoringChecklist.state(for: .hopCalm, facts: facts)
            XCTAssertFalse(LiveChainBoringChecklist.help(for: .hopCalm, state: state).isEmpty, "\(phase)")
        }
    }

    func testLiveChainSummaryNextAndChromeWiring() {
        var facts = Self.liveChainFacts(isStreaming: true)
        XCTAssertEqual(LiveChainBoringChecklist.nextIncomplete(facts), .allowOnceHeld)
        let doneWhileOpen = LiveChainBoringStep.allCases.filter {
            LiveChainBoringChecklist.state(for: $0, facts: facts) == .done
        }.count
        XCTAssertEqual(LiveChainBoringChecklist.summaryLine(facts), "\(doneWhileOpen)/7 — next: Allow-once held (no second sheet)")
        XCTAssertGreaterThan(doneWhileOpen, 0, "ingest + Local DAC path can already be green")
        XCTAssertNil(LiveChainBoringChecklist.listenHover(facts, streaming: false))
        let hover = LiveChainBoringChecklist.listenHover(facts, streaming: true)
        XCTAssertEqual(hover, LiveChainBoringChecklist.help(for: .allowOnceHeld, state: .todo))

        facts = Self.liveChainFacts(boring: true)
        XCTAssertTrue(LiveChainBoringChecklist.isComplete(facts))
        XCTAssertNil(LiveChainBoringChecklist.nextIncomplete(facts))
        XCTAssertNil(LiveChainBoringChecklist.summaryLine(facts))
        XCTAssertNil(LiveChainBoringChecklist.listenHover(facts, streaming: true))

        facts = Self.liveChainFacts(boring: true)
        facts.isStreaming = true
        facts.musicPlaying = true
        facts.tapSilent = true
        XCTAssertEqual(LiveChainBoringChecklist.nextIncomplete(facts), .tapSignal)
        XCTAssertEqual(LiveChainBoringChecklist.summaryLine(facts), "6/7 — next: Source has signal while Music plays")
    }

    func testSessionChromeCadenceSplitsAudioAndNonAudioTicks() {
        XCTAssertEqual(SessionChromeCadence.audioVisualHertz, 120)
        XCTAssertEqual(SessionChromeCadence.graphicsTickHertz, 60)
        XCTAssertEqual(SessionChromeCadence.fillBarHertz, 30)
        XCTAssertEqual(SessionChromeCadence.chromeTickHertz, 2)
        XCTAssertEqual(SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: true), 0.5, accuracy: 1e-12)
        XCTAssertEqual(SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: false), 1.0)
        XCTAssertEqual(SessionChromeCadence.policyTickSeconds(streamingOrMonitoring: true), 0.5)
        XCTAssertEqual(SessionChromeCadence.policyTickSeconds(streamingOrMonitoring: false), 1.0)
        XCTAssertEqual(
            SessionChromeCadence.policyTickSeconds(streamingOrMonitoring: true),
            SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: true)
        )
        XCTAssertEqual(
            SessionChromeCadence.policyTickSeconds(streamingOrMonitoring: false),
            SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: false)
        )
    }

    func testSessionChromeCadenceRoundsDisplayedPlaces() {
        XCTAssertEqual(SessionChromeCadence.rounded(1.25, places: 1), 1.3, accuracy: 1e-12)
        XCTAssertEqual(SessionChromeCadence.rounded(-1.25, places: 1), -1.3, accuracy: 1e-12)
        XCTAssertEqual(SessionChromeCadence.rounded(1.234, places: 2), 1.23, accuracy: 1e-12)
        XCTAssertEqual(SessionChromeCadence.rounded(12.5, places: 0), 13, accuracy: 1e-12)
        XCTAssertEqual(SessionChromeCadence.rounded(12.5, places: -3), 13, accuracy: 1e-12)
        XCTAssertEqual(SessionChromeCadence.rounded(Float(1.25), places: 1), 1.3, accuracy: 1e-5)
        XCTAssertTrue(SessionChromeCadence.rounded(Double.nan, places: 2).isNaN)
        XCTAssertEqual(SessionChromeCadence.rounded(Double.infinity, places: 2), .infinity)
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
    ) -> LiveChainBoringFacts {
        if boring {
            return LiveChainBoringFacts(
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
        return LiveChainBoringFacts(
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
