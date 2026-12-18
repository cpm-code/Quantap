import AppKit
import SwiftUI

final class SpectrumPlotNSView: NSView {
    var store: SpectrumStore?
    var mode = SpectrumMode.default
    var tall = false
    var role: SpectrumPlotRole = .spectrum {
        didSet {
            guard role != oldValue else { return }
            setAccessibilityLabel(role == .delta ? "Spectrum delta plot" : "Spectrum analyser plot")
        }
    }

    var kernel = SpectrumKernelChrome.off
    var onLockRange: ((Double, Double) -> Void)?
    var onResetZoom: (() -> Void)?
    var cursorHz: Double = 0
    var cursorDb: Double = -.infinity
    var cursorReadout = SpectrumCursorReadout.silent
    var panelExpanded = true {
        didSet {
            guard panelExpanded != oldValue else { return }
            SpectrumPlotClock.updateRunning()
            if panelExpanded { needsDisplay = true }
        }
    }

    var shouldPaint: Bool {
        SpectrumPlotPaint.shouldPaint(panelExpanded: panelExpanded, windowVisible: DashboardWindowVisibility.isOnScreen(window))
    }

    let cursorOverlay = SpectrumCursorOverlay()
    let bitFloorOverlay = SpectrumBitFloorOverlay()
    let metalTraces = SpectrumPlotMetalPresenter()
    let metalHost = MetalLayerHostView()
    var lastGPUHop: UInt64 = .max
    var chromeRevealPending = false
    var chromeRevealGeneration: UInt64 = 0
    var chromeRevealSize = CGSize.zero
    var paintedSize = CGSize.zero
    var frameSnapshot = SpectrumFrame.silent
    var paintedTapNyquist = 0.0
    var paintedOverlayNyquist = 0.0
    var hoverInside = false
    var dragStartX: CGFloat?
    var dragStartHz: Double?
    var dragCurrentX: CGFloat?

    override var isFlipped: Bool {
        true
    }

    override var isOpaque: Bool {
        false
    }

    override var intrinsicContentSize: NSSize {
        NSSize(width: NSView.noIntrinsicMetric, height: SpectrumPlotPaint.intrinsicHeight(isDelta: role == .delta, tall: tall))
    }

    override func accessibilityValue() -> Any? {
        let chrome = store?.snapshotChrome()
        if role == .delta {
            let title = chrome?.deltaTitle ?? frameSnapshot.deltaTitle
            return title.isEmpty ? "Delta inactive" : title
        }
        let tapNyquist = chrome?.tapNyquist ?? frameSnapshot.tap.nyquist
        let overlayNyquist = chrome?.overlayNyquist ?? frameSnapshot.overlayNyquist
        let hold = chrome?.hold ?? frameSnapshot.hold
        let maxNyquist = max(tapNyquist, overlayNyquist)
        guard maxNyquist > 0 else { return "Silent" }
        let nyquistKhz = String(format: "%.1f kHz", maxNyquist / 1_000.0)
        return hold ? "Active, up to \(nyquistKhz), hold on" : "Active, up to \(nyquistKhz)"
    }

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        layer?.masksToBounds = true
        layer?.isOpaque = false
        layer?.needsDisplayOnBoundsChange = true
        cursorOverlay.autoresizingMask = [.width, .height]
        bitFloorOverlay.autoresizingMask = [.width, .height]
        if SpectrumBitFloorOverlaySync.usesOwnLayer {
            bitFloorOverlay.wantsLayer = true
            bitFloorOverlay.layer?.isOpaque = false
        }
        addSubview(metalHost)
        addSubview(bitFloorOverlay)
        addSubview(cursorOverlay)
        setAccessibilityElement(true)
        setAccessibilityRole(.image)
        setAccessibilityLabel(role == .delta ? "Spectrum delta plot" : "Spectrum analyser plot")
    }

    required init?(coder: NSCoder) {
        nil
    }

    deinit {
        NotificationCenter.default.removeObserver(self)
    }

    override func viewWillMove(toWindow newWindow: NSWindow?) {
        if newWindow == nil {
            SpectrumPlotClock.remove(self)
            metalTraces.detach()
            chromeRevealSize = .zero
        }
        super.viewWillMove(toWindow: newWindow)
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        layer?.isOpaque = false
        layer?.needsDisplayOnBoundsChange = true
        cursorOverlay.layer?.isOpaque = false
        let nc = NotificationCenter.default
        nc.removeObserver(self, name: LiveScroll.didChange, object: nil)
        nc.removeObserver(self, name: NSWindow.didBecomeKeyNotification, object: nil)
        nc.removeObserver(self, name: NSWindow.didResignKeyNotification, object: nil)
        if let window {
            nc.addObserver(self, selector: #selector(liveScrollDidChange), name: LiveScroll.didChange, object: nil)
            nc.addObserver(self, selector: #selector(windowKeyChanged), name: NSWindow.didBecomeKeyNotification, object: window)
            nc.addObserver(self, selector: #selector(windowKeyChanged), name: NSWindow.didResignKeyNotification, object: window)
            SpectrumPlotClock.add(self)
            metalTraces.bind(metalHost.metalLayer)
            notePlotGeometry()
        } else {
            InfoHover.clearOnDetach(from: self, inside: &hoverInside)
        }
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        needsDisplay = true
    }

    override func viewDidChangeBackingProperties() {
        super.viewDidChangeBackingProperties()
        if window != nil {
            metalHost.syncDrawableAndBindIfNeeded { metalTraces.bind($0) }
            needsDisplay = true
            scheduleMetalTrace(force: true)
        }
    }

    @objc func windowKeyChanged(_ notification: Notification) {
        MainActor.assumeIsolated {
            needsDisplay = true
        }
    }

    func notePlotGeometry() {
        let plot = plotRect
        guard SpectrumPlotPaint.needsLayoutPaint(
            boundsWidth: Double(bounds.width),
            boundsHeight: Double(bounds.height),
            paintedWidth: Double(paintedSize.width),
            paintedHeight: Double(paintedSize.height),
            plotWidth: Double(plot.width),
            plotHeight: Double(plot.height)
        ) else { return }
        needsDisplay = true
    }

    @objc func liveScrollDidChange(_ notification: Notification) {
        MainActor.assumeIsolated {
            SpectrumPlotClock.updateRunning()
        }
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        installBoundsTrackingArea(options: [.mouseEnteredAndExited, .mouseMoved, .activeAlways, .inVisibleRect])
    }

    override func mouseEntered(with event: NSEvent) {
        hoverInside = true
        updateCursor(event)
        let deltaTitle = role == .delta ? (store?.snapshotChrome().deltaTitle ?? frameSnapshot.deltaTitle) : ""
        let title = role == .delta
            ? (deltaTitle.isEmpty ? "Δ" : deltaTitle)
            : "Spectrum"
        let text = role == .delta ? SpectrumCopy.deltaPaneHelp : SpectrumCopy.cursorHelp
        InfoHover.schedule(title: title, text: text, from: self)
    }

    override func layout() {
        super.layout()
        cursorOverlay.frame = bounds
        bitFloorOverlay.frame = bounds
        let plot = plotRect
        metalHost.frame = plot
        notePlotGeometry()
        refreshBitFloorOverlay(gridBits: frameSnapshot.sourceOutBits)
        let sizeChanged = plot.size != chromeRevealSize
        if sizeChanged {
            chromeRevealSize = plot.size
            chromeRevealPending = true
        }
        let drawableChanged = metalHost.syncDrawableAndBindIfNeeded(force: sizeChanged) { metalTraces.bind($0) }
        scheduleMetalTrace(force: drawableChanged || sizeChanged)
    }

    func revealChromeAfterPresent() {
        guard chromeRevealPending else { return }
        let generation = metalTraces.presentedGeneration
        guard generation != chromeRevealGeneration else { return }
        chromeRevealGeneration = generation
        chromeRevealPending = false
        let deferReveal = SpectrumPlotPaint.defersChromeRevealAfterPresent(metalTraces: true)
        let reveal: @Sendable () -> Void = { [weak self] in
            MainActor.assumeIsolated {
                guard let self else { return }
                self.needsDisplay = true
                self.refreshBitFloorOverlay(gridBits: self.frameSnapshot.sourceOutBits)
            }
        }
        if deferReveal {
            DispatchQueue.main.async(execute: reveal)
        } else {
            reveal()
        }
    }

    override func mouseMoved(with event: NSEvent) {
        refreshCursorFrameIfNeeded()
        updateCursor(event)
    }

    func refreshCursorFrameIfNeeded() {
        guard let store else { return }
        let hop = store.publishedHopSeq()
        guard hop != frameSnapshot.hopSeq else { return }
        store.refreshSnapshot(&frameSnapshot)
    }

    func scheduleMetalTrace(force: Bool, presentHop: UInt64? = nil) {
        guard let store else { return }
        let present = presentHop ?? store.presentTick(targetHostSeconds: 0)
        if !force, present == lastGPUHop {
            return
        }
        let chrome = store.snapshotChromeScalars()
        let chromeDSPLive = chrome.dspLive != 0
        if SpectrumPlotPaint.backgroundNeedsRedraw(
            paintedDSPLive: frameSnapshot.dspLive,
            paintedTapNyquist: paintedTapNyquist,
            paintedOverlayNyquist: paintedOverlayNyquist,
            paintedSourceOutBits: frameSnapshot.sourceOutBits,
            chromeDSPLive: chromeDSPLive,
            chromeTapNyquist: chrome.tapNyquist,
            chromeOverlayNyquist: chrome.overlayNyquist,
            chromeSourceOutBits: Int(chrome.sourceOutBits)
        ) {
            frameSnapshot.dspLive = chromeDSPLive
            frameSnapshot.tap.sampleRate = chrome.tapSampleRate
            frameSnapshot.dspPipeSampleRate = chrome.dspPipeSampleRate > 0
                ? chrome.dspPipeSampleRate
                : (chrome.overlayNyquist > chrome.tapNyquist ? chrome.overlayNyquist * 2 : 0)
            frameSnapshot.sourceOutBits = Int(chrome.sourceOutBits)
            frameSnapshot.recordingFloorDb = chrome.recordingFloorDb
            paintedTapNyquist = chrome.tapNyquist
            paintedOverlayNyquist = chrome.overlayNyquist
            needsDisplay = true
        }
        if SpectrumBitFloorOverlaySync.refreshesOutsideParentDraw(metalTraces: true) {
            frameSnapshot.recordingFloorDb = chrome.recordingFloorDb
            refreshBitFloorOverlay(gridBits: Int(chrome.sourceOutBits))
        }
        let plot = plotRect
        guard Double(plot.width) > SpectrumPlotPaint.minPlotExtent,
              Double(plot.height) > SpectrumPlotPaint.minPlotExtent else { return }
        lastGPUHop = present
        metalHost.syncDrawableAndBindIfNeeded { metalTraces.bind($0) }
        let range = mode.displayRange(tapNyquist: chrome.tapNyquist, dspNyquist: chrome.overlayNyquist)
        let scale = Double(metalHost.resolvedBackingScale)
        metalTraces.schedule(
            SpectrumGPUPresent(
                store: store,
                hop: present,
                plotWidth: Double(plot.width),
                plotHeight: Double(plot.height),
                scale: scale > 0 ? scale : 2,
                mode: mode,
                deltaPlot: role == .delta,
                fMin: range.lo,
                fMax: range.hi
            )
        )
    }

    override func mouseDown(with event: NSEvent) {
        if event.clickCount >= 2 {
            onResetZoom?()
            dragStartX = nil
            dragStartHz = nil
            dragCurrentX = nil
            cursorOverlay.setDragSelection(startX: nil, currentX: nil, plot: plotRect)
            return
        }
        let local = convert(event.locationInWindow, from: nil)
        guard plotRect.contains(local) else { return }
        dragStartX = local.x
        dragStartHz = hzAt(x: local.x)
        dragCurrentX = local.x
        cursorOverlay.setDragSelection(startX: local.x, currentX: local.x, plot: plotRect)
    }

    override func mouseDragged(with event: NSEvent) {
        updateCursor(event)
        let local = convert(event.locationInWindow, from: nil)
        if dragStartHz != nil {
            dragCurrentX = local.x
            cursorOverlay.setDragSelection(startX: dragStartX, currentX: local.x, plot: plotRect)
        }
    }

    override func mouseUp(with event: NSEvent) {
        defer {
            dragStartX = nil
            dragStartHz = nil
            dragCurrentX = nil
            cursorOverlay.setDragSelection(startX: nil, currentX: nil, plot: plotRect)
        }
        guard let startHz = dragStartHz, let startX = dragStartX else { return }
        let local = convert(event.locationInWindow, from: nil)
        guard abs(local.x - startX) > 12 else { return }
        let endHz = hzAt(x: local.x)
        let lo = min(startHz, endHz)
        let hi = max(startHz, endHz)
        guard hi > lo, hi / max(lo, 1) > 1.04 else { return }
        onLockRange?(lo, hi)
    }
}
