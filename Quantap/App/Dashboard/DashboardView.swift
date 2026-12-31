import AppKit
import CoreAudio
import Observation
import QuartzCore
import SwiftUI

struct DashboardView: View {
    var session: StreamSession
    @Environment(\.appSettings) private var envSettings

    private var settings: AppSettingsStore {
        envSettings ?? .shared
    }

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 16) {
                DashboardHeader(session: session)
                StageStatusView(session: session)
                DashboardPanelStack(session: session, settings: settings)
            }
            .padding(.horizontal, 20)
            .padding(.vertical, 20)
            .frame(maxWidth: .infinity, alignment: .topLeading)
            .background(DashboardFocusScrollInstaller())
        }
        .background(Color(nsColor: .windowBackgroundColor))
        .quantapChromeRoot()
        .frame(minWidth: 800, minHeight: 600)
        .onAppear {
            if !session.bringUpStarted {
                session.output.startMonitoring()
            }
        }
        .onChange(of: settings.showTestOutput) { _, next in
            AppSettingsStore.enforceTestOutputVisibility(showTestOutput: next, session: session)
        }
        .unknownDACUSBWarning(session: session)
    }
}

private struct DashboardFocusScrollInstaller: NSViewRepresentable {
    func makeNSView(context: Context) -> DashboardDocumentScrollGate {
        DashboardDocumentScrollGate()
    }

    func updateNSView(_ nsView: DashboardDocumentScrollGate, context: Context) {
        nsView.installIfNeeded()
    }
}

private final class DashboardDocumentScrollGate: NSView {
    override func scrollToVisible(_ rect: NSRect) -> Bool {
        guard DashboardFocusScroll.allowsCurrent else { return true }
        return super.scrollToVisible(rect)
    }

    func installIfNeeded() {
        guard let scroll = enclosingScrollView else { return }
        if scroll.contentView is FlippedClipView { return }
        let old = scroll.contentView
        let clip = FlippedClipView(frame: old.frame)
        clip.documentView = old.documentView
        scroll.contentView = clip
    }
}

private final class FlippedClipView: NSClipView {
    override var isFlipped: Bool {
        true
    }

    override func scrollToVisible(_ rect: NSRect) -> Bool {
        guard DashboardFocusScroll.allowsCurrent else { return true }
        return super.scrollToVisible(rect)
    }
}

private struct DashboardPanelStack: View {
    var session: StreamSession
    var settings: AppSettingsStore
    @State private var dropTarget: DashboardPanelID?

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            ForEach(settings.panelOrder, id: \.self) { id in
                panel(id)
                    .overlay(
                        RoundedRectangle(cornerRadius: QuantapChrome.Radius.panel, style: .continuous)
                            .stroke(Color.accentColor, lineWidth: dropTarget == id ? 2 : 0)
                            .allowsHitTesting(false)
                    )
                    .dropDestination(for: String.self) { items, _ in
                        dropTarget = nil
                        settings.dropPanel(sourceRaw: items.first, onto: id)
                        return true
                    } isTargeted: { targeted in
                        if targeted {
                            dropTarget = id
                        } else if dropTarget == id {
                            dropTarget = nil
                        }
                    }
            }
        }
        .frame(maxWidth: .infinity, alignment: .topLeading)
        .environment(\.dashboardPanelReorder, DashboardPanelReorder(
            canMove: { [order = settings.panelOrder] id, action in
                DashboardPanelOrder.canMove(order, id: id, action: action)
            },
            move: { id, action in
                Task { @MainActor in settings.applyPanelMove(id, action) }
            },
            reset: {
                Task { @MainActor in settings.resetPanelOrder() }
            }
        ))
    }

    @ViewBuilder
    private func panel(_ id: DashboardPanelID) -> some View {
        if let top = DashboardTopLevelPanelID(panelID: id) {
            switch top {
            case .profiles:
                ProfilesPanel(session: session)
            case .outputs:
                OutputsPanel(session: session)
            case .dsp:
                DSPSetupView(session: session)
            case .analyser:
                AnalyserPanel(session: session)
            case .diagnostics:
                DiagnosticsPanel(session: session)
            }
        }
    }
}

struct DashboardHeader: View {
    var session: StreamSession
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(alignment: .center, spacing: 8) {
                captureRow
                SignalPathStrip(snapshot: session.captureModel.signalPathChrome)
                    .frame(maxWidth: .infinity, alignment: .center)
                if let note = DashboardStatusLine.badgeLabel(
                    session.captureModel.status,
                    facts: session.outputSinkFacts
                ) {
                    statusBadge(note)
                }
                if let update = ReleaseUpdateChecker.shared.available {
                    Button {
                        NSWorkspace.shared.open(update.pageURL)
                    } label: {
                        DashboardCapsuleBadge(
                            text: loc("Update \(update.version)"),
                            color: .blue,
                            weight: .semibold,
                            font: .caption,
                            horizontalPadding: 9,
                            verticalPadding: 4,
                            fillOpacity: 0.18
                        )
                    }
                    .buttonStyle(.plain)
                    .infoHover(
                        loc("Quantap \(update.version) is available on GitHub Releases. Click to open the release page."),
                        title: loc("Update available")
                    )
                    .accessibilityLabel(loc("Update \(update.version) available"))
                }
                SetupHeaderButton(session: session, openWindow: openWindow)
                Button {
                    session.devices.refreshAudioDevices()
                } label: {
                    Label("Refresh devices", systemImage: DashboardSymbol.refreshDevices)
                        .labelStyle(.iconOnly)
                }
                .controlSize(DashboardChrome.headerControlSize)
                .infoHover(
                    loc("Refresh speakers, DACs, and loopback devices (⌘R)."),
                    title: loc("Refresh devices")
                )
                .accessibilityLabel("Refresh audio devices")
            }
            if let line = DashboardStatusLine.dashboardRoutineLine(
                session.captureModel.status,
                facts: session.outputSinkFacts
            ) {
                dashboardRoutineStatus(line)
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, DashboardHeaderLayout.closedVerticalPadding)
        .frame(maxWidth: .infinity, alignment: .center)
        .background {
            QuantapChromeFill(cornerRadius: QuantapChrome.Radius.panel)
        }
        .onAppear {
            session.latchFirstRunChecklistIfComplete()
            ReleaseUpdateChecker.shared.checkIfNeeded(isPreview: session.isPreview)
        }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
            ReleaseUpdateChecker.shared.checkIfNeeded(isPreview: session.isPreview)
        }
        .onChange(of: session.isStreaming) { _, _ in
            session.latchFirstRunChecklistIfComplete()
        }
    }

    private var captureRow: some View {
        HStack(alignment: .center, spacing: 10) {
            HStack(spacing: 4) {
                ForEach(InputSourceMode.allCases) { mode in
                    let enabled = mode.isEnabled(musicAppRunning: session.music.isMusicAppRunning)
                    let on = session.inputSource == mode && enabled
                    Button {
                        session.setInputSource(mode)
                        if mode == .localFiles {
                            openWindow(id: LocalLibraryWindow.id)
                        }
                    } label: {
                        HStack(spacing: 4) {
                            if mode == .appleMusic {
                                if let appIcon = session.music.musicAppIcon {
                                    Image(nsImage: appIcon)
                                        .resizable()
                                        .interpolation(.high)
                                        .aspectRatio(contentMode: .fit)
                                        .frame(width: 14, height: 14)
                                        .opacity(enabled ? 1 : 0.45)
                                } else {
                                    Image(systemName: mode.systemImage)
                                        .font(.system(size: 11, weight: .semibold))
                                        .symbolRenderingMode(.hierarchical)
                                        .frame(width: 14, height: 14)
                                }
                            } else {
                                Image(systemName: mode.systemImage)
                                    .font(.system(size: 11, weight: .semibold))
                                    .symbolRenderingMode(.hierarchical)
                            }
                            Text(mode.label)
                                .font(.caption.weight(.semibold))
                                .lineLimit(1)
                        }
                        .padding(.horizontal, 8)
                        .frame(height: 24)
                        .background(
                            RoundedRectangle(cornerRadius: 6)
                                .fill(on ? Color.accentColor.opacity(0.18) : Color.primary.opacity(enabled ? 0.05 : 0.03))
                        )
                        .overlay(
                            RoundedRectangle(cornerRadius: 6)
                                .strokeBorder(on ? Color.accentColor.opacity(0.4) : Color.clear, lineWidth: 1)
                        )
                        .foregroundStyle(on ? Color.accentColor : Color.secondary.opacity(enabled ? 1 : 0.45))
                    }
                    .buttonStyle(.plain)
                    .disabled(!enabled)
                    .accessibilityLabel(mode.label)
                }
            }
            .fixedSize(horizontal: true, vertical: false)
            .infoHover(
                loc("Switch between Apple Music and local files (FLAC, ALAC, WAV, AIFF, DSD). Opens Library (⌘L)."),
                title: loc("Input source")
            )

            if session.inputSource == .appleMusic {
                Picker("Loopback", selection: .mainActor(
                    get: { session.devices.selectedLoopbackID },
                    set: { session.devices.setSelectedLoopback($0) }
                )) {
                    if let placeholder = DevicePickerChrome.loopbackPlaceholder(
                        listedEmpty: session.devices.loopbackDevices.isEmpty,
                        selectedID: session.devices.selectedLoopbackID
                    ) {
                        Label(placeholder, systemImage: DashboardSymbol.loopback).tag(AudioObjectID(0))
                    }
                    ForEach(session.devices.loopbackDevices) { device in
                        Label(OutputSinkChrome.displayName(device.name), systemImage: DashboardSymbol.loopback)
                            .tag(device.id)
                    }
                    if DevicePickerChrome.keepsUnlistedSelection(
                        selectedID: session.devices.selectedLoopbackID,
                        listedIDs: session.devices.loopbackDevices.map(\.id)
                    ) {
                        Label(OutputSinkChrome.displayName(session.devices.loopbackDeviceName), systemImage: DashboardSymbol.loopback)
                            .tag(session.devices.selectedLoopbackID)
                    }
                }
                .pickerStyle(.menu)
                .labelsHidden()
                .fixedSize(horizontal: true, vertical: false)
                .disabled(!loopbackPickerEnabled)
                .infoHover(
                    LoopbackPickerChrome.help(enabled: loopbackPickerEnabled, routeCaption: sourceCaption),
                    title: loc("Loopback")
                )
                .accessibilityLabel("Loopback")
                ListenHeaderButton(session: session)
            }
        }
    }

    private var loopbackPickerEnabled: Bool {
        LoopbackPickerChrome.enabled(
            usesLoopback: session.playbackEngine.capturesFromLoopback,
            tapMinted: session.captureModel.tapTCCClientMinted,
            ioStartArmed: session.captureModel.tapIOStartArmed
        ) && !BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive)
    }

    private var sourceCaption: String {
        if session.devices.loopbackDevices.isEmpty {
            return loc("Install a 2-channel loopback driver. Music must play into that device as System Default.")
        }
        if !session.devices.systemOutputIsLoopback {
            return OutputSinkChrome.loopbackRouteCaption(loopbackName: session.devices.loopbackDeviceName)
        }
        return OutputSinkChrome.headerRouteCaption(
            loopbackName: session.devices.loopbackDeviceName,
            alertCaption: HALMonitorList.alertRouteCaption(deviceName: session.devices.alertOutputName),
            facts: session.outputSinkFacts
        )
    }

    private func statusBadge(_ text: String) -> some View {
        let failure = DashboardStatusBadge.isFailure(text)
        let color: Color = failure ? .red : .orange
        return DashboardCapsuleBadge(
            text: text,
            color: color,
            weight: .semibold,
            font: .caption,
            horizontalPadding: 10,
            verticalPadding: 5,
            fillOpacity: 0.18
        )
        .infoHover(text, title: loc("Status"))
        .accessibilityLabel(text)
    }

    private func dashboardRoutineStatus(_ text: String) -> some View {
        Text(text)
            .font(.caption)
            .foregroundStyle(.secondary)
            .lineLimit(2)
            .fixedSize(horizontal: false, vertical: true)
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(.horizontal, 10)
            .padding(.vertical, 5)
            .background(
                RoundedRectangle(cornerRadius: 7, style: .continuous)
                    .fill(.quaternary.opacity(0.35))
            )
            .overlay(
                RoundedRectangle(cornerRadius: 7, style: .continuous)
                    .strokeBorder(.separator, lineWidth: 1)
            )
            .textSelection(.enabled)
            .infoHover(text, title: loc("Status"))
            .accessibilityLabel("Status: \(text)")
    }
}

private struct SetupHeaderButton: View {
    var session: StreamSession
    var openWindow: OpenWindowAction

    var body: some View {
        let firstRunBadge = !session.firstRunChecklistDismissed && FirstRunChrome.shows(
            .headerBadge,
            facts: session.firstRunFacts,
            dismissed: false
        )
        Button {
            openWindow(id: QuantapSetupWindow.id)
        } label: {
            Label {
                Text(QuantapSetupWindow.title)
            } icon: {
                ZStack(alignment: .topTrailing) {
                    Image(systemName: DashboardSymbol.setup)
                    if firstRunBadge {
                        Circle()
                            .fill(Color.orange)
                            .frame(width: 7, height: 7)
                            .offset(x: 2, y: -2)
                            .accessibilityHidden(true)
                    }
                }
            }
            .labelStyle(.iconOnly)
        }
        .controlSize(DashboardChrome.headerControlSize)
        .infoHover(
            setupButtonHover(firstRunBadge: firstRunBadge),
            title: QuantapSetupWindow.title
        )
        .accessibilityLabel(
            firstRunBadge ? loc("Setup, First Listen incomplete") : QuantapSetupWindow.title
        )
    }

    private func setupButtonHover(firstRunBadge: Bool) -> String {
        if firstRunBadge {
            return FirstRunChecklist.summaryLine(session.firstRunFacts)
                ?? loc("Open Setup (⌘,) — First Listen still open.")
        }
        return loc("Open Setup (⌘,) — settings overview and live values.")
    }
}

private struct ListenHeaderButton: View {
    var session: StreamSession

    var body: some View {
        Button {
            session.output.toggleStreaming()
        } label: {
            Label {
                ReservedWidthText(ListenButtonTitle.title(streaming: session.isStreaming), reserving: ListenButtonTitle.all)
            } icon: {
                Image(systemName: session.isStreaming ? DashboardSymbol.stop : DashboardSymbol.start)
            }
        }
        .buttonStyle(.borderedProminent)
        .controlSize(DashboardChrome.headerControlSize)
        .tint(session.isStreaming ? .red : .accentColor)
        .disabled(!session.isStreaming && !session.output.isStartingStreaming && !session.output.canStartTap)
        .accessibilityLabel(ListenButtonTitle.title(streaming: session.isStreaming))
        .accessibilityIdentifier("quantap.listenButton")
        .infoHover(
            title: ListenButtonTitle.title(streaming: session.isStreaming),
            accessibilityHint: ListenButtonTitle.title(streaming: session.isStreaming)
        ) {
            ListenButtonChrome.hover(
                streaming: session.isStreaming,
                canStart: session.output.canStartTap,
                liveChain: session.liveChainHealthFacts,
                firstRun: session.firstRunFacts,
                blocked: OutputSinkChrome.startBlockedHover(facts: session.outputSinkFacts)
            )
        }
    }
}
