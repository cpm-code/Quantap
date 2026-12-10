@testable import Quantap
import SwiftUI
import XCTest

/// Start / Stop, AppStorage-backed panel expansion.
@MainActor
final class DashboardStabilityTests: XCTestCase {
    static let everyBlock: [DSPEnableBlock?] = [nil, .pointless]
    static let everyAutoOff: [String?] = [nil, "", "Needs 24-bit."]

    func testDSPSectionBodyResolveNormalAndOutliers() {
        XCTAssertEqual(Self.everyBlock.count, DSPEnableBlock.allCases.count + 1)
        for block in Self.everyBlock {
            for autoOff in Self.everyAutoOff {
                for hold in [false, true] {
                    XCTAssertEqual(
                        DSPSectionBody.resolve(enabled: true, block: block, autoOff: autoOff, diagnosticHold: hold),
                        .controls,
                        "enabled \(String(describing: block)) \(String(describing: autoOff)) hold=\(hold)"
                    )
                }
            }
        }
        for block in Self.everyBlock {
            for autoOff in Self.everyAutoOff {
                XCTAssertEqual(
                    DSPSectionBody.resolve(enabled: false, block: block, autoOff: autoOff, diagnosticHold: true),
                    .notice(.diagnosticHold),
                    "hold \(String(describing: block)) \(String(describing: autoOff))"
                )
            }
        }
        for autoOff: String? in [nil, "", "Quantap turned it off"] {
            let body = DSPSectionBody.resolve(enabled: false, block: nil, autoOff: autoOff)
            if let autoOff, !autoOff.isEmpty {
                XCTAssertEqual(body, .notice(.autoOff(autoOff)), String(describing: autoOff))
            } else {
                XCTAssertEqual(body, .notice(.off), String(describing: autoOff))
            }
        }
        XCTAssertEqual(
            DSPSectionBody.resolve(enabled: false, block: .pointless, autoOff: "Needs 24-bit at the source rate."),
            .notice(.autoOff("Needs 24-bit at the source rate."))
        )
        XCTAssertEqual(
            DSPSectionBody.resolve(enabled: false, block: nil, autoOff: "  LSX profile has DSP off.  "),
            .notice(.autoOff("LSX profile has DSP off.")),
            "trimmed"
        )
        let blanks: [String?] = [nil, "", "   ", "\n"]
        for autoOff in blanks {
            XCTAssertEqual(
                DSPSectionBody.resolve(enabled: false, block: .pointless, autoOff: autoOff),
                .notice(.blocked(DSPEnableGate.reason(.pointless))),
                String(describing: autoOff)
            )
            XCTAssertEqual(
                DSPSectionBody.resolve(enabled: false, block: nil, autoOff: autoOff),
                .notice(.off),
                String(describing: autoOff)
            )
        }
        XCTAssertFalse(DSPSectionBody.toggleDisabled(allowed: true, enabled: true))
        XCTAssertFalse(DSPSectionBody.toggleDisabled(allowed: true, enabled: false))
        XCTAssertFalse(DSPSectionBody.toggleDisabled(allowed: false, enabled: true))
        XCTAssertFalse(DSPSectionBody.toggleDisabled(allowed: false, enabled: false))
        XCTAssertEqual(DSPSectionBody.resolve(enabled: false, block: nil, autoOff: nil), .notice(.off))
        XCTAssertNil(DSPSectionBody.controls.notice)
        for notice: DSPSectionNotice in [.off, .oneX, .blocked("x"), .autoOff("y"), .diagnosticHold] {
            let body = DSPSectionBody.notice(notice)
            XCTAssertEqual(body.notice, notice)
        }
    }

    static let everyNotice: [DSPSectionNotice] = [
        .off, .oneX, .blocked("Needs 24-bit at the source rate."), .autoOff("LSX profile has DSP off."), .diagnosticHold,
    ]

    func testSectionNoticeChromeTable() {
        XCTAssertEqual(DSPSectionNotice.Section.allCases.count, 3)
        for notice in Self.everyNotice {
            for section in DSPSectionNotice.Section.allCases {
                let chrome = notice.chrome(for: section)
                XCTAssertFalse(chrome.text.trimmingCharacters(in: .whitespaces).isEmpty, "\(notice) \(section)")
                XCTAssertFalse(chrome.symbol.isEmpty, "\(notice) \(section)")
            }
        }

        let offTexts = DSPSectionNotice.Section.allCases.map { DSPSectionNotice.off.chrome(for: $0) }
        XCTAssertEqual(Set(offTexts.map(\.text)).count, offTexts.count, "each section says what it would show")
        for (section, chrome) in zip(DSPSectionNotice.Section.allCases, offTexts) {
            XCTAssertEqual(chrome.text, DSPSectionNotice.offText(section))
            XCTAssertTrue(chrome.text.hasPrefix("DSP is off."), "\(section)")
            XCTAssertEqual(chrome.symbol, "power")
            XCTAssertFalse(chrome.urgent)
        }
        XCTAssertTrue(DSPSectionNotice.offText(.interpolator).contains("interpolator"))
        XCTAssertTrue(DSPSectionNotice.offText(.output).contains("Last-stage"))
        XCTAssertTrue(DSPSectionNotice.offText(.abCompare).contains("compare"))

        for section in DSPSectionNotice.Section.allCases {
            let oneX = DSPSectionNotice.oneX.chrome(for: section)
            XCTAssertEqual(oneX.text, DSPEnableGate.oneXBanner(), oneX.text)
            XCTAssertTrue(oneX.text.contains("upsampler is bypassed"))
            XCTAssertFalse(oneX.urgent)
            XCTAssertEqual(oneX.symbol, "info.circle")

            let reason = "Needs 24-bit at least 96 kHz on LSX. Max 48 kHz cannot take that."
            let blocked = DSPSectionNotice.blocked(reason).chrome(for: section)
            XCTAssertTrue(blocked.text.hasPrefix("DSP is off. \(reason)"), blocked.text)
            XCTAssertTrue(blocked.text.hasSuffix(DSPSectionNotice.returnText(section)), blocked.text)
            XCTAssertFalse(blocked.urgent)
            XCTAssertEqual(blocked.symbol, "lock")

            let autoReason = "Needs 24-bit at the source rate."
            let auto = DSPSectionNotice.autoOff(autoReason).chrome(for: section)
            XCTAssertTrue(auto.text.hasPrefix("Quantap turned DSP off — \(autoReason)"), auto.text)
            XCTAssertTrue(auto.text.hasSuffix(DSPSectionNotice.returnText(section)), auto.text)
            XCTAssertTrue(auto.urgent)
            XCTAssertEqual(auto.symbol, "exclamationmark.triangle")

            let hold = DSPSectionNotice.diagnosticHold.chrome(for: section)
            XCTAssertEqual(hold.text, DSPSectionNotice.diagnosticHoldText)
            XCTAssertTrue(hold.urgent)
            XCTAssertEqual(hold.symbol, "pause.circle")
        }
        XCTAssertTrue(DSPSectionNotice.diagnosticHoldText.contains("until Stop"))

        let returns = DSPSectionNotice.Section.allCases.map(DSPSectionNotice.returnText)
        XCTAssertEqual(Set(returns).count, returns.count)
        for text in returns {
            XCTAssertTrue(text.hasSuffix("when DSP is on."), text)
        }

        let notice = DashboardSectionNotice(text: "x")
        XCTAssertEqual(notice.symbol, "info.circle")
        XCTAssertFalse(notice.urgent)
        XCTAssertNotEqual(notice, DashboardSectionNotice(text: "x", urgent: true))
    }

    func testOneXKeepsOutputControlsAndHidesFIR() {
        let on = DSPSectionBody.resolve(enabled: true, block: nil, autoOff: nil)
        XCTAssertEqual(on, .controls)
        XCTAssertNil(on.notice, "output section stays on controls at 1× because enabled is true")
        let banner = DSPSectionNotice.oneX.chrome(for: .interpolator)
        XCTAssertEqual(banner.text, DSPEnableGate.oneXBanner())
        XCTAssertFalse(banner.urgent)
        XCTAssertEqual(banner.symbol, "info.circle")
        let output = DSPSectionNotice.oneX.chrome(for: .output)
        XCTAssertEqual(output.text, banner.text)
        XCTAssertFalse(output.urgent)
    }

    func testAutoOffNoticeNormalAndOutliers() {
        // endpoint: normal, padded, empty/whitespace → gate fallback
        XCTAssertEqual(DSPAutoOffNotice.endpoint(reason: "Needs 24-bit at least 88.2 kHz.").text, "Needs 24-bit at least 88.2 kHz.")
        XCTAssertEqual(DSPAutoOffNotice.endpoint(reason: "  padded  ").text, "padded")
        XCTAssertEqual(DSPAutoOffNotice.endpoint(reason: "").text, DSPEnableGate.reason(.pointless))
        XCTAssertEqual(DSPAutoOffNotice.endpoint(reason: " \n").text, DSPEnableGate.reason(.pointless))
        // profile: named, padded, blank fallback
        XCTAssertEqual(DSPAutoOffNotice.profile(renderer: "KEF LSX").text, "KEF LSX profile has DSP off.")
        XCTAssertEqual(DSPAutoOffNotice.profile(renderer: "  Rendu ").text, "Rendu profile has DSP off.")
        XCTAssertEqual(DSPAutoOffNotice.profile(renderer: "").text, "This renderer profile has DSP off.")
        XCTAssertNotEqual(DSPAutoOffNotice.profile(renderer: "a"), DSPAutoOffNotice.endpoint(reason: "a"))
    }

    func testHTTPIdleLineOnlyWhileIdleWithAReason() {
        XCTAssertNil(OutputsHTTPStatus.idleLine(idle: false, reason: "box paused"))
        XCTAssertNil(OutputsHTTPStatus.idleLine(idle: false, reason: ""))
        XCTAssertNil(OutputsHTTPStatus.idleLine(idle: true, reason: ""))
        XCTAssertNil(OutputsHTTPStatus.idleLine(idle: true, reason: "  \n"))
        XCTAssertEqual(OutputsHTTPStatus.idleLine(idle: true, reason: " box paused "), "box paused")
    }

    func testHTTPURLLine() {
        XCTAssertNil(OutputsHTTPStatus.urlLine(nil))
        XCTAssertEqual(
            OutputsHTTPStatus.urlLine(URL(string: "http://10.0.0.2:8080/stream.wav")),
            "http://10.0.0.2:8080/stream.wav"
        )
    }

    func testReservedWidthKeepsCurrentAndDropsDuplicates() {
        XCTAssertEqual(ReservedWidthText.reserved(current: "Stop", candidates: ["Start", "Stop"]), ["Start", "Stop"])
        XCTAssertEqual(ReservedWidthText.reserved(current: "Other", candidates: ["Start", "Stop"]), ["Start", "Stop", "Other"])
        XCTAssertEqual(ReservedWidthText.reserved(current: "A", candidates: ["A", "A", "B"]), ["A", "B"])
        XCTAssertEqual(ReservedWidthText.reserved(current: "A", candidates: []), ["A"])
    }

    func testReservedWidthTextDefaultsToCentreAndKeepsCandidates() {
        let view = ReservedWidthText("Stop", reserving: ListenButtonTitle.all)
        XCTAssertEqual(view.current, "Stop")
        XCTAssertEqual(view.candidates, ["Start", "Stop"])
        XCTAssertEqual(view.alignment, .center)
        let leading = ReservedWidthText("x", reserving: [], alignment: .leading)
        XCTAssertEqual(leading.alignment, .leading)
        XCTAssertEqual(leading.candidates, ["x"])
    }

    func testPhaseBadgeTitlesCoverEveryPhaseOnce() {
        XCTAssertEqual(SessionPhase.badgeTitles.count, SessionPhase.allCases.count)
        XCTAssertEqual(Set(SessionPhase.badgeTitles).count, SessionPhase.allCases.count)
        for phase in SessionPhase.allCases {
            XCTAssertTrue(SessionPhase.badgeTitles.contains(phase.badgeTitle), "\(phase)")
        }
        XCTAssertEqual(SessionPhase.preparing.badgeTitle, "Preparing")
        XCTAssertEqual(SessionPhase.playing.badgeTitle, "Playing")
        XCTAssertEqual(SessionPhase.monitoring.badgeTitle, "Monitoring")
        XCTAssertEqual(SessionPhase.idle.badgeTitle, "Idle")
        XCTAssertEqual(SessionPhase.failed.badgeTitle, "Error")
    }

    func testSessionPhaseLiveIngestAndSourceCardBadge() {
        XCTAssertEqual(SessionPhase.playingSourceBadge(), .playing)
        XCTAssertEqual(SessionPhase.playingSourceBadge().badgeTitle, "Playing")
        XCTAssertTrue(SessionPhase.playing.isLiveIngest)
        XCTAssertTrue(SessionPhase.preparing.isLiveIngest)
        XCTAssertFalse(SessionPhase.monitoring.isLiveIngest)
        for phase in SessionPhase.allCases {
            XCTAssertFalse(phase.badgeTitle.isEmpty, "\(phase)")
        }
    }

    func testSessionPhaseSourceCardBadgeColors() {
        XCTAssertEqual(SessionPhase.monitoring.sourceCardBadgeColor, .blue)
        XCTAssertEqual(SessionPhase.preparing.sourceCardBadgeColor, .blue)
        XCTAssertEqual(SessionPhase.playing.sourceCardBadgeColor, .green)
        XCTAssertEqual(SessionPhase.idle.sourceCardBadgeColor, .gray)
        XCTAssertEqual(SessionPhase.failed.sourceCardBadgeColor, .red)
    }

    func testSessionPhaseRepairLeavesPreparingWhenNotStreaming() {
        XCTAssertNil(SessionPhaseRepair.leavePreparingWhenNotStreaming(isStreaming: true, isMonitoring: true, phase: .preparing))
        XCTAssertEqual(
            SessionPhaseRepair.leavePreparingWhenNotStreaming(
                isStreaming: false,
                isMonitoring: true,
                phase: .preparing
            ),
            .monitoring
        )
        XCTAssertEqual(
            SessionPhaseRepair.leavePreparingWhenNotStreaming(
                isStreaming: false,
                isMonitoring: false,
                phase: .preparing
            ),
            .idle
        )
        XCTAssertNil(SessionPhaseRepair.leavePreparingWhenNotStreaming(isStreaming: false, isMonitoring: true, phase: .playing))
    }

    func testListenButtonTitle() {
        XCTAssertEqual(ListenButtonTitle.title(streaming: true), "Stop")
        XCTAssertEqual(ListenButtonTitle.title(streaming: false), "Start")
        XCTAssertEqual(ListenButtonTitle.all, ["Start", "Stop"])
    }
}

@MainActor
extension DashboardStabilityTests {
    func testSettingsManagerChromeLiveLinesAndGates() {
        XCTAssertEqual(SettingsManagerChrome.title, "Settings")
        XCTAssertFalse(SettingsManagerChrome.overview.isEmpty)
        XCTAssertTrue(SettingsManagerChrome.overview.contains("System Audio"))
        XCTAssertTrue(SettingsManagerChrome.overview.contains("track sample-rate history"))
        XCTAssertTrue(SettingsManagerChrome.overview.contains("Toggle track sample-rate history"))
        XCTAssertFalse(SettingsManagerChrome.overview.contains("TAP"))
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
        XCTAssertEqual(lines.first, "Output  Remote renderer")
        XCTAssertTrue(lines.contains("Music  96 kHz / 24-bit"))
        XCTAssertTrue(lines.contains("Source  —"))
        XCTAssertTrue(lines.contains("Track-rate history  On"))
        XCTAssertFalse(lines.contains(where: { $0.hasPrefix("TAP  ") }))
        XCTAssertTrue(lines.contains("DSP  On · Auto"))
        XCTAssertTrue(lines.contains("DAC  —"))
        XCTAssertTrue(SettingsManagerChrome.canForgetCurrentDAC(facts))
        XCTAssertFalse(SettingsManagerChrome.canForgetCurrentRemote(facts))
        XCTAssertFalse(SettingsManagerChrome.canForgetCurrentTrackRate(facts))
        XCTAssertTrue(SettingsManagerChrome.overview.contains("forget this track's sample rate"))
        var withTrack = facts
        withTrack.hasTrackIdentity = true
        XCTAssertTrue(SettingsManagerChrome.canForgetCurrentTrackRate(withTrack))
        var historyOff = facts
        historyOff.useTrackSampleRateHistory = false
        XCTAssertTrue(SettingsManagerChrome.liveLines(historyOff).contains("Track-rate history  Off"))
    }

    func testFirstRunStepAndStateAreExhaustive() {
        XCTAssertEqual(
            FirstRunStep.allCases,
            [
                .loopbackDriver,
                .systemDefaultLoopback,
                .microphone,
                .musicOpen,
                .systemAudioAllow,
                .outputArmed,
            ]
        )
        XCTAssertEqual(FirstRunStepState.allCases, [.done, .todo, .waiting, .blocked])
        for step in FirstRunStep.allCases {
            XCTAssertFalse(FirstRunChecklist.title(for: step).isEmpty, "\(step)")
            for state in FirstRunStepState.allCases {
                let help = FirstRunChecklist.help(for: step, state: state)
                XCTAssertFalse(help.isEmpty, "\(step) \(state)")
            }
        }
        for state in FirstRunStepState.allCases {
            XCTAssertFalse(state.mark.isEmpty, "\(state)")
        }
        XCTAssertEqual(FirstRunChecklist.title, "First Listen")
    }
}
