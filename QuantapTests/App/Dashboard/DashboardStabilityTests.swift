@testable import Quantap
import SwiftUI
import Testing

/// Start / Stop, AppStorage-backed panel expansion.
@MainActor
struct DashboardStabilityTests {
    static let everyBlock: [DSPEnableBlock?] = [nil, .pointless]
    static let everyAutoOff: [String?] = [nil, "", "Needs 24-bit."]

    @Test func dSPSectionBodyResolveNormalAndOutliers() {
        #expect(Self.everyBlock.count == DSPEnableBlock.allCases.count + 1)
        for block in Self.everyBlock {
            for autoOff in Self.everyAutoOff {
                for hold in [false, true] {
                    #expect(DSPSectionBody.resolve(enabled: true, block: block, autoOff: autoOff, diagnosticHold: hold) == .controls, "enabled \(String(describing: block)) \(String(describing: autoOff)) hold=\(hold)")
                }
            }
        }
        for block in Self.everyBlock {
            for autoOff in Self.everyAutoOff {
                #expect(DSPSectionBody.resolve(enabled: false, block: block, autoOff: autoOff, diagnosticHold: true) == .notice(.diagnosticHold), "hold \(String(describing: block)) \(String(describing: autoOff))")
            }
        }
        for autoOff: String? in [nil, "", "Quantap turned it off"] {
            let body = DSPSectionBody.resolve(enabled: false, block: nil, autoOff: autoOff)
            if let autoOff, !autoOff.isEmpty {
                #expect(body == .notice(.autoOff(autoOff)), "\(String(describing: autoOff))")
            } else {
                #expect(body == .notice(.off), "\(String(describing: autoOff))")
            }
        }
        #expect(DSPSectionBody.resolve(enabled: false, block: .pointless, autoOff: "Needs 24-bit at the source rate.") == .notice(.autoOff("Needs 24-bit at the source rate.")))
        #expect(DSPSectionBody.resolve(enabled: false, block: nil, autoOff: "  LSX profile has DSP off.  ") == .notice(.autoOff("LSX profile has DSP off.")), "trimmed")
        let blanks: [String?] = [nil, "", "   ", "\n"]
        for autoOff in blanks {
            #expect(DSPSectionBody.resolve(enabled: false, block: .pointless, autoOff: autoOff) == .notice(.blocked(DSPEnableGate.reason(.pointless))), "\(String(describing: autoOff))")
            #expect(DSPSectionBody.resolve(enabled: false, block: nil, autoOff: autoOff) == .notice(.off), "\(String(describing: autoOff))")
        }
        #expect(!(DSPSectionBody.toggleDisabled(allowed: true, enabled: true)))
        #expect(!(DSPSectionBody.toggleDisabled(allowed: true, enabled: false)))
        #expect(!(DSPSectionBody.toggleDisabled(allowed: false, enabled: true)))
        #expect(!(DSPSectionBody.toggleDisabled(allowed: false, enabled: false)))
        #expect(DSPSectionBody.resolve(enabled: false, block: nil, autoOff: nil) == .notice(.off))
        #expect(DSPSectionBody.controls.notice == nil)
        for notice: DSPSectionNotice in [.off, .oneX, .blocked("x"), .autoOff("y"), .diagnosticHold] {
            let body = DSPSectionBody.notice(notice)
            #expect(body.notice == notice)
        }
    }

    static let everyNotice: [DSPSectionNotice] = [
        .off, .oneX, .blocked("Needs 24-bit at the source rate."), .autoOff("LSX profile has DSP off."), .diagnosticHold,
    ]

    @Test func sectionNoticeChromeTable() {
        #expect(DSPSectionNotice.Section.allCases.count == 3)
        for notice in Self.everyNotice {
            for section in DSPSectionNotice.Section.allCases {
                let chrome = notice.chrome(for: section)
                #expect(!(chrome.text.trimmingCharacters(in: .whitespaces).isEmpty), "\(notice) \(section)")
                #expect(!(chrome.symbol.isEmpty), "\(notice) \(section)")
            }
        }

        let offTexts = DSPSectionNotice.Section.allCases.map { DSPSectionNotice.off.chrome(for: $0) }
        #expect(Set(offTexts.map(\.text)).count == offTexts.count, "each section says what it would show")
        for (section, chrome) in zip(DSPSectionNotice.Section.allCases, offTexts) {
            #expect(chrome.text == DSPSectionNotice.offText(section))
            #expect(chrome.text.hasPrefix("DSP is off."), "\(section)")
            #expect(chrome.symbol == "power")
            #expect(!(chrome.urgent))
        }
        #expect(DSPSectionNotice.offText(.interpolator).contains("interpolator"))
        #expect(DSPSectionNotice.offText(.output).contains("Last-stage"))
        #expect(DSPSectionNotice.offText(.abCompare).contains("compare"))

        for section in DSPSectionNotice.Section.allCases {
            let oneX = DSPSectionNotice.oneX.chrome(for: section)
            #expect(oneX.text == DSPEnableGate.oneXBanner(), "\(oneX.text)")
            #expect(oneX.text.contains("upsampler is bypassed"))
            #expect(!(oneX.urgent))
            #expect(oneX.symbol == "info.circle")

            let reason = "Needs 24-bit at least 96 kHz on LSX. Max 48 kHz cannot take that."
            let blocked = DSPSectionNotice.blocked(reason).chrome(for: section)
            #expect(blocked.text.hasPrefix("DSP is off. \(reason)"), "\(blocked.text)")
            #expect(blocked.text.hasSuffix(DSPSectionNotice.returnText(section)), "\(blocked.text)")
            #expect(!(blocked.urgent))
            #expect(blocked.symbol == "lock")

            let autoReason = "Needs 24-bit at the source rate."
            let auto = DSPSectionNotice.autoOff(autoReason).chrome(for: section)
            #expect(auto.text.hasPrefix("Quantap turned DSP off — \(autoReason)"), "\(auto.text)")
            #expect(auto.text.hasSuffix(DSPSectionNotice.returnText(section)), "\(auto.text)")
            #expect(auto.urgent)
            #expect(auto.symbol == "exclamationmark.triangle")

            let hold = DSPSectionNotice.diagnosticHold.chrome(for: section)
            #expect(hold.text == DSPSectionNotice.diagnosticHoldText)
            #expect(hold.urgent)
            #expect(hold.symbol == "pause.circle")
        }
        #expect(DSPSectionNotice.diagnosticHoldText.contains("until Stop"))

        let returns = DSPSectionNotice.Section.allCases.map(DSPSectionNotice.returnText)
        #expect(Set(returns).count == returns.count)
        for text in returns {
            #expect(text.hasSuffix("when DSP is on."), "\(text)")
        }

        let notice = DashboardSectionNotice(text: "x")
        #expect(notice.symbol == "info.circle")
        #expect(!(notice.urgent))
        #expect(notice != DashboardSectionNotice(text: "x", urgent: true))
    }

    @Test func oneXKeepsOutputControlsAndHidesFIR() {
        let on = DSPSectionBody.resolve(enabled: true, block: nil, autoOff: nil)
        #expect(on == .controls)
        #expect(on.notice == nil, "output section stays on controls at 1× because enabled is true")
        let banner = DSPSectionNotice.oneX.chrome(for: .interpolator)
        #expect(banner.text == DSPEnableGate.oneXBanner())
        #expect(!(banner.urgent))
        #expect(banner.symbol == "info.circle")
        let output = DSPSectionNotice.oneX.chrome(for: .output)
        #expect(output.text == banner.text)
        #expect(!(output.urgent))
    }

    @Test func autoOffNoticeNormalAndOutliers() {
        // endpoint: normal, padded, empty/whitespace → gate fallback
        #expect(DSPAutoOffNotice.endpoint(reason: "Needs 24-bit at least 88.2 kHz.").text == "Needs 24-bit at least 88.2 kHz.")
        #expect(DSPAutoOffNotice.endpoint(reason: "  padded  ").text == "padded")
        #expect(DSPAutoOffNotice.endpoint(reason: "").text == DSPEnableGate.reason(.pointless))
        #expect(DSPAutoOffNotice.endpoint(reason: " \n").text == DSPEnableGate.reason(.pointless))
        // profile: named, padded, blank fallback
        #expect(DSPAutoOffNotice.profile(renderer: "KEF LSX").text == "KEF LSX profile has DSP off.")
        #expect(DSPAutoOffNotice.profile(renderer: "  Rendu ").text == "Rendu profile has DSP off.")
        #expect(DSPAutoOffNotice.profile(renderer: "").text == "This renderer profile has DSP off.")
        #expect(DSPAutoOffNotice.profile(renderer: "a") != DSPAutoOffNotice.endpoint(reason: "a"))
    }

    @Test func hTTPIdleLineOnlyWhileIdleWithAReason() {
        #expect(OutputsHTTPStatus.idleLine(idle: false, reason: "box paused") == nil)
        #expect(OutputsHTTPStatus.idleLine(idle: false, reason: "") == nil)
        #expect(OutputsHTTPStatus.idleLine(idle: true, reason: "") == nil)
        #expect(OutputsHTTPStatus.idleLine(idle: true, reason: "  \n") == nil)
        #expect(OutputsHTTPStatus.idleLine(idle: true, reason: " box paused ") == "box paused")
    }

    @Test func hTTPURLLine() {
        #expect(OutputsHTTPStatus.urlLine(nil) == nil)
        #expect(OutputsHTTPStatus.urlLine(URL(string: "http://10.0.0.2:8080/stream.wav")) == "http://10.0.0.2:8080/stream.wav")
    }

    @Test func reservedWidthKeepsCurrentAndDropsDuplicates() {
        #expect(ReservedWidthText.reserved(current: "Stop", candidates: ["Start", "Stop"]) == ["Start", "Stop"])
        #expect(ReservedWidthText.reserved(current: "Other", candidates: ["Start", "Stop"]) == ["Start", "Stop", "Other"])
        #expect(ReservedWidthText.reserved(current: "A", candidates: ["A", "A", "B"]) == ["A", "B"])
        #expect(ReservedWidthText.reserved(current: "A", candidates: []) == ["A"])
    }

    @Test func reservedWidthTextDefaultsToCentreAndKeepsCandidates() {
        let view = ReservedWidthText("Stop", reserving: ListenButtonTitle.all)
        #expect(view.current == "Stop")
        #expect(view.candidates == ["Start", "Stop"])
        #expect(view.alignment == .center)
        let leading = ReservedWidthText("x", reserving: [], alignment: .leading)
        #expect(leading.alignment == .leading)
        #expect(leading.candidates == ["x"])
    }

    @Test func phaseBadgeTitlesCoverEveryPhaseOnce() {
        #expect(SessionPhase.badgeTitles.count == SessionPhase.allCases.count)
        #expect(Set(SessionPhase.badgeTitles).count == SessionPhase.allCases.count)
        for phase in SessionPhase.allCases {
            #expect(SessionPhase.badgeTitles.contains(phase.badgeTitle), "\(phase)")
        }
        #expect(SessionPhase.preparing.badgeTitle == "Preparing")
        #expect(SessionPhase.playing.badgeTitle == "Playing")
        #expect(SessionPhase.monitoring.badgeTitle == "Monitoring")
        #expect(SessionPhase.idle.badgeTitle == "Idle")
        #expect(SessionPhase.failed.badgeTitle == "Error")
    }

    @Test func sessionPhaseLiveIngestAndSourceCardBadge() {
        #expect(SessionPhase.playingSourceBadge() == .playing)
        #expect(SessionPhase.playingSourceBadge().badgeTitle == "Playing")
        #expect(SessionPhase.playing.isLiveIngest)
        #expect(SessionPhase.preparing.isLiveIngest)
        #expect(!(SessionPhase.monitoring.isLiveIngest))
        for phase in SessionPhase.allCases {
            #expect(!(phase.badgeTitle.isEmpty), "\(phase)")
        }
    }

    @Test func sessionPhaseSourceCardBadgeColors() {
        #expect(SessionPhase.monitoring.sourceCardBadgeColor == .blue)
        #expect(SessionPhase.preparing.sourceCardBadgeColor == .blue)
        #expect(SessionPhase.playing.sourceCardBadgeColor == .green)
        #expect(SessionPhase.idle.sourceCardBadgeColor == .gray)
        #expect(SessionPhase.failed.sourceCardBadgeColor == .red)
    }

    @Test func sessionPhaseRepairLeavesPreparingWhenNotStreaming() {
        #expect(SessionPhaseRepair.leavePreparingWhenNotStreaming(isStreaming: true, isMonitoring: true, phase: .preparing) == nil)
        #expect(SessionPhaseRepair.leavePreparingWhenNotStreaming(
            isStreaming: false,
            isMonitoring: true,
            phase: .preparing
        ) == .monitoring)
        #expect(SessionPhaseRepair.leavePreparingWhenNotStreaming(
            isStreaming: false,
            isMonitoring: false,
            phase: .preparing
        ) == .idle)
        #expect(SessionPhaseRepair.leavePreparingWhenNotStreaming(isStreaming: false, isMonitoring: true, phase: .playing) == nil)
    }

    @Test func listenButtonTitle() {
        #expect(ListenButtonTitle.title(streaming: true) == "Stop")
        #expect(ListenButtonTitle.title(streaming: false) == "Start")
        #expect(ListenButtonTitle.all == ["Start", "Stop"])
    }
}

@MainActor
extension DashboardStabilityTests {
    @Test func settingsManagerChromeLiveLinesAndGates() {
        #expect(SettingsManagerChrome.title == "Settings")
        #expect(!(SettingsManagerChrome.overview.isEmpty))
        #expect(SettingsManagerChrome.overview.contains("System Audio"))
        #expect(SettingsManagerChrome.overview.contains("track sample-rate history"))
        #expect(SettingsManagerChrome.overview.contains("Toggle track sample-rate history"))
        #expect(!(SettingsManagerChrome.overview.contains("TAP")))
        let facts = SettingsLiveFacts(
            musicLabel: "96 kHz / 24-bit",
            tapLabel: nil,
            wireLabel: "Auto",
            handoffLabel: "32",
            always24: true,
            always32: false,
            useTrackSampleRateHistory: true,
            dspEnabled: true,
            dspMultiplierLabel: "Auto",
            volumeModeLabel: "Software",
            volumePercent: 80,
            dacName: "—",
            dacUID: "uid-1",
            outputModeLabel: "Remote renderer",
            remoteProfileKey: nil,
            hasTrackIdentity: false
        )
        let lines = SettingsManagerChrome.liveLines(facts)
        #expect(lines.first == "Output  Remote renderer")
        #expect(lines.contains("Music  96 kHz / 24-bit"))
        #expect(lines.contains("Source  —"))
        #expect(lines.contains("Track-rate history  On"))
        #expect(!(lines.contains(where: { $0.hasPrefix("TAP  ") })))
        #expect(lines.contains("DSP  On · Auto"))
        #expect(lines.contains("DAC  —"))
        #expect(SettingsManagerChrome.canForgetCurrentDAC(facts))
        #expect(!(SettingsManagerChrome.canForgetCurrentRemote(facts)))
        #expect(!(SettingsManagerChrome.canForgetCurrentTrackRate(facts)))
        #expect(SettingsManagerChrome.overview.contains("forget this track's sample rate"))
        var withTrack = facts
        withTrack.hasTrackIdentity = true
        #expect(SettingsManagerChrome.canForgetCurrentTrackRate(withTrack))
        var historyOff = facts
        historyOff.useTrackSampleRateHistory = false
        #expect(SettingsManagerChrome.liveLines(historyOff).contains("Track-rate history  Off"))
    }

    @Test func firstRunStepAndStateAreExhaustive() {
        #expect(FirstRunStep.allCases == [
            .loopbackDriver,
            .systemDefaultLoopback,
            .microphone,
            .musicOpen,
            .systemAudioAllow,
            .outputArmed,
        ])
        #expect(FirstRunStepState.allCases == [.done, .todo, .waiting, .blocked])
        for step in FirstRunStep.allCases {
            #expect(!(FirstRunChecklist.title(for: step).isEmpty), "\(step)")
            for state in FirstRunStepState.allCases {
                let help = FirstRunChecklist.help(for: step, state: state)
                #expect(!(help.isEmpty), "\(step) \(state)")
            }
        }
        for state in FirstRunStepState.allCases {
            #expect(!(state.mark.isEmpty), "\(state)")
        }
        #expect(FirstRunChecklist.title == "First Listen")
    }
}
