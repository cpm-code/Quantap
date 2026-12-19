import AppKit
import SwiftUI

struct MenuBarPopoverView: View {
    var session: StreamSession
    var onOpenMainWindow: () -> Void
    @Environment(\.captureChromeModel) private var captureModel
    @Environment(\.volumeController) private var volumeController
    @Environment(\.outputController) private var outputController

    var body: some View {
        let vol = volumeController ?? session.volume
        let out = outputController ?? session.output
        let capture = captureModel ?? session.captureModel
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Text("Quantap")
                    .font(.headline)
                Spacer()
            }
            compactSignalSummary(snapshot: capture.signalPathChrome)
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
                    Task {
                        if session.isStreaming {
                            await out.stopStreaming()
                        } else {
                            await out.startStreaming()
                        }
                    }
                } label: {
                    Label(
                        session.isStreaming ? "Stop" : "Start",
                        systemImage: session.isStreaming ? DashboardSymbol.stop : DashboardSymbol.start
                    )
                    .frame(maxWidth: .infinity)
                }
                .buttonStyle(.borderedProminent)
                .tint(session.isStreaming ? .red : .accentColor)
                .disabled(!session.isStreaming && !out.canStartTap)
                .infoHover(session.isStreaming ? "Stop Listen (⌘↩)" : "Start Listen (⌘↩)")

                let panicMuted = (session.showsDAC && vol.outputMuted) || (session.showsRemoteRendererVolume && vol.remoteRendererMuted)
                Button {
                    vol.triggerPanicMute()
                } label: {
                    Image(systemName: panicMuted ? "speaker.slash.fill" : "speaker.slash")
                }
                .buttonStyle(.bordered)
                .tint(panicMuted ? .red : .secondary)
                .disabled(!session.showsVolumeControls)
                .infoHover("Panic Mute (⌘.)")
                .accessibilityLabel("Panic Mute")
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
        let summary = hops.isEmpty ? "Idle" : hops.map(\.label).joined(separator: " · ")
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
}
