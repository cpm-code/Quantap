import AppKit
import QuartzCore
import SwiftUI

@MainActor
enum LiveMeterClock {
    private static var lastTime: CFTimeInterval = 0
    private static let clock = DisplayLinkViewClock<LiveHopMeterNSView>(
        preferredHertz: {
            VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: $0, choice: DisplayPaintRateStore.choice)
        },
        onResetTiming: { lastTime = 0 },
        notesPresentStall: true,
        onTick: { duration, target, list in
            let now = target > 0 ? target : CACurrentMediaTime()
            let dt = VUMeterGPUMesh.frameSeconds(previousTarget: lastTime, target: now, duration: duration)
            lastTime = now
            guard !list.isEmpty else { return }
            let store = list.first?.store
            let frame = store?.takeDisplayFrame() ?? .silent
            let primaryWindow = list.first?.window
            let primaryOnScreen = DashboardWindowVisibility.isOnScreen(primaryWindow)
            let isMeterVisible: (LiveHopMeterNSView) -> Bool = { meter in
                meter.window === primaryWindow ? primaryOnScreen : DashboardWindowVisibility.isOnScreen(meter.window)
            }
            let dacLive: (l: Float, r: Float)? = if let store,
                                                    list.contains(where: { $0.hop == .dac && isMeterVisible($0) }) {
                store.takeLiveDAC()
            } else {
                nil
            }
            for meter in list where isMeterVisible(meter) {
                meter.applyMeterFrame(frame, dacLive: dacLive, dt: dt, now: now)
            }
            let syncedHop = SpectrumPlotClock.presentAlongsideMeters(targetHostSeconds: now)
            FillBarClock.presentAlongsideMeters(targetHostSeconds: now)
            DSPToneLiveSpectrumClock.presentAlongsideMeters(targetHostSeconds: now, syncedHop: syncedHop)
            SpectrumPlotClock.scheduleAfterMeterCommit()
        }
    )

    static var hasViews: Bool {
        clock.count > 0
    }

    static func add(_ meter: LiveHopMeterNSView) {
        clock.add(meter)
        SpectrumPlotClock.updateRunning()
        FillBarClock.updateRunning()
        DSPToneLiveSpectrumClock.updateRunning()
    }

    static func remove(_ meter: LiveHopMeterNSView) {
        clock.remove(meter)
        SpectrumPlotClock.updateRunning()
        FillBarClock.updateRunning()
        DSPToneLiveSpectrumClock.updateRunning()
    }

    static func updateRunning() {
        clock.updateRunning()
        SpectrumPlotClock.updateRunning()
        FillBarClock.updateRunning()
        DSPToneLiveSpectrumClock.updateRunning()
    }

    static func pauseLink() {
        clock.pauseLink()
        SpectrumPlotClock.updateRunning()
        FillBarClock.updateRunning()
        DSPToneLiveSpectrumClock.updateRunning()
    }

    static func tick(duration: CFTimeInterval, targetTimestamp: CFTimeInterval = 0) {
        clock.tick(duration: duration, targetTimestamp: targetTimestamp)
    }
}

struct LiveTickText: NSViewRepresentable {
    var fontSize: CGFloat
    var monospaced: Bool
    var lines: Int
    /// Height follows the shown text (up to `lines`) instead of always `lines`.
    var fitsText = false
    var warning: () -> Bool
    var text: () -> String

    func makeNSView(context: Context) -> LiveTickTextNSView {
        let view = LiveTickTextNSView()
        apply(to: view, force: true)
        return view
    }

    func updateNSView(_ view: LiveTickTextNSView, context: Context) {
        apply(to: view, force: false)
    }

    private func apply(to view: LiveTickTextNSView, force: Bool) {
        let fontChanged = force || view.fontSize != fontSize || view.monospaced != monospaced
        let linesChanged = force || view.lines != lines
        view.fontSize = fontSize
        view.monospaced = monospaced
        view.lines = lines
        view.fitsText = fitsText
        view.warning = warning
        view.text = text
        view.applySuppression(!fitsText)
        if fontChanged { view.applyFont() }
        if linesChanged { view.applyLines() }
    }
}

private final class FixedIntrinsicTextField: NSTextField {
    var suppressIntrinsicInvalidation = false

    override func invalidateIntrinsicContentSize() {
        guard !suppressIntrinsicInvalidation else { return }
        super.invalidateIntrinsicContentSize()
    }
}

final class LiveTickTextNSView: NSView {
    var fontSize: CGFloat = 11
    var monospaced = true
    var lines = 3
    var fitsText = false
    var warning: () -> Bool = { false }
    var text: () -> String = { "" }

    private let field = FixedIntrinsicTextField(wrappingLabelWithString: "")
    private var last = ""
    private var lastWarn = false
    private var shownLines = 0

    override var intrinsicContentSize: NSSize {
        let rows = fitsText ? min(shownLines, lines) : lines
        return NSSize(width: NSView.noIntrinsicMetric, height: CGFloat(rows) * (fontSize + 4))
    }

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        configure()
    }

    required init?(coder: NSCoder) {
        super.init(coder: coder)
        configure()
    }

    private func configure() {
        field.drawsBackground = false
        field.isBezeled = false
        field.isEditable = false
        field.isSelectable = true
        field.textColor = .secondaryLabelColor
        field.maximumNumberOfLines = lines
        field.lineBreakMode = .byWordWrapping
        field.translatesAutoresizingMaskIntoConstraints = false
        field.suppressIntrinsicInvalidation = !fitsText
        addSubview(field)
        NSLayoutConstraint.activate([
            field.leadingAnchor.constraint(equalTo: leadingAnchor),
            field.trailingAnchor.constraint(equalTo: trailingAnchor),
            field.topAnchor.constraint(equalTo: topAnchor),
            field.bottomAnchor.constraint(equalTo: bottomAnchor),
        ])
        applyFont()
    }

    override func viewWillMove(toWindow newWindow: NSWindow?) {
        if newWindow == nil { LiveTickClock.remove(self) }
        super.viewWillMove(toWindow: newWindow)
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        if window != nil { LiveTickClock.add(self) }
    }

    fileprivate func applyFont() {
        field.font = monospaced ? .monospacedSystemFont(ofSize: fontSize, weight: .regular) : .systemFont(ofSize: fontSize)
    }

    fileprivate func applyLines() {
        field.maximumNumberOfLines = lines
        field.suppressIntrinsicInvalidation = !fitsText
        invalidateIntrinsicContentSize()
    }

    fileprivate func applySuppression(_ suppress: Bool) {
        field.suppressIntrinsicInvalidation = suppress
    }

    func paint() {
        guard window != nil, LiveScroll.allowsPaint, field.currentEditor() == nil else { return }
        let next = text()
        let warn = warning()
        if warn != lastWarn {
            lastWarn = warn
            field.textColor = warn ? .systemOrange : .secondaryLabelColor
        }
        guard next != last else { return }
        last = next
        field.stringValue = next
        let rows = next.isEmpty ? 0 : (1 + next.utf8.reduce(0) { $0 + ($1 == 10 ? 1 : 0) })
        if fitsText, rows != shownLines {
            shownLines = rows
            invalidateIntrinsicContentSize()
        }
    }
}

extension DashboardWindowVisibility {
    static let visibilityNotifications: [Notification.Name] = [
        NSWindow.didChangeOcclusionStateNotification,
        NSWindow.didMiniaturizeNotification,
        NSWindow.didDeminiaturizeNotification,
        NSApplication.didUnhideNotification,
        NSApplication.didBecomeActiveNotification,
        NSApplication.didResignActiveNotification,
    ]
}

@MainActor
private enum LiveTickClock {
    private static let driver = LiveTickClockDriver()
    private static let views = NSHashTable<LiveTickTextNSView>.weakObjects()
    private static var timer: Timer?
    private static var observersInstalled = false
    static var screensAsleep = false

    static func add(_ view: LiveTickTextNSView) {
        views.add(view)
        if !observersInstalled {
            observersInstalled = true
            let nc = NotificationCenter.default
            for name in DashboardWindowVisibility.visibilityNotifications + [NSApplication.didHideNotification] {
                nc.addObserver(driver, selector: #selector(LiveTickClockDriver.onVisibility), name: name, object: nil)
            }
            nc.addObserver(driver, selector: #selector(LiveTickClockDriver.onTick), name: LiveScroll.didChange, object: nil)
            let wsnc = NSWorkspace.shared.notificationCenter
            wsnc.addObserver(driver, selector: #selector(LiveTickClockDriver.onScreensSleep), name: NSWorkspace.screensDidSleepNotification, object: nil)
            wsnc.addObserver(driver, selector: #selector(LiveTickClockDriver.onScreensWake), name: NSWorkspace.screensDidWakeNotification, object: nil)
        }
        updateRunning()
        view.paint()
    }

    static func remove(_ view: LiveTickTextNSView) {
        views.remove(view)
        guard views.count == 0 else { updateRunning(); return }
        timer?.invalidate()
        timer = nil
        NotificationCenter.default.removeObserver(driver)
        NSWorkspace.shared.notificationCenter.removeObserver(driver)
        screensAsleep = false
        observersInstalled = false
    }

    static func updateRunning() {
        let visible = !NSApp.isHidden && !screensAsleep && views.allObjects.contains { DashboardWindowVisibility.isOnScreen($0.window) }
        if visible, timer == nil {
            let next = Timer(timeInterval: 0.5, target: driver, selector: #selector(LiveTickClockDriver.onTick), userInfo: nil, repeats: true)
            RunLoop.main.add(next, forMode: .default)
            timer = next
            tickAll()
        } else if !visible, let running = timer {
            running.invalidate()
            timer = nil
        }
    }

    static func tickAll() {
        guard LiveScroll.allowsPaint, !NSApp.isHidden, !screensAsleep else { return }
        for view in views.allObjects where DashboardWindowVisibility.isOnScreen(view.window) {
            view.paint()
        }
    }
}

@MainActor
private final class LiveTickClockDriver: NSObject {
    @objc func onTick(_ sender: Any?) {
        MainActor.assumeIsolated { LiveTickClock.tickAll() }
    }

    @objc func onVisibility(_ sender: Any?) {
        MainActor.assumeIsolated { LiveTickClock.updateRunning() }
    }

    @objc func onScreensSleep(_ sender: Any?) {
        MainActor.assumeIsolated {
            LiveTickClock.screensAsleep = true
            LiveTickClock.updateRunning()
        }
    }

    @objc func onScreensWake(_ sender: Any?) {
        MainActor.assumeIsolated {
            LiveTickClock.screensAsleep = false
            LiveTickClock.updateRunning()
        }
    }
}
