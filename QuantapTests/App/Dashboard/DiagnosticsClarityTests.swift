@testable import Quantap
import XCTest

final class DiagnosticsClarityTests: XCTestCase {
    func testHeaderAlertPrioritizesBitTestAndAllHealthBranches() {
        var hal = HALHealth()
        var dsp = DSPLoopHealth()

        XCTAssertNil(DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false))

        // Bit test takes top priority while 0 dBFS signal is active.
        let bitBadge = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: true)
        XCTAssertEqual(bitBadge?.label, "Bit test")
        XCTAssertEqual(bitBadge?.help.isEmpty, false)

        // Abnormal IO stop beats DAC underrun and capture pressure.
        hal.abnormalStops = 2
        hal.renderUnderruns = 3
        hal.outputOverloads = 6
        hal.droppedIngests = 4
        let stopBadge = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)
        XCTAssertEqual(stopBadge?.label, "IO stopped")
        XCTAssertTrue(stopBadge?.help.contains("2") == true)

        // HAL processor overloads alone are not a DAC underrun badge.
        hal.abnormalStops = 0
        hal.renderUnderruns = 0
        let overloadNoBadge = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)
        XCTAssertEqual(overloadNoBadge?.label, "Capture drop")

        // True render underrun (already streak-gated) surfaces even when capture pressure is false.
        hal.droppedIngests = 0
        hal.renderUnderruns = 3
        let dacBadge = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)
        XCTAssertEqual(dacBadge?.label, "DAC underrun")
        XCTAssertTrue(dacBadge?.help.contains("3") == true)

        // Capture handoff drops (singular and plural).
        hal.renderUnderruns = 0
        hal.outputOverloads = 0
        hal.droppedIngests = 1
        let drop1 = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)
        XCTAssertEqual(drop1?.label, "Capture drop")
        XCTAssertTrue(drop1?.help.contains("1 slice ") == true)
        hal.droppedIngests = 5
        let drop5 = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)
        XCTAssertTrue(drop5?.help.contains("5 slices") == true)

        // Capture pressure: load vs skip.
        hal.droppedIngests = 0
        hal.ioCallbacks = 100
        hal.ioCycleUsage = 0.95
        XCTAssertEqual(DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)?.label, "Capture load")
        hal.tapOverloads = 1
        hal.lastEventAt = Date()
        XCTAssertEqual(DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)?.label, "Capture skip")

        // DSP pressure: DSP load vs DSP-in pressure.
        hal = HALHealth()
        dsp.blocks = 50
        dsp.usage = 0.95
        XCTAssertEqual(DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)?.label, "DSP load")
        dsp.usage = 0.10
        dsp.overflowDrops = 2
        dsp.lastOverflowAge = 0.5
        XCTAssertEqual(DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)?.label, "DSP-in")
    }

    func testEventFiltersAndShortBadgesCoverEveryCase() {
        for kind in SessionEvent.Kind.allCases {
            XCTAssertFalse(kind.shortBadge.isEmpty)
            XCTAssertTrue(DiagnosticsEventFilter.all.matches(kind))
        }
        let now = Date()
        let events = [
            SessionEvent(date: now, kind: .info, message: "Started"),
            SessionEvent(date: now, kind: .stream, message: "Streaming"),
            SessionEvent(date: now, kind: .format, message: "96 kHz"),
            SessionEvent(date: now, kind: .health, message: "Load high"),
            SessionEvent(date: now, kind: .error, message: "Failed"),
        ]
        for filter in DiagnosticsEventFilter.allCases {
            XCTAssertFalse(filter.label.isEmpty)
            XCTAssertEqual(filter.id, filter.rawValue)
            XCTAssertEqual(filter.filtered(events).count, filter.count(in: events))
        }
        XCTAssertEqual(DiagnosticsEventFilter.all.count(in: events), 5)
        XCTAssertEqual(DiagnosticsEventFilter.alerts.count(in: events), 2)
        XCTAssertEqual(DiagnosticsEventFilter.audio.count(in: events), 2)
        XCTAssertEqual(DiagnosticsEventFilter.info.count(in: events), 1)
        XCTAssertEqual(DiagnosticsEventFilter.all.filtered(events, limit: 2).count, 2)
        XCTAssertEqual(DiagnosticsEventFilter.all.filtered(events, search: "stream").map(\.message), ["Streaming"])
        XCTAssertEqual(DiagnosticsEventFilter.alerts.filtered(events, search: "load").map(\.message), ["Load high"])
        XCTAssertEqual(DiagnosticsEventFilter.all.filtered(events, search: "   ").count, 5)
    }

    func testTapPCMTracePresentationCoversAllStates() {
        XCTAssertEqual(
            TapPCMTracePresentation.resolve(
                enabled: false,
                demotedWhileLive: true,
                sampleDump: "row",
                waitingLine: "Wait"
            ),
            .off
        )
        XCTAssertEqual(
            TapPCMTracePresentation.resolve(
                enabled: true,
                demotedWhileLive: true,
                sampleDump: "row",
                waitingLine: "Wait"
            ),
            .autoPaused
        )
        XCTAssertEqual(
            TapPCMTracePresentation.resolve(
                enabled: true,
                demotedWhileLive: false,
                sampleDump: "",
                waitingLine: "Waiting for Music"
            ),
            .waiting("Waiting for Music")
        )
        XCTAssertEqual(
            TapPCMTracePresentation.resolve(
                enabled: true,
                demotedWhileLive: false,
                sampleDump: "0 L +0.5",
                waitingLine: "Waiting"
            ),
            .rows(header: TapPCMTracePresentation.columnLegend, body: "0 L +0.5")
        )
    }

    func testTapProbeFileStatusRedactsHomePathsAndFormatsSizes() {
        XCTAssertEqual(TapProbeFileStatus.redactHomePath(""), "")
        let fakeUserRoot = ["", "Users", "sample"].joined(separator: "/")
        let fakeVolRoot = ["", "Volumes", "Disk"].joined(separator: "/")
        XCTAssertEqual(
            TapProbeFileStatus.redactHomePath("\(fakeUserRoot)/Library/Application Support/Quantap/tap-probe.log"),
            "~/Library/Application Support/Quantap/tap-probe.log"
        )
        XCTAssertEqual(TapProbeFileStatus.redactHomePath("\(fakeVolRoot)/Quantap/tap-probe.log"), "~/Volume/Quantap/tap-probe.log")
        XCTAssertEqual(TapProbeFileStatus.redactHomePath("Relative/path.log"), "Relative/path.log")

        XCTAssertEqual(TapProbeFileStatus.sizeLabel(bytes: nil), "Not created yet")
        XCTAssertEqual(TapProbeFileStatus.sizeLabel(bytes: -1), "Not created yet")
        XCTAssertEqual(TapProbeFileStatus.sizeLabel(bytes: 0), "0 B · 4 MB cap")
        XCTAssertEqual(TapProbeFileStatus.sizeLabel(bytes: 512), "512 B · 4 MB cap")
        XCTAssertEqual(TapProbeFileStatus.sizeLabel(bytes: 2_048), "2 KB · 4 MB cap")
        XCTAssertEqual(TapProbeFileStatus.sizeLabel(bytes: 2_097_152), "2.0 MB · 4 MB cap")
        XCTAssertNil(TapProbeFileStatus.liveSizeBytes(atPath: ""))
    }

    func testHALAndDSPHealthPopulateDiagnosticFields() {
        var hal = HALHealth()
        XCTAssertFalse(hal.hasIssue)
        XCTAssertEqual(hal.healthSummaryLabel, "Healthy — 0 overloads · 0 drops")
        hal.droppedIngests = 2
        XCTAssertTrue(hal.hasIssue)
        XCTAssertEqual(hal.healthSummaryLabel, "Source 0 · DAC 0 · dropped 2")

        var chrome = QuantapSourceToSinkDSPChrome()
        chrome.dspOn = 1
        chrome.running = 1
        chrome.dspLive = 1
        chrome.blocks = 20
        chrome.blockFrames = 512
        chrome.tapRate = StreamFormat.dvdRate
        chrome.totalNs = 1_500_000
        chrome.overBudgetBlocks = 3
        chrome.egressMiss = 2
        chrome.ingressStarve = 1
        chrome.inputSeconds = 0.04
        chrome.inputCapSeconds = 0.25

        var dsp = DSPLoopHealth()
        dsp.applySourceToSinkChrome(chrome, live: true, priorPeak: 0)
        XCTAssertEqual(dsp.overBudgetBlocks, 3)
        XCTAssertEqual(dsp.overflowDrops, 2)
        XCTAssertEqual(dsp.starvedBlocks, 1)
        XCTAssertEqual(dsp.inputSeconds, 0.04, accuracy: 1e-9)
        XCTAssertEqual(dsp.inputCapSeconds, 0.25, accuracy: 1e-9)
        XCTAssertEqual(dsp.overloadLabel, "over budget 3 blocks · DSP-in drop 2 · wait 1 blocks")
    }

    @MainActor
    func testSummaryReportResetPeaksAndClearEvents() {
        let session = StreamSession(preview: .idle)
        let fakeUserRoot = ["", "Users", "sample"].joined(separator: "/")
        session.diagnostics.events = [
            SessionEvent(date: Date(), kind: .info, message: "Wrote \(fakeUserRoot)/Library/Application Support/Quantap/tap-probe.log"),
        ]
        session.telemetry.halHealth.ioCycleUsage = 0.20
        session.telemetry.halHealth.ioCyclePeak = 0.85
        session.telemetry.halHealth.droppedIngests = 4
        session.telemetry.dspHealth.usage = 0.15
        session.telemetry.dspHealth.usagePeak = 0.90

        let report = DiagnosticsSummaryReport.build(session: session)
        XCTAssertTrue(report.contains("Quantap Diagnostics Summary"))
        XCTAssertTrue(report.contains("--- Recent Events ---"))
        XCTAssertFalse(report.contains("sample"), report)
        XCTAssertTrue(report.contains("~/Library/Application Support/Quantap/tap-probe.log"), report)

        let liveSession = StreamSession(preview: .streaming)
        liveSession.telemetry.pipelineLatencyMs = 14
        let liveReport = DiagnosticsSummaryReport.build(session: liveSession)
        XCTAssertTrue(liveReport.contains("State: Streaming"))
        XCTAssertTrue(liveReport.contains("Measured delay: 14 ms"))

        session.resetDiagnosticsPeaks()
        XCTAssertEqual(session.telemetry.halHealth.ioCyclePeak, 0.20, accuracy: 1e-9)
        XCTAssertEqual(session.telemetry.halHealth.droppedIngests, 0)
        XCTAssertEqual(session.telemetry.dspHealth.usagePeak, 0.15, accuracy: 1e-9)

        session.clearEvents()
        XCTAssertTrue(session.diagnostics.events.isEmpty)
    }
}
