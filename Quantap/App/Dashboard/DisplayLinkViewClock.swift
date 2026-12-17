import AppKit
import QuartzCore

@MainActor
private final class DisplayLinkClockDriver: NSObject {
    var onVsyncWaitTick: ((_ duration: CFTimeInterval, _ targetTimestamp: CFTimeInterval) -> Void)?
    var onChromeChange: (() -> Void)?
    var onAppHide: (() -> Void)?
    var onScreenSleepChanged: ((Bool) -> Void)?

    @objc func chromeDidChange(_ notification: Notification) {
        MainActor.assumeIsolated {
            onChromeChange?()
        }
    }

    @objc func appDidHide(_ notification: Notification) {
        MainActor.assumeIsolated {
            onAppHide?()
        }
    }

    @objc func screensDidSleep(_ notification: Notification) {
        MainActor.assumeIsolated {
            onScreenSleepChanged?(true)
        }
    }

    @objc func screensDidWake(_ notification: Notification) {
        MainActor.assumeIsolated {
            onScreenSleepChanged?(false)
        }
    }
}

private func displayVsyncWaitTick(
    _ duration: Double,
    _ target: Double,
    _ context: UnsafeMutableRawPointer?
) {
    guard let context,
          let driver = CBridgeTokenRegistry.lookup(UInt(bitPattern: context), as: DisplayLinkClockDriver.self)
    else { return }
    MainActor.assumeIsolated {
        driver.onVsyncWaitTick?(duration, target)
    }
}

/// Shared display-clock coordinator for Dashboard `NSView` surfaces; uses display vsync wait because `CADisplayLink` unsyncs when inactive.
@MainActor
final class DisplayLinkViewClock<View: NSView> {
    private struct WeakBox {
        weak var value: View?
    }

    private let driver = DisplayLinkClockDriver()
    private let driverToken: UInt
    private var viewBoxes: [WeakBox] = []
    private var scratchViews: [View] = []
    private var scratchBusy = false
    private let teardownBag = DeinitTeardownBag()
    private var vsyncWait: UnsafeMutableRawPointer?
    private var clockSource = Int(quantapDisplayClockSourceNone)
    private(set) var appliedHertz: Float = 0
    private weak var host: View?
    private weak var hostWindow: NSWindow?
    private var observersInstalled = false
    private var screensAsleep = false
    private var lastTickTarget: CFTimeInterval = 0
    private let notesPresentStall: Bool

    private let preferredHertz: (Int) -> Float
    private let isViewActive: (View) -> Bool
    private let computePaused: (_ appHidden: Bool, _ allowsPaint: Bool, _ anyActive: Bool) -> Bool
    private let onResetTiming: (() -> Void)?
    private let onPauseChanged: ((_ wasPaused: Bool, _ paused: Bool, _ allViews: [View]) -> Void)?
    private let onTick: (_ duration: CFTimeInterval, _ targetTimestamp: CFTimeInterval, _ allViews: [View]) -> Void

    init(
        preferredHertz: @escaping (Int) -> Float,
        isViewActive: @escaping (View) -> Bool = { DashboardWindowVisibility.isOnScreen($0.window) },
        computePaused: @escaping (_ appHidden: Bool, _ allowsPaint: Bool, _ anyActive: Bool) -> Bool = {
            appHidden, allowsPaint, anyActive in
            SpectrumPlotPaint.linkPaused(
                appHidden: appHidden,
                allowsPaint: allowsPaint,
                anyPlotVisible: anyActive
            )
        },
        onResetTiming: (() -> Void)? = nil,
        onPauseChanged: ((_ wasPaused: Bool, _ paused: Bool, _ allViews: [View]) -> Void)? = nil,
        notesPresentStall: Bool = false,
        onTick: @escaping (_ duration: CFTimeInterval, _ targetTimestamp: CFTimeInterval, _ allViews: [View]) -> Void
    ) {
        self.preferredHertz = preferredHertz
        self.isViewActive = isViewActive
        self.computePaused = computePaused
        self.onResetTiming = onResetTiming
        self.onPauseChanged = onPauseChanged
        self.notesPresentStall = notesPresentStall
        self.onTick = onTick

        let token = CBridgeTokenRegistry.allocate()
        driverToken = token
        CBridgeTokenRegistry.bind(token, to: driver)
        teardownBag.setCustomTeardown(forKey: "driverToken", runPrevious: false) {
            CBridgeTokenRegistry.unregister(token)
        }

        driver.onVsyncWaitTick = { [weak self] duration, target in
            guard let self, vsyncWait != nil else { return }
            tick(duration: duration, targetTimestamp: target)
        }
        driver.onChromeChange = { [weak self] in
            self?.updateRunning()
        }
        driver.onAppHide = { [weak self] in
            self?.pauseLink()
        }
    }

    var count: Int {
        viewBoxes.reduce(0) { $0 + ($1.value != nil ? 1 : 0) }
    }

    var allViews: [View] {
        var result: [View] = []
        result.reserveCapacity(viewBoxes.count)
        var hasNil = false
        for box in viewBoxes {
            if let v = box.value {
                result.append(v)
            } else {
                hasNil = true
            }
        }
        if hasNil {
            viewBoxes.removeAll { $0.value == nil }
        }
        return result
    }

    func withLiveViews(_ body: ([View]) -> Void) {
        if scratchBusy {
            body(allViews)
            return
        }
        scratchBusy = true
        scratchViews.removeAll(keepingCapacity: true)
        var hasNil = false
        for box in viewBoxes {
            if let v = box.value {
                scratchViews.append(v)
            } else {
                hasNil = true
            }
        }
        if hasNil {
            viewBoxes.removeAll { $0.value == nil }
        }
        body(scratchViews)
        scratchViews.removeAll(keepingCapacity: true)
        scratchBusy = false
    }

    var currentHost: View? {
        host
    }

    var isPaused: Bool {
        vsyncWait == nil
    }

    func add(_ view: View) {
        viewBoxes.removeAll { $0.value == nil || $0.value === view }
        viewBoxes.append(WeakBox(value: view))
        if host == nil || hostWindow !== view.window {
            attach(view)
        }
        ensureObservers()
        updateRunning()
    }

    func remove(_ view: View) {
        viewBoxes.removeAll { $0.value == nil || $0.value === view }
        let remaining = allViews
        if remaining.isEmpty {
            detach()
            removeObservers()
        } else if host === view || host?.window == nil {
            detach()
            if let next = remaining.first(where: { $0.window != nil }) {
                attach(next)
            }
        }
        updateRunning()
    }

    func syncFrameRateToScreen() {
        updateRunning()
    }

    func updateRunning() {
        let currentViews = allViews
        let anyActive = currentViews.contains(where: isViewActive)
        let appHidden = (NSApp?.isHidden ?? false) || screensAsleep
        let allowsPaint = LiveScroll.allowsPaint
        let paused = computePaused(appHidden, allowsPaint, anyActive)
        let wasPaused = isPaused
        let stopReason = SpectrumPlotPaint.displayClockStopReason(appHidden: appHidden, allowsPaint: allowsPaint, onScreen: anyActive)
        applyClockSource(paused: paused, onScreen: anyActive, stopReason: stopReason)
        onPauseChanged?(wasPaused, paused, currentViews)
    }

    func pauseLink() {
        stopVsyncWait()
    }

    func tick(duration: CFTimeInterval, targetTimestamp: CFTimeInterval) {
        guard LiveScroll.allowsPaint else { return }
        withLiveViews { shown in
            let started = CACurrentMediaTime()
            onTick(duration, targetTimestamp, shown)
            if notesPresentStall {
                let work = CACurrentMediaTime() - started
                let hz = appliedHertz > 0 ? Double(appliedHertz) : currentPreferredHertz()
                let interval = (lastTickTarget > 0 && targetTimestamp > lastTickTarget)
                    ? targetTimestamp - lastTickTarget : 0
                MeterPresentHealthMonitor.shared.record(
                    workSeconds: work, intervalSeconds: interval, preferredHertz: hz
                )
                SpectrumPlotPaint.notePresentStall(
                    previousTarget: lastTickTarget,
                    target: targetTimestamp,
                    workSeconds: work,
                    preferredHertz: hz,
                    viewCount: shown.count,
                    nowSeconds: CACurrentMediaTime()
                )
                if targetTimestamp > 0 { lastTickTarget = targetTimestamp }
            }
        }
    }

    private func currentPreferredHertz() -> Double {
        let screenMax = host?.window?.screen?.maximumFramesPerSecond
            ?? hostWindow?.screen?.maximumFramesPerSecond
            ?? 60
        return Double(preferredHertz(screenMax))
    }

    private func applyClockSource(paused: Bool, onScreen: Bool, stopReason: Int) {
        let hz = currentPreferredHertz()
        let next: Int = if paused {
            Int(quantapDisplayClockSourceNone)
        } else {
            SpectrumPlotPaint.displayClockSource(onScreen: onScreen)
        }
        SpectrumPlotPaint.noteDisplayClockSourceChange(previous: clockSource, next: next, preferredHertz: hz, stopReason: stopReason)
        clockSource = next
        if next == Int(quantapDisplayClockSourceVsyncWait) {
            startVsyncWait(preferredHertz: hz)
        } else {
            stopVsyncWait()
        }
    }

    private func startVsyncWait(preferredHertz: Double) {
        let hz = SpectrumPlotPaint.displayLinkFallbackHertz(preferredHertz: preferredHertz)
        vsyncWait = SpectrumPlotPaint.startDisplayVsyncWait(
            existing: vsyncWait,
            displayID: currentDisplayID(),
            preferredHertz: hz,
            tick: displayVsyncWaitTick,
            context: CBridgeTokenRegistry.rawContext(driverToken)
        )
        nonisolated(unsafe) let handle = vsyncWait
        teardownBag.setCustomTeardown(forKey: "vsyncWait", runPrevious: false) {
            SpectrumPlotPaint.stopDisplayVsyncWait(handle)
        }
        appliedHertz = vsyncWait != nil ? Float(hz) : 0
    }

    private static func collectMetalLayerIDs(in view: NSView, into ids: inout [ObjectIdentifier]) {
        if let metal = view.layer as? CAMetalLayer {
            ids.append(ObjectIdentifier(metal))
        }
        for sub in view.subviews {
            collectMetalLayerIDs(in: sub, into: &ids)
        }
    }

    private func stopVsyncWait() {
        let wasRunning = vsyncWait != nil
        teardownBag.setCustomTeardown(forKey: "vsyncWait", runPrevious: false, nil)
        SpectrumPlotPaint.stopDisplayVsyncWait(vsyncWait)
        vsyncWait = nil
        appliedHertz = 0
        if wasRunning {
            var layerIDs: [ObjectIdentifier] = []
            for view in allViews {
                Self.collectMetalLayerIDs(in: view, into: &layerIDs)
            }
            MetalAlphaPipeline.resetDrawableFlights(for: layerIDs)
        }
    }

    private func currentDisplayID() -> UInt32 {
        let screen = host?.window?.screen ?? hostWindow?.screen
        let number = screen?.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber
        return number?.uint32Value ?? 0
    }

    private func attach(_ view: View) {
        detach()
        guard let window = view.window else { return }
        host = view
        hostWindow = window
    }

    private func detach() {
        stopVsyncWait()
        lastTickTarget = 0
        onResetTiming?()
        host = nil
        hostWindow = nil
    }

    private func ensureObservers() {
        guard !observersInstalled else { return }
        observersInstalled = true
        let nc = NotificationCenter.default
        for name in DashboardWindowVisibility.visibilityNotifications + [
            NSWindow.didChangeScreenNotification,
            LiveScroll.didChange,
        ] {
            nc.addObserver(driver, selector: #selector(DisplayLinkClockDriver.chromeDidChange(_:)), name: name, object: nil)
        }
        nc.addObserver(
            driver,
            selector: #selector(DisplayLinkClockDriver.appDidHide(_:)),
            name: NSApplication.didHideNotification,
            object: nil
        )
        driver.onScreenSleepChanged = { [weak self] asleep in
            self?.screensAsleep = asleep
            self?.updateRunning()
        }
        let wsnc = NSWorkspace.shared.notificationCenter
        wsnc.addObserver(driver, selector: #selector(DisplayLinkClockDriver.screensDidSleep(_:)), name: NSWorkspace.screensDidSleepNotification, object: nil)
        wsnc.addObserver(driver, selector: #selector(DisplayLinkClockDriver.screensDidWake(_:)), name: NSWorkspace.screensDidWakeNotification, object: nil)
        let target = driver
        teardownBag.setCustomTeardown(forKey: "observers", runPrevious: false) {
            NotificationCenter.default.removeObserver(target)
            NSWorkspace.shared.notificationCenter.removeObserver(target)
        }
    }

    private func removeObservers() {
        guard observersInstalled else { return }
        teardownBag.setCustomTeardown(forKey: "observers", runPrevious: false, nil)
        NotificationCenter.default.removeObserver(driver)
        NSWorkspace.shared.notificationCenter.removeObserver(driver)
        screensAsleep = false
        observersInstalled = false
    }
}
