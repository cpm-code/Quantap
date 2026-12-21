import AppKit
import SwiftUI
import UniformTypeIdentifiers

@MainActor
enum QuantapFilePanel {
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
            message: "Quantap walking-bit/PRBS at the current depth, stereo, and Source rate. Play from Music to test decode→Source. Not an RME Bit Test file. Full-scale 0 dBFS — amp or headphones off or very low.",
            prompt: "Save",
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

    func loggingSection(session: StreamSession) -> some View {
        DiagnosticsLoggingSection(session: session)
    }

    func tapProbeSection(session: StreamSession) -> some View {
        DiagnosticsTapProbeSection(session: session)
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
            }
            .frame(maxWidth: .infinity, alignment: .leading)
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

private struct DiagnosticsTapProbeSection: View {
    var session: StreamSession
    @State private var tapProbeSizeBytes: Int64?

    var body: some View {
        DashboardNestedSection.panel(.tapProbe, spacing: 8, defaultExpanded: false) {
            let rawPath = session.telemetry.tapProbeLogPath
            let cleanPath = TapProbeFileStatus.redactHomePath(rawPath)
            let sizeText = TapProbeFileStatus.sizeLabel(bytes: tapProbeSizeBytes)
            HStack(spacing: 8) {
                Button("Show in Finder") {
                    tapProbeSizeBytes = TapProbeFileStatus.liveSizeBytes(atPath: rawPath)
                    session.revealTapProbeLog()
                }
                .buttonStyle(.bordered)
                .disabled(rawPath.isEmpty)
                .infoHover(
                    rawPath.isEmpty
                        ? "Append-only probe file. Available once the first probe line is written."
                        : "Reveal tap-probe.log in Finder. Volume follows Log level; PCM rows follow PCM Trace.",
                    title: "tap-probe.log"
                )
                Text(sizeText)
                    .font(.caption2.monospacedDigit())
                    .foregroundStyle(.tertiary)
            }
            .onAppear {
                tapProbeSizeBytes = TapProbeFileStatus.liveSizeBytes(atPath: rawPath)
            }
            .onChange(of: rawPath) { _, next in
                tapProbeSizeBytes = TapProbeFileStatus.liveSizeBytes(atPath: next)
            }
            Text(cleanPath.isEmpty ? "No probe lines yet — path appears after the first write." : cleanPath)
                .dashboardSecondaryCaption(useCaption2: true)
                .textSelection(.enabled)
                .lineLimit(2)
                .truncationMode(.middle)
        }
    }
}
