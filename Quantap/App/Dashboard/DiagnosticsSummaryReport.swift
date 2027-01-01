import AppKit
import Foundation
import SwiftUI

enum DiagnosticsHeaderAlert {
    struct Badge: Equatable {
        let label: String
        let help: String
    }

    static func current(
        hal: HALHealth,
        dsp: DSPLoopHealth,
        bitTestActive: Bool,
        showsDAC: Bool = true
    ) -> Badge? {
        if bitTestActive {
            return Badge(label: "Bit test", help: "0 dBFS bit-exact diagnostic signal is currently playing to the DAC.")
        }
        if hal.abnormalStops > 0 {
            return Badge(
                label: "IO stopped",
                help: "CoreAudio reported an abnormal IO stop (\(hal.abnormalStops)). Expand Audio path below for details."
            )
        }
        if hal.renderUnderruns > 0 {
            return Badge(
                label: showsDAC ? "DAC underrun" : "Output underrun",
                help: showsDAC
                    ? "The DAC ran out of buffered samples for a run of callbacks (\(hal.renderUnderruns)). Brief 1–2 callback glitches are ignored. Expand Audio path below."
                    : "The output ran out of buffered samples for a run of callbacks (\(hal.renderUnderruns)). Brief 1–2 callback glitches are ignored. Expand Audio path below."
            )
        }
        if hal.droppedIngests > 0 {
            return Badge(
                label: "Capture drop",
                help: "Capture handoff queue dropped \(hal.droppedIngests) slice\(hal.droppedIngests == 1 ? "" : "s") before packing."
            )
        }
        if hal.pressure {
            return Badge(
                label: hal.totalOverloads > 0 ? "Capture skip" : "Capture load",
                help: "Source capture thread is loaded or skipped. Numbers are in Audio path below."
            )
        }
        if dsp.pressure {
            return Badge(
                label: dsp.tapInPressure ? "DSP-in" : "DSP load",
                help: "Process thread is over budget, DSP-in is filling, or Source was dropped in the last 2 s. Counts are in Audio path below."
            )
        }
        return nil
    }
}

enum DiagnosticsEventFilter: String, CaseIterable, Identifiable {
    case all
    case alerts
    case audio
    case info

    var id: String {
        rawValue
    }

    var label: String {
        switch self {
        case .all: "All"
        case .alerts: "Alerts"
        case .audio: "Audio & Format"
        case .info: "Info"
        }
    }

    func matches(_ kind: SessionEvent.Kind) -> Bool {
        switch self {
        case .all: true
        case .alerts: kind == .error || kind == .health
        case .audio: kind == .stream || kind == .format
        case .info: kind == .info
        }
    }

    func filtered(_ events: [SessionEvent], search: String = "", limit: Int = 80) -> [SessionEvent] {
        let needle = search.trimmingCharacters(in: .whitespacesAndNewlines)
        return Array(events.lazy.filter { event in
            matches(event.kind) && (needle.isEmpty || event.message.localizedCaseInsensitiveContains(needle))
        }.prefix(limit))
    }

    func count(in events: [SessionEvent], search: String = "") -> Int {
        let needle = search.trimmingCharacters(in: .whitespacesAndNewlines)
        return events.reduce(into: 0) { count, event in
            if matches(event.kind), needle.isEmpty || event.message.localizedCaseInsensitiveContains(needle) {
                count += 1
            }
        }
    }
}

extension SessionEvent.Kind {
    var shortBadge: String {
        switch self {
        case .error: "ERR"
        case .health: "WARN"
        case .format: "FMT"
        case .stream: "AUDIO"
        case .info: "INFO"
        }
    }
}

enum TapPCMTracePresentation: Equatable {
    case off
    case autoPaused
    case waiting(String)
    case rows(header: String, body: String)

    static let columnLegend = "frame · ch · float32 in · int24 word · grid err (0 = exact) · low byte"

    static func resolve(
        enabled: Bool,
        demotedWhileLive: Bool,
        sampleDump: String,
        waitingLine: String
    ) -> Self {
        guard enabled else { return .off }
        if demotedWhileLive {
            return .autoPaused
        }
        if sampleDump.isEmpty {
            return .waiting(waitingLine)
        }
        return .rows(header: columnLegend, body: sampleDump)
    }
}

enum TapProbeFileStatus {
    private static let homeDir = NSHomeDirectory()

    static func redactHomePath(_ text: String) -> String {
        guard !text.isEmpty else { return "" }
        var out = (text as NSString).abbreviatingWithTildeInPath
        if !homeDir.isEmpty, out.contains(homeDir) {
            out = out.replacingOccurrences(of: homeDir, with: "~")
        }
        out = out.replacing(#/(^|[\s"“‘'(])\/Users\/[^\/\s"”’')]+/#) { "\($0.output.1)~" }
        out = out.replacing(#/(^|[\s"“‘'(])\/Volumes\/[^\/\s"”’')]+/#) { "\($0.output.1)~/Volume" }
        return out
    }

    static func sizeLabel(bytes: Int64?) -> String {
        guard let bytes, bytes >= 0 else { return "Not created yet" }
        if bytes < 1_024 {
            return "\(bytes) B · 4 MB cap"
        }
        if bytes < 1_048_576 {
            let kb = max(1, Int((Double(bytes) / 1_024.0).rounded()))
            return "\(kb) KB · 4 MB cap"
        }
        return String(format: "%.1f MB · 4 MB cap", Double(bytes) / 1_048_576.0)
    }

    static func liveSizeBytes(atPath path: String) -> Int64? {
        guard !path.isEmpty,
              let attrs = try? FileManager.default.attributesOfItem(atPath: path),
              let num = attrs[.size] as? NSNumber
        else { return nil }
        return num.int64Value
    }
}

enum DiagnosticsSummaryReport {
    private static let noisyProbeMarkers = [
        "spectrum present stall",
        "meter-clock vsync-wait",
        "grid-hunt skip-play",
    ]

    private static func captureStateLabel(_ state: CaptureState) -> String {
        switch state {
        case .idle:
            "idle"
        case .running(let fmt):
            "running(\(fmt.shortLabel))"
        case .switching(let from, let to):
            "switching(\(from.shortLabel)->\(to.shortLabel))"
        case .failed(let message):
            "failed(\(TapProbeFileStatus.redactHomePath(message)))"
        }
    }

    static func deduplicatedEventLines(_ events: [SessionEvent], limit: Int = 25) -> [String] {
        guard !events.isEmpty, limit > 0 else { return [] }
        var out: [String] = []
        var idx = 0
        while idx < events.count, out.count < limit {
            let head = events[idx]
            var count = 1
            while idx + count < events.count {
                let next = events[idx + count]
                guard next.kind == head.kind, next.message == head.message else { break }
                count += 1
            }
            let clean = TapProbeFileStatus.redactHomePath(head.message)
            let stamp = HALHealth.formatTime(head.date)
            let suffix = count > 1 ? " (×\(count))" : ""
            out.append("[\(stamp)] [\(head.kind.shortBadge)] \(clean)\(suffix)")
            idx += count
        }
        return out
    }

    private static func probeLineBody(_ line: String) -> String {
        guard let space = line.firstIndex(of: " "),
              line[..<space].hasSuffix("Z")
        else { return line }
        return String(line[line.index(after: space)...])
    }

    static func probeLogTail(atPath path: String, maxBytes: Int = 32_768, maxLines: Int = 25) -> [String] {
        guard !path.isEmpty, maxBytes > 0, maxLines > 0,
              let handle = FileHandle(forReadingAtPath: path)
        else { return [] }
        defer { try? handle.close() }
        let fileSize = (try? handle.seekToEnd()) ?? 0
        guard fileSize > 0 else { return [] }
        let start = fileSize > UInt64(maxBytes) ? fileSize - UInt64(maxBytes) : 0
        try? handle.seek(toOffset: start)
        let data = (try? handle.readToEnd()) ?? Data()
        guard let text = String(data: data, encoding: .utf8) ?? String(data: data, encoding: .ascii) else { return [] }
        var rawLines = text.split(whereSeparator: \.isNewline).map(String.init)
        if start > 0, !rawLines.isEmpty {
            rawLines.removeFirst()
        }
        var filtered: [String] = []
        filtered.reserveCapacity(rawLines.count)
        for line in rawLines {
            if noisyProbeMarkers.contains(where: { line.contains($0) }) { continue }
            filtered.append(TapProbeFileStatus.redactHomePath(line))
        }
        var collapsed: [String] = []
        var idx = 0
        while idx < filtered.count {
            let line = filtered[idx]
            let body = probeLineBody(line)
            var count = 1
            while idx + count < filtered.count, probeLineBody(filtered[idx + count]) == body {
                count += 1
            }
            let newest = filtered[idx + count - 1]
            collapsed.append(count > 1 ? "\(newest) (×\(count))" : newest)
            idx += count
        }
        return collapsed.count > maxLines ? Array(collapsed.suffix(maxLines)) : collapsed
    }

    @MainActor
    static func build(session: StreamSession) -> String {
        var lines: [String] = []
        lines.append("Quantap Diagnostics Summary")
        let appVersion = QuantapVersion.current()?.markedVersion ?? "dev"
        let macOS = ProcessInfo.processInfo.operatingSystemVersionString
        lines.append("Version: Quantap \(appVersion) · macOS \(macOS)")
        let status = DashboardStatusLine.presented(
            session.captureModel.status,
            facts: session.outputSinkFacts
        ) ?? session.captureModel.status
        lines.append("Status: \(TapProbeFileStatus.redactHomePath(status))")
        let srcLabel = session.inputFormat?.shortLabel ?? "—"
        let isLib = session.inputSource == .localFiles
        let isDoP = isLib && session.localLibrary.isDoPActive
        lines.append("State: \(session.isStreaming ? "Streaming" : "Idle") · Source \(isLib ? "Library" : "Music") \(srcLabel) → Pipe \(session.format.shortLabel)")
        let t = session.telemetry
        if isLib {
            let track = session.localLibrary.currentTrack
            let codec = track?.info?.codec ?? "—"
            let decodePath = if isDoP {
                "DoP 1.1 (\(StreamFormat.rateLabel(for: session.format.sampleRate)) carrier · Fixed 0 dBFS)"
            } else if codec.uppercased().hasPrefix("DSD") {
                "DSD → PCM32 (\(session.dsp.dsdPCMFilterPhase.shortLabel) · \(session.dsp.dsdPCMLowPass.shortLabel) · \(session.dsp.dsdPCMGain.shortLabel))"
            } else {
                "PCM direct"
            }
            let rgText = if isDoP {
                "off (DoP)"
            } else if !session.dsp.isUpsamplingEnabled {
                "off (DSP off)"
            } else if let db = session.dsp.activeReplayGainDb {
                String(format: "%@ (%+.1f dB%@)", session.dsp.replayGainMode.displayLabel, db, session.dsp.replayGainPreventClipping ? ", clip-safe" : "")
            } else {
                "\(session.dsp.replayGainMode.displayLabel) (no tags)"
            }
            let nextText = session.localLibrary.preArmedNext.map { URL(fileURLWithPath: $0.path).lastPathComponent } ?? "none"
            lines.append("Library: codec=\(codec) · decode=\(decodePath) · rg=\(rgText) · next=\(nextText)")
        } else {
            let lb = OutputSinkChrome.diagnosticsLoopbackLabel(session.devices.loopbackDeviceName)
            let cadMeas = Int(t.tapCadenceMeasuredHz.rounded())
            let cadExp = Int(t.tapCadenceExpectedHz.rounded())
            let s2sLive = session.output.sourceToSinkLive ? 1 : 0
            let deadline = session.output.hasSourceToSinkDeadline() ? 1 : 0
            lines.append(
                "Tap: \(captureStateLabel(session.captureModel.captureState)) · hunt=\(session.gridHuntState) · loopback=\(lb) · noData=\(t.tapNoData ? 1 : 0) · zero=\(t.tapZeroData ? 1 : 0) · silent=\(t.tapSilent ? 1 : 0) · cadenceLost=\(t.tapCadenceLost ? 1 : 0) · cadence=\(cadMeas)/\(cadExp) Hz · ioproc=\(t.tapOffIoprocRun)/\(t.tapBudgetIoprocUsed)/\(t.tapIoprocBudget) · sweeps=\(t.tapHuntSweeps) · s2sLive=\(s2sLive) · deadline=\(deadline)"
            )
            let snap = session.music.lastMusicPlaybackSnapshot
            let musicVol = snap?.soundVolume.map { "\($0)%" } ?? "unverified"
            let musicEQ = snap?.eqEnabled.map { $0 ? "on" : "off" } ?? "unverified"
            let musicConflicts = session.music.musicPlaybackConflicts.map(\.key)
            let conflictText = musicConflicts.isEmpty ? "none" : musicConflicts.joined(separator: ",")
            lines.append(
                "Music: vol=\(musicVol) · eq=\(musicEQ) · verified=\(snap?.controlsVerified == true ? 1 : 0) · conflicts=\(conflictText)"
            )
        }
        lines.append(
            OutputSinkChrome.diagnosticsOutputLine(
                facts: session.outputSinkFacts,
                integerClient: session.devices.dacHALClientKind.isInteger,
                hardwareVolume: session.volume.usesHardwareVolume,
                exclusive: session.devices.dacExclusive
            )
        )
        lines.append(
            "DSP: \(isDoP ? "bypassed (DoP 1.1)" : t.dspHealth.loadLabel) · Capture: \(isLib ? "file" : t.halHealth.loadLabel) · Health: \(t.halHealth.healthSummaryLabel)"
        )
        if !isDoP, session.dsp.isUpsamplingEnabled {
            let eqMode: String = if !session.dsp.dspTone.on {
                "off"
            } else if session.dsp.dspTone.usesConvolution {
                "ir"
            } else if session.dsp.dspTone.usesGraphicEQ {
                session.dsp.dspTone.linearPhase ? "geq-linear" : "geq-min"
            } else {
                session.dsp.dspTone.linearPhase ? "peq-linear" : "peq-min"
            }
            let xfeed = session.dsp.dspCrossfeed > 0 ? "on" : "off"
            let loud = session.dsp.dspLoudnessEnabled ? "on" : "off"
            let hpss = session.dsp.dspHybridSplit == .hpss ? "hpss" : "off"
            lines.append("DSP Stages: eq=\(eqMode) · loudness=\(loud) · xfeed=\(xfeed) · split=\(hpss)")
        }
        if t.pipelineLatencyMs > 0 {
            lines.append(String(format: "Measured delay: %.0f ms", t.pipelineLatencyMs))
        }
        lines.append(
            String(
                format: "UI: Chrome %.0f µs avg · Spectrum %.0f µs avg · VU %.0f µs avg",
                t.chromeHealth.chromeMs * 1_000.0,
                t.spectrumHealth.tickMs * 1_000.0,
                t.meterPresentHealth.workMs * 1_000.0
            )
        )
        let timing = TimingGridView.copyText().trimmingCharacters(in: .whitespacesAndNewlines)
        if !timing.isEmpty {
            lines.append("")
            lines.append("--- Timing ---")
            lines.append(timing)
        }
        let eventLines = deduplicatedEventLines(session.diagnostics.events)
        if !eventLines.isEmpty {
            lines.append("")
            lines.append("--- Recent Events ---")
            lines.append(contentsOf: eventLines)
        }
        if !session.isPreview, !t.tapProbeLogPath.isEmpty {
            let tail = probeLogTail(atPath: t.tapProbeLogPath)
            if !tail.isEmpty {
                lines.append("")
                lines.append("--- Probe Log Tail ---")
                lines.append(contentsOf: tail)
            }
        }
        if !t.tapProbeLogPath.isEmpty {
            let cleanPath = TapProbeFileStatus.redactHomePath(t.tapProbeLogPath)
            let size = TapProbeFileStatus.sizeLabel(bytes: TapProbeFileStatus.liveSizeBytes(atPath: t.tapProbeLogPath))
            lines.append("")
            lines.append("Probe log: \(cleanPath) (\(size))")
        }
        return lines.joined(separator: "\n")
    }
}

struct AudioHealthSummaryStrip: View {
    var session: StreamSession

    var body: some View {
        let hal = session.telemetry.halHealth
        let dsp = session.telemetry.dspHealth
        let issue = hal.hasIssue || dsp.pressure
        VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 8) {
                HStack(spacing: 5) {
                    Circle()
                        .fill(issue ? Color.orange : Color.green)
                        .frame(width: 7, height: 7)
                    Text(issue ? "Attention" : "Healthy")
                        .font(.caption.weight(.semibold))
                        .foregroundStyle(issue ? Color.orange : Color.primary)
                }
                Text("·")
                    .font(.caption)
                    .foregroundStyle(.tertiary)
                Text(hal.healthSummaryLabel)
                    .font(.caption.monospacedDigit())
                    .foregroundStyle(hal.hasIssue ? Color.orange : Color.secondary)
                if dsp.enabled || dsp.running {
                    Text("·")
                        .font(.caption)
                        .foregroundStyle(.tertiary)
                    Text("DSP \(dsp.statusText)")
                        .font(.caption.monospacedDigit())
                        .foregroundStyle(dsp.pressure ? Color.orange : Color.secondary)
                    if dsp.limitGain > 0, 20.0 * log10(Double(dsp.limitGain)) < -0.05 {
                        Text("·")
                            .font(.caption)
                            .foregroundStyle(.tertiary)
                        Text(String(format: "GR %.1f dB", 20.0 * log10(Double(dsp.limitGain))))
                            .font(.caption.monospacedDigit())
                            .foregroundStyle(.orange)
                    }
                }
                Spacer(minLength: 4)
            }
            Text(pathSummaryLine)
                .font(.caption2.monospacedDigit())
                .foregroundStyle(.secondary)
                .lineLimit(1)
        }
        .padding(.vertical, 2)
    }

    private var pathSummaryLine: String {
        let isLib = session.inputSource == .localFiles
        let isDoP = isLib && session.localLibrary.isDoPActive
        var hops: [String] = []
        if isLib {
            if let info = session.localLibrary.currentTrack?.info {
                if isDoP {
                    hops.append("\(info.codec) → DoP 1.1 (\(StreamFormat.rateLabel(for: session.format.sampleRate)))")
                } else if info.codec.uppercased().hasPrefix("DSD") {
                    hops.append("\(info.codec) → PCM32")
                } else {
                    hops.append("\(info.codec) \(info.bitsPerSample)/\(StreamFormat.rateLabel(for: info.sampleRate))")
                }
            } else {
                hops.append("Library")
            }
        } else {
            hops.append("Music Tap")
        }
        if !isDoP, session.dsp.isUpsamplingEnabled {
            if isLib, let rgDb = session.dsp.activeReplayGainDb, abs(rgDb) >= 0.05 {
                hops.append(String(format: "RG %+.1f dB", rgDb))
            }
            hops.append("DSP")
        }
        if session.showsHTTPOut { hops.append("HTTP→ \(session.httpTxRateLabel)") }
        if session.showsHTTPIn { hops.append("HTTP← \(session.lan.dmrState.soap) \(session.httpRxRateLabel)") }
        if let sink = OutputSinkChrome.diagnosticsPathSink(
            facts: session.outputSinkFacts,
            dacExclusive: session.devices.dacExclusive
        ) {
            hops.append(isDoP ? "\(sink) (Fixed 0 dBFS)" : sink)
        }
        var parts = [hops.joined(separator: " → ")]
        if session.isStreaming, session.telemetry.pipelineLatencyMs > 0 {
            parts.append(String(format: "delay %.0f ms", session.telemetry.pipelineLatencyMs))
        }
        if session.telemetry.bufferSeconds > 0 {
            parts.append("ring \(healthSecondsAsMillisecondsLabel(session.telemetry.bufferSeconds))")
        }
        return parts.joined(separator: " · ")
    }
}

@MainActor
struct UnknownDACUSBWarningSheet: View {
    var session: StreamSession
    @State private var dontWarnAgain = UnknownDACUSBWarning.dontWarnAgainDefault

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            Text("Unmeasured USB volume")
                .font(.headline)
            Text(message)
                .fixedSize(horizontal: false, vertical: true)
            Toggle(
                UnknownDACUSBWarning.dontWarnAgainLabel(deviceName: session.volume.unknownDACPrompt?.name ?? ""),
                isOn: $dontWarnAgain
            )
            .toggleStyle(.checkbox)
            .font(.callout)
            .disabled(!canDontWarnAgain)
            .infoHover(
                canDontWarnAgain
                    ? loc("Skip this warning for this DAC from now on.")
                    : loc("Available from the second USB pick for this DAC."),
                title: loc("Don't warn again")
            )
            HStack {
                Button("Cancel") {
                    session.volume.cancelUnknownDACUSB()
                }
                .keyboardShortcut(.cancelAction)
                Spacer()
                Button("Use USB") {
                    session.volume.confirmUnknownDACUSB(dontWarnAgain: dontWarnAgain)
                }
                .keyboardShortcut(.defaultAction)
            }
        }
        .padding(20)
        .frame(minWidth: 420, maxWidth: 480)
    }

    private var canDontWarnAgain: Bool {
        session.volume.unknownDACPrompt?.canDontWarnAgain == true
    }

    private var message: String {
        let prompt = session.volume.unknownDACPrompt
        let name = OutputSinkChrome.named(prompt?.name ?? "") ?? "This output"
        var parts = [
            "\(name) has an unverified USB volume curve and may jump to full volume. Unplug headphones before continuing.",
        ]
        if prompt?.willQuietStart == true {
            parts.append("First time, volume drops to 10% before USB.")
        }
        return parts.joined(separator: " ")
    }
}

extension View {
    func unknownDACUSBWarning(session: StreamSession) -> some View {
        sheet(
            isPresented: Binding(
                get: { session.volume.unknownDACPrompt != nil },
                set: { if !$0 { session.volume.cancelUnknownDACUSB() } }
            )
        ) {
            UnknownDACUSBWarningSheet(session: session)
        }
    }
}
