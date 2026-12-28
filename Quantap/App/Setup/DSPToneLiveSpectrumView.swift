import AppKit
import Metal
import QuartzCore
import SwiftUI
import Synchronization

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
        // periphery:ignore - ColumnMapKey cache key via synthesized Equatable
        let binCount: Int
        // periphery:ignore - ColumnMapKey cache key via synthesized Equatable
        let fftSize: Int
        // periphery:ignore - ColumnMapKey cache key via synthesized Equatable
        let pixels: Int
        // periphery:ignore - ColumnMapKey cache key via synthesized Equatable
        let sampleRate: Double
        // periphery:ignore - ColumnMapKey cache key via synthesized Equatable
        let minHz: Double
        // periphery:ignore - ColumnMapKey cache key via synthesized Equatable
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

private struct DSPToneLiveSpectrumColors: Equatable, Sendable {
    var tapFill: SIMD4<Float> = .zero
    var tapStroke: SIMD4<Float> = .zero
    var toneStroke: SIMD4<Float> = .zero
    var boostFill: SIMD4<Float> = .zero
    var cutFill: SIMD4<Float> = .zero

    static let clear = DSPToneLiveSpectrumColors()

    static func rgba(_ color: NSColor, alpha: CGFloat) -> SIMD4<Float> {
        let srgb = color.usingColorSpace(.sRGB) ?? color
        return SIMD4(
            Float(srgb.redComponent),
            Float(srgb.greenComponent),
            Float(srgb.blueComponent),
            Float(alpha)
        )
    }
}

private struct DSPToneLiveSpectrumPresent: Equatable, Sendable {
    var store: SpectrumStore?
    var hopSeq: UInt64
    var size: CGSize
    var scale: CGFloat
    var nyquist: Double
    var colors: DSPToneLiveSpectrumColors

    static func == (lhs: Self, rhs: Self) -> Bool {
        lhs.store === rhs.store &&
            lhs.hopSeq == rhs.hopSeq &&
            lhs.size == rhs.size &&
            lhs.scale == rhs.scale &&
            lhs.nyquist == rhs.nyquist &&
            lhs.colors == rhs.colors
    }
}

private enum DSPToneLiveSpectrumGeometry {
    private struct Workspace {
        var frame = SpectrumFrame.silent
        var scratch = DSPToneLiveSpectrumSampler.Scratch()
        var verts: [Float] = []
    }

    private static let workspace = Mutex(Workspace())

    static func build(
        _ present: DSPToneLiveSpectrumPresent,
        pool: MetalVertexPool
    ) -> (checkout: MetalVertexPool.Checkout?, vertexCount: Int, viewport: SIMD2<Float>) {
        let scale = max(1.0, present.scale)
        let viewport = SIMD2<Float>(
            Float(max(present.size.width * scale, 1)),
            Float(max(present.size.height * scale, 1))
        )
        let maxHz = max(DSPToneBand.minHz + 1, present.nyquist)
        let plot = DSPTonePlot(size: present.size, minHz: DSPToneBand.minHz, maxHz: maxHz)
        let pixels = min(max(2, Int(plot.plotW.rounded(.up))), 600)
        let result: (checkout: MetalVertexPool.Checkout?, vertexCount: Int) = workspace.withLock { ws in
            if let store = present.store {
                store.refreshSnapshot(&ws.frame, laneMask: SpectrumStore.toneLiveLaneMask)
            } else {
                ws.frame = .silent
            }
            DSPToneLiveSpectrumSampler.sample(frame: ws.frame, plot: plot, count: pixels, into: ws.scratch)
            ws.verts.removeAll(keepingCapacity: true)
            let points = ws.scratch.points
            guard !points.isEmpty else { return (nil, 0) }
            let s = Float(scale)
            let clipMinX = Float(plot.leftPad) * s
            let clipMaxX = Float(plot.leftPad + plot.plotW) * s
            let clipMinY = Float(plot.topPad) * s
            let clipMaxY = Float(plot.topPad + plot.plotH) * s
            appendArea(points: points, bottomY: clipMaxY, scale: s, clipX: clipMinX...clipMaxX, clipY: clipMinY...clipMaxY, color: present.colors.tapFill, into: &ws.verts)
            appendDiff(points: points, colors: present.colors, scale: s, clipX: clipMinX...clipMaxX, clipY: clipMinY...clipMaxY, into: &ws.verts)
            appendStroke(points: points, useTone: false, width: 1.0 * s, scale: s, clipX: clipMinX...clipMaxX, clipY: clipMinY...clipMaxY, color: present.colors.tapStroke, into: &ws.verts)
            appendStroke(points: points, useTone: true, width: 1.15 * s, scale: s, clipX: clipMinX...clipMaxX, clipY: clipMinY...clipMaxY, color: present.colors.toneStroke, into: &ws.verts)
            let vCount = ws.verts.count / 6
            guard vCount >= 3 else { return (nil, 0) }
            let bytes = ws.verts.count * MemoryLayout<Float>.stride
            guard let checkout = pool.checkout(byteCount: bytes), pool.store(ws.verts, byteCount: bytes, in: checkout) else {
                return (nil, 0)
            }
            return (checkout, vCount)
        }
        return (result.checkout, result.vertexCount, viewport)
    }

    private static func push(_ x: Float, _ y: Float, _ c: SIMD4<Float>, clipX: ClosedRange<Float>, clipY: ClosedRange<Float>, into verts: inout [Float]) {
        verts.append(min(max(x, clipX.lowerBound), clipX.upperBound))
        verts.append(min(max(y, clipY.lowerBound), clipY.upperBound))
        verts.append(c.x); verts.append(c.y); verts.append(c.z); verts.append(c.w)
    }

    private static func appendQuad(
        _ x0: Float, _ y0: Float, _ x1: Float, _ y1: Float,
        _ x2: Float, _ y2: Float, _ x3: Float, _ y3: Float,
        _ c: SIMD4<Float>, clipX: ClosedRange<Float>, clipY: ClosedRange<Float>, into verts: inout [Float]
    ) {
        push(x0, y0, c, clipX: clipX, clipY: clipY, into: &verts)
        push(x1, y1, c, clipX: clipX, clipY: clipY, into: &verts)
        push(x2, y2, c, clipX: clipX, clipY: clipY, into: &verts)
        push(x0, y0, c, clipX: clipX, clipY: clipY, into: &verts)
        push(x2, y2, c, clipX: clipX, clipY: clipY, into: &verts)
        push(x3, y3, c, clipX: clipX, clipY: clipY, into: &verts)
    }

    private static func appendArea(
        points: [DSPToneLiveSpectrumSampler.Point], bottomY: Float, scale: Float,
        clipX: ClosedRange<Float>, clipY: ClosedRange<Float>, color: SIMD4<Float>, into verts: inout [Float]
    ) {
        var prev: (x: Float, y: Float)?
        for pt in points {
            guard let y = pt.tapY else { prev = nil; continue }
            let cur = (x: Float(pt.x) * scale, y: Float(y) * scale)
            if let p = prev {
                appendQuad(p.x, p.y, cur.x, cur.y, cur.x, bottomY, p.x, bottomY, color, clipX: clipX, clipY: clipY, into: &verts)
            }
            prev = cur
        }
    }

    private static func appendDiff(
        points: [DSPToneLiveSpectrumSampler.Point], colors: DSPToneLiveSpectrumColors, scale: Float,
        clipX: ClosedRange<Float>, clipY: ClosedRange<Float>, into verts: inout [Float]
    ) {
        for idx in 1..<points.count {
            let p = points[idx - 1]
            let c = points[idx]
            guard let pyTap = p.tapY, let pyTone = p.toneY, let cyTap = c.tapY, let cyTone = c.toneY else { continue }
            let avgDelta = ((p.deltaDb ?? 0) + (c.deltaDb ?? 0)) * 0.5
            guard abs(avgDelta) > 0.1 else { continue }
            let fill = avgDelta > 0 ? colors.boostFill : colors.cutFill
            appendQuad(
                Float(p.x) * scale, Float(pyTap) * scale,
                Float(c.x) * scale, Float(cyTap) * scale,
                Float(c.x) * scale, Float(cyTone) * scale,
                Float(p.x) * scale, Float(pyTone) * scale,
                fill, clipX: clipX, clipY: clipY, into: &verts
            )
        }
    }

    private static func appendStroke(
        points: [DSPToneLiveSpectrumSampler.Point], useTone: Bool, width: Float, scale: Float,
        clipX: ClosedRange<Float>, clipY: ClosedRange<Float>, color: SIMD4<Float>, into verts: inout [Float]
    ) {
        let halfW = width * 0.5
        var prev: (x: Float, y: Float)?
        for pt in points {
            guard let rawY = useTone ? pt.toneY : pt.tapY else { prev = nil; continue }
            let cur = (x: Float(pt.x) * scale, y: Float(rawY) * scale)
            if let p = prev {
                let dx = cur.x - p.x
                let dy = cur.y - p.y
                let len = hypot(dx, dy)
                if len > 1e-4 {
                    let nx = -dy / len * halfW
                    let ny = dx / len * halfW
                    appendQuad(
                        p.x + nx, p.y + ny, cur.x + nx, cur.y + ny,
                        cur.x - nx, cur.y - ny, p.x - nx, p.y - ny,
                        color, clipX: clipX, clipY: clipY, into: &verts
                    )
                }
            }
            prev = cur
        }
    }
}

private final nonisolated class DSPToneLiveSpectrumPresenter: Sendable {
    private let core = MetalSlotPresenter<DSPToneLiveSpectrumPresent>(
        workQueue: DispatchQueue(label: "com.quantap.peq-spectrum-build", qos: .userInitiated),
        minimumBytes: 1_024
    )

    func bind(_ metal: CAMetalLayer?) {
        core.bind(metal)
    }

    func detach() {
        core.detach()
    }

    func schedule(_ present: DSPToneLiveSpectrumPresent) {
        core.schedule(
            present,
            action: { last, next in last == next ? .skip : .enqueue },
            encode: { payload, metal, gpu, pool in
                let built = DSPToneLiveSpectrumGeometry.build(payload, pool: pool)
                guard metal != nil else {
                    if let checkout = built.checkout {
                        pool.recycle(checkout.id)
                    }
                    return
                }
                if let checkout = built.checkout {
                    _ = gpu.encodeTriangles(
                        to: metal,
                        viewport: built.viewport,
                        checkout: checkout,
                        vertexCount: built.vertexCount,
                        pool: pool
                    )
                } else {
                    _ = gpu.encodeTriangles(to: metal, viewport: built.viewport)
                }
            }
        )
    }
}

final class DSPToneLiveSpectrumNSView: MetalLayerHostView {
    var store: SpectrumStore?
    var nyquist: Double = 24_000 {
        didSet {
            guard nyquist != oldValue else { return }
            refreshFromStore(force: true)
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
            refreshFromStore(force: true)
        }
    }

    var shouldPaint: Bool {
        active && DashboardWindowVisibility.isOnScreen(window) && !isHiddenOrHasHiddenAncestor
    }

    private let presenter = DSPToneLiveSpectrumPresenter()
    private var lastHopSeq: UInt64 = .max
    private var cachedColorAlpha: CGFloat = -1
    private var cachedColors = DSPToneLiveSpectrumColors.clear

    private func ensureColors(alpha: CGFloat) {
        guard alpha != cachedColorAlpha else { return }
        cachedColorAlpha = alpha
        effectiveAppearance.performAsCurrentDrawingAppearance {
            let tapInk = SpectrumLegendItem.tap.swatch
            let toneInk = SpectrumLegendItem.tone.swatch
            let tapColor = NSColor(srgbRed: tapInk.r, green: tapInk.g, blue: tapInk.b, alpha: 1)
            let toneColor = NSColor(srgbRed: toneInk.r, green: toneInk.g, blue: toneInk.b, alpha: 1)
            cachedColors = DSPToneLiveSpectrumColors(
                tapFill: DSPToneLiveSpectrumColors.rgba(tapColor, alpha: 0.14 * alpha),
                tapStroke: DSPToneLiveSpectrumColors.rgba(tapColor, alpha: 0.60 * alpha),
                toneStroke: DSPToneLiveSpectrumColors.rgba(toneColor, alpha: 0.85 * alpha),
                boostFill: DSPToneLiveSpectrumColors.rgba(.systemGreen, alpha: 0.26 * alpha),
                cutFill: DSPToneLiveSpectrumColors.rgba(.systemOrange, alpha: 0.26 * alpha)
            )
        }
    }

    override var isFlipped: Bool {
        true
    }

    override func layout() {
        super.layout()
        refreshFromStore(force: true)
    }

    override func viewWillMove(toWindow newWindow: NSWindow?) {
        if newWindow == nil {
            DSPToneLiveSpectrumClock.remove(self)
            presenter.detach()
        }
        super.viewWillMove(toWindow: newWindow)
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        cachedColorAlpha = -1
        refreshFromStore(force: true)
    }

    override func viewDidChangeBackingProperties() {
        super.viewDidChangeBackingProperties()
        syncDrawableAndBindIfNeeded { presenter.bind($0) }
        refreshFromStore(force: true)
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        if window != nil {
            syncDrawableAndBindIfNeeded(force: true) { presenter.bind($0) }
            DSPToneLiveSpectrumClock.add(self)
            refreshFromStore(force: true)
        }
    }

    func refreshFromStore(force: Bool = false) {
        guard shouldPaint, window != nil, bounds.width > 8, bounds.height > 8 else { return }
        let seq: UInt64
        if let store {
            let published = store.publishedHopSeq()
            guard force || published != lastHopSeq else { return }
            seq = published
        } else {
            guard force else { return }
            seq = 0
        }
        lastHopSeq = seq
        let scale = resolvedBackingScale
        syncDrawableSize(scale: scale)
        ensureColors(alpha: CGFloat(min(max(spectrumOpacity, 0.1), 1.0)))
        let present = DSPToneLiveSpectrumPresent(
            store: store,
            hopSeq: seq,
            size: bounds.size,
            scale: scale,
            nyquist: nyquist,
            colors: cachedColors
        )
        presenter.schedule(present)
    }
}
