import AppKit
import SwiftUI
import UniformTypeIdentifiers

struct DiagnosticsPanel: View {
    var session: StreamSession
    @Environment(\.diagnosticsModel) private var envDiagnostics
    @State var showBitExactWarning = false
    @State var showBitExactWAVWarning = false
    @State var pendingBitExactWAV: URL?
    @State var summaryCopied = false
    @State private var copyResetToken = 0

    private var diagnostics: SessionDiagnosticsModel {
        envDiagnostics ?? session.diagnostics
    }

    var body: some View {
        DashboardPanel(
            .diagnostics,
            title: DashboardPanelID.diagnostics.displayName,
            systemImage: DashboardSymbol.diagnostics,
            badge: headerBadge,
            badgeColor: .orange,
            badgeHelp: headerBadgeHelp,
            padding: 16,
            defaultExpanded: false
        ) {
            VStack(alignment: .leading, spacing: 6) {
                diagnosticsActionBar
                    .task(id: copyResetToken) {
                        guard copyResetToken > 0 else { return }
                        try? await Task.sleep(nanoseconds: 1_500_000_000)
                        guard !Task.isCancelled else { return }
                        summaryCopied = false
                    }
                Divider()
                halSection
                costTickSections
                Divider()
                bitExactSection
                Divider()
                tapTraceSection
                Divider()
                loggingSection(session: session)
                Divider()
                tapProbeSection(session: session)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
        .alert("0 dBFS — turn the amp down", isPresented: $showBitExactWarning) {
            Button("Cancel", role: .cancel) {}
            Button("Play \(diagnostics.bitExactDiagnosticDepth.rawValue)-bit \(diagnostics.bitExactDiagnosticStereo.bitTestLabel)", role: .destructive) {
                Task { await session.beginBitExactDiagnostic() }
            }
        } message: {
            Text("Pause Music first — Stop restores Source packing and a playing track comes back abruptly. \(BitExactListenSafety.confirm) Up to 30 seconds.")
        }
        .alert("0 dBFS — turn the amp down", isPresented: $showBitExactWAVWarning) {
            Button("Cancel", role: .cancel) {
                pendingBitExactWAV = nil
            }
            Button("Play WAV", role: .destructive) {
                guard let url = pendingBitExactWAV else { return }
                pendingBitExactWAV = nil
                Task { await diagnostics.beginBitExactWAVDiagnostic(url: url) }
            }
        } message: {
            Text(
                pendingBitExactWAV.map {
                    "Pause Music first — the track returns when this ends. “\($0.lastPathComponent)”. \(BitExactListenSafety.confirm) Look at the DAC for Bit Test Passed. Stop when it locks (2 min cap)."
                } ?? "Pause Music. \(BitExactListenSafety.confirm)"
            )
        }
    }

    private var diagnosticsActionBar: some View {
        HStack(spacing: 8) {
            Text("Live audio health, timing budget, bit-exact verification, and event trace")
                .font(.caption2)
                .foregroundStyle(.secondary)
                .lineLimit(1)
            Spacer(minLength: 8)
            Button {
                session.resetDiagnosticsPeaks()
            } label: {
                Label("Reset Peaks", systemImage: "arrow.counterclockwise")
            }
            .controlSize(.small)
            .buttonStyle(.bordered)
            .infoHover(
                "Reset session max timings, peak CPU percentages, and overload counters without interrupting playback.",
                title: "Reset Peaks"
            )
            Button {
                copyDiagnosticsSummary()
            } label: {
                Label {
                    ReservedWidthText(summaryCopied ? "Copied" : "Copy Summary", reserving: ["Copy Summary", "Copied"])
                } icon: {
                    Image(systemName: summaryCopied ? "checkmark" : "doc.on.doc")
                }
            }
            .controlSize(.small)
            .buttonStyle(.bordered)
            .infoHover(
                OutputSinkChrome.diagnosticsSummaryCopyHelp,
                title: "Copy Summary"
            )
        }
    }

    private func copyDiagnosticsSummary() {
        let report = DiagnosticsSummaryReport.build(session: session)
        QuantapPasteboard.copy(report)
        summaryCopied = true
        copyResetToken &+= 1
    }

    private func diagnosticSettingBinding<T>(
        _ keyPath: ReferenceWritableKeyPath<SessionDiagnosticsModel, T>
    ) -> Binding<T> {
        Binding(
            get: { diagnostics[keyPath: keyPath] },
            set: {
                diagnostics[keyPath: keyPath] = $0
                if !diagnostics.bitExactDiagnosticActive {
                    diagnostics.bitExactDiagnosticSource = nil
                }
            }
        )
    }

    var headerBadge: String? {
        session.telemetry.diagnosticsHeaderBadge?.label
    }

    var headerBadgeHelp: String? {
        session.telemetry.diagnosticsHeaderBadge?.help
    }

    var halSection: some View {
        diagSection(.diagCapture) {
            AudioHealthSummaryStrip(session: session)
            timingTable
        }
    }

    var timingTable: some View {
        TimingGridView()
            .infoHover(
                "Per-stage compute (µs) and share of that thread's allowed block time (%). Hover any stage row for a plain-English explanation. Delay is audio wait, not compute. Right-click to copy or reset peaks.",
                title: "Timing"
            )
    }

    @ViewBuilder var costTickSections: some View {
        Divider()
        diagSection(.diagChrome) {
            UISpectrumMetricsGrid(session: session)
        }
        .infoHover(
            "Chrome is main-thread refresh (2 Hz live, 1 Hz idle). Spectrum is the 120 Hz FFT pump. VU is the meter paint: µs is compute, % is of that tick's allowed period, and delay is how late the frame is vs vsync. The one-core CPU total is under the grid.",
            title: "UI"
        )
    }

    var bitExactSection: some View {
        diagSection(.diagBitExact, spacing: 8) {
            Text(BitExactDiagnosticsChrome.heading(showsDAC: session.showsDAC))
                .font(.caption2)
                .foregroundStyle(.tertiary)
            if let caption = BitExactDiagnosticsChrome.pathCaption(showsDAC: session.showsDAC) {
                Text(caption)
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
            }
            Text("0 dBFS — turn the amp off or very low; unplug headphones")
                .font(.caption2)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
            let banner = BitExactMusicBanner.banner(
                active: diagnostics.bitExactDiagnosticActive,
                ingestOn: session.isStreaming,
                musicPlaying: session.music.musicPlaying
            )
            if let banner {
                Text(banner.text)
                    .font(.caption2)
                    .foregroundStyle(banner.urgent ? Color.orange : Color.secondary)
                    .fixedSize(horizontal: false, vertical: true)
            }
            HStack(spacing: 10) {
                Picker("Depth", selection: diagnosticSettingBinding(\.bitExactDiagnosticDepth)) {
                    Text("16-bit").tag(SyntheticBitDepth.int16)
                    Text("24-bit").tag(SyntheticBitDepth.int24)
                }
                .pickerStyle(.segmented)
                .frame(maxWidth: 200)
                .disabled(diagnostics.bitExactDiagnosticActive)
                .infoHover("Quantap walking-bit / PRBS width. Play RME WAV uses the file. 32-bit is not offered — float Source path cannot carry true int32.", title: "Depth")
                Picker("Stereo", selection: diagnosticSettingBinding(\.bitExactDiagnosticStereo)) {
                    Text("L=R").tag(SyntheticStereoMode.identical)
                    Text("L≠R").tag(SyntheticStereoMode.decorrelated)
                }
                .pickerStyle(.segmented)
                .frame(maxWidth: 140)
                .disabled(diagnostics.bitExactDiagnosticActive)
                .infoHover("L=R is the classic listen. L≠R catches mono fold and channel swap. RME WAV uses the file’s channels.", title: "Stereo")
            }
            bitExactPlayControls
            if !diagnostics.bitExactDiagnosticActive, !session.bitExactPlayEnabled {
                HStack(spacing: 6) {
                    Image(systemName: "info.circle")
                        .font(.caption2)
                        .foregroundStyle(.orange)
                    Text(session.bitExactPlayDisabledReason)
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            HStack(alignment: .firstTextBaseline, spacing: 10) {
                Text("For Music")
                    .font(.caption2)
                    .foregroundStyle(.tertiary)
                Button("Save Quantap WAV…") {
                    saveQuantapWAV()
                }
                .font(.caption)
                .disabled(diagnostics.bitExactDiagnosticActive)
                .infoHover("Write Quantap’s PRBS as a WAV. Play it from Music to test decode→Source. Not an RME Bit Test file. Full-scale 0 dBFS — amp or headphones off or very low.", title: "Save Quantap WAV")
                Text("Play that file in Music to test decode→Source")
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
            DiagnosticsLiveTickRow(
                monospaced: false,
                lines: 2,
                minHeight: 32,
                alignment: .leading,
                warning: { session.bitExactDiagnosticPathWarning },
                text: { session.bitExactDiagnosticHeaderLine }
            )
            DiagnosticsLiveTickRow(
                monospaced: true,
                lines: 1,
                minHeight: 16,
                alignment: .leading,
                warning: { session.bitExactDiagnosticPathWarning },
                text: { session.bitExactDiagnosticChainLine },
                hoverTitle: "DAC chain",
                hoverText: "Same Packed / AUHAL / Device words as the DAC card. This is what Play sends."
            )
            bitExactHopTable
            if !diagnostics.bitExactDiagnosticActive, !diagnostics.bitExactDiagnosticLastResult.isEmpty {
                Text(diagnostics.bitExactDiagnosticLastResult)
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                    .textSelection(.enabled)
            }
        }
    }

    private var bitExactPlayControls: some View {
        HStack(spacing: 10) {
            if diagnostics.bitExactDiagnosticActive {
                Button("Stop") {
                    Task { await session.endBitExactDiagnostic(rebuildPipe: true, reason: "user") }
                }
                .controlSize(.small)
                .buttonStyle(.borderedProminent)
                .tint(.red)
                .infoHover("Restore DSP, PEQ, Always-24, and volume. Pause Music first if it is playing — packing comes back on Stop.", title: "Stop")
                TimelineView(.periodic(from: .now, by: 0.5)) { _ in
                    if let ends = diagnostics.bitExactDiagnosticEndsAt {
                        let secs = max(0, Int(ceil(ends.timeIntervalSinceNow)))
                        DashboardCapsuleBadge(
                            text: "Playing · \(secs) s left",
                            color: .orange,
                            weight: .medium,
                            font: .caption.monospacedDigit(),
                            horizontalPadding: 8,
                            fillOpacity: 0.14
                        )
                    }
                }
            } else {
                bitExactPlayButton(
                    BitExactPlayChrome.playQuantapTest.label,
                    help: "Pause Music. Amp or headphones off or very low. Quantap PRBS to the Local DAC for up to 30 s. Not an RME file. Look at Quantap verdict.",
                    title: BitExactPlayChrome.playQuantapTest.label
                ) {
                    showBitExactWarning = true
                }
                bitExactPlayButton(
                    "Play RME WAV…",
                    help: "Pause Music. Amp or headphones off or very low. Your Digicheck file (16/24 stereo PCM). Loops until Stop. Look at the DAC for Bit Test Passed.",
                    title: "Play RME WAV"
                ) {
                    pickBitExactWAV()
                }
                if diagnostics.bitExactLastWAVURL != nil {
                    bitExactPlayButton(
                        diagnostics.bitExactLastWAVReplayLabel,
                        help: "Play the last Digicheck file again without the open panel.",
                        title: "Replay last WAV"
                    ) {
                        pendingBitExactWAV = diagnostics.bitExactLastWAVURL
                        showBitExactWAVWarning = true
                    }
                }
            }
        }
    }

    private func bitExactPlayButton(
        _ label: String,
        help: String,
        title: String,
        action: @escaping () -> Void
    ) -> some View {
        Button(label, action: action)
            .font(.caption)
            .disabled(!session.bitExactPlayEnabled)
            .infoHover(
                session.bitExactPlayEnabled ? help : session.bitExactPlayDisabledReason,
                title: title
            )
    }

    private var bitExactHopTable: some View {
        let hops = session.bitExactPathSnapshot.diagnosticHops()
        return VStack(alignment: .leading, spacing: 3) {
            ForEach(hops, id: \.id) { hop in
                HStack(alignment: .firstTextBaseline, spacing: 8) {
                    Circle()
                        .fill(hop.warning ? Color.orange : Color.green.opacity(0.75))
                        .frame(width: 6, height: 6)
                    Text(hop.caption)
                        .font(.caption2.weight(.semibold))
                        .frame(width: 64, alignment: .leading)
                    Text(hop.width)
                        .font(.system(size: 10, design: .monospaced))
                        .foregroundStyle(hop.warning ? Color.orange : Color.primary)
                        .frame(width: 112, alignment: .leading)
                    Text(hop.detail)
                        .font(.caption2)
                        .foregroundStyle(hop.warning ? Color.orange : Color.secondary)
                        .lineLimit(2)
                        .fixedSize(horizontal: false, vertical: true)
                    Spacer(minLength: 0)
                }
            }
        }
        .padding(.vertical, 4)
        .textSelection(.enabled)
        .infoHover(
            "Source is test vectors, not Music. Convert is the capture float. \(CaptureChrome.GridVoteHop.aliasRule) Packed is the ring. DAC Packed / AUHAL / Device is what the chip receives.",
            title: "Bit tests hops"
        )
    }

    func pickBitExactWAV() {
        QuantapFilePanel.openFile(
            allowedContentTypes: [.wav],
            message: "Choose an RME Digicheck Bit Test WAV (16- or 24-bit stereo PCM). Quantap does not ship these files.",
            prompt: "Choose",
            configure: { applyBitExactWAVDirectory($0) }
        ) { url in
            pendingBitExactWAV = url
            showBitExactWAVWarning = true
        }
    }
}
