import AppKit
import QuartzCore
import SwiftUI

extension SpectrumPlotNSView {
    override func mouseExited(with event: NSEvent) {
        hoverInside = false
        cursorHz = 0
        cursorDb = -.infinity
        cursorReadout = .silent
        cursorOverlay.clear()
        InfoHover.hide(from: self)
    }

    var isSelectingRange: Bool {
        dragStartX != nil
    }

    var frameSnapshotBits: Int {
        frameSnapshot.sourceOutBits
    }

    func applyFrame(_ frame: SpectrumFrame, force: Bool = false) {
        if !force, frame.hopSeq == frameSnapshot.hopSeq, frame.hopSeq != 0, dragStartX == nil {
            return
        }
        frameSnapshot = frame
        needsDisplay = true
        refreshBitFloorOverlay(gridBits: frame.sourceOutBits)
    }

    func presentStagedMetalTrace() {
        metalTraces.presentStaged()
    }

    func refreshCursor(hz: Double, frame: SpectrumFrame) {
        if role == .delta {
            cursorReadout = .silent
            cursorDb = SpectrumLaneDb.interpolateDb(
                hz: hz,
                bins: frame.delta.db,
                sampleRate: frame.delta.sampleRate,
                fftSize: frame.delta.fftSize
            )
            return
        }
        cursorReadout = SpectrumCursorReadout.from(hz: hz, frame: frame)
        cursorDb = cursorReadout.tapDb
    }

    func currentRange() -> (lo: Double, hi: Double) {
        let tapN = frameSnapshot.tap.nyquist
        let dspN = frameSnapshot.overlayNyquist
        return mode.displayRange(tapNyquist: tapN, dspNyquist: dspN)
    }

    func hzAt(x: CGFloat) -> Double {
        let plot = plotRect
        let t = Double((x - plot.minX) / max(plot.width, 1))
        let range = currentRange()
        return SpectrumAxis.hz(t: t, fMin: range.lo, fMax: range.hi)
    }

    func updateCursor(_ event: NSEvent) {
        let local = convert(event.locationInWindow, from: nil)
        let plot = plotRect
        guard plot.width > 1, plot.contains(local) else { return }
        cursorHz = hzAt(x: local.x)
        refreshCursor(hz: cursorHz, frame: frameSnapshot)
        let range = currentRange()
        let label: String = if role == .delta {
            "\(SpectrumCopy.slot(SpectrumCopy.hzLabel(cursorHz), width: 5))  \(SpectrumCopy.dbSlot(cursorDb)) dB  "
                + SpectrumCopy.slot(SpectrumCopy.noteLabel(cursorHz), width: 4)
        } else {
            cursorReadout.label(
                showTone: !frameSnapshot.tone.db.isEmpty,
                showSolo: !frameSnapshot.soloDelta.db.isEmpty,
                showShaped: !frameSnapshot.shaped.db.isEmpty
            )
        }
        cursorOverlay.apply(hz: cursorHz, fMin: range.lo, fMax: max(range.hi, range.lo * 1.01), plot: plot, label: label)
    }

    var plotRect: CGRect {
        let content = SpectrumPlotPaint.plotContentRect(
            boundsWidth: Double(bounds.width),
            boundsHeight: Double(bounds.height),
            verticalInset: Double(SpectrumPlotPaint.verticalInset(isDelta: role == .delta))
        )
        return CGRect(x: content.x, y: content.y, width: content.width, height: content.height)
    }
}

@MainActor
enum SpectrumPlotClock {
    private static var lastPresentHop: UInt64?
    private static var pendingMeterVsyncSchedule: [SpectrumPlotNSView] = []
    private(set) static var sharedVsyncPresentCount = 0
    private(set) static var lastSharedVsyncTarget: CFTimeInterval = 0

    private static let clock = DisplayLinkViewClock<SpectrumPlotNSView>(
        preferredHertz: {
            SpectrumPlotPaint.preferredFrameHertz(screenMaximum: $0, choice: DisplayPaintRateStore.choice)
        },
        isViewActive: \.shouldPaint,
        computePaused: { appHidden, allowsPaint, anyVisible in
            if SpectrumPlotPaint.presentsOnMeterVsync(), LiveMeterClock.hasViews {
                return true
            }
            return SpectrumPlotPaint.linkPaused(appHidden: appHidden, allowsPaint: allowsPaint, anyPlotVisible: anyVisible)
        },
        onPauseChanged: { wasPaused, paused, plots in
            guard SpectrumPlotPaint.shouldRedrawOnUnpause(wasPaused: wasPaused, paused: paused) else { return }
            for plot in plots where plot.shouldPaint {
                plot.needsDisplay = true
                plot.scheduleMetalTrace(force: true)
            }
        },
        onTick: { _, targetHostSeconds, plots in
            present(plots, targetHostSeconds: targetHostSeconds, wrapTransaction: true)
        }
    )

    static func add(_ plot: SpectrumPlotNSView) {
        clock.add(plot)
    }

    static func remove(_ plot: SpectrumPlotNSView) {
        clock.remove(plot)
    }

    static func syncFrameRateToScreen() {
        clock.syncFrameRateToScreen()
    }

    static func updateRunning() {
        clock.updateRunning()
    }

    static func pauseLink() {
        clock.pauseLink()
    }

    /// Advances the store clock once per display refresh so all visible panes render the same timestamp.
    static func tick(targetHostSeconds: Double) {
        clock.tick(duration: 0, targetTimestamp: targetHostSeconds)
    }

    /// Presents staged traces inside the caller's vsync transaction (the meter clock).
    @discardableResult
    static func presentAlongsideMeters(targetHostSeconds: CFTimeInterval) -> UInt64? {
        guard SpectrumPlotPaint.presentsOnMeterVsync() else { return nil }
        sharedVsyncPresentCount += 1
        lastSharedVsyncTarget = targetHostSeconds
        present(clock.allViews, targetHostSeconds: targetHostSeconds, wrapTransaction: false)
        return lastPresentHop
    }

    static func scheduleAfterMeterCommit() {
        scheduleAfterPresent(pendingMeterVsyncSchedule)
        pendingMeterVsyncSchedule.removeAll(keepingCapacity: true)
    }

    private static func present(
        _ plots: [SpectrumPlotNSView],
        targetHostSeconds: CFTimeInterval,
        wrapTransaction: Bool
    ) {
        var storeSynced = false
        var syncedHop: UInt64?
        var firstVisible: SpectrumPlotNSView?
        for plot in plots where plot.shouldPaint {
            if !storeSynced {
                storeSynced = true
                syncedHop = plot.store?.presentTick(targetHostSeconds: targetHostSeconds)
                if wrapTransaction {
                    CATransaction.begin()
                    CATransaction.setDisableActions(true)
                }
            }
            if firstVisible == nil { firstVisible = plot }
            plot.presentStagedMetalTrace()
        }
        if storeSynced, wrapTransaction {
            CATransaction.commit()
        }
        if wrapTransaction {
            for plot in plots where plot.shouldPaint {
                plot.scheduleMetalTrace(force: false, presentHop: syncedHop)
                plot.revealChromeAfterPresent()
                if plot.isSelectingRange {
                    plot.needsDisplay = true
                }
            }
        } else {
            lastPresentHop = syncedHop
            pendingMeterVsyncSchedule.removeAll(keepingCapacity: true)
            if firstVisible != nil {
                for plot in plots where plot.shouldPaint {
                    pendingMeterVsyncSchedule.append(plot)
                }
            }
        }
    }

    private static func scheduleAfterPresent(_ plots: [SpectrumPlotNSView]) {
        let presentHop = lastPresentHop
        lastPresentHop = nil
        for plot in plots {
            plot.scheduleMetalTrace(force: false, presentHop: presentHop)
            plot.revealChromeAfterPresent()
            if plot.isSelectingRange {
                plot.needsDisplay = true
            }
        }
    }
}
