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

    static func clearOnDetach(from view: NSView, inside: inout Bool) {
        inside = false
        hide(from: view)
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
            NSWindow.didMoveNotification,
            NSMenu.didBeginTrackingNotification,
        ] {
            let obs = nc.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.dismiss() }
            }
            teardownBag.addObserver(obs, center: nc)
        }
        let monitor = NSEvent.addLocalMonitorForEvents(
            matching: [.leftMouseDown, .rightMouseDown, .otherMouseDown, .keyDown, .scrollWheel]
        ) { [weak self] event in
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
                if !text.isEmpty {
                    InfoHoverTracker(title: title, text: text)
                        .allowsHitTesting(false)
                }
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

struct LazyInfoHoverModifier: ViewModifier {
    var title: String?
    var accessibilityHint: String
    var provider: () -> String

    func body(content: Content) -> some View {
        content
            .accessibilityHint(accessibilityHint)
            .background {
                LazyInfoHoverTracker(title: title, provider: provider)
                    .allowsHitTesting(false)
            }
    }
}

private struct LazyInfoHoverTracker: NSViewRepresentable {
    var title: String?
    var provider: () -> String

    func makeNSView(context: Context) -> HoverTrackingNSView {
        let view = HoverTrackingNSView()
        view.updateLazyHover(title: title, provider: provider)
        return view
    }

    func updateNSView(_ view: HoverTrackingNSView, context: Context) {
        view.updateLazyHover(title: title, provider: provider)
    }
}

extension View {
    func infoHover(_ text: String, title: String? = nil) -> some View {
        modifier(InfoHoverModifier(title: title, text: text))
    }

    func infoHover(
        title: String? = nil,
        accessibilityHint: String = "",
        _ provider: @escaping () -> String
    ) -> some View {
        modifier(LazyInfoHoverModifier(title: title, accessibilityHint: accessibilityHint, provider: provider))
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
    private var hoverProvider: (() -> String)?
    private var inside = false
    private var published: Bool?
    private var observingScroll = false

    @discardableResult
    func updateHover(title: String?, text: String) -> Bool {
        hoverProvider = nil
        guard hoverTitle != title || hoverText != text else { return false }
        hoverTitle = title
        hoverText = text
        return true
    }

    func updateLazyHover(title: String?, provider: @escaping () -> String) {
        hoverTitle = title
        hoverText = nil
        hoverProvider = provider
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
            InfoHover.clearOnDetach(from: self, inside: &inside)
            if published == true {
                published = false
                onChange?(false)
            }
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
        } else if let hoverProvider {
            if inside {
                let text = hoverProvider()
                if !text.isEmpty {
                    InfoHover.schedule(title: hoverTitle, text: text, from: self)
                }
            } else {
                InfoHover.hide(from: self)
            }
        } else if let hoverText {
            if inside {
                InfoHover.schedule(title: hoverTitle, text: hoverText, from: self)
            } else {
                InfoHover.hide(from: self)
            }
        }
    }
}

extension NSView {
    func installBoundsTrackingArea(options: NSTrackingArea.Options) {
        guard trackingAreas.isEmpty else { return }
        addTrackingArea(NSTrackingArea(rect: .zero, options: options, owner: self, userInfo: nil))
    }
}
