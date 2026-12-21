import AppKit
import Observation
import SwiftUI

struct OutputModePicker: View {
    var session: StreamSession
    @Environment(\.appSettings) private var envSettings

    private static let buttonWidth: CGFloat = 158

    private var visibleModes: [OutputMode] {
        let showTest = (envSettings ?? .shared).showTestOutput
        if showTest || session.lan.outputMode == .localRenderer {
            return [.localDAC, .remoteRenderer, .localRenderer]
        }
        return [.localDAC, .remoteRenderer]
    }

    var body: some View {
        HStack(spacing: 6) {
            ForEach(visibleModes) { mode in
                let on = session.lan.outputMode == mode
                Button {
                    DashboardLayout.snap {
                        session.output.setOutputMode(mode)
                    }
                } label: {
                    HStack(spacing: 6) {
                        Image(systemName: mode.systemImage)
                            .font(.system(size: 12, weight: .semibold))
                            .symbolRenderingMode(.hierarchical)
                        Text(mode.title)
                            .font(.caption.weight(.semibold))
                            .lineLimit(1)
                    }
                    .frame(width: Self.buttonWidth, height: 28)
                    .background(
                        RoundedRectangle(cornerRadius: 7)
                            .fill(on ? Color.accentColor.opacity(0.18) : Color.primary.opacity(0.05))
                    )
                    .overlay(
                        RoundedRectangle(cornerRadius: 7)
                            .strokeBorder(on ? Color.accentColor.opacity(0.4) : Color.clear, lineWidth: 1)
                    )
                    .foregroundStyle(on ? Color.accentColor : Color.secondary)
                    .contentShape(RoundedRectangle(cornerRadius: 7))
                }
                .buttonStyle(.plain)
                .infoHover(mode.caption, title: mode.title)
                .accessibilityLabel(mode.title)
                .accessibilityAddTraits(on ? [.isSelected] : [])
            }
        }
        .accessibilityElement(children: .contain)
        .accessibilityLabel("Output")
        .disabled(BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive))
    }
}

protocol OutputModePaintable: RawRepresentable, CaseIterable, Identifiable where RawValue: BinaryInteger {
    static func paintCode(_ code: Int32, _ out: UnsafeMutablePointer<QuantapOutputModePaint>?)
    static func parseCode(_ raw: String) -> Int32
}

extension OutputModePaintable {
    public var id: String {
        persistName
    }

    var policyCode: Int32 {
        Int32(rawValue)
    }

    fileprivate func paint() -> QuantapOutputModePaint {
        var out = QuantapOutputModePaint()
        Self.paintCode(Int32(rawValue), &out)
        return out
    }

    init?(rawValue: String) {
        let code = Self.parseCode(rawValue)
        guard code >= 0, let value = Self(rawValue: RawValue(code)) else {
            return nil
        }
        self = value
    }

    var persistName: String {
        quantapBridgedFixedCString(paint().persistBuf)
    }

    var title: String {
        quantapBridgedFixedCString(paint().titleBuf)
    }
}

typealias OutputMode = QuantapOutputMode

extension QuantapOutputMode: OutputModePaintable {
    public static var allCases: [QuantapOutputMode] {
        [.localDAC, .localRenderer, .remoteRenderer]
    }

    static func paintCode(_ code: Int32, _ out: UnsafeMutablePointer<QuantapOutputModePaint>?) {
        quantap_output_mode_paint(code, out)
    }

    static func parseCode(_ raw: String) -> Int32 {
        quantap_output_mode_parse(raw)
    }

    var systemImage: String {
        quantapBridgedFixedCString(paint().systemImageBuf)
    }

    var caption: String {
        quantapBridgedFixedCString(paint().captionBuf)
    }
}

typealias LocalMonitorMode = QuantapLocalMonitorMode

extension QuantapLocalMonitorMode: OutputModePaintable {
    public static var allCases: [QuantapLocalMonitorMode] {
        [.off, .localDAC, .localRenderer]
    }

    static func paintCode(_ code: Int32, _ out: UnsafeMutablePointer<QuantapOutputModePaint>?) {
        quantap_local_monitor_mode_paint(code, out)
    }

    static func parseCode(_ raw: String) -> Int32 {
        quantap_local_monitor_mode_parse(raw)
    }

    static func fromPolicyCode(_ code: Int32) -> LocalMonitorMode {
        LocalMonitorMode(rawValue: QuantapLocalMonitorMode.RawValue(code)) ?? .off
    }
}

typealias OutputRouter = QuantapOutputRouter

extension QuantapOutputRouter: Equatable {
    public static func == (lhs: QuantapOutputRouter, rhs: QuantapOutputRouter) -> Bool {
        lhs.localModeCode == rhs.localModeCode && lhs.remoteSelectedFlag == rhs.remoteSelectedFlag
    }

    init(localMode: LocalMonitorMode, remoteSelected: Bool) {
        self.init(localModeCode: localMode.policyCode, remoteSelectedFlag: remoteSelected ? 1 : 0)
    }

    var localMode: LocalMonitorMode {
        LocalMonitorMode.fromPolicyCode(localModeCode)
    }

    var remoteSelected: Bool {
        remoteSelectedFlag != 0
    }

    static let localDAC = OutputRouter(localMode: .localDAC, remoteSelected: false)

    var isLocalDACMode: Bool {
        localMode == .localDAC
    }

    var usesLocalRenderer: Bool {
        localMode == .localRenderer
    }

    var usesLocalDAC: Bool {
        isLocalDACMode || usesLocalRenderer
    }

    var usesRemoteHTTP: Bool {
        remoteSelected
    }

    var usesHTTPOut: Bool {
        usesRemoteHTTP || usesLocalRenderer
    }

    var needsFanout: Bool {
        OutputPolicy.needsFanout(localMode: localMode, remoteSelected: remoteSelected)
    }

    static func chainDepthTitle(_ role: Int32) -> String {
        switch role {
        case Int32(quantapChainDepthAlways24): PackedPipe.always24Name
        case Int32(quantapChainDepthHandoff): "Handoff"
        case Int32(quantapChainDepthWire): "Wire"
        case Int32(quantapChainDepthVolume): "Volume"
        default: ""
        }
    }

    static func chainDepthLine(_ role: Int32) -> String {
        QuantapCString.fill(512) { quantap_chain_depth_story_line(role, $0, $1) }
    }

    static func chainDepthHelp(_ role: Int32, detail: String) -> String {
        QuantapCString.fill(768) { dst, n in
            detail.withCString { quantap_chain_depth_story_help(role, $0, dst, n) }
        }
    }
}

enum RemoteHTTPIdleCause: String, Equatable, Sendable, CaseIterable {
    case none
    case rateNotAdvertised

    var isIdle: Bool {
        self != .none
    }

    func chrome(packedLabel: String) -> String? {
        let code = self == .rateNotAdvertised
            ? Int32(quantapRemoteHTTPIdleRateNotAdvertised)
            : Int32(quantapRemoteHTTPIdleNone)
        let text = QuantapCString.fill(320) { dst, n in
            packedLabel.withCString { quantap_remote_http_idle_chrome(code, $0, dst, n) }
        }
        return text.isEmpty ? nil : text
    }
}

struct RemoteHTTPIdleFacts: Equatable, Sendable {
    var usesRemoteHTTP: Bool
    var remoteCapsUnknown: Bool
    var acceptsPacked: Bool
    var packedLabel: String
}

enum RemoteHTTPIdleGate {
    static func cause(_ facts: RemoteHTTPIdleFacts) -> RemoteHTTPIdleCause {
        let code = quantap_remote_http_idle_cause(
            facts.usesRemoteHTTP ? 1 : 0,
            facts.remoteCapsUnknown ? 1 : 0,
            facts.acceptsPacked ? 1 : 0
        )
        return code == Int32(quantapRemoteHTTPIdleRateNotAdvertised)
            ? .rateNotAdvertised
            : .none
    }

    static func chrome(_ facts: RemoteHTTPIdleFacts) -> String? {
        cause(facts).chrome(packedLabel: facts.packedLabel)
    }
}

enum OutputPolicy {
    static func hogExclusive(_ mode: LocalMonitorMode) -> Bool {
        quantap_output_policy_hog_exclusive(mode.policyCode) != 0
    }

    static func mayCombineLocalDACAndLocalRenderer() -> Bool {
        quantap_output_policy_may_combine_local_dac_and_local_renderer() != 0
    }

    static func needsFanout(localMode: LocalMonitorMode, remoteSelected: Bool) -> Bool {
        quantap_output_policy_needs_fanout(localMode.policyCode, remoteSelected ? 1 : 0) != 0
    }

    static func hogReleased(from: LocalMonitorMode, to: LocalMonitorMode) -> Bool {
        quantap_output_policy_hog_released(from.policyCode, to.policyCode) != 0
    }

    static func fanoutStarts(from: OutputRouter, to: OutputRouter) -> Bool {
        quantap_output_policy_fanout_starts(
            from.localMode.policyCode,
            from.remoteSelected ? 1 : 0,
            to.localMode.policyCode,
            to.remoteSelected ? 1 : 0
        ) != 0
    }

    static func fanoutStops(from: OutputRouter, to: OutputRouter) -> Bool {
        quantap_output_policy_fanout_stops(
            from.localMode.policyCode,
            from.remoteSelected ? 1 : 0,
            to.localMode.policyCode,
            to.remoteSelected ? 1 : 0
        ) != 0
    }

    static func router(
        mode: OutputMode,
        lanMonitorEnabled: Bool,
        remoteSelected: Bool
    ) -> OutputRouter {
        let plan = quantap_output_policy_router(mode.policyCode, lanMonitorEnabled ? 1 : 0, remoteSelected ? 1 : 0)
        return OutputRouter(localMode: LocalMonitorMode.fromPolicyCode(plan.localMode), remoteSelected: plan.remoteSelected != 0)
    }

    static func defaultVolumeIsSoftware() -> Bool {
        quantap_output_policy_default_volume_is_software() != 0
    }
}

struct UISpectrumMetricsGrid: View {
    var session: StreamSession

    var body: some View {
        let chromeHz = 1 / SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: session.isStreaming)
        let chromeMs = 1_000 / chromeHz
        let specMs = SpectrumPumpCadence.fft.seconds * 1_000
        let chrome = session.telemetry.chromeHealth
        let spec = session.telemetry.spectrumHealth
        let meters = session.telemetry.meterPresentHealth
        let meterHz = meters.hertz > 1 ? meters.hertz : 60
        let meterMs = 1_000 / meterHz
        let chromeUs = chrome.ticks > 0 ? chrome.chromeMs * 1_000 : nil
        let chromePct = chrome.ticks > 0 ? chrome.chromeMs / chromeMs * 100 : nil
        let specUs = spec.ticks > 0 ? spec.tickMs * 1_000 : nil
        let specPct = spec.ticks > 0 ? spec.tickMs / specMs * 100 : nil
        let meterUs = meters.ticks > 0 ? meters.workMs * 1_000 : nil
        let meterPct = meters.ticks > 0 ? meters.workMs / meterMs * 100 : nil
        let meterLate = meters.ticks > 0 ? meters.lateMs : nil
        let core = (chrome.ticks > 0 ? chrome.chromeMs * chromeHz / 10 : 0)
            + (spec.ticks > 0 ? spec.tickMs * SpectrumPumpCadence.fft.hertz / 10 : 0)
            + (meters.ticks > 0 ? meters.workMs * meterHz / 10 : 0)
        VStack(alignment: .leading, spacing: 2) {
            Text("% is of that tick's allowed period, shown on each group. Other is unused allowance. VU delay is vsync frame lateness.")
                .font(.caption2).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            VStack(alignment: .leading, spacing: 1) {
                DiagMetricsGrid.line(DiagMetricsGrid.headers, kind: -1, warn: false)
                group("Chrome", hz: chromeHz, periodMs: chromeMs)
                row("Chrome", avgUs: chromeUs, avgPct: chromePct, delayMs: nil, note: chromeNote(chrome, streaming: session.isStreaming), warn: (chromePct ?? 0) > 20)
                DiagMetricsGrid.line(DiagMetricsGrid.otherCells(usedUs: chromeUs, usedPct: chromePct, periodUs: chromeMs * 1_000), kind: quantapTimingGridKindOther, warn: false)
                group("Spectrum", hz: SpectrumPumpCadence.fft.hertz, periodMs: specMs)
                row("Spectrum", avgUs: specUs, avgPct: specPct, delayMs: nil, note: spectrumNote(spec), warn: (specPct ?? 0) > 20)
                DiagMetricsGrid.line(DiagMetricsGrid.otherCells(usedUs: specUs, usedPct: specPct, periodUs: specMs * 1_000), kind: quantapTimingGridKindOther, warn: false)
                group("VU", hz: meterHz, periodMs: meterMs)
                row("VU", avgUs: meterUs, avgPct: meterPct, delayMs: meterLate, note: meterNote(meters), warn: (meterPct ?? 0) > 20)
                DiagMetricsGrid.line(DiagMetricsGrid.otherCells(usedUs: meterUs, usedPct: meterPct, periodUs: meterMs * 1_000), kind: quantapTimingGridKindOther, warn: false)
            }
            .font(.system(size: 11).monospacedDigit())
            .lineLimit(1)
            Text(String(localized: "CPU load \(String(format: "%.1f%%", core)) of one core, not of the block-time \("%") above"))
                .font(.caption.weight(.semibold))
                .padding(.top, 4)
                .accessibilityLabel(String(localized: "CPU load \(String(format: "%.1f", core)) percent of one core, not of the time-allowance percent above"))
        }
        .accessibilityElement(children: .contain)
        .accessibilityLabel("UI")
    }

    private func chromeNote(_ health: ChromeHealth, streaming: Bool) -> String {
        guard health.ticks > 0 else { return "idle" }
        return "\(streaming ? "2 Hz live" : "1 Hz idle") · #\(health.ticks)"
    }

    private func spectrumNote(_ health: SpectrumHealth) -> String {
        guard health.ticks > 0 else { return "paused" }
        if health.hopsLast <= 0 { return "standby · #\(health.ticks)" }
        return health.hopsLast == 1 ? "1 active trace" : "\(health.hopsLast) active traces"
    }

    private func meterNote(_ health: MeterPresentHealth) -> String {
        guard health.ticks > 0 else { return "offscreen" }
        return String(format: "%.0f Hz · #%d", health.hertz, Int(health.ticks))
    }

    private func group(_ name: String, hz: Double, periodMs: Double) -> some View {
        DiagMetricsGrid.line(
            DiagMetricsGrid.cells(name: name, note: String(format: "%.0f Hz / %.1f ms", hz, periodMs)),
            kind: quantapTimingGridKindSection, warn: false
        )
    }

    private func row(_ name: String, avgUs: Double?, avgPct: Double?, delayMs: Double?, note: String, warn: Bool) -> some View {
        DiagMetricsGrid.line(
            DiagMetricsGrid.cells(name: name, avgUs: avgUs, avgPct: avgPct, delayMs: delayMs, note: note),
            kind: quantapTimingGridKindStage, warn: warn
        )
    }
}
