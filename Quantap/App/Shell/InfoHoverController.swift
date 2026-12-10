import AppKit
import Darwin
import Foundation
import os
import SwiftUI

@MainActor
enum InfoHover {
    static let delay: TimeInterval = 0.35
    static let maxWidth: CGFloat = 280

    static var mayPresent: Bool {
        LiveScroll.allowsPaint
    }

    static let controller = InfoHoverController()

    static func schedule(title: String?, text: String, from view: NSView) {
        controller.schedule(title: title, text: text, from: view)
    }

    static func hide(from view: NSView? = nil) {
        controller.hide(from: view)
    }

    static func stop() {
        controller.stop()
    }

    static func updateIfShowing(title: String?, text: String, from view: NSView) {
        controller.updateIfShowing(title: title, text: text, from: view)
    }

    static var isVisible: Bool {
        controller.isVisible
    }
}

@MainActor
final class InfoHoverController {
    private var token = 0
    private weak var source: NSView?
    private var panel: InfoHoverPanel?
    private let teardownBag = DeinitTeardownBag()

    var isVisible: Bool {
        panel?.isVisible == true
    }

    func schedule(title: String?, text: String, from view: NSView) {
        start()
        let body = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !body.isEmpty, LiveScroll.allowsPaint, view.window != nil else { return }
        source = view
        token += 1
        let id = token
        let nextTask = Task { @MainActor [weak self, weak view] in
            let nanos = UInt64(InfoHover.delay * 1_000_000_000)
            // Hover delay: the deadline is the event.
            try? await Task.sleep(nanoseconds: nanos)
            guard !Task.isCancelled, let self, let view, token == id, LiveScroll.allowsPaint else { return }
            present(title: title, text: body, from: view)
        }
        teardownBag.replaceTask(nextTask, forKey: "hover")
    }

    func hide(from view: NSView?) {
        if let view, source !== view { return }
        dismiss()
    }

    func stop() {
        dismiss()
        teardownBag.tearDown()
    }

    func updateIfShowing(title: String?, text: String, from view: NSView) {
        guard source === view, isVisible, LiveScroll.allowsPaint else { return }
        let body = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !body.isEmpty else {
            dismiss()
            return
        }
        guard let panel else { return }
        panel.apply(title: title, text: body)
        panel.place(from: view)
    }

    private func present(title: String?, text: String, from view: NSView) {
        guard LiveScroll.allowsPaint, view.window != nil else { return }
        let panel = panel ?? InfoHoverPanel()
        self.panel = panel
        source = view
        panel.apply(title: title, text: text)
        panel.place(from: view)
        panel.orderFront(nil)
    }

    private func dismiss() {
        token += 1
        teardownBag.cancelTask(forKey: "hover")
        source = nil
        panel?.orderOut(nil)
    }

    private func start() {
        guard !teardownBag.hasObservers else { return }
        let nc = NotificationCenter.default
        let scrollObs = nc.addObserver(forName: LiveScroll.didChange, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated {
                if !LiveScroll.allowsPaint {
                    self?.dismiss()
                }
            }
        }
        teardownBag.addObserver(scrollObs, center: nc)
        for name in [
            NSApplication.didResignActiveNotification,
            NSWindow.didResignKeyNotification,
            NSWindow.willBeginSheetNotification,
        ] {
            let obs = nc.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.dismiss() }
            }
            teardownBag.addObserver(obs, center: nc)
        }
        let monitor = NSEvent.addLocalMonitorForEvents(matching: [.leftMouseDown]) { [weak self] event in
            MainActor.assumeIsolated { self?.dismiss() }
            return event
        }
        teardownBag.setEventMonitor(monitor, forKey: "mouse")
    }
}

struct InfoHoverModifier: ViewModifier {
    var title: String?
    var text: String

    func body(content: Content) -> some View {
        content
            .accessibilityHint(text)
            .background {
                InfoHoverTracker(title: title, text: text)
                    .allowsHitTesting(false)
            }
    }
}

private struct InfoHoverTracker: NSViewRepresentable {
    var title: String?
    var text: String

    func makeNSView(context: Context) -> HoverTrackingNSView {
        let view = HoverTrackingNSView()
        view.updateHover(title: title, text: text)
        return view
    }

    func updateNSView(_ view: HoverTrackingNSView, context: Context) {
        guard view.updateHover(title: title, text: text) else { return }
        InfoHover.updateIfShowing(title: title, text: text, from: view)
    }
}

extension View {
    @ViewBuilder
    func infoHover(_ text: String, title: String? = nil) -> some View {
        if text.isEmpty {
            self
        } else {
            modifier(InfoHoverModifier(title: title, text: text))
        }
    }
}

struct HoverTrackingView: NSViewRepresentable {
    var onChange: (Bool) -> Void

    func makeNSView(context: Context) -> HoverTrackingNSView {
        let view = HoverTrackingNSView()
        view.onChange = onChange
        return view
    }

    func updateNSView(_ view: HoverTrackingNSView, context: Context) {
        view.onChange = onChange
    }
}

final class HoverTrackingNSView: NSView {
    var onChange: ((Bool) -> Void)?
    private var hoverTitle: String?
    private var hoverText: String?
    private var inside = false
    private var published: Bool?
    private var observingScroll = false

    @discardableResult
    func updateHover(title: String?, text: String) -> Bool {
        guard hoverTitle != title || hoverText != text else { return false }
        hoverTitle = title
        hoverText = text
        return true
    }

    deinit {
        NotificationCenter.default.removeObserver(self)
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        installBoundsTrackingArea(options: [.mouseEnteredAndExited, .activeInActiveApp, .inVisibleRect])
    }

    override func mouseEntered(with event: NSEvent) {
        setInside(true)
    }

    override func mouseExited(with event: NSEvent) {
        setInside(false)
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        if window == nil {
            stopObservingScroll()
            setInside(false)
        }
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        nil
    }

    @objc private func liveScrollDidChange(_ notification: Notification) {
        MainActor.assumeIsolated { publishIfIdle() }
    }

    private func startObservingScrollIfNeeded() {
        guard !observingScroll, window != nil else { return }
        observingScroll = true
        NotificationCenter.default.addObserver(self, selector: #selector(liveScrollDidChange), name: LiveScroll.didChange, object: nil)
    }

    private func stopObservingScroll() {
        guard observingScroll else { return }
        observingScroll = false
        NotificationCenter.default.removeObserver(self, name: LiveScroll.didChange, object: nil)
    }

    private func setInside(_ value: Bool) {
        guard inside != value else { return }
        inside = value
        publishIfIdle()
    }

    private func publishIfIdle() {
        guard LiveScroll.allowsPaint else {
            if published != inside { startObservingScrollIfNeeded() }
            return
        }
        stopObservingScroll()
        guard published != inside else { return }
        published = inside
        if let onChange {
            onChange(inside)
        } else if let hoverText {
            if inside {
                InfoHover.schedule(title: hoverTitle, text: hoverText, from: self)
            } else {
                InfoHover.hide(from: self)
            }
        }
    }
}

/// ConnectionManager handshake: renderer SinkProtocolInfo is the DAC cap.
enum ConnectionManager {
    static func getProtocolInfo(controlURL: URL) async throws -> RendererCapabilities {
        let xml = try await UPnPSOAP.invoke(
            controlURL: controlURL,
            service: UPnPIdentity.connectionManager,
            action: UPnPSOAPAction.getProtocolInfo,
            timeout: UPnPSOAP.protocolInfoTimeout
        )
        let sink = UPnPSOAPAction.element(xml, localName: "SinkProtocolInfo")
            ?? UPnPSOAPAction.element(xml, localName: "Sink")
            ?? ""
        return RendererCapabilities.parse(sinkProtocolInfo: UPnPSOAPAction.unescape(sink))
    }
}

typealias DMRTransportState = QuantapDMRTransportState
typealias DLNATransportStatus = QuantapDLNATransportStatus

extension QuantapDLNATransportStatus: Equatable, CaseIterable {
    public static func == (lhs: QuantapDLNATransportStatus, rhs: QuantapDLNATransportStatus) -> Bool {
        lhs.kind == rhs.kind && lhs.failedMessage == rhs.failedMessage
    }

    private var failedMessage: String {
        kind == Int32(quantapDLNATransportFailed) ? quantapBridgedFixedCString(failedMessageBuf) : ""
    }

    private static func make(_ kind: Int32) -> QuantapDLNATransportStatus {
        var status = QuantapDLNATransportStatus()
        status.kind = kind
        return status
    }

    static let idle = make(Int32(quantapDLNATransportIdle))
    static let searching = make(Int32(quantapDLNATransportSearching))
    static let selected = make(Int32(quantapDLNATransportSelected))
    static let serverOnly = make(Int32(quantapDLNATransportServerOnly))
    static let settingURI = make(Int32(quantapDLNATransportSettingURI))
    static let playing = make(Int32(quantapDLNATransportPlaying))
    static let stopped = make(Int32(quantapDLNATransportStopped))
    static let switching = make(Int32(quantapDLNATransportSwitching))
    static let noControlURL = make(Int32(quantapDLNATransportNoControlURL))

    static func failed(_ message: String) -> QuantapDLNATransportStatus {
        var status = make(Int32(quantapDLNATransportFailed))
        quantapBridgedCopyFixedCString(&status.failedMessageBuf, message)
        return status
    }

    public static var allCases: [QuantapDLNATransportStatus] {
        [
            .idle, .searching, .selected, .serverOnly, .settingURI,
            .playing, .stopped, .switching, .noControlURL, .failed(""),
        ]
    }

    var label: String {
        QuantapCString.fill(256) { buf, n in
            _ = failedMessage.withCString { quantap_dlna_transport_status_label(kind, $0, buf, n) }
        }
    }
}

extension NSView {
    func installBoundsTrackingArea(options: NSTrackingArea.Options) {
        guard trackingAreas.isEmpty else { return }
        addTrackingArea(NSTrackingArea(rect: .zero, options: options, owner: self, userInfo: nil))
    }
}
