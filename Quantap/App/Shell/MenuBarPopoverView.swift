import AppKit
import QuantapCore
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
            SignalPathStrip(snapshot: capture.signalPathChrome)
            if !session.musicCardTrackName.isEmpty {
                Text(session.musicCardTrackName)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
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

                Button {
                    vol.triggerPanicMute()
                } label: {
                    Image(systemName: vol.outputMuted ? "speaker.slash.fill" : "speaker.slash")
                }
                .buttonStyle(.bordered)
                .tint(vol.outputMuted ? .red : .secondary)
                .help("Panic Mute (⌘.)")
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
        .padding(14)
        .frame(width: 300)
    }
}
