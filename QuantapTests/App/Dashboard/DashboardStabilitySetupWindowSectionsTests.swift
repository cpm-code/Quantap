@testable import Quantap
import SwiftUI
import XCTest

extension DashboardStabilityTests {
    func testSetupWindowSectionsAndLiveOverviewBranches() {
        XCTAssertEqual(QuantapSetupWindow.title, "Setup"); XCTAssertEqual(QuantapSetupWindow.id, "quantap-setup")
        XCTAssertEqual(SetupWindowSection.allCases, [.firstListen, .liveChain, .settingsOverview, .logging, .liveValues, .clearActions])
        XCTAssertTrue(SetupWindowSection.allCases.allSatisfy { !SetupWindowChrome.title(for: $0).isEmpty })
        XCTAssertEqual(SetupWindowChrome.title(for: .liveChain), LiveChainBoringChecklist.title)
        XCTAssertEqual(
            SetupWindowChrome.help(for: .liveChain),
            "Source → pack → Local DAC / HTTP is calm when every step is green. No HAL write or second Start to “fix” a sheet. MAJOR stays 0 until this stays boring."
        )
        XCTAssertEqual(
            SetupWindowChrome.help(for: .logging),
            "Quiet is errors and health pressure. General is the shipped default and still gives a lead on issues. Debug adds verbose lines only for the areas you tick, so you can isolate a path without the rest."
        )
        for section in [SetupWindowSection.firstListen, .settingsOverview, .liveValues, .clearActions] {
            XCTAssertNil(SetupWindowChrome.help(for: section), "\(section)")
        }
        var facts = Self.firstRunFacts(); let idleLive = Self.liveChainFacts()
        XCTAssertFalse(
            SetupWindowChrome.shows(
                .firstListen,
                firstRunFacts: facts,
                firstRunDismissed: false,
                liveChainFacts: idleLive
            ),
            "First Listen parked — Setup section stays off"
        )
        XCTAssertFalse(SetupWindowChrome.shows(.firstListen, firstRunFacts: facts, firstRunDismissed: true, liveChainFacts: idleLive))
        XCTAssertFalse(
            SetupWindowChrome.shows(
                .liveChain,
                firstRunFacts: facts,
                firstRunDismissed: false,
                liveChainFacts: idleLive
            ),
            "Live chain parked"
        )
        for section in [SetupWindowSection.settingsOverview, .logging, .liveValues, .clearActions] {
            XCTAssertTrue(
                SetupWindowChrome.shows(
                    section,
                    firstRunFacts: facts,
                    firstRunDismissed: true,
                    liveChainFacts: idleLive
                ),
                "\(section)"
            )
        }
        facts.isStreaming = true
        XCTAssertFalse(SetupWindowChrome.shows(.firstListen, firstRunFacts: facts, firstRunDismissed: false, liveChainFacts: idleLive))
        let openLive = Self.liveChainFacts(isStreaming: true)
        XCTAssertFalse(
            SetupWindowChrome.shows(
                .liveChain,
                firstRunFacts: facts,
                firstRunDismissed: false,
                liveChainFacts: openLive
            ),
            "Live chain parked — Setup section stays off even while streaming"
        )
        let boringLive = Self.liveChainFacts(boring: true)
        XCTAssertFalse(
            SetupWindowChrome.shows(
                .liveChain,
                firstRunFacts: facts,
                firstRunDismissed: false,
                liveChainFacts: boringLive
            ),
            "Live chain parked — Setup section stays off when complete"
        )

        XCTAssertEqual(SetupSettingsTopic.allCases.count, 6)
        for topic in SetupSettingsTopic.allCases {
            XCTAssertFalse(SetupSettingsOverview.title(for: topic).isEmpty, "\(topic)")
            let caption = SetupSettingsOverview.caption(for: topic); XCTAssertFalse(caption.isEmpty, "\(topic)")
            XCTAssertFalse(
                caption.contains("process-tap") || caption.contains("process tap"),
                "\(topic) must not paint process-tap product wording: \(caption)"
            )
            XCTAssertFalse(
                caption.contains("tap aggregate") || caption.contains("CATap"),
                "\(topic) must not paint tap-aggregate/CATap product wording: \(caption)"
            )
        }
        XCTAssertEqual(SetupSettingsOverview.title(for: .trackSampleRateHistory), "Track sample-rate history")
        XCTAssertTrue(SetupSettingsOverview.caption(for: .trackSampleRateHistory).contains("track-rate.sqlite"))
        XCTAssertTrue(SetupSettingsOverview.caption(for: .trackSampleRateHistory).contains("forget the current track"))
        XCTAssertTrue(SetupSettingsOverview.caption(for: .trackSampleRateHistory).contains("default off"))
        XCTAssertEqual(SetupClearChrome.useHistoryTitle, "Use track sample-rate history"); XCTAssertFalse(SetupClearChrome.useHistoryDefault)
        XCTAssertTrue(SetupClearChrome.useHistoryHelp.contains("empty DB")); XCTAssertFalse(SetupClearChrome.useHistoryHelp.contains("TAP"))
        XCTAssertTrue(SetupSettingsOverview.caption(for: .neverClear).contains("Source-capture UUID"))
        XCTAssertEqual(SetupSettingsOverview.title(for: .gridHuntOrder), "Grid hunt order")
        XCTAssertTrue(SetupSettingsOverview.caption(for: .gridHuntOrder).contains("44.1")); XCTAssertFalse(SetupClearChrome.huntOrderHelp.contains("TAP"))
        XCTAssertFalse(SetupClearChrome.srcClearOutTitle.isEmpty); XCTAssertEqual(SetupClearChrome.srcClearOutTitle, "IOProc allowances")
        XCTAssertTrue(SetupClearChrome.srcClearOutHelp.contains("44.1")); XCTAssertTrue(SetupClearChrome.srcClearOutHelp.contains("192"))
        XCTAssertTrue(SetupClearChrome.srcClearOutHelp.contains("2/2/2")); XCTAssertFalse(SetupClearChrome.srcClearOutHelp.contains("TAP"))

        let live = SetupLiveFacts(
            musicLabel: "44.1 kHz / 24",
            tapLabel: "44.1 kHz / 24",
            pipeLabel: "44.1 kHz / 24",
            dspLabel: "Off",
            volumeLabel: "80% · Software",
            dacLabel: "UA2",
            outputModeLabel: "Local DAC",
            loopbackLabel: "BlackHole 2ch",
            huntOrderLabel: "44.1 kHz → 48 kHz → 88.2 kHz → 96 kHz → 176.4 kHz → 192 kHz",
            streaming: true
        )
        let rows = SetupLiveOverview.rows(live); XCTAssertEqual(rows.count, 10)
        XCTAssertEqual(rows.map(\.0), [
            "Music", "Source", "Pipe", "DSP", "Volume",
            "Local DAC", "Output", "Loopback", "Hunt order", "Ingest",
        ])
        XCTAssertFalse(rows.map(\.0).contains("TAP")); XCTAssertFalse(rows.map(\.0).contains("Phase")); XCTAssertEqual(rows.last?.1, "On")
        XCTAssertEqual(SetupLiveOverview.rows(SetupLiveFacts(
            musicLabel: "—", tapLabel: "—", pipeLabel: "—", dspLabel: "Off",
            volumeLabel: "—", dacLabel: "—", outputModeLabel: "—",
            loopbackLabel: "—", huntOrderLabel: "—", streaming: false
        )).last?.1, "Off")

        XCTAssertEqual(SetupClearAction.allCases.count, 5)
        for action in SetupClearAction.allCases {
            XCTAssertFalse(SetupClearChrome.title(for: action).isEmpty, "\(action)"); XCTAssertFalse(SetupClearChrome.help(for: action).isEmpty, "\(action)")
            XCTAssertFalse(SetupClearChrome.help(for: action).contains("Destroy the tap"), "\(action)")
            XCTAssertFalse(
                SetupClearChrome.isEnabled(
                    action,
                    clearAPIReady: false,
                    hasMonitorUID: true,
                    hasTrackIdentity: true
                ),
                "\(action)"
            )
        }
        XCTAssertEqual(SetupClearChrome.title(for: .clearTrackSampleRateHistory), SettingsManager.title(for: .clearTrackSampleRateHistory))
        XCTAssertEqual(SetupClearChrome.help(for: .clearTrackSampleRateHistory), SettingsManager.help(for: .clearTrackSampleRateHistory))
        XCTAssertEqual(SetupClearChrome.title(for: .clearCurrentTrackSampleRate), SettingsManager.title(for: .clearCurrentTrackSampleRate))
        XCTAssertEqual(SetupClearChrome.help(for: .clearCurrentTrackSampleRate), SettingsManager.help(for: .clearCurrentTrackSampleRate))
        XCTAssertTrue(SetupClearChrome.help(for: .resetListeningDefaults).contains("Destroy Source capture"))
        XCTAssertFalse(SettingsManager.help(for: .resetListeningDefaults).contains("tap identity"))
        XCTAssertTrue(SettingsManager.help(for: .resetListeningDefaults).contains("Source-capture identity"))
        XCTAssertTrue(
            SetupClearChrome.isEnabled(
                .resetListeningDefaults,
                clearAPIReady: true,
                hasMonitorUID: false,
                hasTrackIdentity: false
            )
        )
        XCTAssertTrue(
            SetupClearChrome.isEnabled(
                .clearTrackSampleRateHistory,
                clearAPIReady: true,
                hasMonitorUID: false,
                hasTrackIdentity: false
            ),
            "track-rate clear-all does not need a selected DAC or TrackId"
        )
        XCTAssertFalse(
            SetupClearChrome.isEnabled(
                .clearCurrentTrackSampleRate,
                clearAPIReady: true,
                hasMonitorUID: true,
                hasTrackIdentity: false
            ),
            "forget this track needs Music TrackId"
        )
        XCTAssertTrue(
            SetupClearChrome.isEnabled(
                .clearCurrentTrackSampleRate,
                clearAPIReady: true,
                hasMonitorUID: false,
                hasTrackIdentity: true
            )
        )
        XCTAssertFalse(SetupClearChrome.isEnabled(.forgetThisDAC, clearAPIReady: true, hasMonitorUID: false, hasTrackIdentity: true))
        XCTAssertTrue(SetupClearChrome.isEnabled(.forgetThisDAC, clearAPIReady: true, hasMonitorUID: true, hasTrackIdentity: false))
        XCTAssertNotNil(SetupClearChrome.unavailableHelp(clearAPIReady: false)); XCTAssertNil(SetupClearChrome.unavailableHelp(clearAPIReady: true))
    }

    func testHTTPBodyFooterToggleOnlyForWAV() {
        XCTAssertEqual(HTTPStreamBody.allCases.count, 2)
        XCTAssertTrue(HTTPStreamBody.allCases.allSatisfy { HTTPBodyFooter.toggleEnabled(body: $0) == $0.sendsWAVHeader })
        XCTAssertTrue(HTTPBodyFooter.toggleEnabled(body: .wav)); XCTAssertFalse(HTTPBodyFooter.toggleEnabled(body: .lpcm))
    }

    func testHTTPBodyFooterCaptionCoversEveryBodyAndLength() {
        XCTAssertEqual(
            HTTPBodyFooter.caption(body: .wav, unknownLength: true),
            "Unknown-length header (0xFFFFFFFF) — try if the box stops at ~2 GiB."
        )
        XCTAssertEqual(HTTPBodyFooter.caption(body: .wav, unknownLength: false), "Header advertises ~2 GiB (Signature Rendu SE default).")
        for unknown in [false, true] {
            XCTAssertEqual(
                HTTPBodyFooter.caption(body: .lpcm, unknownLength: unknown),
                "Raw PCM has no header — length is not advertised.",
                "raw PCM ignores the WAV toggle"
            )
        }
        for body in HTTPStreamBody.allCases {
            XCTAssertTrue([false, true].allSatisfy { !HTTPBodyFooter.caption(body: body, unknownLength: $0).isEmpty })
        }
    }

    func testRemoteRendererRowDetailSelectedShowsCaps() {
        XCTAssertEqual(
            RemoteRendererRowDetail.line(selected: true, capsSummary: " 24-bit up to 192 kHz ", profileSummary: "profile"),
            "24-bit up to 192 kHz",
            "selected ignores the profile and trims"
        )
        XCTAssertNil(RemoteRendererRowDetail.line(selected: true, capsSummary: "", profileSummary: "profile"))
        XCTAssertNil(RemoteRendererRowDetail.line(selected: true, capsSummary: " \n", profileSummary: nil))
    }

    func testRemoteRendererRowDetailUnselectedShowsProfileOrBlank() {
        XCTAssertEqual(
            RemoteRendererRowDetail.line(selected: false, capsSummary: "caps", profileSummary: " DSP 2× · 96 kHz "),
            "DSP 2× · 96 kHz"
        )
        XCTAssertNil(RemoteRendererRowDetail.line(selected: false, capsSummary: "caps", profileSummary: nil))
        XCTAssertNil(RemoteRendererRowDetail.line(selected: false, capsSummary: "caps", profileSummary: ""))
        XCTAssertNil(RemoteRendererRowDetail.line(selected: false, capsSummary: "caps", profileSummary: "  "))
    }

    func testVolumeModePickerHelpPassesThroughWhenHardwareIsAvailable() {
        let help = "USB chip volume on KA3. PCM stays full-scale."
        XCTAssertEqual(VolumeRowChrome.modePickerHelp(hardwareAvailable: true, deviceName: "KA3", help: help), help)
        XCTAssertEqual(VolumeRowChrome.modePickerHelp(hardwareAvailable: true, deviceName: "", help: help), help)
    }

    func testVolumeModePickerHelpNamesTheDeviceWithoutVolume() {
        let help = "Digital gain in Quantap. The DAC stays at 0 dB."
        XCTAssertEqual(
            VolumeRowChrome.modePickerHelp(hardwareAvailable: false, deviceName: " AirPlay ", help: help),
            "AirPlay has no device volume. \(help)"
        )
        XCTAssertEqual(
            VolumeRowChrome.modePickerHelp(hardwareAvailable: false, deviceName: "", help: help),
            "This output has no device volume. \(help)"
        )
        XCTAssertEqual(
            VolumeRowChrome.modePickerHelp(hardwareAvailable: false, deviceName: " \n", help: help),
            "This output has no device volume. \(help)"
        )
    }

    func testBalanceHelpAndCaptionCoverBothPanStates() {
        XCTAssertEqual(VolumeRowChrome.balanceHelp(hasStereoPan: true), VolumeRowChrome.balanceHelp)
        XCTAssertEqual(VolumeRowChrome.balanceHelp(hasStereoPan: false), VolumeRowChrome.noBalanceHelp)
        XCTAssertNotEqual(VolumeRowChrome.balanceHelp, VolumeRowChrome.noBalanceHelp)
        XCTAssertTrue(VolumeRowChrome.noBalanceHelp.contains("no balance control"))

        XCTAssertEqual(VolumeRowChrome.balanceCaption(hasStereoPan: true, balance: 0), "C")
        XCTAssertEqual(VolumeRowChrome.balanceCaption(hasStereoPan: true, balance: 12), "+12")
        XCTAssertEqual(VolumeRowChrome.balanceCaption(hasStereoPan: true, balance: -50), "-50")
        for balance in [-50, -1, 0, 1, 50] {
            XCTAssertEqual(VolumeRowChrome.balanceCaption(hasStereoPan: false, balance: balance), "—", "\(balance)")
        }
    }

    func testFirstRunCompleteWhenStreamingOrPreview() {
        var facts = Self.firstRunFacts(); facts.isStreaming = true
        XCTAssertTrue(FirstRunChecklist.isComplete(facts)); XCTAssertFalse(FirstRunChecklist.shows(facts))
        XCTAssertNil(FirstRunChecklist.nextIncomplete(facts)); XCTAssertNil(FirstRunChecklist.summaryLine(facts))
        XCTAssertNil(FirstRunChecklist.listenHover(facts, streaming: false))
        XCTAssertTrue(FirstRunStep.allCases.allSatisfy { FirstRunChecklist.state(for: $0, facts: facts) == .done })
        facts = Self.firstRunFacts(); facts.isPreview = true; facts.isStreaming = false; XCTAssertTrue(FirstRunChecklist.isComplete(facts))
        XCTAssertFalse(FirstRunChecklist.shows(facts))
    }

    func testFirstRunStepStateNormalAndOutliers() {
        var facts = Self.firstRunFacts(); XCTAssertEqual(FirstRunChecklist.state(for: .loopbackDriver, facts: facts), .todo)
        XCTAssertEqual(FirstRunChecklist.state(for: .systemDefaultLoopback, facts: facts), .todo); facts.hasLoopbackDriver = true
        XCTAssertEqual(FirstRunChecklist.state(for: .loopbackDriver, facts: facts), .done)
        XCTAssertEqual(FirstRunChecklist.state(for: .systemDefaultLoopback, facts: facts), .todo); facts.systemOutputIsLoopback = true
        XCTAssertEqual(FirstRunChecklist.state(for: .systemDefaultLoopback, facts: facts), .done)
        facts.hasLoopbackDriver = false; facts.systemOutputIsLoopback = true
        XCTAssertEqual(FirstRunChecklist.state(for: .systemDefaultLoopback, facts: facts), .todo)

        facts = Self.firstRunFacts()
        for permission in CaptureRecordPermission.allCases {
            facts.mic = permission
            let want: FirstRunStepState = switch permission {
            case .granted: .done
            case .undetermined: .waiting
            case .denied: .blocked
            }
            XCTAssertEqual(FirstRunChecklist.state(for: .microphone, facts: facts), want, "\(permission)")
            XCTAssertFalse(FirstRunChecklist.help(for: .microphone, state: want).isEmpty, "\(permission)")
        }

        facts = Self.firstRunFacts(); XCTAssertEqual(FirstRunChecklist.state(for: .musicOpen, facts: facts), .todo)
        facts.musicRunning = true; XCTAssertEqual(FirstRunChecklist.state(for: .musicOpen, facts: facts), .done)
        XCTAssertEqual(FirstRunChecklist.state(for: .outputArmed, facts: facts), .todo); facts.canStart = true
        XCTAssertEqual(FirstRunChecklist.state(for: .outputArmed, facts: facts), .done)

        facts = Self.firstRunFacts(); facts.usesProcessTap = false; XCTAssertEqual(FirstRunChecklist.state(for: .systemAudioAllow, facts: facts), .done)
        facts.usesProcessTap = true; XCTAssertEqual(FirstRunChecklist.state(for: .systemAudioAllow, facts: facts), .todo)
        facts.musicRunning = true; XCTAssertEqual(FirstRunChecklist.state(for: .systemAudioAllow, facts: facts), .todo)
        facts.tapInstalled = true; XCTAssertEqual(FirstRunChecklist.state(for: .systemAudioAllow, facts: facts), .waiting)
        let waitingHelp = FirstRunChecklist.help(for: .systemAudioAllow, state: .waiting); XCTAssertTrue(waitingHelp.contains("Source aggregate"), waitingHelp)
        XCTAssertTrue(waitingHelp.contains("not Create"), waitingHelp); XCTAssertTrue(waitingHelp.contains("Destroy+Create"), waitingHelp)

        facts.tccMinted = true; XCTAssertEqual(FirstRunChecklist.state(for: .systemAudioAllow, facts: facts), .done)
        facts.hasLoopbackDriver = true; facts.systemOutputIsLoopback = true; facts.mic = .granted; facts.musicRunning = true
        facts.canStart = true; XCTAssertNil(FirstRunChecklist.nextIncomplete(facts)); XCTAssertNil(FirstRunChecklist.summaryLine(facts))
    }

    func testFirstRunSummaryNextAndListenHover() {
        var facts = Self.firstRunFacts(); XCTAssertEqual(FirstRunChecklist.nextIncomplete(facts), .loopbackDriver)
        XCTAssertEqual(FirstRunChecklist.summaryLine(facts), "0/6 — next: Install a 2-channel loopback driver")
        let hover = FirstRunChecklist.listenHover(facts, streaming: false); XCTAssertEqual(hover, FirstRunChecklist.help(for: .loopbackDriver, state: .todo))
        XCTAssertNil(FirstRunChecklist.listenHover(facts, streaming: true))

        facts.hasLoopbackDriver = true; facts.systemOutputIsLoopback = true
        facts.mic = .granted; facts.musicRunning = true; facts.tccMinted = true; facts.canStart = true
        XCTAssertTrue(FirstRunChecklist.isComplete(facts)); XCTAssertNil(FirstRunChecklist.nextIncomplete(facts))
        XCTAssertNil(FirstRunChecklist.summaryLine(facts)); XCTAssertNil(FirstRunChecklist.listenHover(facts, streaming: false))
    }

    func testFirstRunPartialProgressAndBlockedNext() {
        var facts = Self.firstRunFacts(hasLoopbackDriver: true, systemOutputIsLoopback: true, mic: .denied)
        XCTAssertEqual(FirstRunChecklist.nextIncomplete(facts), .microphone); XCTAssertEqual(FirstRunChecklist.state(for: .microphone, facts: facts), .blocked)
        XCTAssertEqual(FirstRunChecklist.summaryLine(facts), "2/6 — next: Allow Microphone once")
        XCTAssertTrue(FirstRunChecklist.listenHover(facts, streaming: false)?.contains("Privacy & Security → Microphone") == true)
        facts.mic = .undetermined; XCTAssertEqual(FirstRunChecklist.state(for: .microphone, facts: facts), .waiting)
        facts.mic = .granted; facts.musicRunning = true; facts.tapInstalled = true; XCTAssertEqual(FirstRunChecklist.nextIncomplete(facts), .systemAudioAllow)
        XCTAssertEqual(FirstRunChecklist.summaryLine(facts), "4/6 — next: Allow System Audio Recording once (Start)")
        facts.tccMinted = true; XCTAssertEqual(FirstRunChecklist.nextIncomplete(facts), .outputArmed)
        XCTAssertEqual(FirstRunChecklist.summaryLine(facts), "5/6 — next: Arm Local DAC or a renderer")
    }
}

extension DashboardStabilityTests {
    func testSpeakerSymbolCasesAndSystemNamesStayFixed() {
        XCTAssertEqual(
            VolumeRowChrome.SpeakerSymbol.allCases.map(\.rawValue),
            [
                "speaker.slash.fill",
                "speaker.wave.1.fill",
                "speaker.wave.2.fill",
                "speaker.wave.3.fill",
            ]
        )
        for symbol in VolumeRowChrome.SpeakerSymbol.allCases {
            XCTAssertEqual(symbol.systemName, symbol.rawValue, "\(symbol)")
            XCTAssertEqual(VolumeRowChrome.SpeakerSymbol(rawValue: symbol.rawValue), symbol)
        }
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.muted.systemName, "speaker.slash.fill")
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.low.systemName, "speaker.wave.1.fill")
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.mid.systemName, "speaker.wave.2.fill")
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.high.systemName, "speaker.wave.3.fill")
    }

    func testSpeakerSymbolResolveCoversMuteAndEveryLevelBand() {
        let quiet = VolumeRowChrome.SpeakerSymbol.quietThreshold
        let mid = VolumeRowChrome.SpeakerSymbol.midThreshold
        let loud = VolumeRowChrome.SpeakerSymbol.loudThreshold
        XCTAssertEqual(quiet, 0.5)
        XCTAssertEqual(mid, 33)
        XCTAssertEqual(loud, 66)

        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: true, percent: 0), .muted)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: true, percent: 100), .muted)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: true, percent: -1), .muted)

        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: -1), .muted)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 0), .muted)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: quiet - 0.001), .muted)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: quiet), .low)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 1), .low)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: mid - 0.001), .low)

        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: mid), .mid)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 50), .mid)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: loud - 0.001), .mid)

        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: loud), .high)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 80), .high)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 100), .high)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 1_000), .high)
    }

    func testSpeakerIconSlotIsSizedForTheLoudestGlyph() {
        XCTAssertEqual(VolumeRowChrome.speakerIconWidth, 24)
        XCTAssertEqual(VolumeRowChrome.speakerIconHeight, 16)
        XCTAssertGreaterThan(
            VolumeRowChrome.speakerIconWidth,
            VolumeRowChrome.speakerIconHeight,
            "wave.3 is wider than tall; slot must stay landscape"
        )
        XCTAssertGreaterThanOrEqual(
            VolumeRowChrome.speakerIconWidth,
            22,
            "must clear speaker.wave.3.fill at body size (was 18 → panel reflow)"
        )
        XCTAssertGreaterThanOrEqual(VolumeRowChrome.speakerIconHeight, 14)
        // Loudest glyph is the reservation target; every CaseIterable symbol
        // paints inside that one slot so quiet→loud cannot grow the panel.
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.allCases.last, VolumeRowChrome.SpeakerSymbol.high)
        XCTAssertEqual(VolumeRowChrome.SpeakerSymbol.high.systemName, "speaker.wave.3.fill")
    }

    func testMatchTitlesCoverEveryCaseOnce() {
        XCTAssertEqual(CaptureChrome.Match.badges.count, CaptureChrome.Match.allCases.count)
        XCTAssertEqual(Set(CaptureChrome.Match.badges).count, CaptureChrome.Match.allCases.count)
        for match in CaptureChrome.Match.allCases {
            XCTAssertTrue(CaptureChrome.Match.badges.contains(match.badge), "\(match)")
        }
        XCTAssertEqual(CaptureChrome.Match.badges, ["Match", "Resampled", "Mismatch"])
    }

    func testStageCardHeaderTrailKindCoversEverySlot() {
        XCTAssertEqual(StageCardHeaderTrail.Kind.allCases.map(\.rawValue), ["rateOrigin", "extra", "status"])
        XCTAssertEqual(StageCardHeaderTrail.spacing, 6)
        for (index, kind) in StageCardHeaderTrail.Kind.allCases.enumerated() {
            XCTAssertEqual(kind.sortIndex, index, "\(kind)")
        }
        for origin in CaptureChrome.RateOrigin.allCases {
            XCTAssertEqual(StageCardHeaderTrail.Item.rateOrigin(origin.badge).id, .rateOrigin, "\(origin)")
            XCTAssertEqual(StageCardHeaderTrail.Item.rateOrigin(origin.badge).kind, .rateOrigin, "\(origin)")
        }
        XCTAssertEqual(StageCardHeaderTrail.Item.extra(PackedPipe.always24Name).id, .extra)
        XCTAssertEqual(StageCardHeaderTrail.Item.extra(PackedPipe.always24Name).kind, .extra)
        XCTAssertEqual(StageCardHeaderTrail.Item.status("Idle").id, .status)
        XCTAssertEqual(StageCardHeaderTrail.Item.status("Idle").kind, .status)
    }

    func testStageCardHeaderTrailShowsOmitGhostsNormalAndOutliers() {
        for ghost: String? in [nil, "", " ", "  \n\t"] {
            XCTAssertFalse(StageCardHeaderTrail.showsRateOrigin(ghost), String(describing: ghost))
            XCTAssertFalse(StageCardHeaderTrail.showsExtra(ghost), String(describing: ghost))
        }
        for origin in CaptureChrome.RateOrigin.allCases {
            XCTAssertTrue(StageCardHeaderTrail.showsRateOrigin(origin.badge), "\(origin)")
        }
        XCTAssertTrue(StageCardHeaderTrail.showsRateOrigin("0"))

        XCTAssertTrue(StageCardHeaderTrail.showsExtra(PackedPipe.always24Name))
        XCTAssertTrue(StageCardHeaderTrail.showsExtra("float32"))
        XCTAssertTrue(StageCardHeaderTrail.showsExtra("Music settings"))
        XCTAssertTrue(StageCardHeaderTrail.showsExtra("ok"))
        XCTAssertTrue(StageCardHeaderTrail.showsExtra(MusicCardSettingsChrome.ok.badge))
        XCTAssertTrue(StageCardHeaderTrail.showsExtra(MusicCardSettingsChrome.conflict.badge))
        XCTAssertTrue(StageCardHeaderTrail.showsExtra("0"))

        for ghost in ["", " ", "\n"] {
            XCTAssertFalse(StageCardHeaderTrail.showsStatus(ghost), ghost)
        }
        XCTAssertTrue(StageCardHeaderTrail.showsStatus("Idle"))
        XCTAssertTrue(StageCardHeaderTrail.showsStatus("Streaming"))
        XCTAssertTrue(StageCardHeaderTrail.showsStatus("0"))
    }

    func testStageCardHeaderTrailItemsSkipGhostsAndKeepOrder() {
        let origins: [String?] = [nil, "", " ", "  \n"]
            + CaptureChrome.RateOrigin.allCases.map(\.badge)
        let extras: [String?] = [nil, "", " ", "  \n", PackedPipe.always24Name, "float32"]
        let statuses = ["", " ", "Idle", "Streaming"]
        for rateOrigin in origins {
            for extra in extras {
                for status in statuses {
                    let items = StageCardHeaderTrail.items(rateOrigin: rateOrigin, extra: extra, status: status)
                    let kinds = items.map(\.kind)
                    XCTAssertEqual(
                        kinds.filter { $0 == .rateOrigin }.count,
                        StageCardHeaderTrail.showsRateOrigin(rateOrigin) ? 1 : 0,
                        "\(String(describing: rateOrigin))"
                    )
                    XCTAssertEqual(
                        kinds.filter { $0 == .extra }.count,
                        StageCardHeaderTrail.showsExtra(extra) ? 1 : 0,
                        "\(String(describing: extra))"
                    )
                    XCTAssertEqual(
                        kinds.filter { $0 == .status }.count,
                        StageCardHeaderTrail.showsStatus(status) ? 1 : 0,
                        "\(status)"
                    )
                    XCTAssertEqual(
                        kinds,
                        kinds.sorted { $0.sortIndex < $1.sortIndex },
                        "order \(kinds)"
                    )
                    if !StageCardHeaderTrail.showsRateOrigin(rateOrigin),
                       !StageCardHeaderTrail.showsExtra(extra),
                       !StageCardHeaderTrail.showsStatus(status) {
                        XCTAssertTrue(items.isEmpty, "all ghosts")
                    }
                }
            }
        }
        XCTAssertEqual(
            StageCardHeaderTrail.items(
                rateOrigin: CaptureChrome.RateOrigin.db.badge,
                extra: "float32",
                status: "Shared"
            ),
            [
                .rateOrigin("DB"),
                .extra("float32"),
                .status("Shared"),
            ]
        )
        XCTAssertEqual(
            StageCardHeaderTrail.items(
                rateOrigin: CaptureChrome.RateOrigin.discovered.badge,
                extra: nil,
                status: "Idle"
            ),
            [.rateOrigin("Discovered"), .status("Idle")]
        )
        XCTAssertEqual(StageCardHeaderTrail.items(rateOrigin: " ", extra: " ", status: "Playing"), [.status("Playing")])
        XCTAssertEqual(StageCardHeaderTrail.items(rateOrigin: nil, extra: "  x", status: ""), [.extra("  x")])
        XCTAssertEqual(StageCardHeaderTrail.items(rateOrigin: "DB", extra: nil, status: ""), [.rateOrigin("DB")])
    }

    func testReservedHeightsMatchTheLiveViews() {
        XCTAssertEqual(DashboardReserve.sessionLogListHeight, 180)
        XCTAssertEqual(DashboardReserve.sessionEventCap, 80)
        XCTAssertGreaterThan(DashboardReserve.noticeMinHeight, 0)
        XCTAssertGreaterThan(DashboardReserve.bitExactBannerMinHeight, 0)
        XCTAssertGreaterThan(DashboardReserve.captionLineMinHeight, 0)
    }

    func testNewestFirstLogPrependCapsEmptyAndOversize() {
        XCTAssertEqual(NewestFirstLog.prepend("a", onto: [String](), cap: 3), ["a"])
        XCTAssertEqual(NewestFirstLog.prepend("b", onto: ["a"], cap: 3), ["b", "a"])
        XCTAssertEqual(NewestFirstLog.prepend("c", onto: ["b", "a"], cap: 3), ["c", "b", "a"])
        XCTAssertEqual(NewestFirstLog.prepend("d", onto: ["c", "b", "a"], cap: 3), ["d", "c", "b"])
        XCTAssertEqual(NewestFirstLog.prepend("x", onto: ["a", "b", "c", "d"], cap: 3), ["x", "a", "b"])
        XCTAssertEqual(NewestFirstLog.prepend("z", onto: ["keep"], cap: 1), ["z"])
        XCTAssertEqual(NewestFirstLog.prepend("z", onto: ["keep"], cap: 0), [])
        XCTAssertEqual(NewestFirstLog.prepend("z", onto: ["keep"], cap: -1), [])
        XCTAssertEqual(NewestFirstLog.prepend(1, onto: [2, 3], cap: 2), [1, 2])
    }

    func testAnalyserPlotFillsCardWidthWithAsymmetricInsets() {
        XCTAssertEqual(SpectrumPlotPaint.plotLeadingInset, 48)
        XCTAssertEqual(SpectrumPlotPaint.plotTrailingInset, 16)
        XCTAssertLessThan(SpectrumPlotPaint.plotTrailingInset, SpectrumPlotPaint.plotLeadingInset)
        XCTAssertEqual(
            SpectrumPlotPaint.plotContentRect(
                boundsWidth: 1_028,
                boundsHeight: Double(SpectrumPlotPaint.spectrumHeight)
                    + 2 * Double(SpectrumPlotPaint.spectrumVerticalInset),
                verticalInset: Double(SpectrumPlotPaint.spectrumVerticalInset)
            ).width,
            1_028 - Double(SpectrumPlotPaint.plotLeadingInset) - Double(SpectrumPlotPaint.plotTrailingInset)
        )
    }

    func testPreferHopCardsWhenHTTPHopsAreUp() {
        XCTAssertTrue(
            OutputsHTTPStatus.preferHopCards(
                showsHTTPOut: true, showsHTTPIn: false,
                httpOutCollapsed: false, httpInCollapsed: true
            )
        )
        XCTAssertTrue(
            OutputsHTTPStatus.preferHopCards(
                showsHTTPOut: false, showsHTTPIn: true,
                httpOutCollapsed: true, httpInCollapsed: false
            )
        )
        XCTAssertFalse(
            OutputsHTTPStatus.preferHopCards(
                showsHTTPOut: true, showsHTTPIn: true,
                httpOutCollapsed: true, httpInCollapsed: true
            ),
            "both HTTP hops collapsed → keep idle one-liner"
        )
        XCTAssertFalse(
            OutputsHTTPStatus.preferHopCards(
                showsHTTPOut: false, showsHTTPIn: false,
                httpOutCollapsed: false, httpInCollapsed: false
            ),
            "no HTTP hops → keep idle one-liner"
        )
    }
}
