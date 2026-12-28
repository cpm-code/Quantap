@testable import Quantap
import Testing

struct DiagnosticsClarityTests {
    @Test func headerAlertPrioritizesBitTestAndAllHealthBranches() {
        var hal = HALHealth()
        var dsp = DSPLoopHealth()

        #expect(DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false) == nil)

        // Bit test takes top priority while 0 dBFS signal is active.
        let bitBadge = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: true)
        #expect(bitBadge?.label == "Bit test")
        #expect(bitBadge?.help.isEmpty == false)

        // Abnormal IO stop beats DAC underrun and capture pressure.
        hal.abnormalStops = 2
        hal.renderUnderruns = 3
        hal.outputOverloads = 6
        hal.droppedIngests = 4
        let stopBadge = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)
        #expect(stopBadge?.label == "IO stopped")
        #expect(stopBadge?.help.contains("2") == true)

        // HAL processor overloads alone are not a DAC underrun badge.
        hal.abnormalStops = 0
        hal.renderUnderruns = 0
        let overloadNoBadge = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)
        #expect(overloadNoBadge?.label == "Capture drop")

        // True render underrun (already streak-gated) surfaces even when capture pressure is false.
        hal.droppedIngests = 0
        hal.renderUnderruns = 3
        let dacBadge = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)
        #expect(dacBadge?.label == "DAC underrun")
        #expect(dacBadge?.help.contains("3") == true)
        let rendererBadge = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false, showsDAC: false)
        #expect(rendererBadge?.label == "Output underrun")
        #expect(rendererBadge?.help.contains("3") == true)
        #expect(rendererBadge?.help.contains("DAC") == false)

        // Capture handoff drops (singular and plural).
        hal.renderUnderruns = 0
        hal.outputOverloads = 0
        hal.droppedIngests = 1
        let drop1 = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)
        #expect(drop1?.label == "Capture drop")
        #expect(drop1?.help.contains("1 slice ") == true)
        hal.droppedIngests = 5
        let drop5 = DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)
        #expect(drop5?.help.contains("5 slices") == true)

        // Capture pressure: load vs skip.
        hal.droppedIngests = 0
        hal.ioCallbacks = 100
        hal.ioCycleUsage = 0.95
        #expect(DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)?.label == "Capture load")
        hal.tapOverloads = 1
        hal.lastEventAt = Date()
        #expect(DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)?.label == "Capture skip")

        // DSP pressure: DSP load vs DSP-in pressure.
        hal = HALHealth()
        dsp.blocks = 50
        dsp.usage = 0.95
        #expect(DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)?.label == "DSP load")
        dsp.usage = 0.10
        dsp.overflowDrops = 2
        dsp.lastOverflowAge = 0.5
        #expect(DiagnosticsHeaderAlert.current(hal: hal, dsp: dsp, bitTestActive: false)?.label == "DSP-in")
    }

    @Test func eventFiltersAndShortBadgesCoverEveryCase() {
        for kind in SessionEvent.Kind.allCases {
            #expect(!(kind.shortBadge.isEmpty))
            #expect(DiagnosticsEventFilter.all.matches(kind))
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
            #expect(!(filter.label.isEmpty))
            #expect(filter.id == filter.rawValue)
            #expect(filter.filtered(events).count == filter.count(in: events))
        }
        #expect(DiagnosticsEventFilter.all.count(in: events) == 5)
        #expect(DiagnosticsEventFilter.alerts.count(in: events) == 2)
        #expect(DiagnosticsEventFilter.audio.count(in: events) == 2)
        #expect(DiagnosticsEventFilter.info.count(in: events) == 1)
        #expect(DiagnosticsEventFilter.all.filtered(events, limit: 2).count == 2)
        #expect(DiagnosticsEventFilter.all.filtered(events, search: "stream").map(\.message) == ["Streaming"])
        #expect(DiagnosticsEventFilter.alerts.filtered(events, search: "load").map(\.message) == ["Load high"])
        #expect(DiagnosticsEventFilter.all.filtered(events, search: "   ").count == 5)
        #expect(DiagnosticsEventFilter.all.count(in: events, search: "stream") == 1)
        #expect(DiagnosticsEventFilter.alerts.count(in: events, search: "load") == 1)
        #expect(DiagnosticsEventFilter.audio.count(in: events, search: "load") == 0)
        #expect(DiagnosticsEventFilter.all.count(in: events, search: "   ") == 5)
        #expect(DiagnosticsLogCopyChrome.copyEnabled(visibleCount: 0) == false)
        #expect(DiagnosticsLogCopyChrome.copyEnabled(visibleCount: 1) == true)
        #expect(DiagnosticsLogCopyChrome.clearEnabled(eventCount: 0) == false)
        #expect(DiagnosticsLogCopyChrome.clearEnabled(eventCount: 2) == true)
    }

    @Test func tapPCMTracePresentationCoversAllStates() {
        #expect(TapPCMTracePresentation.resolve(
            enabled: false,
            demotedWhileLive: true,
            sampleDump: "row",
            waitingLine: "Wait"
        ) == .off)
        #expect(TapPCMTracePresentation.resolve(
            enabled: true,
            demotedWhileLive: true,
            sampleDump: "row",
            waitingLine: "Wait"
        ) == .autoPaused)
        #expect(TapPCMTracePresentation.resolve(
            enabled: true,
            demotedWhileLive: false,
            sampleDump: "",
            waitingLine: "Waiting for Music"
        ) == .waiting("Waiting for Music"))
        #expect(TapPCMTracePresentation.resolve(
            enabled: true,
            demotedWhileLive: false,
            sampleDump: "0 L +0.5",
            waitingLine: "Waiting"
        ) == .rows(header: TapPCMTracePresentation.columnLegend, body: "0 L +0.5"))
    }

    @Test func tapProbeFileStatusRedactsHomePathsAndFormatsSizes() {
        #expect(TapProbeFileStatus.redactHomePath("") == "")
        let fakeUserRoot = ["", "Users", "sample"].joined(separator: "/")
        let fakeVolRoot = ["", "Volumes", "Disk"].joined(separator: "/")
        #expect(TapProbeFileStatus.redactHomePath("\(fakeUserRoot)/Library/Application Support/Quantap/tap-probe.log") == "~/Library/Application Support/Quantap/tap-probe.log")
        #expect(TapProbeFileStatus.redactHomePath("\(fakeVolRoot)/Quantap/tap-probe.log") == "~/Volume/Quantap/tap-probe.log")
        #expect(TapProbeFileStatus.redactHomePath("Relative/path.log") == "Relative/path.log")

        #expect(TapProbeFileStatus.sizeLabel(bytes: nil) == "Not created yet")
        #expect(TapProbeFileStatus.sizeLabel(bytes: -1) == "Not created yet")
        #expect(TapProbeFileStatus.sizeLabel(bytes: 0) == "0 B · 4 MB cap")
        #expect(TapProbeFileStatus.sizeLabel(bytes: 512) == "512 B · 4 MB cap")
        #expect(TapProbeFileStatus.sizeLabel(bytes: 2_048) == "2 KB · 4 MB cap")
        #expect(TapProbeFileStatus.sizeLabel(bytes: 2_097_152) == "2.0 MB · 4 MB cap")
        #expect(TapProbeFileStatus.liveSizeBytes(atPath: "") == nil)
    }

    @Test func hALAndDSPHealthPopulateDiagnosticFields() {
        var hal = HALHealth()
        #expect(!(hal.hasIssue))
        #expect(hal.healthSummaryLabel == "Healthy — 0 overloads · 0 drops")
        hal.droppedIngests = 2
        #expect(hal.hasIssue)
        #expect(hal.healthSummaryLabel == "Source 0 · DAC 0 · dropped 2")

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
        #expect(dsp.overBudgetBlocks == 3)
        #expect(dsp.overflowDrops == 2)
        #expect(dsp.starvedBlocks == 1)
        #expect(abs((dsp.inputSeconds) - 0.04) <= 1e-9)
        #expect(abs((dsp.inputCapSeconds) - 0.25) <= 1e-9)
        #expect(dsp.overloadLabel == "over budget 3 blocks · DSP-in drop 2 · wait 1 blocks")
    }

    @MainActor
    @Test func summaryReportResetPeaksAndClearEvents() throws {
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
        #expect(report.contains("Quantap Diagnostics Summary"))
        #expect(report.contains("Version: Quantap "))
        #expect(report.contains("Tap: idle"))
        #expect(report.contains("ioproc=0/0/0 · sweeps=0"))
        #expect(report.contains("Music: vol=unverified · eq=unverified · verified=0 · conflicts=none"))
        #expect(report.contains("--- Recent Events ---"))
        #expect(!(report.contains("sample")), "\(report)")
        #expect(report.contains("~/Library/Application Support/Quantap/tap-probe.log"), "\(report)")

        var spamEvents: [SessionEvent] = (0..<20).map { _ in
            SessionEvent(date: Date(), kind: .error, message: "stream — DMR did not take exclusive Mojo2")
        }
        spamEvents.append(SessionEvent(date: Date(), kind: .stream, message: "play — tap armed"))
        let deduped = DiagnosticsSummaryReport.deduplicatedEventLines(spamEvents)
        #expect(deduped.count == 2)
        #expect(deduped[0].contains("stream — DMR did not take exclusive Mojo2 (×20)"))
        #expect(deduped[1].contains("play — tap armed"))

        let tempLog = FileManager.default.temporaryDirectory.appendingPathComponent("quantap-probe-tail-\(UUID().uuidString).log")
        defer { try? FileManager.default.removeItem(at: tempLog) }
        let sampleLog = [
            "2026-12-12T13:07:40.000Z spectrum present stall interval=17ms skipped=1 work=0ms views=2",
            "2026-12-12T13:07:40.100Z grid-hunt skip-play 44100 Hz reason=dark cad=44100",
            "2026-12-12T13:07:40.200Z meter-clock vsync-wait stopped reason=scroll",
            "2026-12-12T13:07:40.300Z dac-error reason=stream — DMR did not take exclusive Mojo2",
            "2026-12-12T13:07:41.300Z dac-error reason=stream — DMR did not take exclusive Mojo2",
            "2026-12-12T13:07:41.500Z log path \(fakeUserRoot)/Library/Application Support/Quantap/tap-probe.log",
        ].joined(separator: "\n")
        try sampleLog.write(to: tempLog, atomically: true, encoding: .utf8)
        let tail = DiagnosticsSummaryReport.probeLogTail(atPath: tempLog.path)
        #expect(tail.count == 2, "\(tail)")
        #expect(tail[0].contains("dac-error reason=stream — DMR did not take exclusive Mojo2 (×2)"))
        #expect(tail[1].contains("~/Library/Application Support/Quantap/tap-probe.log"))
        #expect(!(tail.joined(separator: "\n").contains("sample")))

        let liveSession = StreamSession(preview: .streaming)
        liveSession.telemetry.pipelineLatencyMs = 14
        let liveReport = DiagnosticsSummaryReport.build(session: liveSession)
        #expect(liveReport.contains("State: Streaming"))
        #expect(liveReport.contains("Measured delay: 14 ms"))

        session.resetDiagnosticsPeaks()
        #expect(abs((session.telemetry.halHealth.ioCyclePeak) - 0.20) <= 1e-9)
        #expect(session.telemetry.halHealth.droppedIngests == 0)
        #expect(abs((session.telemetry.dspHealth.usagePeak) - 0.15) <= 1e-9)

        session.clearEvents()
        #expect(session.diagnostics.events.isEmpty)
    }

    @MainActor
    @Test func probeLogTailTruncationAndReportStateFormatting() throws {
        let fakeUserRoot = URL(fileURLWithPath: NSHomeDirectory()).path
        let tempLog = FileManager.default.temporaryDirectory.appendingPathComponent("quantap-tail-trunc-\(UUID().uuidString).log")
        defer { try? FileManager.default.removeItem(at: tempLog) }

        let lines = [
            "partial-leading-line-should-be-dropped-when-truncated",
            "2026-12-13T02:00:00.000Z play route default=55 mix=55",
            "2026-12-13T02:00:01.000Z play route default=55 mix=55",
            "2026-12-13T02:00:02.000Z dac-error reason=stall",
        ]
        try lines.joined(separator: "\n").write(to: tempLog, atomically: true, encoding: .utf8)
        let tail = DiagnosticsSummaryReport.probeLogTail(atPath: tempLog.path, maxBytes: 160, maxLines: 2)
        #expect(tail.count == 2)
        #expect(tail[0].contains("2026-12-13T02:00:01.000Z") && tail[0].contains("(×2)"))
        #expect(tail[1].contains("dac-error reason=stall"))
        #expect(DiagnosticsSummaryReport.probeLogTail(atPath: tempLog.path, maxBytes: 0, maxLines: 5).isEmpty)

        let events = [
            SessionEvent(date: Date(), kind: .stream, message: "same"),
            SessionEvent(date: Date(), kind: .error, message: "same"),
            SessionEvent(date: Date(), kind: .stream, message: "same"),
        ]
        let deduped = DiagnosticsSummaryReport.deduplicatedEventLines(events, limit: 10)
        #expect(deduped.count == 3)

        let session = StreamSession(preview: .idle)
        session.captureModel.status = "Failed (\(fakeUserRoot)/Music/fail.wav)"
        session.music.applyPlaybackSnapshot(.mockLossless100) { _, _ in }
        let report = DiagnosticsSummaryReport.build(session: session)
        #expect(report.contains("Status: Failed (~/Music/fail.wav)"))
        #expect(report.contains("Music: vol=100% · eq=off · verified=1 · conflicts=none"))
    }

    @Test @MainActor func eventFilterSizeLabelAndStreamSessionDiagnosticBitExactSurface() {
        let events = [
            SessionEvent(date: Date(), kind: .error, message: "DAC stall"),
            SessionEvent(date: Date(), kind: .health, message: "Hold low"),
            SessionEvent(date: Date(), kind: .stream, message: "Locked 96k"),
            SessionEvent(date: Date(), kind: .format, message: "Format changed"),
            SessionEvent(date: Date(), kind: .info, message: "Ready"),
        ]
        #expect(DiagnosticsEventFilter.all.count(in: events) == 5)
        #expect(DiagnosticsEventFilter.alerts.count(in: events) == 2)
        #expect(DiagnosticsEventFilter.audio.count(in: events) == 2)
        #expect(DiagnosticsEventFilter.info.count(in: events) == 1)
        #expect(DiagnosticsEventFilter.alerts.filtered(events, search: "stall", limit: 10).count == 1)
        #expect(DiagnosticsEventFilter.audio.filtered(events, search: "", limit: 1).count == 1)

        #expect(TapProbeFileStatus.sizeLabel(bytes: nil) == "Not created yet")
        #expect(TapProbeFileStatus.sizeLabel(bytes: 512).contains("B"))
        #expect(TapProbeFileStatus.sizeLabel(bytes: 2_048).contains("KB"))
        #expect(TapProbeFileStatus.sizeLabel(bytes: 2_000_000).contains("MB"))

        let session = StreamSession(preview: .idle)
        #expect(session.bitExactExportSampleRate > 0)
        _ = session.bitExactPathSnapshot
        _ = session.bitExactPlayEnabled
        _ = session.bitExactPlayDisabledReason
        #expect(!session.bitExactDiagnosticHeaderLine.isEmpty)
        #expect(!session.bitExactDiagnosticChainLine.isEmpty)
        _ = session.bitExactDiagnosticPathWarning

        session.diagnostics.events = events
        session.resetDiagnosticsPeaks()
        session.clearEvents()
        #expect(session.diagnostics.events.isEmpty)
    }

    @Test @MainActor func libraryModeDiagnosticsSummaryOmitsTapAndShowsDoPBypass() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        session.setInputSource(.localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.localLibrary.isDoPActive = true

        let dopReport = DiagnosticsSummaryReport.build(session: session)
        #expect(dopReport.contains("Source Library"))
        #expect(dopReport.contains("Library:"))
        #expect(dopReport.contains("DoP 1.1"))
        #expect(dopReport.contains("DSP: bypassed (DoP 1.1)"))
        #expect(!dopReport.contains("Tap:"))
        #expect(!dopReport.contains("Music:"))
        #expect(dopReport.contains("UI:"))

        // publishSourceToSinkHALHealth accepts nil in Library mode without crashing.
        session.analyser.publishSourceToSinkHALHealth(nil)
        #expect(session.telemetry.halHealth.ioCallbacks == 0)

        // DSPLoopHealth surfaces limiter, loudness, and PEQ delay telemetry.
        var chrome = QuantapSourceToSinkDSPChrome()
        chrome.dspOn = 1
        chrome.running = 1
        chrome.blocks = 10
        chrome.tapRate = 48_000
        chrome.blockFrames = 1_024
        chrome.limitGain = 0.5
        chrome.limitTruePeakIn = 1.2
        chrome.limitOversampling = 4
        chrome.limitDetectionRate = 192_000
        chrome.loudnessActive = 1
        chrome.peqDelaySamples = 1_023
        var health = DSPLoopHealth()
        health.applySourceToSinkChrome(chrome, live: true, priorPeak: 0, priorLimitGainPeak: 1.0)
        #expect(health.loudnessActive)
        #expect(health.peqDelaySamples == 1_023)
        #expect(health.limitOversampling == 4)
        #expect(abs(health.limitGain - 0.5) < 1e-6)
        #expect(abs(health.limitGainPeak - 0.5) < 1e-6)
    }
}
