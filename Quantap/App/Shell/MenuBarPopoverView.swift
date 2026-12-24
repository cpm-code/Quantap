import AppKit
import SwiftUI

struct MenuBarPopoverView: View {
    var session: StreamSession
    var onOpenMainWindow: () -> Void

    var body: some View {
        let vol = session.volume
        let out = session.output
        let capture = session.captureModel
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Text("Quantap")
                    .font(.headline)
                Spacer()
            }
            compactSignalSummary(snapshot: capture.signalPathChrome)
            if let status = DashboardStatusLine.presented(capture.status, facts: session.outputSinkFacts) {
                menuBarStatusLine(status)
            }
            if !session.musicCardTrackName.isEmpty {
                Text(session.musicCardTrackName)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
            if session.showsRemoteRendererVolume {
                RemoteRendererVolumeView(session: session, menuBar: true)
            }
            if session.showsDAC {
                LocalDACVolumeView(session: session, menuBar: true)
            }
            HStack(spacing: 8) {
                Button {
                    session.devices.refreshAudioDevices()
                } label: {
                    Image(systemName: DashboardSymbol.refreshDevices)
                }
                .buttonStyle(.bordered)
                .infoHover("Refresh speakers, DACs, and loopback devices (⌘R).", title: "Refresh devices")
                .accessibilityLabel("Refresh audio devices")
                if session.playbackEngine.usesDirectPlaybackToggle {
                    let control = session.playbackEngine.primaryTransportControl
                    Button {
                        session.playbackEngine.performPrimaryTransport()
                    } label: {
                        Label(control.title, systemImage: control.systemImage)
                            .frame(maxWidth: .infinity)
                    }
                    .buttonStyle(.borderedProminent)
                    .disabled(!control.isEnabled)
                    .accessibilityLabel(control.accessibilityLabel)
                } else {
                    Button {
                        out.toggleStreaming()
                    } label: {
                        Label {
                            ReservedWidthText(
                                ListenButtonTitle.title(streaming: session.isStreaming),
                                reserving: ListenButtonTitle.all
                            )
                        } icon: {
                            Image(systemName: session.isStreaming ? DashboardSymbol.stop : DashboardSymbol.start)
                        }
                        .frame(maxWidth: .infinity)
                    }
                    .buttonStyle(.borderedProminent)
                    .tint(session.isStreaming ? .red : .accentColor)
                    .disabled(!session.isStreaming && !out.isStartingStreaming && !out.canStartTap)
                    .accessibilityLabel(ListenButtonTitle.title(streaming: session.isStreaming))
                    .infoHover(
                        title: ListenButtonTitle.title(streaming: session.isStreaming),
                        accessibilityHint: ListenButtonTitle.title(streaming: session.isStreaming)
                    ) {
                        ListenButtonChrome.hover(
                            streaming: session.isStreaming,
                            canStart: out.canStartTap,
                            liveChain: session.liveChainBoringFacts,
                            firstRun: session.firstRunFacts,
                            blocked: OutputSinkChrome.startBlockedHover(facts: session.outputSinkFacts)
                        )
                    }
                }

                let panicMuted = OutputSinkChrome.panicMuteEngaged(
                    showsDAC: session.showsDAC,
                    dacMuted: vol.outputMuted,
                    showsRemoteVolume: session.showsRemoteRendererVolume,
                    remoteMuted: vol.remoteRendererMuted
                )
                Button {
                    vol.triggerPanicMute()
                } label: {
                    Image(systemName: panicMuted ? "speaker.slash.fill" : "speaker.slash")
                }
                .buttonStyle(.bordered)
                .tint(panicMuted ? .red : .secondary)
                .disabled(!BitExactChrome.panicMuteEnabled(
                    showsVolume: session.showsVolumeControls,
                    diagnosticHold: session.diagnostics.bitExactDiagnosticActive
                ))
                .infoHover(
                    PanicMuteChrome.help(
                        showsDAC: session.showsDAC,
                        showsRemote: session.showsRemoteRendererVolume
                    )
                )
                .accessibilityLabel(
                    PanicMuteChrome.menuTitle(
                        showsDAC: session.showsDAC,
                        showsRemote: session.showsRemoteRendererVolume
                    )
                )
            }
            Divider()
            HStack {
                Button("Show Quantap") {
                    onOpenMainWindow()
                }
                .buttonStyle(.borderless)
                Spacer()
                Button("Quit") {
                    NSApp.terminate(nil)
                }
                .buttonStyle(.borderless)
                .foregroundStyle(.secondary)
            }
            .font(.caption)
        }
        .padding(16)
        .frame(width: 348)
        .fixedSize(horizontal: false, vertical: true)
    }

    private func compactSignalSummary(snapshot: SignalPathSnapshot) -> some View {
        let hops = snapshot.hopsList
        let dotColor: Color = if hops.contains(where: \.isDegraded) {
            .orange
        } else if hops.contains(where: { $0.tone == Int32(quantapSignalPathToneBlue) }) {
            .blue
        } else if hops.allSatisfy(\.isGood), !hops.isEmpty {
            .green
        } else {
            .secondary
        }
        let summary = MenuBarSignalSummaryChrome.summary(
            labels: hops.map(\.label),
            destination: OutputSinkChrome.destinationLabel(session.outputSinkFacts)
        )
        return HStack(alignment: .top, spacing: 6) {
            Circle()
                .fill(dotColor)
                .frame(width: 7, height: 7)
                .padding(.top, 4)
                .accessibilityHidden(true)
            Text(summary)
                .font(.caption)
                .foregroundStyle(.secondary)
                .lineLimit(2)
                .fixedSize(horizontal: false, vertical: true)
        }
        .accessibilityElement(children: .combine)
        .accessibilityLabel("Signal Path: \(summary)")
    }

    private func menuBarStatusLine(_ status: String) -> some View {
        let color: Color = switch DashboardStatusLine.tone(status) {
        case .failure: .red
        case .attention: .orange
        case .routine: .secondary
        }
        return Text(status)
            .font(.caption)
            .foregroundStyle(color)
            .lineLimit(2)
            .fixedSize(horizontal: false, vertical: true)
            .accessibilityLabel("Status: \(status)")
    }
}
