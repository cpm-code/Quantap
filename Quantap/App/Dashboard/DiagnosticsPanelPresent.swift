import AppKit
import SwiftUI
import UniformTypeIdentifiers

extension DiagnosticsPanel {
    @MainActor
    static func present(_ panel: NSSavePanel, onOK: @escaping @MainActor (URL) -> Void) {
        let finish: (NSApplication.ModalResponse) -> Void = { response in
            MainActor.assumeIsolated {
                guard response == .OK, let url = panel.url else { return }
                onOK(url)
            }
        }
        if let window = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: window, completionHandler: finish)
        } else {
            panel.begin(completionHandler: finish)
        }
    }

    func saveQuantapWAV() {
        let panel = NSSavePanel()
        panel.allowedContentTypes = [.wav]
        panel.canCreateDirectories = true
        panel.nameFieldStringValue = session.diagnostics.bitExactExportWAVSuggestedName
        panel.message = "Quantap walking-bit/PRBS at the current depth, stereo, and Source rate. Play from Music to test decode→Source. Not an RME Bit Test file. Full-scale 0 dBFS — amp or headphones off or very low."
        panel.prompt = "Save"
        applyBitExactWAVDirectory(panel)
        Self.present(panel) { url in
            session.diagnostics.exportBitExactPatternWAV(to: url)
        }
    }

    func applyBitExactWAVDirectory(_ panel: NSSavePanel) {
        if let path = AppSettingsStore.defaults.string(forKey: StreamSession.bitExactWAVDirectoryKey),
           !path.isEmpty {
            let dir = URL(fileURLWithPath: path, isDirectory: true)
            var isDir: ObjCBool = false
            if FileManager.default.fileExists(atPath: dir.path, isDirectory: &isDir), isDir.boolValue {
                panel.directoryURL = dir
            }
        }
    }

    var tapTraceSection: some View {
        let state = TapPCMTracePresentation.resolve(
            enabled: session.diagnostics.tapPCMTraceEnabled,
            demotedWhileLive: session.digTraceShouldDemote(),
            sampleDump: session.telemetry.tapSampleDump,
            waitingLine: tapTraceWaitingLine
        )
        return DashboardNestedSection.panel(.diagTrace, defaultExpanded: false, accessory: { EmptyView() }, toolbar: { EmptyView() }) {
            switch state {
            case .off:
                Text("Off — PCM rows hidden; summaries follow Log amount")
                    .dashboardTertiaryCaption2()
            case .autoPaused:
                HStack(spacing: 6) {
                    Image(systemName: "pause.circle")
                        .font(.caption2)
                        .foregroundStyle(.orange)
                    Text("Auto-paused while live to protect real-time buffers — enable “Keep traces while live” in Settings → Logging to sample live audio.")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
                .frame(maxWidth: .infinity, minHeight: 40, alignment: .topLeading)
            case .waiting(let line):
                Text(line)
                    .dashboardSecondaryCaption(useCaption2: true)
                    .frame(maxWidth: .infinity, minHeight: 48, alignment: .topLeading)
            case .rows(let header, let body):
                VStack(alignment: .leading, spacing: 3) {
                    Text(header)
                        .font(.system(size: 9.5, design: .monospaced))
                        .foregroundStyle(.tertiary)
                    Text(body)
                        .font(.system(size: 10, design: .monospaced))
                        .textSelection(.enabled)
                        .frame(maxWidth: .infinity, minHeight: 48, maxHeight: 56, alignment: .topLeading)
                        .lineLimit(4)
                }
                .infoHover("Two sample rows in UI; full five rows in tap-probe.log", title: "PCM Trace")
            }
        }
    }

    var tapTraceWaitingLine: String {
        TapPCMTraceWaiting.line(
            tapSilent: session.telemetry.tapSilent,
            musicPlaying: session.music.musicPlaying,
            state: session.captureModel.captureState
        )
    }

    var loggingSection: some View {
        DashboardNestedSection.panel(.diagLogging, defaultExpanded: false) {
            VStack(alignment: .leading, spacing: 8) {
                Text("Level and component toggles are in Settings → Logging.")
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                eventFilterToolbar
                sessionEventsList
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    private var eventFilterToolbar: some View {
        HStack(spacing: 6) {
            TextField("Search logs", text: $logSearch)
                .textFieldStyle(.roundedBorder)
                .frame(maxWidth: 180)
                .controlSize(.mini)
                .accessibilityLabel("Search logs")
            ForEach(DiagnosticsEventFilter.allCases) { filter in
                let count = filter.count(in: session.diagnostics.events)
                let selected = eventFilter == filter
                Button {
                    eventFilter = filter
                } label: {
                    Text(count > 0 ? "\(filter.label) (\(count))" : filter.label)
                        .font(.caption2.monospacedDigit())
                }
                .controlSize(.mini)
                .buttonStyle(.bordered)
                .tint(selected ? .accentColor : nil)
            }
            Spacer(minLength: 4)
            Button("Copy") {
                let rows = eventFilter.filtered(session.diagnostics.events, search: logSearch, limit: 80).map { event in
                    let stamp = HALHealth.formatTime(event.date)
                    return "[\(stamp)] [\(event.kind.shortBadge)] \(TapProbeFileStatus.redactHomePath(event.message))"
                }
                NSPasteboard.general.clearContents()
                NSPasteboard.general.setString(rows.joined(separator: "\n"), forType: .string)
            }
            .controlSize(.mini)
            .buttonStyle(.bordered)
            .disabled(session.diagnostics.events.isEmpty)
            Button("Clear") {
                session.clearEvents()
            }
            .controlSize(.mini)
            .buttonStyle(.bordered)
            .disabled(session.diagnostics.events.isEmpty)
        }
    }

    @ViewBuilder
    var sessionEventsList: some View {
        let shown = eventFilter.filtered(session.diagnostics.events, search: logSearch, limit: 80)
        if shown.isEmpty {
            Text(session.diagnostics.events.isEmpty ? "No session events yet." : logSearch.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty ? "No matching events in \(eventFilter.label)." : "No matching events in \(eventFilter.label) for this search.")
                .dashboardSecondaryCaption(minHeight: DashboardReserve.sessionLogListHeight)
        } else {
            ScrollView {
                LazyVStack(alignment: .leading, spacing: 4) {
                    ForEach(shown) { event in
                        HStack(alignment: .top, spacing: 8) {
                            Circle()
                                .fill(sessionEventColor(event.kind))
                                .frame(width: 7, height: 7)
                                .padding(.top, 5)
                            Text(event.kind.shortBadge)
                                .font(.system(size: 9.5, weight: .semibold, design: .monospaced))
                                .foregroundStyle(sessionEventColor(event.kind))
                                .frame(width: 38, alignment: .leading)
                                .padding(.top, 2)
                            VStack(alignment: .leading, spacing: 2) {
                                Text(event.message)
                                    .textSelection(.enabled)
                                Text(event.date, style: .time)
                                    .font(.caption2)
                                    .foregroundStyle(.tertiary)
                            }
                        }
                    }
                }
            }
            .scrollIndicators(.visible)
            .scrollBounceBehavior(.basedOnSize)
            .frame(height: DashboardReserve.sessionLogListHeight)
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    func sessionEventColor(_ kind: SessionEvent.Kind) -> Color {
        switch kind {
        case .info: .blue
        case .stream: .green
        case .format: .orange
        case .error: .red
        case .health: .orange
        }
    }

    func diagSection(
        _ id: DashboardPanelID,
        spacing: CGFloat = 6,
        @ViewBuilder content: @escaping () -> some View
    ) -> some View {
        DashboardNestedSection.panel(id, spacing: spacing, defaultExpanded: false, content: content)
    }

    var tapProbeSection: some View {
        let rawPath = session.telemetry.tapProbeLogPath
        let cleanPath = TapProbeFileStatus.redactHomePath(rawPath)
        let sizeText = TapProbeFileStatus.sizeLabel(bytes: TapProbeFileStatus.liveSizeBytes(atPath: rawPath))
        return DashboardNestedSection.panel(.tapProbe, spacing: 8, defaultExpanded: false) {
            HStack(spacing: 8) {
                Button("Show in Finder") {
                    session.revealTapProbeLog()
                }
                .buttonStyle(.bordered)
                .disabled(rawPath.isEmpty)
                .infoHover(
                    rawPath.isEmpty
                        ? "Append-only probe file. Available once the first probe line is written."
                        : "Reveal tap-probe.log in Finder. Volume follows Log amount; PCM rows follow Trace.",
                    title: "tap-probe.log"
                )
                Text(sizeText)
                    .font(.caption2.monospacedDigit())
                    .foregroundStyle(.tertiary)
            }
            Text(cleanPath.isEmpty ? "No probe lines yet — path appears after the first write." : cleanPath)
                .dashboardSecondaryCaption(useCaption2: true)
                .textSelection(.enabled)
                .lineLimit(2)
                .truncationMode(.middle)
        }
    }
}

final class AudioFormatAnalyzer: @unchecked Sendable {
    static let gridThresholds = quantap_grid_thresholds()
    static let windowFrames = Int(gridThresholds.windowFrames)
    static let confirmWindows = Int(gridThresholds.confirmWindows)
    static let maxMeanResidual: Float = gridThresholds.maxMeanResidual
    static let useShapeGridVote = gridThresholds.useShapeGridVote != 0
    static let minShapeUnitDyadicMass: Float = gridThresholds.minShapeUnitDyadicMass, maxShapeMessy: Float = gridThresholds.maxShapeMessy
    static let maxVolumeMean: Float = gridThresholds.maxVolumeMean, maxBimodalMean: Float = gridThresholds.maxBimodalMean
    static let maxHotChorusMean: Float = gridThresholds.maxHotChorusMean, minHotChorusMass: Float = gridThresholds.minHotChorusMass
    static let maxHotChorusMessy: Float = gridThresholds.maxHotChorusMessy, minBimodalHitRate: Float = gridThresholds.minBimodalHitRate
    static let minBimodalMass: Float = gridThresholds.minBimodalMass, maxBimodalMessy: Float = gridThresholds.maxBimodalMessy
    static let residualQuarterHi: Float = gridThresholds.residualQuarterHi, residualUnitDyadic25Hi: Float = gridThresholds.residualUnitDyadic25Hi
    static let minHalfResidual: Float = gridThresholds.minHalfResidual, minPadRateForScaled16: Float = gridThresholds.minPadRateForScaled16
    static let scale24: Float = gridThresholds.scale24, maxInt24: Float = gridThresholds.maxInt24
    static let scale16: Float = gridThresholds.scale16, maxInt16: Float = gridThresholds.maxInt16

    let capacity: Int
    var scaled: [Float]
    var rounded: [Float]
    var residual: [Float]
    var fixed: [Int32]
    var lsbBins: [Int]
    private(set) var lastProbeCount = 0
    private(set) var lastResidualNanoseconds: UInt64 = 0
    private(set) var lastLSBNanoseconds: UInt64 = 0
    private(set) var lastProbeNanoseconds: UInt64 = 0

    init(maxSamples: Int) {
        capacity = max(maxSamples, 64)
        scaled = [Float](repeating: 0, count: capacity)
        rounded = [Float](repeating: 0, count: capacity)
        residual = [Float](repeating: 0, count: capacity)
        fixed = [Int32](repeating: 0, count: capacity)
        lsbBins = [Int](repeating: 0, count: 256)
    }

    func probe(buffer: UnsafePointer<Float>, stride: Int = 1, count: Int, knownPeak: Float? = nil, isFloatTap: Bool = true) -> TapGridProbe {
        lastResidualNanoseconds = 0
        lastLSBNanoseconds = 0
        lastProbeNanoseconds = 0
        lastProbeCount = 0
        var verdict = QuantapGridVerdict()
        let havePeak = knownPeak == nil ? 0 : 1
        let peak = knownPeak ?? 0
        scaled.withUnsafeMutableBufferPointer { scaledBuf in
            rounded.withUnsafeMutableBufferPointer { roundedBuf in
                residual.withUnsafeMutableBufferPointer { residualBuf in
                    fixed.withUnsafeMutableBufferPointer { fixedBuf in
                        lsbBins.withUnsafeMutableBufferPointer { bins in
                            quantap_grid_probe(buffer, Int32(stride), Int32(count), Int32(havePeak), peak, isFloatTap ? 1 : 0, scaledBuf.baseAddress, roundedBuf.baseAddress, residualBuf.baseAddress, fixedBuf.baseAddress, bins.baseAddress, Int32(capacity), &verdict)
                        }
                    }
                }
            }
        }
        lastProbeCount = Int(verdict.examined)
        lastResidualNanoseconds = verdict.residualNs
        lastLSBNanoseconds = verdict.lsbNs
        lastProbeNanoseconds = verdict.probeNs
        return TapGridProbe(grid: verdict)
    }

    static func isOnGridWindow(_ probe: TapGridProbe) -> Bool {
        isOnGridWindow(meanBest: probe.meanBest, hitRate: probe.hitRate, quarterRate: probe.quarterRate, unitDyadic25Rate: probe.unitDyadic25Rate, messyRate: probe.messyRate, halfRate: probe.halfRate, floatPCMUnitDyadic: probe.floatPCMUnitDyadic)
    }

    static func isOnGridWindow(meanBest: Float, hitRate: Float, quarterRate: Float = 0, unitDyadic25Rate: Float = 0, messyRate: Float = 0, halfRate: Float, floatPCMUnitDyadic: Bool = false) -> Bool {
        if floatPCMUnitDyadic { return true }
        return quantap_grid_on_window(meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate) != 0
    }

    static func isOnUnitDyadicWindow(hitRate: Float, quarterRate: Float = 0, unitDyadic25Rate: Float = 0, messyRate: Float = 0, halfRate: Float) -> Bool {
        quantap_grid_window_on_unit_dyadic(hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate) != 0
    }

    static func isBimodalFloatULP(_ probe: TapGridProbe) -> Bool {
        isBimodalFloatULP(meanBest: probe.meanBest, hitRate: probe.hitRate, quarterRate: probe.quarterRate, unitDyadic25Rate: probe.unitDyadic25Rate, messyRate: probe.messyRate, halfRate: probe.halfRate)
    }

    static func isBimodalFloatULP(meanBest: Float, hitRate: Float, quarterRate: Float = 0, unitDyadic25Rate: Float = 0, messyRate: Float = 0, halfRate: Float) -> Bool {
        quantap_grid_bimodal(meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate) != 0
    }

    static func offGridWhy(meanBest: Float, hitRate: Float, quarterRate: Float, unitDyadic25Rate: Float, messyRate: Float, halfRate: Float, isFloatTap: Bool = false, floatPCMUnitDyadic: Bool = false) -> String {
        String(cString: quantap_grid_off_why(meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate, isFloatTap ? 1 : 0, floatPCMUnitDyadic ? 1 : 0))
    }

    static func floatResidual(_ f: Float, scale: Float) -> Float {
        quantap_tap_float_residual(f, scale)
    }

    static func onGrid(_ f: Float) -> Bool {
        floatResidual(f, scale: scale24) < maxMeanResidual
    }

    static func recoveredInt24(_ f: Float) -> Int32 {
        quantap_tap_recovered_int24(f)
    }

    struct WindowCommit {
        var window: TapGridProbe
        var padZeros: Int
        var padConsidered: Int
        var depthKind: TapDepthKind
    }
}
