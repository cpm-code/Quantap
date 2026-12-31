import AppKit
import SwiftUI
import UniformTypeIdentifiers

struct DiagnosticsPanel: View {
    var session: StreamSession
    @State var showBitExactWarning = false
    @State var showBitExactWAVWarning = false
    @State var pendingBitExactWAV: URL?
    @State var summaryCopied = false
    @State private var copyResetToken = 0

    private var diagnostics: SessionDiagnosticsModel {
        session.diagnostics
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
                Divider()
                pipelineSection(session: session)
                costTickSections
                Divider()
                bitExactSection
                if session.inputSource != .localFiles {
                    Divider()
                    tapTraceSection
                }
                Divider()
                loggingSection(session: session)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
        .alert("0 dBFS — turn the amp down", isPresented: $showBitExactWarning) {
            Button("Cancel", role: .cancel) {}
            Button("Play \(diagnostics.bitExactDiagnosticDepth.rawValue)-bit \(diagnostics.bitExactDiagnosticStereo.bitTestLabel)", role: .destructive) {
                Task { await session.beginBitExactDiagnostic() }
            }
        } message: {
            let pauseHint = session.inputSource == .localFiles
                ? loc("Pause Library playback first")
                : loc("Pause Music first")
            Text("\(pauseHint) — Stop restores normal packing and a playing track comes back abruptly. \(BitExactListenSafety.confirm) Up to 30 seconds.")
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
            let pauseHint = session.inputSource == .localFiles
                ? loc("Pause Library playback first")
                : loc("Pause Music first")
            Text(
                pendingBitExactWAV.map {
                    loc("\(pauseHint) — the track returns when this ends. “\($0.lastPathComponent)”. \(BitExactListenSafety.confirm) Look at the DAC for Bit Test Passed. Stop when it locks (2 min cap).")
                } ?? loc("\(pauseHint). \(BitExactListenSafety.confirm)")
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
                loc("Reset session max timings, peak CPU percentages, and overload counters without interrupting playback."),
                title: loc("Reset Peaks")
            )
            Button {
                copyDiagnosticsSummary()
            } label: {
                Label {
                    ReservedWidthText(
                        summaryCopied ? loc("Copied") : loc("Copy Summary"),
                        reserving: [loc("Copy Summary"), loc("Copied")]
                    )
                } icon: {
                    Image(systemName: summaryCopied ? "checkmark" : "doc.on.doc")
                }
            }
            .controlSize(.small)
            .buttonStyle(.bordered)
            .infoHover(
                OutputSinkChrome.diagnosticsSummaryCopyHelp,
                title: loc("Copy Summary")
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
                loc("Stage compute time (µs) and % of block budget. Hover a row for details; right-click to copy or reset peaks."),
                title: loc("Timing")
            )
    }

    @ViewBuilder var costTickSections: some View {
        Divider()
        diagSection(.diagChrome) {
            UISpectrumMetricsGrid(session: session)
        }
        .infoHover(
            loc("Main-thread UI, 120 Hz Spectrum FFT, and VU meters. Shows work time (µs), frame budget (%), and vsync delay."),
            title: loc("UI")
        )
    }

    var bitExactSection: some View {
        diagSection(.diagBitExact, spacing: 8) {
            let isDoP = session.inputSource == .localFiles && session.localLibrary.isDoPActive
            let isDecimatedDSD = session.inputSource == .localFiles && session.localLibrary.isCurrentTrackDecimatedDSD
            let isBitExactPCM = !isDoP && !isDecimatedDSD && !session.dsp.isUpsamplingEnabled
                && (!session.showsDAC || session.volume.usesHardwareVolume)
            let verdictText = if isDoP {
                loc("Path verdict: Bit-Exact DoP 1.1")
            } else if isDecimatedDSD {
                session.dsp.isUpsamplingEnabled
                    ? loc("Path verdict: Modified (DSD → PCM + DSP)")
                    : loc("Path verdict: Modified (DSD → PCM)")
            } else if isBitExactPCM {
                loc("Path verdict: Bit-Exact PCM")
            } else if !session.dsp.isUpsamplingEnabled {
                loc("Path verdict: Modified (Software volume)")
            } else {
                loc("Path verdict: Modified (DSP active)")
            }
            Text(verdictText)
                .font(.caption2.weight(.semibold))
                .foregroundStyle((isDoP || isBitExactPCM) ? Color.green : Color.secondary)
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
                musicPlaying: session.isSourcePlaying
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
                .infoHover(
                    loc("Test bit depth (16 or 24-bit). 32-bit is omitted because float32 cannot carry exact 32-bit integers."),
                    title: loc("Depth")
                )
                Picker("Stereo", selection: diagnosticSettingBinding(\.bitExactDiagnosticStereo)) {
                    Text("L=R").tag(SyntheticStereoMode.identical)
                    Text("L≠R").tag(SyntheticStereoMode.decorrelated)
                }
                .pickerStyle(.segmented)
                .frame(maxWidth: 140)
                .disabled(diagnostics.bitExactDiagnosticActive)
                .infoHover(
                    loc("L=R sends identical channels; L≠R also catches mono summing or swapped channels."),
                    title: loc("Stereo")
                )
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
            if session.inputSource != .localFiles {
                HStack(alignment: .firstTextBaseline, spacing: 10) {
                    Text("For Music")
                        .font(.caption2)
                        .foregroundStyle(.tertiary)
                    Button("Save Quantap WAV…") {
                        saveQuantapWAV()
                    }
                    .font(.caption)
                    .disabled(diagnostics.bitExactDiagnosticActive)
                    .infoHover(
                        loc("Exports Quantap’s 0 dBFS test signal as a WAV to play from Apple Music. Turn volume down or off before playing."),
                        title: loc("Save Quantap WAV")
                    )
                    Text("Play that file in Music to test decode→Source")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                }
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
                hoverTitle: loc("DAC chain"),
                hoverText: loc("Matches the DAC card's output format chain. This is the exact format sent during the test.")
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
                .infoHover(
                    loc("Restores DSP, EQ, bit-depth widening, and volume. Pause playback first so audio does not resume abruptly."),
                    title: loc("Stop")
                )
                TimelineView(.periodic(from: .now, by: 0.5)) { _ in
                    if let ends = diagnostics.bitExactDiagnosticEndsAt {
                        let secs = max(0, Int(ceil(ends.timeIntervalSinceNow)))
                        DashboardCapsuleBadge(
                            text: loc("Playing · \(secs) s left"),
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
                    help: loc("Sends a full-scale bit-exact test signal to the Local DAC (up to 30 s). Pause Music and turn volume down or off first."),
                    title: BitExactPlayChrome.playQuantapTest.label
                ) {
                    showBitExactWarning = true
                }
                bitExactPlayButton(
                    loc("Play RME WAV…"),
                    help: loc("Loops an RME DigiCheck WAV (16/24-bit stereo) until stopped. Pause Music and turn volume down or off first."),
                    title: loc("Play RME WAV")
                ) {
                    pickBitExactWAV()
                }
                if diagnostics.bitExactLastWAVURL != nil {
                    bitExactPlayButton(
                        diagnostics.bitExactLastWAVReplayLabel,
                        help: loc("Play the last DigiCheck file again without the open panel."),
                        title: loc("Replay last WAV")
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
            loc("Source sends test patterns instead of Music. Convert is the float capture stage, \(CaptureChrome.GridVoteHop.aliasRule) Packed is the output buffer, and the DAC stages show what reaches the hardware."),
            title: loc("Bit tests hops")
        )
    }

    func pickBitExactWAV() {
        QuantapFilePanel.openFile(
            allowedContentTypes: [.wav],
            message: loc("Choose an RME DigiCheck Bit Test WAV (16- or 24-bit stereo PCM). Quantap does not ship these files."),
            prompt: loc("Choose"),
            configure: { applyBitExactWAVDirectory($0) }
        ) { url in
            pendingBitExactWAV = url
            showBitExactWAVWarning = true
        }
    }
}
