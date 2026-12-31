import AppKit
import SwiftUI
import UniformTypeIdentifiers

@MainActor
enum QuantapFilePanel {
    static func present(_ panel: NSSavePanel, onOK: @escaping @MainActor (URL) -> Void) {
        let finish: (NSApplication.ModalResponse) -> Void = { response in
            guard response == .OK, let url = panel.url else { return }
            onOK(url)
        }
        if let window = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: window, completionHandler: finish)
        } else {
            panel.begin(completionHandler: finish)
        }
    }

    static func openFile(
        allowedContentTypes: [UTType],
        message: String? = nil,
        prompt: String? = nil,
        configure: ((NSOpenPanel) -> Void)? = nil,
        onOK: @escaping @MainActor (URL) -> Void
    ) {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = false
        panel.allowedContentTypes = allowedContentTypes
        if let message { panel.message = message }
        if let prompt { panel.prompt = prompt }
        configure?(panel)
        present(panel, onOK: onOK)
    }

    static func openDirectory(
        message: String? = nil,
        prompt: String? = nil,
        configure: ((NSOpenPanel) -> Void)? = nil,
        onOK: @escaping @MainActor (URL) -> Void
    ) {
        let panel = NSOpenPanel()
        panel.canChooseFiles = false
        panel.canChooseDirectories = true
        panel.allowsMultipleSelection = false
        if let message { panel.message = message }
        if let prompt { panel.prompt = prompt }
        configure?(panel)
        present(panel, onOK: onOK)
    }

    static func saveFile(
        name: String,
        allowedContentTypes: [UTType],
        message: String? = nil,
        prompt: String? = nil,
        configure: ((NSSavePanel) -> Void)? = nil,
        onOK: @escaping @MainActor (URL) -> Void
    ) {
        let panel = NSSavePanel()
        panel.canCreateDirectories = true
        panel.nameFieldStringValue = name
        panel.allowedContentTypes = allowedContentTypes
        if let message { panel.message = message }
        if let prompt { panel.prompt = prompt }
        configure?(panel)
        present(panel, onOK: onOK)
    }
}

extension DiagnosticsPanel {
    func saveQuantapWAV() {
        QuantapFilePanel.saveFile(
            name: session.diagnostics.bitExactExportWAVSuggestedName,
            allowedContentTypes: [.wav],
            message: loc("Quantap walking-bit/PRBS at the current depth, stereo, and Source rate. Play from Music to test decode→Source. Not an RME Bit Test file. Full-scale 0 dBFS — amp or headphones off or very low."),
            prompt: loc("Save"),
            configure: { applyBitExactWAVDirectory($0) }
        ) { url in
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
        DashboardNestedSection.panel(.diagTrace, defaultExpanded: false, accessory: { EmptyView() }, toolbar: { EmptyView() }) {
            let state = TapPCMTracePresentation.resolve(
                enabled: session.diagnostics.tapPCMTraceEnabled,
                demotedWhileLive: session.digTraceShouldDemote(),
                sampleDump: session.telemetry.tapSampleDump,
                waitingLine: tapTraceWaitingLine
            )
            switch state {
            case .off:
                Text("Off — PCM rows hidden; summaries follow Log level")
                    .dashboardTertiaryCaption2()
            case .autoPaused:
                HStack(spacing: 6) {
                    Image(systemName: "pause.circle")
                        .font(.caption2)
                        .foregroundStyle(.orange)
                    Text("Auto-paused while live to protect real-time buffers — enable “Keep traces while live” in Setup → Logging to sample live audio.")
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
                .infoHover(loc("Two sample rows in UI; full five rows in tap-probe.log"), title: loc("PCM Trace"))
            }
        }
    }

    var tapTraceWaitingLine: String {
        TapPCMTraceWaiting.line(
            tapSilent: session.telemetry.tapSilent,
            musicPlaying: session.isSourcePlaying,
            state: session.captureModel.captureState
        )
    }

    func loggingSection(session: StreamSession) -> some View {
        DiagnosticsLoggingSection(session: session)
    }

    func pipelineSection(session: StreamSession) -> some View {
        DiagnosticsPipelineInspector(session: session)
    }

    func diagSection(
        _ id: DashboardPanelID,
        spacing: CGFloat = 6,
        @ViewBuilder content: @escaping () -> some View
    ) -> some View {
        DashboardNestedSection.panel(id, spacing: spacing, defaultExpanded: false, content: content)
    }
}

private struct DiagnosticsLoggingSection: View {
    var session: StreamSession
    @State private var eventFilter: DiagnosticsEventFilter = .all
    @State private var logSearch = ""

    var body: some View {
        DashboardNestedSection.panel(.diagLogging, defaultExpanded: false) {
            VStack(alignment: .leading, spacing: 8) {
                Text("Level and component toggles are in Setup → Logging.")
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                eventFilterToolbar
                sessionEventsList
                Divider()
                engineLogFooter
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    @State private var tapProbeSizeBytes: Int64?

    private var engineLogFooter: some View {
        let rawPath = session.telemetry.tapProbeLogPath
        let cleanPath = TapProbeFileStatus.redactHomePath(rawPath)
        let sizeText = TapProbeFileStatus.sizeLabel(bytes: tapProbeSizeBytes)
        return VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 8) {
                Text("Engine log")
                    .font(.caption2.weight(.semibold))
                    .foregroundStyle(.secondary)
                Button("Show in Finder") {
                    tapProbeSizeBytes = TapProbeFileStatus.liveSizeBytes(atPath: rawPath)
                    session.revealTapProbeLog()
                }
                .buttonStyle(.bordered)
                .controlSize(.mini)
                .disabled(rawPath.isEmpty)
                .infoHover(
                    rawPath.isEmpty
                        ? loc("Append-only engine log file. Available once the first line is written.")
                        : loc("Reveal the unified engine log in Finder. Volume follows Setup → Logging."),
                    title: loc("Engine log")
                )
                Text(sizeText)
                    .font(.caption2.monospacedDigit())
                    .foregroundStyle(.tertiary)
                Spacer(minLength: 0)
            }
            .onAppear {
                tapProbeSizeBytes = TapProbeFileStatus.liveSizeBytes(atPath: rawPath)
            }
            .onChange(of: rawPath) { _, next in
                tapProbeSizeBytes = TapProbeFileStatus.liveSizeBytes(atPath: next)
            }
            if !cleanPath.isEmpty {
                Text(cleanPath)
                    .dashboardSecondaryCaption(useCaption2: true)
                    .textSelection(.enabled)
                    .lineLimit(1)
                    .truncationMode(.middle)
            }
        }
    }

    private var eventFilterToolbar: some View {
        let counts = Self.filterCounts(in: session.diagnostics.events, search: logSearch)
        let visibleCount = eventFilter.filtered(session.diagnostics.events, search: logSearch, limit: 80).count
        return VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 6) {
                TextField("Search logs", text: $logSearch)
                    .textFieldStyle(.roundedBorder)
                    .frame(maxWidth: .infinity)
                    .controlSize(.mini)
                    .textEntryFocusGate("diagLogSearch")
                    .accessibilityLabel("Search logs")
                Button("Copy") {
                    let rows = eventFilter.filtered(session.diagnostics.events, search: logSearch, limit: 80).map { event in
                        let stamp = HALHealth.formatTime(event.date)
                        return "[\(stamp)] [\(event.kind.shortBadge)] \(TapProbeFileStatus.redactHomePath(event.message))"
                    }
                    QuantapPasteboard.copy(rows.joined(separator: "\n"))
                }
                .controlSize(.mini)
                .buttonStyle(.bordered)
                .disabled(!DiagnosticsLogCopyChrome.copyEnabled(visibleCount: visibleCount))
                Button("Clear") {
                    session.clearEvents()
                }
                .controlSize(.mini)
                .buttonStyle(.bordered)
                .disabled(!DiagnosticsLogCopyChrome.clearEnabled(eventCount: session.diagnostics.events.count))
            }
            HStack(spacing: 6) {
                ForEach(DiagnosticsEventFilter.allCases) { filter in
                    let count = counts[filter] ?? 0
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
                Spacer(minLength: 0)
            }
        }
    }

    private static func filterCounts(in events: [SessionEvent], search: String) -> [DiagnosticsEventFilter: Int] {
        var counts: [DiagnosticsEventFilter: Int] = [:]
        for filter in DiagnosticsEventFilter.allCases {
            counts[filter] = filter.count(in: events, search: search)
        }
        return counts
    }

    @ViewBuilder
    private var sessionEventsList: some View {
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

    private func sessionEventColor(_ kind: SessionEvent.Kind) -> Color {
        switch kind {
        case .info: .blue
        case .stream: .green
        case .format: .orange
        case .error: .red
        case .health: .orange
        }
    }
}

struct DiagnosticsPipelineInspector: View {
    var session: StreamSession

    var body: some View {
        DashboardNestedSection.panel(
            .tapProbe,
            title: "Pipeline",
            systemImage: "point.3.connected.trianglepath.dotted",
            spacing: 8,
            defaultExpanded: true
        ) {
            let isLib = session.inputSource == .localFiles
            let isDoP = isLib && session.localLibrary.isDoPActive
            VStack(alignment: .leading, spacing: 8) {
                group(title: isLib ? loc("Source · Library") : loc("Source · Music Tap")) {
                    if isLib {
                        libraryRows(isDoP: isDoP)
                    } else {
                        musicRows
                    }
                }
                Divider()
                group(title: "DSP") {
                    dspRows(isDoP: isDoP)
                }
                Divider()
                group(title: loc("Buffers & Output")) {
                    outputRows(isDoP: isDoP)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    private func group(title: String, @ViewBuilder content: () -> some View) -> some View {
        VStack(alignment: .leading, spacing: 3) {
            Text(title)
                .font(.caption2.weight(.semibold))
                .foregroundStyle(.secondary)
            content()
        }
    }

    private func kv(_ key: String, _ value: String, warn: Bool = false) -> some View {
        HStack(alignment: .firstTextBaseline, spacing: 8) {
            Text(key)
                .font(.caption2)
                .foregroundStyle(.tertiary)
                .frame(width: 96, alignment: .leading)
            Text(value)
                .font(.system(size: 11, design: .monospaced))
                .foregroundStyle(warn ? Color.orange : Color.primary)
                .lineLimit(2)
                .fixedSize(horizontal: false, vertical: true)
            Spacer(minLength: 0)
        }
    }

    @ViewBuilder
    private func libraryRows(isDoP: Bool) -> some View {
        let track = session.localLibrary.currentTrack
        let codec = track?.info?.codec ?? "—"
        let srcFmt = session.inputFormat?.shortLabel ?? "—"
        kv(loc("Format"), "\(codec) · \(srcFmt)")
        if isDoP {
            kv(
                loc("Decode"),
                loc("DoP 1.1 · \(StreamFormat.rateLabel(for: session.format.sampleRate)) carrier · Fixed 0 dBFS")
            )
        } else if codec.uppercased().hasPrefix("DSD") {
            kv(
                loc("Decode"),
                "DSD → PCM 32-bit · \(session.dsp.dsdPCMFilterPhase.shortLabel) · \(session.dsp.dsdPCMLowPass.shortLabel) · \(session.dsp.dsdPCMGain.shortLabel)"
            )
        } else {
            kv(loc("Decode"), loc("PCM direct"))
        }
        let rgText = if isDoP {
            loc("Off (DoP 1.1)")
        } else if !session.dsp.isUpsamplingEnabled {
            loc("Off (DSP off)")
        } else if let db = session.dsp.activeReplayGainDb {
            if session.dsp.replayGainPreventClipping {
                loc("\(session.dsp.replayGainMode.displayLabel) \(String(format: "%+.1f", db)) dB · clip-safe")
            } else {
                String(format: "%@ %+.1f dB", session.dsp.replayGainMode.displayLabel, db)
            }
        } else {
            loc("\(session.dsp.replayGainMode.displayLabel) (no tags)")
        }
        kv(loc("ReplayGain"), rgText)
        let next = session.localLibrary.preArmedNext.map { URL(fileURLWithPath: $0.path).lastPathComponent } ?? loc("None")
        kv(loc("Gapless next"), next)
    }

    @ViewBuilder
    private var musicRows: some View {
        let t = session.telemetry
        let cad = "\(Int(t.tapCadenceMeasuredHz.rounded())) / \(Int(t.tapCadenceExpectedHz.rounded())) Hz"
        let sweepText = t.tapHuntSweeps == 1
            ? loc("1 sweep")
            : loc("\(t.tapHuntSweeps) sweeps")
        kv(loc("Hunt"), "\(session.gridHuntState) · \(sweepText)", warn: t.tapCadenceLost)
        kv(loc("Cadence"), cad, warn: t.tapCadenceLost)
        kv(loc("IOProc off-grid"), "\(t.tapOffIoprocRun)/\(t.tapBudgetIoprocUsed)/\(t.tapIoprocBudget)")
        let snap = session.music.lastMusicPlaybackSnapshot
        let vol = snap?.soundVolume.map { "\($0)%" } ?? loc("unverified")
        let eq = snap?.eqEnabled.map { $0 ? loc("on") : loc("off") } ?? loc("unverified")
        kv("Music.app", loc("Vol \(vol) · EQ \(eq)"), warn: !session.music.musicPlaybackConflicts.isEmpty)
    }

    @ViewBuilder
    private func dspRows(isDoP: Bool) -> some View {
        if isDoP {
            kv(loc("State"), loc("Bypassed (DoP 1.1 bit-exact)"))
        } else if !session.dsp.isUpsamplingEnabled {
            kv(loc("State"), loc("Bypassed (Bit-Exact)"))
        } else {
            let h = session.telemetry.dspHealth
            kv(session.dsp.dspTone.shortBadge, peqSummaryText(h))
            kv(
                loc("Loudness"),
                (session.dsp.dspLoudnessEnabled || h.loudnessActive)
                    ? loc("On (4-band ISO 226:2023)")
                    : loc("Off")
            )
            kv(loc("Crossfeed"), session.dsp.dspCrossfeed > 0 ? loc("On") : loc("Off"))
            kv("HPSS", session.dsp.dspHybridSplit == .hpss ? loc("MQT 75% overlap (stereo-linked)") : loc("Off"))
            let grDb = h.limitGain > 0 ? 20.0 * log10(Double(h.limitGain)) : 0.0
            let grPeakDb = h.limitGainPeak > 0 ? 20.0 * log10(Double(h.limitGainPeak)) : 0.0
            let tpInDb = h.limitTruePeakIn > 1e-6 ? String(format: "%.1f dBTP", 20.0 * log10(Double(h.limitTruePeakIn))) : "—"
            let osLabel = h.limitOversampling > 0
                ? (h.limitDetectionRate > 0
                    ? "\(h.limitOversampling)× OS · \(StreamFormat.rateLabel(for: h.limitDetectionRate))"
                    : "\(h.limitOversampling)× OS")
                : "—"
            kv(
                loc("Limiter"),
                String(format: "%@ · in %@ · GR %.1f / pk %.1f dB", osLabel, tpInDb, grDb, grPeakDb),
                warn: grDb < -0.5
            )
        }
    }

    private func peqSummaryText(_ h: DSPLoopHealth) -> String {
        guard session.dsp.dspTone.on else { return loc("Off") }
        let delayMs = h.peqDelaySamples > 0 && h.tapHz > 0
            ? String(format: " · %.1f ms", Double(h.peqDelaySamples) * 1_000.0 / h.tapHz)
            : ""
        let modeDetail = session.dsp.dspTone.usesConvolution
            ? loc("Convolution IR")
            : (session.dsp.dspTone.linearPhase ? loc("Linear-phase") : loc("Min-phase"))
        if let name = session.dsp.matchedDSPToneUserConfig?.name, !name.isEmpty {
            return "\(name) · \(modeDetail)\(delayMs)"
        }
        return "\(modeDetail)\(delayMs)"
    }

    @ViewBuilder
    private func outputRows(isDoP: Bool) -> some View {
        let t = session.telemetry
        if t.bufferSeconds > 0 {
            kv(loc("Buffer ring"), healthSecondsAsMillisecondsLabel(t.bufferSeconds))
        }
        if session.showsHTTPOut {
            kv(loc("HTTP out"), session.httpTxRateLabel)
        }
        let clientKind = session.devices.dacHALClientKind.isInteger ? loc("Direct Int") : "Float32"
        let volPath = isDoP
            ? loc("Fixed 0 dBFS (DoP)")
            : (session.volume.usesHardwareVolume ? loc("Hardware USB") : loc("Software"))
        let sink = OutputSinkChrome.diagnosticsPathSink(facts: session.outputSinkFacts, dacExclusive: session.devices.dacExclusive) ?? "—"
        kv(loc("Sink"), "\(sink) · \(clientKind)")
        kv(loc("Volume path"), volPath)
    }
}
