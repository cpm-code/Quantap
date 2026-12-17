import AppKit
import CoreGraphics
import Foundation
import Metal
import SwiftUI

struct FillBarLane: Equatable, Sendable {
    var fill: Double
    var peak: Double
    var showWait: Bool
    var fillColor: SIMD4<Float>
    var waitColor: SIMD4<Float>
    var marker: SIMD4<Float>
}

enum FillBarMesh {
    static let orange = SIMD4<Float>(1, 0.62, 0.15, 0.9)
    static let teal = SIMD4<Float>(0.19, 0.69, 0.72, 0.9)
    static let purple = SIMD4<Float>(0.62, 0.36, 0.86, 0.9)
    static let ink = SIMD4<Float>(0.95, 0.95, 0.95, 0.75)
    static let orangeWait = SIMD4<Float>(1, 0.62, 0.15, 0.16)
    static let purpleWait = SIMD4<Float>(0.62, 0.36, 0.86, 0.16)

    static func write(
        lanes: [FillBarLane],
        bounds: CGSize,
        scale: Double,
        into rawBuffer: UnsafeMutableRawPointer,
        byteCapacity: Int
    ) -> Int {
        guard !lanes.isEmpty else { return 0 }
        let vertexCap = byteCapacity / MemoryLayout<VUMeterGPUVertex>.stride
        guard vertexCap > 0 else { return 0 }
        let outPtr = rawBuffer.assumingMemoryBound(to: QuantapMeterVertex.self)
        return withUnsafeTemporaryAllocation(of: QuantapFillBarLane.self, capacity: lanes.count) { cLanes in
            for i in lanes.indices {
                let lane = lanes[i]
                cLanes[i] = QuantapFillBarLane(
                    fill: lane.fill,
                    peak: lane.peak,
                    showWait: lane.showWait ? 1 : 0,
                    fillColor: meterColor(lane.fillColor),
                    waitColor: meterColor(lane.waitColor),
                    marker: meterColor(lane.marker)
                )
            }
            return Int(quantap_fill_bar_build(
                cLanes.baseAddress,
                Int32(lanes.count),
                Double(bounds.width),
                Double(bounds.height),
                scale,
                outPtr,
                Int32(vertexCap)
            ))
        }
    }

    static func triangles(
        lanes: [FillBarLane],
        bounds: CGSize,
        scale: Double
    ) -> [VUMeterGPUVertex] {
        guard !lanes.isEmpty else { return [] }
        let cap = Int(quantapFillBarVerticesPerLane) * lanes.count
        var verts = [VUMeterGPUVertex](repeating: VUMeterGPUVertex(), count: cap)
        let count = verts.withUnsafeMutableBytes { raw in
            guard let base = raw.baseAddress else { return 0 }
            return write(lanes: lanes, bounds: bounds, scale: scale, into: base, byteCapacity: raw.count)
        }
        verts.removeSubrange(count...)
        return verts
    }

    private static func meterColor(_ c: SIMD4<Float>) -> QuantapMeterColor {
        QuantapMeterColor(r: c.x, g: c.y, b: c.z, a: c.w)
    }
}

extension FillBarMesh {
    static var maxFrameHertz: Double {
        SessionChromeCadence.fillBarHertz
    }

    static func preferredFrameHertz(screenMaximum: Int) -> Float {
        quantap_fill_bar_preferred_frame_hertz(Int32(screenMaximum), maxFrameHertz)
    }

    static func presentsOnMeterVsync() -> Bool {
        quantap_fill_bar_presents_on_meter_vsync() != 0
    }

    static func shouldPaintOnSharedVsync(
        lastTarget: Double,
        target: Double,
        preferredHertz: Double
    ) -> Bool {
        quantap_fill_bar_should_paint_on_shared_vsync(lastTarget, target, preferredHertz) != 0
    }
}

final class FillBarNSView: MetalLayerHostView {
    var lanes: (SyncFillSmoothState) -> [FillBarLane] = { _ in [] }
    let syncSmooth = SyncFillSmoothState()
    private let bars = FillBarMetalPresenter()
    private var lastBounds: CGSize = .zero

    override var isFlipped: Bool {
        true
    }

    override func viewWillMove(toWindow newWindow: NSWindow?) {
        super.viewWillMove(toWindow: newWindow)
        if newWindow == nil {
            lastBounds = .zero
            FillBarClock.remove(self)
            bars.detach()
        }
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        setAccessibilityElement(true)
        setAccessibilityRole(.levelIndicator)
        setAccessibilityLabel("Buffer fill level")
        lastBounds = .zero
        if window != nil {
            FillBarClock.add(self)
            syncDrawableAndBindIfNeeded(force: true) { bars.bind($0) }
        }
    }

    override func viewDidChangeBackingProperties() {
        super.viewDidChangeBackingProperties()
        if window != nil {
            syncDrawableAndBindIfNeeded(force: true) { bars.bind($0) }
        }
    }

    override func layout() {
        super.layout()
        let drawableChanged = syncDrawableAndBindIfNeeded(force: bounds.size != lastBounds) { bars.bind($0) }
        if drawableChanged || bounds.size != lastBounds {
            lastBounds = bounds.size
        }
    }

    func paintFrame() {
        let scale = resolvedBackingScale
        if bounds.width > 1, syncDrawableAndBindIfNeeded(bind: { bars.bind($0) }) {
            lastBounds = bounds.size
        }
        var nextLanes = lanes(syncSmooth)
        let pixelSteps = max(Double(bounds.width * scale), 1.0)
        for i in nextLanes.indices {
            nextLanes[i].fill = (nextLanes[i].fill * pixelSteps).rounded() / pixelSteps
            if nextLanes[i].peak > 0 {
                nextLanes[i].peak = (nextLanes[i].peak * pixelSteps).rounded() / pixelSteps
            }
        }
        bars.schedule(FillBarGPUPresent(lanes: nextLanes, bounds: bounds.size, scale: Double(scale)))
    }
}

struct FillBarRepresentable: NSViewRepresentable {
    var smoothedLanes: (SyncFillSmoothState) -> [FillBarLane]

    init(lanes: @escaping () -> [FillBarLane]) {
        smoothedLanes = { _ in lanes() }
    }

    init(smoothedLanes: @escaping (SyncFillSmoothState) -> [FillBarLane]) {
        self.smoothedLanes = smoothedLanes
    }

    func makeNSView(context: Context) -> FillBarNSView {
        let view = FillBarNSView()
        view.lanes = smoothedLanes
        return view
    }

    func updateNSView(_ view: FillBarNSView, context: Context) {
        view.lanes = smoothedLanes
    }
}

@MainActor
enum FillBarClock {
    private static var lastSharedPaintTarget: CFTimeInterval = 0
    private(set) static var sharedVsyncPresentCount = 0
    private(set) static var lastSharedVsyncTarget: CFTimeInterval = 0

    private static let clock = DisplayLinkViewClock<FillBarNSView>(
        preferredHertz: { FillBarMesh.preferredFrameHertz(screenMaximum: $0) },
        computePaused: { appHidden, allowsPaint, anyActive in
            if FillBarMesh.presentsOnMeterVsync(), LiveMeterClock.hasViews {
                return true
            }
            return SpectrumPlotPaint.linkPaused(appHidden: appHidden, allowsPaint: allowsPaint, anyPlotVisible: anyActive)
        },
        onTick: { _, _, list in
            paint(list, wrapTransaction: true)
        }
    )

    static func add(_ view: FillBarNSView) {
        clock.add(view)
    }

    static func remove(_ view: FillBarNSView) {
        clock.remove(view)
    }

    static func updateRunning() {
        clock.updateRunning()
    }

    static func pauseLink() {
        clock.pauseLink()
    }

    static func tick() {
        clock.tick(duration: 0, targetTimestamp: 0)
    }

    private static var lastScreenMaxFPS = 60

    /// Paints visible bars inside the caller's vsync transaction (the meter clock),
    /// still capped at the fill-bar rate.
    static func presentAlongsideMeters(targetHostSeconds: CFTimeInterval) {
        guard FillBarMesh.presentsOnMeterVsync() else { return }
        let hz = Double(FillBarMesh.preferredFrameHertz(screenMaximum: lastScreenMaxFPS))
        guard FillBarMesh.shouldPaintOnSharedVsync(
            lastTarget: lastSharedPaintTarget,
            target: targetHostSeconds,
            preferredHertz: hz
        ) else { return }
        clock.withLiveViews { list in
            if let fps = list.first?.window?.screen?.maximumFramesPerSecond, fps > 0 {
                lastScreenMaxFPS = fps
            }
            sharedVsyncPresentCount += 1
            lastSharedVsyncTarget = targetHostSeconds
            lastSharedPaintTarget = targetHostSeconds
            paint(list, wrapTransaction: false)
        }
    }

    private static func paint(_ list: [FillBarNSView], wrapTransaction: Bool) {
        if wrapTransaction {
            CATransaction.begin()
            CATransaction.setDisableActions(true)
        }
        for view in list where DashboardWindowVisibility.isOnScreen(view.window) {
            view.paintFrame()
        }
        if wrapTransaction {
            CATransaction.commit()
        }
    }
}
