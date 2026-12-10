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
        bitTestActive: Bool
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
                label: "DAC underrun",
                help: "The DAC ran out of buffered samples for a run of callbacks (\(hal.renderUnderruns)). A one or two callback kiss does not count. Expand Audio path below."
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

    func count(in events: [SessionEvent]) -> Int {
        events.reduce(into: 0) { count, event in
            if matches(event.kind) { count += 1 }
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
    @MainActor
    static func build(session: StreamSession) -> String {
        var lines: [String] = []
        lines.append("Quantap Diagnostics Summary")
        lines.append("Status: \(TapProbeFileStatus.redactHomePath(session.captureModel.status))")
        let srcLabel = session.inputFormat?.shortLabel ?? "—"
        lines.append("State: \(session.isStreaming ? "Streaming" : "Idle") · Source \(srcLabel) → Pipe \(session.format.shortLabel)")
        lines.append(
            "Output: \(session.devices.monitorOutputName) · \(session.devices.dacHALClientKind.isInteger ? "Integer AUHAL" : "Float32 AUHAL") · \(session.volume.usesHardwareVolume ? "USB hardware volume" : "Software volume") · \(session.devices.dacExclusive ? "Exclusive" : "Shared")"
        )
        lines.append(
            "DSP: \(session.telemetry.dspHealth.loadLabel) · Capture: \(session.telemetry.halHealth.loadLabel) · Health: \(session.telemetry.halHealth.healthSummaryLabel)"
        )
        if session.telemetry.pipelineLatencyMs > 0 {
            lines.append(String(format: "Measured delay: %.0f ms", session.telemetry.pipelineLatencyMs))
        }
        let timing = TimingGridView.copyText().trimmingCharacters(in: .whitespacesAndNewlines)
        if !timing.isEmpty {
            lines.append("")
            lines.append("--- Timing ---")
            lines.append(timing)
        }
        if !session.diagnostics.events.isEmpty {
            lines.append("")
            lines.append("--- Recent Events ---")
            for event in session.diagnostics.events.prefix(15) {
                let stamp = HALHealth.formatTime(event.date)
                let clean = TapProbeFileStatus.redactHomePath(event.message)
                lines.append("[\(stamp)] [\(event.kind.shortBadge)] \(clean)")
            }
        }
        if !session.telemetry.tapProbeLogPath.isEmpty {
            let cleanPath = TapProbeFileStatus.redactHomePath(session.telemetry.tapProbeLogPath)
            let size = TapProbeFileStatus.sizeLabel(bytes: TapProbeFileStatus.liveSizeBytes(atPath: session.telemetry.tapProbeLogPath))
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
        var hops = ["Source"]
        if session.dsp.isUpsamplingEnabled { hops.append("DSP") }
        if session.showsHTTPOut { hops.append("HTTP→ \(session.httpTxRateLabel)") }
        if session.showsHTTPIn { hops.append("HTTP← \(session.lan.dmrState.soap) \(session.httpRxRateLabel)") }
        if session.showsDAC { hops.append(session.devices.dacExclusive ? "DAC exclusive" : "DAC shared") }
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
                    ? "Skip this warning for this DAC from now on."
                    : "Available from the second USB pick for this DAC.",
                title: "Don't warn again"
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
        let name = prompt?.name ?? "This output"
        var parts = [
            "\(name) is not a measured Local DAC. USB Feature Unit volume can jump to full scale. Unplug headphones.",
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
