@testable import Quantap
import SwiftUI
import Synchronization
import Testing

extension DashboardStabilityTests {
    @Test func setupWindowSectionsAndLiveOverviewBranches() {
        #expect(QuantapSetupWindow.title == "Setup"); #expect(QuantapSetupWindow.id == "quantap-setup")
        #expect(SetupWindowSection.allCases == [.firstListen, .liveChain, .settingsOverview, .logging, .liveValues, .clearActions])
        #expect(SetupWindowSection.allCases.allSatisfy { !SetupWindowChrome.title(for: $0).isEmpty })
        #expect(SetupWindowChrome.title(for: .liveChain) == LiveChainHealthChecklist.title)
        var facts = Self.firstRunFacts(); let idleLive = Self.liveChainFacts()
        #expect(!(SetupWindowChrome.shows(
            .firstListen,
            firstRunFacts: facts,
            firstRunDismissed: false,
            liveChainFacts: idleLive
        )), "First Listen parked — Setup section stays off")
        #expect(!(SetupWindowChrome.shows(.firstListen, firstRunFacts: facts, firstRunDismissed: true, liveChainFacts: idleLive)))
        #expect(!(SetupWindowChrome.shows(
            .liveChain,
            firstRunFacts: facts,
            firstRunDismissed: false,
            liveChainFacts: idleLive
        )), "Live chain parked")
        for section in [SetupWindowSection.settingsOverview, .logging, .liveValues, .clearActions] {
            #expect(SetupWindowChrome.shows(
                section,
                firstRunFacts: facts,
                firstRunDismissed: true,
                liveChainFacts: idleLive
            ), "\(section)")
        }
        facts.isStreaming = true
        #expect(!(SetupWindowChrome.shows(.firstListen, firstRunFacts: facts, firstRunDismissed: false, liveChainFacts: idleLive)))
        let openLive = Self.liveChainFacts(isStreaming: true)
        #expect(!(SetupWindowChrome.shows(
            .liveChain,
            firstRunFacts: facts,
            firstRunDismissed: false,
            liveChainFacts: openLive
        )), "Live chain parked — Setup section stays off even while streaming")
        let healthyLive = Self.liveChainFacts(boring: true)
        #expect(!(SetupWindowChrome.shows(
            .liveChain,
            firstRunFacts: facts,
            firstRunDismissed: false,
            liveChainFacts: healthyLive
        )), "Live chain parked — Setup section stays off when complete")

        #expect(SetupClearChrome.useHistoryTitle == "Use track sample-rate history"); #expect(!(SetupClearChrome.useHistoryDefault))
        #expect(SetupClearChrome.useHistoryHelp.contains("always starts at 44.1")); #expect(!(SetupClearChrome.useHistoryHelp.contains("TAP")))
        #expect(SetupClearChrome.useAlbumBadgeTitle == "Hint hunt from album-page badges"); #expect(SetupClearChrome.useAlbumBadgeDefault)
        #expect(SetupClearChrome.useAlbumBadgeHelp.contains("Default on")); #expect(!(SetupClearChrome.useAlbumBadgeHelp.contains("TAP")))
        #expect(SetupSettingsOverview.neverClearCaption.contains("Capture device IDs"))
        #expect(!(SetupClearChrome.huntOrderHelp.contains("TAP")))
        #expect(!(SetupClearChrome.srcClearOutTitle.isEmpty)); #expect(SetupClearChrome.srcClearOutTitle == "Rate-lock timing")
        #expect(SetupClearChrome.srcClearOutHelp.contains("2048-frame")); #expect(SetupClearChrome.srcClearOutHelp.contains("silence wait"))
        #expect(SetupClearChrome.srcClearOutHelp.contains("clean blocks")); #expect(!(SetupClearChrome.srcClearOutHelp.contains("TAP")))

        let live = SetupLiveFacts(
            musicLabel: "44.1 kHz / 24",
            tapLabel: "44.1 kHz / 24",
            pipeLabel: "44.1 kHz / 24",
            dspLabel: "Off",
            volumeLabel: "80% · Software",
            destinationLabel: "UA2",
            outputModeLabel: "Local DAC",
            loopbackLabel: "BlackHole 2ch",
            huntOrderLabel: "44.1 kHz → 48 kHz → 88.2 kHz → 96 kHz → 176.4 kHz → 192 kHz",
            streaming: true
        )
        let rows = SetupLiveOverview.rows(live); #expect(rows.count == 10)
        #expect(rows.map(\.0) == [
            "Music", "Source", "Pipe", "DSP", "Volume",
            "Output", "Destination", "Loopback", "Search order", "Streaming",
        ])
        #expect(!(rows.map(\.0).contains("TAP"))); #expect(!(rows.map(\.0).contains("Phase"))); #expect(rows.last?.1 == "On")
        #expect(SetupLiveOverview.rows(SetupLiveFacts(
            musicLabel: "—", tapLabel: "—", pipeLabel: "—", dspLabel: "Off",
            volumeLabel: "—", destinationLabel: "—", outputModeLabel: "—",
            loopbackLabel: "—", huntOrderLabel: "—", streaming: false
        )).last?.1 == "Off")

        #expect(SetupClearAction.allCases.count == 5)
        for action in SetupClearAction.allCases {
            #expect(!(SetupClearChrome.title(for: action).isEmpty), "\(action)"); #expect(!(SetupClearChrome.help(for: action).isEmpty), "\(action)")
            #expect(!(SetupClearChrome.help(for: action).contains("Destroy the tap")), "\(action)")
        }
        #expect(SetupClearChrome.title(for: .clearTrackSampleRateHistory) == SettingsManager.title(for: .clearTrackSampleRateHistory))
        #expect(SetupClearChrome.help(for: .clearTrackSampleRateHistory) == SettingsManager.help(for: .clearTrackSampleRateHistory))
        #expect(SetupClearChrome.title(for: .clearCurrentTrackSampleRate) == SettingsManager.title(for: .clearCurrentTrackSampleRate))
        #expect(SetupClearChrome.help(for: .clearCurrentTrackSampleRate) == SettingsManager.help(for: .clearCurrentTrackSampleRate))
        #expect(SetupClearChrome.help(for: .resetListeningDefaults).contains("audio permissions"))
        #expect(!(SettingsManager.help(for: .resetListeningDefaults).contains("tap identity")))
        #expect(SettingsManager.help(for: .resetListeningDefaults).contains("Source-capture identity"))
        #expect(SetupClearChrome.isEnabled(
            .resetListeningDefaults,
            hasMonitorUID: false,
            hasTrackIdentity: false
        ))
        #expect(SetupClearChrome.isEnabled(
            .clearTrackSampleRateHistory,
            hasMonitorUID: false,
            hasTrackIdentity: false
        ), "track-rate clear-all does not need a selected DAC or TrackId")
        #expect(!(SetupClearChrome.isEnabled(
            .clearCurrentTrackSampleRate,
            hasMonitorUID: true,
            hasTrackIdentity: false
        )), "forget this track needs Music TrackId")
        #expect(SetupClearChrome.isEnabled(
            .clearCurrentTrackSampleRate,
            hasMonitorUID: false,
            hasTrackIdentity: true
        ))
        #expect(!(SetupClearChrome.isEnabled(.forgetThisDAC, hasMonitorUID: false, hasTrackIdentity: true)))
        #expect(SetupClearChrome.isEnabled(.forgetThisDAC, hasMonitorUID: true, hasTrackIdentity: false))
    }

    @Test func hTTPBodyFooterToggleOnlyForWAV() {
        #expect(HTTPStreamBody.allCases.count == 2)
        #expect(HTTPStreamBody.allCases.allSatisfy { HTTPBodyFooter.toggleEnabled(body: $0) == $0.sendsWAVHeader })
        #expect(HTTPBodyFooter.toggleEnabled(body: .wav)); #expect(!(HTTPBodyFooter.toggleEnabled(body: .lpcm)))
    }

    @Test func hTTPBodyFooterCaptionCoversEveryBodyAndLength() {
        #expect(HTTPBodyFooter.caption(body: .wav, unknownLength: true) == "Advertises an unlimited WAV length — enable if your renderer stops playing after ~2 GiB.")
        #expect(HTTPBodyFooter.caption(body: .wav, unknownLength: false) == "Standard WAV header (~2 GiB limit) for maximum renderer compatibility.")
        for unknown in [false, true] {
            #expect(HTTPBodyFooter.caption(body: .lpcm, unknownLength: unknown) == "Raw PCM has no header — length is not advertised.", "raw PCM ignores the WAV toggle")
        }
        for body in HTTPStreamBody.allCases {
            #expect([false, true].allSatisfy { !HTTPBodyFooter.caption(body: body, unknownLength: $0).isEmpty })
        }
    }

    @Test func remoteRendererRowDetailSelectedShowsCaps() {
        #expect(RemoteRendererRowDetail.line(selected: true, capsSummary: " 24-bit up to 192 kHz ", profileSummary: "profile") == "24-bit up to 192 kHz", "selected ignores the profile and trims")
        #expect(RemoteRendererRowDetail.line(selected: true, capsSummary: "", profileSummary: "profile") == nil)
        #expect(RemoteRendererRowDetail.line(selected: true, capsSummary: " \n", profileSummary: nil) == nil)
    }

    @Test func remoteRendererRowDetailUnselectedShowsProfileOrBlank() {
        #expect(RemoteRendererRowDetail.line(selected: false, capsSummary: "caps", profileSummary: " DSP 2× · 96 kHz ") == "DSP 2× · 96 kHz")
        #expect(RemoteRendererRowDetail.line(selected: false, capsSummary: "caps", profileSummary: nil) == nil)
        #expect(RemoteRendererRowDetail.line(selected: false, capsSummary: "caps", profileSummary: "") == nil)
        #expect(RemoteRendererRowDetail.line(selected: false, capsSummary: "caps", profileSummary: "  ") == nil)
    }

    @Test func remoteRendererRowSubtitleJoinsHostAndDetail() {
        #expect(RemoteRendererRowDetail.subtitle(host: " 192.168.1.50 ", detail: " 24-bit up to 192 kHz ") == "192.168.1.50 · 24-bit up to 192 kHz")
        #expect(RemoteRendererRowDetail.subtitle(host: "192.168.1.50", detail: nil) == "192.168.1.50")
        #expect(RemoteRendererRowDetail.subtitle(host: "192.168.1.50", detail: "  ") == "192.168.1.50")
        #expect(RemoteRendererRowDetail.subtitle(host: "  ", detail: "DSP 2× · 96 kHz") == "DSP 2× · 96 kHz")
        #expect(RemoteRendererRowDetail.subtitle(host: "", detail: nil) == "")
    }

    @Test func remoteRendererSearchCaptionCoversAdapterStates() {
        #expect(RemoteRendererSearchCaption.line(adapterName: "", missing: false, pickerLabel: "Wi-Fi") == "Searching all attached networks.")
        #expect(RemoteRendererSearchCaption.line(adapterName: "  ", missing: true, pickerLabel: nil) == "Searching all attached networks.")
        #expect(RemoteRendererSearchCaption.line(adapterName: "en0", missing: true, pickerLabel: "Wi-Fi (en0 · 10.0.0.2)") == "en0 is unplugged.")
        #expect(RemoteRendererSearchCaption.line(adapterName: "en0", missing: false, pickerLabel: " Wi-Fi (en0 · 10.0.0.2) ") == "Searching Wi-Fi (en0 · 10.0.0.2).")
        #expect(RemoteRendererSearchCaption.line(adapterName: "en0", missing: false, pickerLabel: nil) == "Searching en0.")
        #expect(RemoteRendererSearchCaption.line(adapterName: "en0", missing: false, pickerLabel: "  ") == "Searching en0.")
        #expect(RemoteRendererSearchCaption.emptyList == "No remote renderer yet. Find remote renderers searches the selected network.")
        #expect(!RemoteRendererSearchCaption.emptyList.contains("unplugged"))
    }

    struct VolumeModeHelpCase: Sendable, CustomTestStringConvertible {
        var hardwareAvailable: Bool
        var deviceName: String
        var expectedName: String?

        var testDescription: String {
            "hw=\(hardwareAvailable) name=\(deviceName.isEmpty ? "<empty>" : deviceName)"
        }
    }

    private nonisolated static let volumeModeHelpCases: [VolumeModeHelpCase] = [
        VolumeModeHelpCase(hardwareAvailable: true, deviceName: "KA3", expectedName: nil),
        VolumeModeHelpCase(hardwareAvailable: true, deviceName: "", expectedName: nil),
        VolumeModeHelpCase(hardwareAvailable: true, deviceName: "—", expectedName: nil),
        VolumeModeHelpCase(hardwareAvailable: false, deviceName: " AirPlay ", expectedName: "AirPlay"),
        VolumeModeHelpCase(hardwareAvailable: false, deviceName: "KA3", expectedName: "KA3"),
        VolumeModeHelpCase(hardwareAvailable: false, deviceName: "", expectedName: "This output"),
        VolumeModeHelpCase(hardwareAvailable: false, deviceName: " \n", expectedName: "This output"),
        VolumeModeHelpCase(hardwareAvailable: false, deviceName: "—", expectedName: "This output"),
        VolumeModeHelpCase(hardwareAvailable: false, deviceName: " — ", expectedName: "This output"),
    ]

    @Test(arguments: volumeModeHelpCases)
    func volumeModePickerHelpCoversHardwareAndUnnamedOutputs(_ c: VolumeModeHelpCase) {
        let help = "Digital gain in Quantap. The DAC stays at 0 dB."
        let line = VolumeRowChrome.modePickerHelp(
            hardwareAvailable: c.hardwareAvailable,
            deviceName: c.deviceName,
            help: help
        )
        if let expectedName = c.expectedName {
            #expect(line == "\(expectedName) has no device volume. \(help)")
        } else {
            #expect(line == help)
        }
        let usbHelp = "USB chip volume on \(c.deviceName). PCM stays full-scale."
        let presented = VolumeRowChrome.presentedModeHelp(usbHelp, deviceName: c.deviceName)
        if OutputSinkChrome.named(c.deviceName) == nil, !c.deviceName.isEmpty {
            #expect(presented == "USB chip volume on This output. PCM stays full-scale.", "\(c.deviceName)")
        } else {
            #expect(presented == usbHelp, "\(c.deviceName)")
        }
    }

    @Test func balanceHelpAndCaptionCoverBothPanStates() {
        #expect(VolumeRowChrome.balanceHelp(hasStereoPan: true) == VolumeRowChrome.balanceHelp)
        #expect(VolumeRowChrome.balanceHelp(hasStereoPan: false) == VolumeRowChrome.noBalanceHelp)
        #expect(VolumeRowChrome.balanceHelp != VolumeRowChrome.noBalanceHelp)
        #expect(VolumeRowChrome.noBalanceHelp.contains("no balance control"))

        #expect(VolumeRowChrome.balanceCaption(hasStereoPan: true, balance: 0) == "C")
        #expect(VolumeRowChrome.balanceCaption(hasStereoPan: true, balance: 12) == "+12")
        #expect(VolumeRowChrome.balanceCaption(hasStereoPan: true, balance: -50) == "-50")
        for balance in [-50, -1, 0, 1, 50] {
            #expect(VolumeRowChrome.balanceCaption(hasStereoPan: false, balance: balance) == "—", "\(balance)")
        }
    }

    @Test func firstRunCompleteWhenStreamingOrPreview() {
        var facts = Self.firstRunFacts(); facts.isStreaming = true
        #expect(FirstRunChecklist.isComplete(facts)); #expect(!(FirstRunChecklist.shows(facts)))
        #expect(FirstRunChecklist.nextIncomplete(facts) == nil); #expect(FirstRunChecklist.summaryLine(facts) == nil)
        #expect(FirstRunChecklist.listenHover(facts, streaming: false) == nil)
        #expect(FirstRunStep.allCases.allSatisfy { FirstRunChecklist.state(for: $0, facts: facts) == .done })
        facts = Self.firstRunFacts(); facts.isPreview = true; facts.isStreaming = false; #expect(FirstRunChecklist.isComplete(facts))
        #expect(!(FirstRunChecklist.shows(facts)))
    }

    @Test func firstRunStepStateNormalAndOutliers() {
        var facts = Self.firstRunFacts(); #expect(FirstRunChecklist.state(for: .loopbackDriver, facts: facts) == .todo)
        #expect(FirstRunChecklist.state(for: .systemDefaultLoopback, facts: facts) == .todo); facts.hasLoopbackDriver = true
        #expect(FirstRunChecklist.state(for: .loopbackDriver, facts: facts) == .done)
        #expect(FirstRunChecklist.state(for: .systemDefaultLoopback, facts: facts) == .todo); facts.systemOutputIsLoopback = true
        #expect(FirstRunChecklist.state(for: .systemDefaultLoopback, facts: facts) == .done)
        facts.hasLoopbackDriver = false; facts.systemOutputIsLoopback = true
        #expect(FirstRunChecklist.state(for: .systemDefaultLoopback, facts: facts) == .todo)

        facts = Self.firstRunFacts()
        for permission in CaptureRecordPermission.allCases {
            facts.mic = permission
            let want: FirstRunStepState = switch permission {
            case .granted: .done
            case .undetermined: .waiting
            case .denied: .blocked
            }
            #expect(FirstRunChecklist.state(for: .microphone, facts: facts) == want, "\(permission)")
            #expect(!(FirstRunChecklist.help(for: .microphone, state: want).isEmpty), "\(permission)")
        }

        facts = Self.firstRunFacts(); #expect(FirstRunChecklist.state(for: .musicOpen, facts: facts) == .todo)
        facts.musicRunning = true; #expect(FirstRunChecklist.state(for: .musicOpen, facts: facts) == .done)
        #expect(FirstRunChecklist.state(for: .outputArmed, facts: facts) == .todo); facts.canStart = true
        #expect(FirstRunChecklist.state(for: .outputArmed, facts: facts) == .done)

        facts = Self.firstRunFacts(); facts.usesProcessTap = false; #expect(FirstRunChecklist.state(for: .systemAudioAllow, facts: facts) == .done)
        facts.usesProcessTap = true; #expect(FirstRunChecklist.state(for: .systemAudioAllow, facts: facts) == .todo)
        facts.musicRunning = true; #expect(FirstRunChecklist.state(for: .systemAudioAllow, facts: facts) == .todo)
        facts.tapInstalled = true; #expect(FirstRunChecklist.state(for: .systemAudioAllow, facts: facts) == .waiting)
        let waitingHelp = FirstRunChecklist.help(for: .systemAudioAllow, state: .waiting)
        #expect(waitingHelp.contains("System Audio Recording"), "\(waitingHelp)")
        #expect(waitingHelp.contains("Allow once"), "\(waitingHelp)")
        #expect(!(waitingHelp.contains("tccd")), "\(waitingHelp)")

        facts.tccMinted = true; #expect(FirstRunChecklist.state(for: .systemAudioAllow, facts: facts) == .done)
        facts.hasLoopbackDriver = true; facts.systemOutputIsLoopback = true; facts.mic = .granted; facts.musicRunning = true
        facts.canStart = true; #expect(FirstRunChecklist.nextIncomplete(facts) == nil); #expect(FirstRunChecklist.summaryLine(facts) == nil)
    }

    @Test func firstRunSummaryNextAndListenHover() {
        var facts = Self.firstRunFacts(); #expect(FirstRunChecklist.nextIncomplete(facts) == .loopbackDriver)
        #expect(FirstRunChecklist.summaryLine(facts) == "0/6 — next: Install a 2-channel loopback driver")
        let hover = FirstRunChecklist.listenHover(facts, streaming: false); #expect(hover == FirstRunChecklist.help(for: .loopbackDriver, state: .todo))
        #expect(FirstRunChecklist.listenHover(facts, streaming: true) == nil)

        facts.hasLoopbackDriver = true; facts.systemOutputIsLoopback = true
        facts.mic = .granted; facts.musicRunning = true; facts.tccMinted = true; facts.canStart = true
        #expect(FirstRunChecklist.isComplete(facts)); #expect(FirstRunChecklist.nextIncomplete(facts) == nil)
        #expect(FirstRunChecklist.summaryLine(facts) == nil); #expect(FirstRunChecklist.listenHover(facts, streaming: false) == nil)
    }

    @Test func firstRunPartialProgressAndBlockedNext() {
        var facts = Self.firstRunFacts(hasLoopbackDriver: true, systemOutputIsLoopback: true, mic: .denied)
        #expect(FirstRunChecklist.nextIncomplete(facts) == .microphone); #expect(FirstRunChecklist.state(for: .microphone, facts: facts) == .blocked)
        #expect(FirstRunChecklist.summaryLine(facts) == "2/6 — next: Allow Microphone once")
        #expect(FirstRunChecklist.listenHover(facts, streaming: false)?.contains("Privacy & Security → Microphone") == true)
        facts.mic = .undetermined; #expect(FirstRunChecklist.state(for: .microphone, facts: facts) == .waiting)
        facts.mic = .granted; facts.musicRunning = true; facts.tapInstalled = true; #expect(FirstRunChecklist.nextIncomplete(facts) == .systemAudioAllow)
        #expect(FirstRunChecklist.summaryLine(facts) == "4/6 — next: Allow System Audio Recording once (Start)")
        facts.tccMinted = true; #expect(FirstRunChecklist.nextIncomplete(facts) == .outputArmed)
        #expect(FirstRunChecklist.summaryLine(facts) == "5/6 — next: Arm a Local DAC")
    }
}

extension DashboardStabilityTests {
    @Test func speakerSymbolCasesAndSystemNamesStayFixed() {
        #expect(VolumeRowChrome.SpeakerSymbol.allCases.map(\.rawValue) == [
            "speaker.slash.fill",
            "speaker.wave.1.fill",
            "speaker.wave.2.fill",
            "speaker.wave.3.fill",
        ])
        for symbol in VolumeRowChrome.SpeakerSymbol.allCases {
            #expect(symbol.systemName == symbol.rawValue, "\(symbol)")
            #expect(VolumeRowChrome.SpeakerSymbol(rawValue: symbol.rawValue) == symbol)
        }
        #expect(VolumeRowChrome.SpeakerSymbol.muted.systemName == "speaker.slash.fill")
        #expect(VolumeRowChrome.SpeakerSymbol.low.systemName == "speaker.wave.1.fill")
        #expect(VolumeRowChrome.SpeakerSymbol.mid.systemName == "speaker.wave.2.fill")
        #expect(VolumeRowChrome.SpeakerSymbol.high.systemName == "speaker.wave.3.fill")
    }

    @Test func speakerSymbolResolveCoversMuteAndEveryLevelBand() {
        let quiet = VolumeRowChrome.SpeakerSymbol.quietThreshold
        let mid = VolumeRowChrome.SpeakerSymbol.midThreshold
        let loud = VolumeRowChrome.SpeakerSymbol.loudThreshold
        #expect(quiet == HALDeviceVolume.chipMuteThreshold * 100.0)
        #expect(mid == 33)
        #expect(loud == 66)

        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: true, percent: 0) == .muted)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: true, percent: 100) == .muted)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: true, percent: -1) == .muted)

        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: -1) == .muted)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 0) == .muted)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: quiet - 0.001) == .muted)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: quiet) == .low)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 1) == .low)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: mid - 0.001) == .low)

        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: mid) == .mid)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 50) == .mid)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: loud - 0.001) == .mid)

        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: loud) == .high)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 80) == .high)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 100) == .high)
        #expect(VolumeRowChrome.SpeakerSymbol.resolve(muted: false, percent: 1_000) == .high)
    }

    @Test func speakerIconSlotIsSizedForTheLoudestGlyph() {
        #expect(VolumeRowChrome.speakerIconWidth == 24)
        #expect(VolumeRowChrome.speakerIconHeight == 16)
        #expect(VolumeRowChrome.speakerIconWidth > VolumeRowChrome.speakerIconHeight, "wave.3 is wider than tall; slot must stay landscape")
        #expect(VolumeRowChrome.speakerIconWidth >= 22, "must clear speaker.wave.3.fill at body size (was 18 → panel reflow)")
        #expect(VolumeRowChrome.speakerIconHeight >= 14)
        // Loudest glyph is the reservation target; every CaseIterable symbol
        // paints inside that one slot so quiet→loud cannot grow the panel.
        #expect(VolumeRowChrome.SpeakerSymbol.allCases.last == VolumeRowChrome.SpeakerSymbol.high)
        #expect(VolumeRowChrome.SpeakerSymbol.high.systemName == "speaker.wave.3.fill")
    }

    @Test func matchTitlesCoverEveryCaseOnce() {
        #expect(CaptureChrome.Match.badges.count == CaptureChrome.Match.allCases.count)
        #expect(Set(CaptureChrome.Match.badges).count == CaptureChrome.Match.allCases.count)
        for match in CaptureChrome.Match.allCases {
            #expect(CaptureChrome.Match.badges.contains(match.badge), "\(match)")
        }
        #expect(CaptureChrome.Match.badges == ["Match", "Resampled", "Mismatch"])
    }

    @Test func stageCardHeaderTrailKindCoversEverySlot() {
        #expect(StageCardHeaderTrail.Kind.allCases.map(\.rawValue) == ["rateOrigin", "extra", "status"])
        #expect(StageCardHeaderTrail.spacing == 6)
        for (index, kind) in StageCardHeaderTrail.Kind.allCases.enumerated() {
            #expect(kind.sortIndex == index, "\(kind)")
        }
        for origin in CaptureChrome.RateOrigin.allCases {
            #expect(StageCardHeaderTrail.Item.rateOrigin(origin.badge).id == .rateOrigin, "\(origin)")
            #expect(StageCardHeaderTrail.Item.rateOrigin(origin.badge).kind == .rateOrigin, "\(origin)")
        }
        #expect(StageCardHeaderTrail.Item.extra(PackedPipe.always24Name).id == .extra)
        #expect(StageCardHeaderTrail.Item.extra(PackedPipe.always24Name).kind == .extra)
        #expect(StageCardHeaderTrail.Item.status("Idle").id == .status)
        #expect(StageCardHeaderTrail.Item.status("Idle").kind == .status)
    }

    @Test func stageCardHeaderTrailShowsOmitGhostsNormalAndOutliers() {
        for ghost: String? in [nil, "", " ", "  \n\t"] {
            #expect(!(StageCardHeaderTrail.showsRateOrigin(ghost)), "\(String(describing: ghost))")
            #expect(!(StageCardHeaderTrail.showsExtra(ghost)), "\(String(describing: ghost))")
        }
        for origin in CaptureChrome.RateOrigin.allCases {
            #expect(StageCardHeaderTrail.showsRateOrigin(origin.badge), "\(origin)")
        }
        #expect(StageCardHeaderTrail.showsRateOrigin("0"))

        #expect(StageCardHeaderTrail.showsExtra(PackedPipe.always24Name))
        #expect(StageCardHeaderTrail.showsExtra("float32"))
        #expect(StageCardHeaderTrail.showsExtra("Music settings"))
        #expect(StageCardHeaderTrail.showsExtra("ok"))
        #expect(StageCardHeaderTrail.showsExtra(MusicCardSettingsChrome.ok.badge))
        #expect(StageCardHeaderTrail.showsExtra(MusicCardSettingsChrome.conflict.badge))
        #expect(StageCardHeaderTrail.showsExtra("0"))

        for ghost in ["", " ", "\n"] {
            #expect(!(StageCardHeaderTrail.showsStatus(ghost)), "\(ghost)")
        }
        #expect(StageCardHeaderTrail.showsStatus("Idle"))
        #expect(StageCardHeaderTrail.showsStatus("Streaming"))
        #expect(StageCardHeaderTrail.showsStatus("0"))
    }

    @Test func stageCardHeaderTrailItemsSkipGhostsAndKeepOrder() {
        let origins: [String?] = [nil, "", " ", "  \n"]
            + CaptureChrome.RateOrigin.allCases.map(\.badge)
        let extras: [String?] = [nil, "", " ", "  \n", PackedPipe.always24Name, "float32"]
        let statuses = ["", " ", "Idle", "Streaming"]
        for rateOrigin in origins {
            for extra in extras {
                for status in statuses {
                    let items = StageCardHeaderTrail.items(rateOrigin: rateOrigin, extra: extra, status: status)
                    let kinds = items.map(\.kind)
                    #expect(kinds.filter { $0 == .rateOrigin }.count == (StageCardHeaderTrail.showsRateOrigin(rateOrigin) ? 1 : 0), "\(String(describing: rateOrigin))")
                    #expect(kinds.filter { $0 == .extra }.count == (StageCardHeaderTrail.showsExtra(extra) ? 1 : 0), "\(String(describing: extra))")
                    #expect(kinds.filter { $0 == .status }.count == (StageCardHeaderTrail.showsStatus(status) ? 1 : 0), "\(status)")
                    #expect(kinds == kinds.sorted { $0.sortIndex < $1.sortIndex }, "order \(kinds)")
                    if !StageCardHeaderTrail.showsRateOrigin(rateOrigin),
                       !StageCardHeaderTrail.showsExtra(extra),
                       !StageCardHeaderTrail.showsStatus(status) {
                        #expect(items.isEmpty, "all ghosts")
                    }
                }
            }
        }
        #expect(StageCardHeaderTrail.items(
            rateOrigin: CaptureChrome.RateOrigin.db.badge,
            extra: "float32",
            status: "Shared"
        ) == [
            .rateOrigin("DB"),
            .extra("float32"),
            .status("Shared"),
        ])
        #expect(StageCardHeaderTrail.items(
            rateOrigin: CaptureChrome.RateOrigin.discovered.badge,
            extra: nil,
            status: "Idle"
        ) == [.rateOrigin("Discovered"), .status("Idle")])
        #expect(StageCardHeaderTrail.items(rateOrigin: " ", extra: " ", status: "Playing") == [.status("Playing")])
        #expect(StageCardHeaderTrail.items(rateOrigin: nil, extra: "  x", status: "") == [.extra("  x")])
        #expect(StageCardHeaderTrail.items(rateOrigin: "DB", extra: nil, status: "") == [.rateOrigin("DB")])
    }

    @Test func reservedHeightsMatchTheLiveViews() {
        #expect(DashboardReserve.sessionLogListHeight == 180)
        #expect(DashboardReserve.sessionEventCap == 80)
        #expect(DashboardReserve.noticeMinHeight > 0)
        #expect(DashboardReserve.captionLineMinHeight > 0)
    }

    @Test func newestFirstLogPrependCapsEmptyAndOversize() {
        #expect(NewestFirstLog.prepend("a", onto: [String](), cap: 3) == ["a"])
        #expect(NewestFirstLog.prepend("b", onto: ["a"], cap: 3) == ["b", "a"])
        #expect(NewestFirstLog.prepend("c", onto: ["b", "a"], cap: 3) == ["c", "b", "a"])
        #expect(NewestFirstLog.prepend("d", onto: ["c", "b", "a"], cap: 3) == ["d", "c", "b"])
        #expect(NewestFirstLog.prepend("x", onto: ["a", "b", "c", "d"], cap: 3) == ["x", "a", "b"])
        #expect(NewestFirstLog.prepend("z", onto: ["keep"], cap: 1) == ["z"])
        #expect(NewestFirstLog.prepend("z", onto: ["keep"], cap: 0) == [])
        #expect(NewestFirstLog.prepend("z", onto: ["keep"], cap: -1) == [])
        #expect(NewestFirstLog.prepend(1, onto: [2, 3], cap: 2) == [1, 2])
    }

    @Test func analyserPlotFillsCardWidthWithAsymmetricInsets() {
        #expect(SpectrumPlotPaint.plotLeadingInset == 48)
        #expect(SpectrumPlotPaint.plotTrailingInset == 16)
        #expect(SpectrumPlotPaint.plotTrailingInset < SpectrumPlotPaint.plotLeadingInset)
        #expect(SpectrumPlotPaint.plotContentRect(
            boundsWidth: 1_028,
            boundsHeight: Double(SpectrumPlotPaint.spectrumHeight)
                + 2 * Double(SpectrumPlotPaint.spectrumVerticalInset),
            verticalInset: Double(SpectrumPlotPaint.spectrumVerticalInset)
        ).width == 1_028 - Double(SpectrumPlotPaint.plotLeadingInset) - Double(SpectrumPlotPaint.plotTrailingInset))
    }

    @Test func preferHopCardsWhenHTTPHopsAreUp() {
        #expect(OutputsHTTPStatus.preferHopCards(
            showsHTTPOut: true, showsHTTPIn: false,
            httpOutCollapsed: false, httpInCollapsed: true
        ))
        #expect(OutputsHTTPStatus.preferHopCards(
            showsHTTPOut: false, showsHTTPIn: true,
            httpOutCollapsed: true, httpInCollapsed: false
        ))
        #expect(!(OutputsHTTPStatus.preferHopCards(
            showsHTTPOut: true, showsHTTPIn: true,
            httpOutCollapsed: true, httpInCollapsed: true
        )), "both HTTP hops collapsed → keep idle one-liner")
        #expect(!(OutputsHTTPStatus.preferHopCards(
            showsHTTPOut: false, showsHTTPIn: false,
            httpOutCollapsed: false, httpInCollapsed: false
        )), "no HTTP hops → keep idle one-liner")
    }

    @Test func sourceHuntSweepBadgeStates() {
        #expect(SourceHuntSweepBadge.resolve(rateOrigin: nil, sweeps: 0, active: true) == nil)
        #expect(SourceHuntSweepBadge.resolve(rateOrigin: .discovered, sweeps: 2, active: true) == nil)
        #expect(SourceHuntSweepBadge.resolve(rateOrigin: nil, sweeps: 2, active: false) == nil)

        let one = SourceHuntSweepBadge.resolve(rateOrigin: nil, sweeps: 1, active: true)
        #expect(one?.badge == "All rates · 1×")
        #expect(one?.color == .orange)
        #expect(one?.help.contains("1 full sweep)") == true)

        let three = SourceHuntSweepBadge.resolve(rateOrigin: nil, sweeps: 3, active: true)
        #expect(three?.badge == "All rates · 3×")
        #expect(three?.color == .orange)
        #expect(three?.help.contains("3 full sweeps)") == true)

        let cleanOne = SourceHuntSweepBadge.resolve(rateOrigin: nil, sweeps: 1, active: true, musicSettingsClean: true)
        #expect(cleanOne?.badge == "All rates · 1×")

        let likelyAAC = SourceHuntSweepBadge.resolve(rateOrigin: nil, sweeps: 2, active: true, musicSettingsClean: true)
        #expect(likelyAAC?.badge == "Likely AAC · 2×")
        #expect(likelyAAC?.color == .orange)
        #expect(likelyAAC?.help.contains("lossy AAC") == true)
    }

    @Test func releaseUpdateCheckerParsesAndComparesTags() {
        #expect(ReleaseUpdateChecker.parseVersionTuple("v0.1.348") != nil)
        #expect(ReleaseUpdateChecker.parseVersionTuple("0.1.348-alpha") != nil)
        #expect(ReleaseUpdateChecker.parseVersionTuple("bad") == nil)
        #expect(ReleaseUpdateChecker.isNewer(candidate: "v0.1.348", than: "0.1.347"))
        #expect(ReleaseUpdateChecker.isNewer(candidate: "v0.2.0", than: "0.1.999"))
        #expect(!ReleaseUpdateChecker.isNewer(candidate: "v0.1.347", than: "0.1.347"))
        #expect(!ReleaseUpdateChecker.isNewer(candidate: "v0.1.346", than: "0.1.347"))

        let json = Data(#"""
        [
          {"tag_name":"v0.1.349","draft":true,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.1.349"},
          {"tag_name":"v0.1.348","draft":false,"prerelease":true,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.1.348"}
        ]
        """#.utf8)
        let info = ReleaseUpdateChecker.parseRelease(from: json, currentVersion: "0.1.347")
        #expect(info?.version == "0.1.348")
        #expect(info?.tag == "v0.1.348")
        #expect(info?.pageURL.absoluteString == "https://github.com/cpm-code/Quantap/releases/tag/v0.1.348")
        #expect(ReleaseUpdateChecker.parseRelease(from: json, currentVersion: "0.1.348") == nil)

        let badHost = Data(#"""
        [{"tag_name":"v0.9.0","draft":false,"html_url":"https://evil.example/release"}]
        """#.utf8)
        #expect(ReleaseUpdateChecker.parseRelease(from: badHost, currentVersion: "0.1.347") == nil)

        let outOfOrder = Data(#"""
        [
          {"tag_name":"v0.1.347","draft":false,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.1.347"},
          {"tag_name":"v0.1.348","draft":false,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.1.348"},
          {"tag_name":"v0.2.0","draft":false,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.2.0"},
          {"tag_name":"v0.1.349","draft":false,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.1.349"}
        ]
        """#.utf8)
        let highest = ReleaseUpdateChecker.parseRelease(from: outOfOrder, currentVersion: "0.1.347")
        #expect(highest?.version == "0.2.0")
        #expect(highest?.tag == "v0.2.0")
        #expect(ReleaseUpdateChecker.parseRelease(from: outOfOrder, currentVersion: "invalid") == nil)

        let mixedStability = Data(#"""
        [
          {"tag_name":"v0.2.0-rc1","draft":false,"prerelease":false,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.2.0-rc1"},
          {"tag_name":"v0.2.1","draft":false,"prerelease":true,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.2.1"},
          {"tag_name":"v0.2.0","draft":false,"prerelease":false,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.2.0"}
        ]
        """#.utf8)
        let stableOnly = ReleaseUpdateChecker.parseRelease(from: mixedStability, currentVersion: "0.1.347", allowPrerelease: false)
        #expect(stableOnly?.tag == "v0.2.0")
        let sameTuple = Data(#"""
        [
          {"tag_name":"v0.2.0-rc1","draft":false,"prerelease":true,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.2.0-rc1"},
          {"tag_name":"v0.2.0","draft":false,"prerelease":false,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v0.2.0"}
        ]
        """#.utf8)
        let preferredStable = ReleaseUpdateChecker.parseRelease(from: sameTuple, currentVersion: "0.1.347", allowPrerelease: true)
        #expect(preferredStable?.tag == "v0.2.0")
    }

    @Test func releaseUpdateCheckerRetriesAfterOfflineFailureOnceCooldownElapses() async {
        let checker = ReleaseUpdateChecker()
        let attempts = Mutex(0)
        let t0 = Date(timeIntervalSince1970: 1_000)

        let body = Data(#"""
        [{"tag_name":"v99.0.0","draft":false,"prerelease":false,"html_url":"https://github.com/cpm-code/Quantap/releases/tag/v99.0.0"}]
        """#.utf8)

        checker.checkIfNeeded(isPreview: false, now: t0) { _ in
            attempts.withLock { $0 += 1 }
            return .failed
        }
        try? await Task.sleep(for: .milliseconds(30))
        #expect(attempts.withLock { $0 } == 1)
        #expect(checker.available == nil)

        // Within cooldown: skipped.
        checker.checkIfNeeded(isPreview: false, now: t0.addingTimeInterval(10)) { _ in
            attempts.withLock { $0 += 1 }
            return MusicInsightHTTP(status: 200, body: body)
        }
        try? await Task.sleep(for: .milliseconds(30))
        #expect(attempts.withLock { $0 } == 1)

        // After cooldown: retries and succeeds.
        checker.checkIfNeeded(isPreview: false, now: t0.addingTimeInterval(120)) { _ in
            attempts.withLock { $0 += 1 }
            return MusicInsightHTTP(status: 200, body: body)
        }
        try? await Task.sleep(for: .milliseconds(50))
        #expect(attempts.withLock { $0 } == 2)
        #expect(checker.available?.tag == "v99.0.0")
    }

    @Test func bitPerfectChecklistAllBranches() {
        let clean = MusicPlaybackSnapshot.mockLossless100
        let pass = BitPerfectChecklist.evaluate(
            snapshot: clean,
            loopbackName: "BlackHole 2ch",
            outputName: "Mojo2",
            outputMatchesLoopback: false
        )
        #expect(pass.status == .pass)
        #expect(pass.title.contains("All good"))
        #expect(pass.items.allSatisfy { $0.status == .pass })

        var dirty = clean
        dirty.soundEnhancer = true
        dirty.transitions = true
        dirty.soundVolume = 50
        let warn = BitPerfectChecklist.evaluate(
            snapshot: dirty,
            loopbackName: "BlackHole 2ch",
            outputName: "Mojo2",
            outputMatchesLoopback: false
        )
        #expect(warn.status == .warn)
        #expect(warn.items.first(where: { $0.id == "soundEnhancer" })?.status == .warn)
        #expect(warn.items.first(where: { $0.id == "transitions" })?.status == .warn)
        #expect(warn.items.first(where: { $0.id == "volume" })?.status == .warn)

        let unverifiedSnap = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 20,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ])
        let unverified = BitPerfectChecklist.evaluate(
            snapshot: unverifiedSnap,
            loopbackName: "BlackHole 2ch",
            outputName: "Mojo2",
            outputMatchesLoopback: false
        )
        #expect(unverified.status == .unverified)
        #expect(unverified.items.first(where: { $0.id == "volume" })?.status == .unverified)
        #expect(unverified.items.first(where: { $0.id == "eq" })?.status == .unverified)
        #expect(unverified.items.first(where: { $0.id == "soundEnhancer" })?.status == .pass)
        #expect(unverified.subtitle.contains("Allow Automation"))

        let plistOnlyUnverified = BitPerfectChecklist.evaluate(
            snapshot: unverifiedSnap.merging(volume: 100, eqEnabled: false),
            loopbackName: "BlackHole 2ch",
            outputName: "Mojo2",
            outputMatchesLoopback: false
        )
        #expect(plistOnlyUnverified.status == .unverified)
        #expect(plistOnlyUnverified.items.first(where: { $0.id == "transitions" })?.status == .unverified)
        #expect(!plistOnlyUnverified.subtitle.contains("Allow Automation"))

        let sameDevice = BitPerfectChecklist.evaluate(
            snapshot: clean,
            loopbackName: "BlackHole 2ch",
            outputName: "BlackHole 2ch",
            outputMatchesLoopback: true
        )
        #expect(sameDevice.status == .warn)
        #expect(sameDevice.items.first(where: { $0.id == "output" })?.status == .warn)
    }
}
