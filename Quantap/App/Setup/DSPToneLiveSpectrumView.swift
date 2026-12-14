import AppKit
import SwiftUI

enum DSPToneLiveSpectrumSampler {
    struct Point: Equatable {
        let x: CGFloat
        let tapY: CGFloat?
        let toneY: CGFloat?
        let deltaDb: Double?
    }

    static let floorDb: Double = SpectrumMode.floorDb

    static func y(forDbfs db: Double, in plot: DSPTonePlot, floorDb: Double = floorDb) -> CGFloat {
        let clamped = min(max(db, floorDb), 0.0)
        let frac = (0.0 - clamped) / max(0.0 - floorDb, 1.0)
        return plot.topPad + plot.plotH * CGFloat(frac)
    }

    private static func buildColumnMap(
        binCount: Int,
        fftSize: Int,
        pixels: Int,
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        into columns: inout [Int32]
    ) {
        columns.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_trace_build_column_map(
                Int32(binCount),
                Int32(fftSize),
                Int32(pixels),
                sampleRate,
                minHz,
                maxHz,
                buf.baseAddress
            )
        }
    }

    private static func holdEdges(sampleRate: Double, maxHz: Double) -> Int32 {
        quantap_spectrum_trace_hold_edges(sampleRate, maxHz)
    }

    private static func curveSamples(
        bins: [Float],
        columns: [Int32],
        pixels: Int,
        floorDb: Double,
        outT: inout [Double],
        outDb: inout [Double],
        holdToPlotEdge: Int32
    ) -> Int {
        bins.withUnsafeBufferPointer { binBuf in
            columns.withUnsafeBufferPointer { colBuf in
                outT.withUnsafeMutableBufferPointer { tBuf in
                    outDb.withUnsafeMutableBufferPointer { dbBuf in
                        Int(quantap_spectrum_trace_curve_samples(
                            binBuf.baseAddress,
                            colBuf.baseAddress,
                            Int32(bins.count),
                            Int32(pixels),
                            floorDb,
                            tBuf.baseAddress,
                            dbBuf.baseAddress,
                            Int32(pixels),
                            holdToPlotEdge
                        ))
                    }
                }
            }
        }
    }

    struct ColumnMapKey: Equatable {
        let binCount: Int
        let fftSize: Int
        let pixels: Int
        let sampleRate: Double
        let minHz: Double
        let maxHz: Double
    }

    final class LaneScratch {
        var key: ColumnMapKey?
        var columns: [Int32] = []
        var outT: [Double] = []
        var outDb: [Double] = []
        var byCol: [Double?] = []
    }

    final class Scratch {
        let tap = LaneScratch()
        let tone = LaneScratch()
        var points: [Point] = []
    }

    private static func traceLane(
        _ lane: SpectrumLane,
        minHz: Double,
        maxHz: Double,
        pixels: Int,
        floorDb: Double,
        scratch: LaneScratch
    ) {
        if scratch.byCol.count != pixels {
            scratch.byCol = [Double?](repeating: nil, count: pixels)
        } else {
            for idx in 0..<pixels {
                scratch.byCol[idx] = nil
            }
        }
        guard lane.db.count > 1, lane.fftSize > 0, lane.sampleRate >= StreamFormat.minRate else { return }
        let key = ColumnMapKey(
            binCount: lane.db.count,
            fftSize: lane.fftSize,
            pixels: pixels,
            sampleRate: lane.sampleRate,
            minHz: minHz,
            maxHz: maxHz
        )
        if scratch.key != key || scratch.columns.count != lane.db.count {
            if scratch.columns.count != lane.db.count {
                scratch.columns = [Int32](repeating: -1, count: lane.db.count)
            }
            buildColumnMap(
                binCount: lane.db.count,
                fftSize: lane.fftSize,
                pixels: pixels,
                sampleRate: lane.sampleRate,
                minHz: minHz,
                maxHz: maxHz,
                into: &scratch.columns
            )
            scratch.key = key
        }
        let hold = holdEdges(sampleRate: lane.sampleRate, maxHz: maxHz)
        if scratch.outT.count != pixels {
            scratch.outT = [Double](repeating: 0, count: pixels)
            scratch.outDb = [Double](repeating: 0, count: pixels)
        }
        let written = curveSamples(
            bins: lane.db,
            columns: scratch.columns,
            pixels: pixels,
            floorDb: floorDb,
            outT: &scratch.outT,
            outDb: &scratch.outDb,
            holdToPlotEdge: hold
        )
        for i in 0..<written {
            let db = scratch.outDb[i]
            guard db.isFinite else { continue }
            let col = min(max(Int((scratch.outT[i] * Double(pixels)).rounded(.down)), 0), pixels - 1)
            scratch.byCol[col] = db
        }
    }

    static func sample(
        frame: SpectrumFrame,
        plot: DSPTonePlot,
        count: Int? = nil,
        floorDb: Double = floorDb,
        into scratch: Scratch
    ) {
        scratch.points.removeAll(keepingCapacity: true)
        guard !frame.tap.db.isEmpty || !frame.tone.db.isEmpty else { return }
        let pixels = max(count ?? Int(plot.plotW.rounded(.up)), 2)
        traceLane(frame.tap, minHz: plot.minHz, maxHz: plot.maxHz, pixels: pixels, floorDb: floorDb, scratch: scratch.tap)
        traceLane(frame.tone, minHz: plot.minHz, maxHz: plot.maxHz, pixels: pixels, floorDb: floorDb, scratch: scratch.tone)
        if scratch.points.capacity < pixels {
            scratch.points.reserveCapacity(pixels)
        }
        for col in 0..<pixels {
            let x = plot.leftPad + plot.plotW * CGFloat((Double(col) + 0.5) / Double(pixels))
            let tapDb = scratch.tap.byCol[col]
            let toneDb = scratch.tone.byCol[col]
            let tapY = tapDb.map { y(forDbfs: $0, in: plot, floorDb: floorDb) }
            let toneY = toneDb.map { y(forDbfs: $0, in: plot, floorDb: floorDb) }
            let deltaDb: Double? = if let tapDb, let toneDb {
                toneDb - tapDb
            } else {
                nil
            }
            scratch.points.append(Point(x: x, tapY: tapY, toneY: toneY, deltaDb: deltaDb))
        }
    }

    static func sample(
        frame: SpectrumFrame,
        plot: DSPTonePlot,
        count: Int? = nil,
        floorDb: Double = floorDb
    ) -> [Point] {
        let scratch = Scratch()
        sample(frame: frame, plot: plot, count: count, floorDb: floorDb, into: scratch)
        return scratch.points
    }
}

struct DSPToneLiveSpectrumView: NSViewRepresentable {
    var store: SpectrumStore
    var nyquist: Double
    var active: Bool
    var opacity: Double = 0.55

    func makeNSView(context: Context) -> DSPToneLiveSpectrumNSView {
        let view = DSPToneLiveSpectrumNSView()
        view.store = store
        view.nyquist = nyquist
        view.active = active
        view.spectrumOpacity = opacity
        return view
    }

    func updateNSView(_ view: DSPToneLiveSpectrumNSView, context: Context) {
        view.store = store
        view.nyquist = nyquist
        view.active = active
        view.spectrumOpacity = opacity
    }
}

@MainActor
enum DSPToneLiveSpectrumClock {
    private static let clock = DisplayLinkViewClock<DSPToneLiveSpectrumNSView>(
        preferredHertz: {
            SpectrumPlotPaint.preferredFrameHertz(screenMaximum: $0, choice: DisplayPaintRateStore.choice)
        },
        isViewActive: \.shouldPaint,
        computePaused: { appHidden, allowsPaint, anyVisible in
            if LiveMeterClock.hasViews {
                return true
            }
            return appHidden || !allowsPaint || !anyVisible
        },
        onPauseChanged: { wasPaused, paused, views in
            guard SpectrumPlotPaint.shouldRedrawOnUnpause(wasPaused: wasPaused, paused: paused) else { return }
            for view in views where view.shouldPaint {
                view.refreshFromStore(force: true)
            }
        },
        onTick: { _, targetHostSeconds, views in
            paint(views, targetHostSeconds: targetHostSeconds)
        }
    )

    private static func paint(
        _ views: [DSPToneLiveSpectrumNSView],
        targetHostSeconds: CFTimeInterval,
        syncedHop: UInt64? = nil
    ) {
        var syncedStore = syncedHop != nil
        for view in views where view.shouldPaint {
            if !syncedStore, let store = view.store {
                syncedStore = true
                _ = store.presentTick(targetHostSeconds: targetHostSeconds)
            }
            view.refreshFromStore()
        }
    }

    static func presentAlongsideMeters(targetHostSeconds: CFTimeInterval, syncedHop: UInt64? = nil) {
        guard clock.count > 0 else { return }
        clock.withLiveViews { views in
            paint(views, targetHostSeconds: targetHostSeconds, syncedHop: syncedHop)
        }
    }

    static func add(_ view: DSPToneLiveSpectrumNSView) {
        clock.add(view)
    }

    static func remove(_ view: DSPToneLiveSpectrumNSView) {
        clock.remove(view)
    }

    static func updateRunning() {
        clock.updateRunning()
    }
}

final class DSPToneLiveSpectrumNSView: NSView {
    var store: SpectrumStore?
    var nyquist: Double = 24_000 {
        didSet {
            guard nyquist != oldValue else { return }
            needsDisplay = true
        }
    }

    var active: Bool = false {
        didSet {
            guard active != oldValue else { return }
            DSPToneLiveSpectrumClock.updateRunning()
            if active {
                refreshFromStore(force: true)
            }
        }
    }

    var spectrumOpacity: Double = 0.55 {
        didSet {
            guard spectrumOpacity != oldValue else { return }
            cachedColorAlpha = -1
            needsDisplay = true
        }
    }

    var shouldPaint: Bool {
        active && DashboardWindowVisibility.isOnScreen(window) && !isHiddenOrHasHiddenAncestor
    }

    var lastRenderedHopSeq: UInt64 {
        lastHopSeq
    }

    private var lastHopSeq: UInt64 = .max
    private var cachedFrame = SpectrumFrame.silent
    private let scratch = DSPToneLiveSpectrumSampler.Scratch()
    private var cachedColorAlpha: CGFloat = -1
    private var tapFillCG: CGColor = NSColor.clear.cgColor
    private var tapStrokeCG: CGColor = NSColor.clear.cgColor
    private var toneStrokeCG: CGColor = NSColor.clear.cgColor
    private var boostFillCG: CGColor = NSColor.clear.cgColor
    private var cutFillCG: CGColor = NSColor.clear.cgColor

    private func ensureColors(alpha: CGFloat) {
        guard alpha != cachedColorAlpha else { return }
        cachedColorAlpha = alpha
        let tapInk = SpectrumLegendItem.tap.swatch
        let toneInk = SpectrumLegendItem.tone.swatch
        let tapColor = NSColor(srgbRed: tapInk.r, green: tapInk.g, blue: tapInk.b, alpha: 1)
        let toneColor = NSColor(srgbRed: toneInk.r, green: toneInk.g, blue: toneInk.b, alpha: 1)
        tapFillCG = tapColor.withAlphaComponent(0.14 * alpha).cgColor
        tapStrokeCG = tapColor.withAlphaComponent(0.60 * alpha).cgColor
        toneStrokeCG = toneColor.withAlphaComponent(0.85 * alpha).cgColor
        boostFillCG = NSColor.systemGreen.withAlphaComponent(0.26 * alpha).cgColor
        cutFillCG = NSColor.systemOrange.withAlphaComponent(0.26 * alpha).cgColor
    }

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        configureLayer()
    }

    required init?(coder: NSCoder) {
        super.init(coder: coder)
        configureLayer()
    }

    private func configureLayer() {
        wantsLayer = true
        layerContentsRedrawPolicy = .onSetNeedsDisplay
        layer?.isOpaque = false
        layer?.needsDisplayOnBoundsChange = true
    }

    override var isFlipped: Bool {
        true
    }

    override var isOpaque: Bool {
        false
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        nil
    }

    override func layout() {
        super.layout()
        needsDisplay = true
    }

    override func viewWillMove(toWindow newWindow: NSWindow?) {
        if newWindow == nil {
            DSPToneLiveSpectrumClock.remove(self)
        }
        super.viewWillMove(toWindow: newWindow)
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        cachedColorAlpha = -1
        needsDisplay = true
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        if window != nil {
            DSPToneLiveSpectrumClock.add(self)
            refreshFromStore(force: true)
        }
    }

    func refreshFromStore(force: Bool = false) {
        if let store {
            let seq = store.publishedHopSeq()
            guard force || seq != lastHopSeq else { return }
            store.refreshSnapshot(&cachedFrame, laneMask: SpectrumStore.toneLiveLaneMask)
            lastHopSeq = cachedFrame.hopSeq
            needsDisplay = true
        } else if force {
            lastHopSeq = 0
            cachedFrame = .silent
            needsDisplay = true
        }
    }

    override func draw(_ dirtyRect: NSRect) {
        let maxHz = max(DSPToneBand.minHz + 1, nyquist)
        let plot = DSPTonePlot(size: bounds.size, minHz: DSPToneBand.minHz, maxHz: maxHz)
        let scale = max(1.0, window?.backingScaleFactor ?? 2.0)
        let pixels = max(2, Int((plot.plotW * scale).rounded(.up)))
        DSPToneLiveSpectrumSampler.sample(frame: cachedFrame, plot: plot, count: pixels, into: scratch)
        let points = scratch.points
        guard !points.isEmpty, let ctx = NSGraphicsContext.current?.cgContext else { return }

        ctx.saveGState()
        let clip = CGRect(x: plot.leftPad, y: plot.topPad, width: plot.plotW, height: plot.plotH)
        ctx.clip(to: clip)
        let bottomY = plot.topPad + plot.plotH
        ensureColors(alpha: CGFloat(min(max(spectrumOpacity, 0.1), 1.0)))

        drawLaneFillAndStroke(
            points: points,
            yOf: \.tapY,
            bottomY: bottomY,
            fill: tapFillCG,
            stroke: tapStrokeCG,
            lineWidth: 1.0,
            in: ctx
        )
        drawDiffFills(points: points, in: ctx)
        drawLaneFillAndStroke(
            points: points,
            yOf: \.toneY,
            bottomY: bottomY,
            fill: nil,
            stroke: toneStrokeCG,
            lineWidth: 1.15,
            in: ctx
        )
        ctx.restoreGState()
    }

    private func drawLaneFillAndStroke(
        points: [DSPToneLiveSpectrumSampler.Point],
        yOf: KeyPath<DSPToneLiveSpectrumSampler.Point, CGFloat?>,
        bottomY: CGFloat,
        fill: CGColor?,
        stroke: CGColor,
        lineWidth: CGFloat,
        in ctx: CGContext
    ) {
        let line = CGMutablePath()
        var firstPt: CGPoint?
        var lastPt: CGPoint?
        for pt in points {
            guard let y = pt[keyPath: yOf] else { continue }
            let cg = CGPoint(x: pt.x, y: y)
            if firstPt == nil {
                line.move(to: cg)
                firstPt = cg
            } else {
                line.addLine(to: cg)
            }
            lastPt = cg
        }
        guard let first = firstPt, let last = lastPt else { return }
        if let fill, let area = line.mutableCopy() {
            area.addLine(to: CGPoint(x: last.x, y: bottomY))
            area.addLine(to: CGPoint(x: first.x, y: bottomY))
            area.closeSubpath()
            ctx.setFillColor(fill)
            ctx.addPath(area)
            ctx.fillPath()
        }
        ctx.setStrokeColor(stroke)
        ctx.setLineWidth(lineWidth)
        ctx.addPath(line)
        ctx.strokePath()
    }

    private static func appendDiffRun(
        points: [DSPToneLiveSpectrumSampler.Point],
        start: Int,
        end: Int,
        into path: CGMutablePath
    ) {
        if let y0 = points[start].tapY {
            path.move(to: CGPoint(x: points[start].x, y: y0))
        }
        for idx in (start + 1)...end {
            if let y = points[idx].tapY { path.addLine(to: CGPoint(x: points[idx].x, y: y)) }
        }
        for idx in stride(from: end, through: start, by: -1) {
            if let y = points[idx].toneY { path.addLine(to: CGPoint(x: points[idx].x, y: y)) }
        }
        path.closeSubpath()
    }

    private func drawDiffFills(points: [DSPToneLiveSpectrumSampler.Point], in ctx: CGContext) {
        let boostPath = CGMutablePath()
        let cutPath = CGMutablePath()
        var hasBoost = false
        var hasCut = false
        var runSign = 0
        var runStart = 0
        for idx in 1..<points.count {
            let prev = points[idx - 1]
            let cur = points[idx]
            guard prev.tapY != nil, prev.toneY != nil, cur.tapY != nil, cur.toneY != nil else {
                if runSign != 0, idx - 1 > runStart {
                    let path = runSign > 0 ? boostPath : cutPath
                    if runSign > 0 { hasBoost = true } else { hasCut = true }
                    Self.appendDiffRun(points: points, start: runStart, end: idx - 1, into: path)
                }
                runSign = 0
                continue
            }
            let avgDelta = ((prev.deltaDb ?? 0) + (cur.deltaDb ?? 0)) * 0.5
            let sign = abs(avgDelta) > 0.1 ? (avgDelta > 0 ? 1 : -1) : 0
            if sign != runSign {
                if runSign != 0, idx - 1 > runStart {
                    let path = runSign > 0 ? boostPath : cutPath
                    if runSign > 0 { hasBoost = true } else { hasCut = true }
                    Self.appendDiffRun(points: points, start: runStart, end: idx - 1, into: path)
                }
                runSign = sign
                runStart = idx - 1
            }
        }
        let last = points.count - 1
        if runSign != 0, last > runStart {
            let path = runSign > 0 ? boostPath : cutPath
            if runSign > 0 { hasBoost = true } else { hasCut = true }
            Self.appendDiffRun(points: points, start: runStart, end: last, into: path)
        }
        if hasBoost {
            ctx.setFillColor(boostFillCG)
            ctx.addPath(boostPath)
            ctx.fillPath()
        }
        if hasCut {
            ctx.setFillColor(cutFillCG)
            ctx.addPath(cutPath)
            ctx.fillPath()
        }
    }
}
