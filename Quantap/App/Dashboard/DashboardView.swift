import AppKit
import CoreAudio
import Observation
import QuartzCore
import SwiftUI

@MainActor
@Observable
final class DashboardChromeState {
    private let settings: AppSettingsStore

    var panelOrder: [DashboardPanelID] {
        settings.panelOrder
    }

    init(settings: AppSettingsStore = .shared) {
        self.settings = settings
    }

    func apply(_ id: DashboardPanelID, _ action: DashboardPanelMove) {
        settings.applyPanelMove(id, action)
    }

    func drop(sourceRaw: String?, onto target: DashboardPanelID) {
        settings.dropPanel(sourceRaw: sourceRaw, onto: target)
    }

    func reset() {
        settings.resetPanelOrder()
    }
}

struct DashboardView: View {
    var session: StreamSession
    @State private var chrome = DashboardChromeState()

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 16) {
                DashboardHeader(session: session)
                StageStatusView(session: session)
                DashboardPanelStack(session: session, chrome: chrome)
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
    var chrome: DashboardChromeState
    @State private var dropTarget: DashboardPanelID?

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            ForEach(chrome.panelOrder, id: \.self) { id in
                panel(id)
                    .overlay(
                        RoundedRectangle(cornerRadius: QuantapChrome.Radius.panel, style: .continuous)
                            .stroke(Color.accentColor, lineWidth: dropTarget == id ? 2 : 0)
                            .allowsHitTesting(false)
                    )
                    .dropDestination(for: String.self) { items, _ in
                        dropTarget = nil
                        chrome.drop(sourceRaw: items.first, onto: id)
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
            canMove: { [order = chrome.panelOrder] id, action in
                DashboardPanelOrder.canMove(order, id: id, action: action)
            },
            move: { id, action in
                Task { @MainActor in chrome.apply(id, action) }
            },
            reset: {
                Task { @MainActor in chrome.reset() }
            }
        ))
    }

    @ViewBuilder
    private func panel(_ id: DashboardPanelID) -> some View {
        if let top = DashboardTopLevelPanelID(panelID: id) {
            switch top {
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
                if let note = DashboardStatusBadge.label(session.captureModel.status) {
                    statusBadge(note)
                }
                SetupHeaderButton(session: session, openWindow: openWindow)
                ListenHeaderButton(session: session)
                Button {
                    session.devices.refreshAudioDevices()
                } label: {
                    Label("Refresh devices", systemImage: DashboardSymbol.refreshDevices)
                        .labelStyle(.iconOnly)
                }
                .controlSize(DashboardChrome.headerControlSize)
                .infoHover("Refresh speakers, DACs, and loopback devices (⌘R).", title: "Refresh devices")
                .accessibilityLabel("Refresh audio devices")
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, DashboardHeaderLayout.closedVerticalPadding)
        .frame(maxWidth: .infinity, alignment: .center)
        .background {
            QuantapChromeFill(cornerRadius: QuantapChrome.Radius.panel)
        }
        .textSelection(.enabled)
        .onAppear { session.latchFirstRunChecklistIfComplete() }
        .onChange(of: session.isStreaming) { _, _ in
            session.latchFirstRunChecklistIfComplete()
        }
    }

    private var captureRow: some View {
        HStack(alignment: .center, spacing: 12) {
            HStack(alignment: .center, spacing: 6) {
                DashboardIcon(name: DashboardSymbol.loopback, size: 16)
                Picker("Loopback", selection: .mainActor(
                    get: { session.devices.selectedLoopbackID },
                    set: { session.devices.setSelectedLoopback($0) }
                )) {
                    if session.devices.loopbackDevices.isEmpty {
                        Text("No loopback — install a 2-channel loopback driver").tag(AudioObjectID(0))
                    } else {
                        ForEach(session.devices.loopbackDevices) { device in
                            Text(device.name).tag(device.id)
                        }
                    }
                }
                .pickerStyle(.menu)
                .labelsHidden()
                .fixedSize(horizontal: true, vertical: false)
            }
            .fixedSize(horizontal: true, vertical: false)
            .infoHover(sourceCaption, title: "Loopback")
            .accessibilityLabel("Loopback")
        }
    }

    private var sourceCaption: String {
        if session.devices.loopbackDevices.isEmpty {
            return "Install a 2-channel loopback driver. Music must play into that device as System Default."
        }
        if !session.devices.systemOutputIsLoopback {
            return "Set \(session.devices.loopbackDeviceName) as System Default in System Settings → Sound → Output so Music routes into Quantap."
        }
        return "\(session.devices.loopbackDeviceName) is System Default. \(HALMonitorList.alertRouteCaption(deviceName: session.devices.alertOutputName)). Local DAC \(session.devices.monitorOutputName)."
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
        .infoHover(text, title: "Status")
        .accessibilityLabel(text)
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
            firstRunBadge ? "Setup, First Listen incomplete" : QuantapSetupWindow.title
        )
    }

    private func setupButtonHover(firstRunBadge: Bool) -> String {
        if firstRunBadge {
            return FirstRunChecklist.summaryLine(session.firstRunFacts)
                ?? "Open Setup (⌘,) — First Listen still open."
        }
        return "Open Setup (⌘,) — settings overview and live values."
    }
}

private struct ListenHeaderButton: View {
    var session: StreamSession

    var body: some View {
        Button {
            Task {
                if session.isStreaming {
                    await session.output.stopStreaming()
                } else {
                    await session.output.startStreaming()
                }
            }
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
        .disabled(!session.isStreaming && !session.output.canStartTap)
        .accessibilityLabel(ListenButtonTitle.title(streaming: session.isStreaming))
        .accessibilityIdentifier("quantap.listenButton")
        .infoHover(
            session.isStreaming
                ? (LiveChainBoringChecklist.listenHover(session.liveChainBoringFacts, streaming: true)
                    ?? "Stop Listen (⌘↩). Music monitoring stays up.")
                : FirstRunChecklist.listenHover(session.firstRunFacts, streaming: false)
                ?? (session.output.canStartTap
                    ? "Start Listen to the armed output (⌘↩)."
                    : "Waiting for a Local DAC or renderer."),
            title: ListenButtonTitle.title(streaming: session.isStreaming)
        )
    }
}
