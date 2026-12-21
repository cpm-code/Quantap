import AppKit
import SwiftUI

@main
struct QuantapApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var appDelegate
    @Environment(\.openWindow) private var openWindow
    @State private var session: StreamSession
    @State private var settings = AppSettingsStore.shared

    init() {
        QuantapHostCallbacksInstall.registerIfNeeded()
        QuantapSoleInstance.abortIfDuplicate()
        // Run before StreamSession.init reads stored defaults (didFinishLaunching is too late).
        SystemOutputRestore.installRecordPathOnControlLoop()
        SystemOutputRestore.restoreAfterCrash()
        _session = State(initialValue: StreamSession.hosted)
    }

    var body: some Scene {
        Window("Quantap", id: QuantapApp.dashboardWindowID) {
            DashboardView(session: session)
                .quantapSessionEnvironment(session, settings: settings)
                .onAppear {
                    appDelegate.session = session
                    VolumeArrowKeyFocus.shared.bind(session)
                }
        }
        .defaultSize(width: 1_100, height: 800)
        .commands {
            CommandGroup(replacing: .appInfo) {
                Button("About Quantap") {
                    QuantapAbout.orderFront()
                }
            }
            CommandGroup(replacing: .appSettings) {
                Button("Settings…") {
                    openWindow(id: QuantapSetupWindow.id)
                }
                .keyboardShortcut(",", modifiers: [.command])
            }
            CommandGroup(after: .windowList) {
                Button(MusicInsightWindow.title) {
                    openWindow(id: MusicInsightWindow.id)
                }
                .keyboardShortcut("n", modifiers: [.command, .shift])
            }
            ListenCommands(session: session)
        }

        Window(MusicInsightWindow.title, id: MusicInsightWindow.id) {
            TrackInsightView(session: session)
                .quantapSessionEnvironment(session, settings: settings)
        }
        .defaultSize(width: 760, height: 680)

        Window(QuantapSetupWindow.title, id: QuantapSetupWindow.id) {
            SetupView(session: session)
                .quantapSessionEnvironment(session, settings: settings)
        }
        .defaultSize(width: 560, height: 640)
    }

    static let dashboardWindowID = "dashboard"
}

private struct ListenCommands: Commands {
    var session: StreamSession

    var body: some Commands {
        CommandMenu("Listen") {
            let typing = TextEntryFocus.shared.isTyping
            let volumeWindow = VolumeArrowKeyFocus.shared.window
            let diagnosticHold = session.diagnostics.bitExactDiagnosticActive
            let volumeArrows = VolumeArrowKeyGate.binds(
                showsDAC: session.showsDAC,
                showsRemote: session.showsRemoteRendererVolume,
                remoteLoaded: session.volume.remoteRendererVolumeLoaded,
                diagnosticHold: diagnosticHold,
                window: volumeWindow
            )
            Button(session.isStreaming ? "Stop Listen" : "Start Listen") {
                session.output.toggleStreaming()
            }
            .keyboardShortcut(.return, modifiers: [.command])
            .disabled(!session.isStreaming && !session.output.isStartingStreaming && !session.output.canStartTap)
            Button(PanicMuteChrome.menuTitle(
                showsDAC: session.showsDAC,
                showsRemote: session.showsRemoteRendererVolume
            )) {
                session.volume.triggerPanicMute()
            }
            .keyboardShortcut(".", modifiers: [.command])
            .disabled(!BitExactChrome.panicMuteEnabled(
                showsVolume: session.showsVolumeControls,
                diagnosticHold: diagnosticHold
            ))
            Button("Refresh Audio Devices") {
                session.devices.refreshAudioDevices()
            }
            .keyboardShortcut("r", modifiers: [.command])
            Divider()
            Button("Interpolator \(session.dspAB.dspABHearingLabel(.interpolator))") {
                session.cycleDSPABBank(.interpolator)
            }
            .keyboardShortcut(BareKeyEquivalent.shortcut("i", typing: typing))
            .disabled(!BitExactChrome.abEnabled(
                canAB: session.dspAB.canDSPAB,
                diagnosticHold: diagnosticHold
            ))
            Button("PEQ \(session.dspAB.dspABHearingLabel(.peq))") {
                session.cycleDSPABBank(.peq)
            }
            .keyboardShortcut(BareKeyEquivalent.shortcut("p", typing: typing))
            .disabled(!BitExactChrome.abEnabled(
                canAB: session.dspAB.canToneAB,
                diagnosticHold: diagnosticHold
            ))
            Divider()
            // Up/Down nudge volume while Quantap is frontmost (text fields keep arrows).
            Button("Quieter") {
                session.volume.nudgeOutputVolume(-1)
            }
            .keyboardShortcut(
                BareKeyEquivalent.shortcut(.downArrow, enabled: volumeArrows, typing: typing)
            )
            .disabled(!BitExactChrome.volumeNudgeEnabled(
                showsDAC: session.showsDAC,
                showsRemote: session.showsRemoteRendererVolume,
                remoteLoaded: session.volume.remoteRendererVolumeLoaded,
                diagnosticHold: diagnosticHold
            ))
            Button("Louder") {
                session.volume.nudgeOutputVolume(1)
            }
            .keyboardShortcut(
                BareKeyEquivalent.shortcut(.upArrow, enabled: volumeArrows, typing: typing)
            )
            .disabled(
                !BitExactChrome.volumeNudgeEnabled(
                    showsDAC: session.showsDAC,
                    showsRemote: session.showsRemoteRendererVolume,
                    remoteLoaded: session.volume.remoteRendererVolumeLoaded,
                    diagnosticHold: diagnosticHold
                )
                    || session.volume.louderOutputNudgeBlocked
            )
            Button("Quieter 1 dB") {
                session.volume.nudgeOutputVolume(-1, coarse: true)
            }
            .keyboardShortcut(
                volumeArrows && !typing ? KeyboardShortcut(.downArrow, modifiers: [.shift]) : nil
            )
            .disabled(!BitExactChrome.volumeNudgeEnabled(
                showsDAC: session.showsDAC,
                showsRemote: session.showsRemoteRendererVolume,
                remoteLoaded: session.volume.remoteRendererVolumeLoaded,
                diagnosticHold: diagnosticHold
            ))
            Button("Louder 1 dB") {
                session.volume.nudgeOutputVolume(1, coarse: true)
            }
            .keyboardShortcut(
                volumeArrows && !typing ? KeyboardShortcut(.upArrow, modifiers: [.shift]) : nil
            )
            .disabled(
                !BitExactChrome.volumeNudgeEnabled(
                    showsDAC: session.showsDAC,
                    showsRemote: session.showsRemoteRendererVolume,
                    remoteLoaded: session.volume.remoteRendererVolumeLoaded,
                    diagnosticHold: diagnosticHold
                )
                    || session.volume.louderOutputNudgeBlocked
            )
            if ListenVolumeCommandChrome.showsRendererNudge(
                showsDAC: session.showsDAC,
                showsRemote: session.showsRemoteRendererVolume
            ) {
                Divider()
                Button("Quieter renderer") {
                    session.volume.nudgeRemoteRendererVolume(-1)
                }
                .disabled(
                    diagnosticHold
                        || !ListenVolumeCommandChrome.rendererNudgeEnabled(
                            loaded: session.volume.remoteRendererVolumeLoaded
                        )
                )
                Button("Louder renderer") {
                    session.volume.nudgeRemoteRendererVolume(1)
                }
                .disabled(
                    diagnosticHold
                        || !ListenVolumeCommandChrome.rendererLouderEnabled(
                            loaded: session.volume.remoteRendererVolumeLoaded,
                            percent: session.volume.remoteRendererVolumePercent
                        )
                )
            }
        }
    }
}
