import AppKit
import CoreGraphics
import Dispatch
import Foundation
import Metal
import QuartzCore
import Synchronization

/// Shared non-interactive `NSView` backed by a transparent `.bgra8Unorm` `CAMetalLayer`
/// for dashboard meters, fill bars, and spectrum traces.
class MetalLayerHostView: NSView {
    let metalLayer: CAMetalLayer = {
        let layer = CAMetalLayer()
        layer.pixelFormat = .bgra8Unorm
        layer.framebufferOnly = false
        layer.isOpaque = false
        layer.allowsNextDrawableTimeout = true
        layer.maximumDrawableCount = 3
        return layer
    }()

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        if layer !== metalLayer {
            layer = metalLayer
        }
        layerContentsRedrawPolicy = .never
    }

    required init?(coder: NSCoder) {
        nil
    }

    override func makeBackingLayer() -> CALayer {
        metalLayer
    }

    override var isOpaque: Bool {
        false
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        nil
    }

    var resolvedBackingScale: CGFloat {
        let s = window?.backingScaleFactor ?? metalLayer.contentsScale
        return s > 0 ? s : 2
    }

    @discardableResult
    func syncDrawableSize(scale: CGFloat) -> Bool {
        let resolvedScale = scale > 0 ? scale : 2
        let want = CGSize(width: max(bounds.width, 1) * resolvedScale, height: max(bounds.height, 1) * resolvedScale)
        guard metalLayer.contentsScale != resolvedScale || metalLayer.drawableSize != want else {
            return false
        }
        metalLayer.contentsScale = resolvedScale
        metalLayer.drawableSize = want
        return true
    }

    @discardableResult
    func syncDrawableAndBindIfNeeded(force: Bool = false, bind: (CAMetalLayer) -> Void) -> Bool {
        let changed = syncDrawableSize(scale: resolvedBackingScale)
        if force || changed || metalLayer.device == nil {
            bind(metalLayer)
        }
        return changed
    }
}

/// Shared Metal device, command queue, and alpha-blended pixel-space `{x, y, r, g, b, a}`
/// triangle pipeline used across VU meters, fill bars, and spectrum trace presenters.
nonisolated struct MetalAlphaPipeline: Sendable {
    let device: MTLDevice
    let pipeline: MTLRenderPipelineState
    let commandQueue: MTLCommandQueue

    static let shared: MetalAlphaPipeline? = make(
        shaderSource: pixelSpaceTriangleShader,
        vertexFunction: "quantap_alpha_vertex",
        fragmentFunction: "quantap_alpha_fragment"
    )

    static func make(
        shaderSource: String,
        vertexFunction: String,
        fragmentFunction: String
    ) -> MetalAlphaPipeline? {
        guard let device = MTLCreateSystemDefaultDevice(),
              let library = try? device.makeLibrary(source: shaderSource, options: nil),
              let vertex = library.makeFunction(name: vertexFunction),
              let fragment = library.makeFunction(name: fragmentFunction),
              let commandQueue = device.makeCommandQueue()
        else { return nil }
        let descriptor = MTLRenderPipelineDescriptor()
        descriptor.vertexFunction = vertex
        descriptor.fragmentFunction = fragment
        descriptor.colorAttachments[0].pixelFormat = .bgra8Unorm
        guard let color = descriptor.colorAttachments[0] else { return nil }
        color.isBlendingEnabled = true
        color.sourceRGBBlendFactor = .sourceAlpha
        color.destinationRGBBlendFactor = .oneMinusSourceAlpha
        color.sourceAlphaBlendFactor = .one
        color.destinationAlphaBlendFactor = .oneMinusSourceAlpha
        guard let pipeline = try? device.makeRenderPipelineState(descriptor: descriptor) else {
            return nil
        }
        return MetalAlphaPipeline(device: device, pipeline: pipeline, commandQueue: commandQueue)
    }

    func configureLayer(_ metal: CAMetalLayer, framebufferOnly: Bool = true) {
        if metal.device !== device { metal.device = device }
        if metal.presentsWithTransaction { metal.presentsWithTransaction = false }
        if metal.maximumDrawableCount != 3 { metal.maximumDrawableCount = 3 }
        if !metal.allowsNextDrawableTimeout { metal.allowsNextDrawableTimeout = true }
        if metal.isOpaque { metal.isOpaque = false }
        if metal.pixelFormat != .bgra8Unorm { metal.pixelFormat = .bgra8Unorm }
        if metal.framebufferOnly != framebufferOnly { metal.framebufferOnly = framebufferOnly }
        if metal.colorspace == nil {
            metal.colorspace = CGColorSpace(name: CGColorSpace.sRGB)
        }
    }

    static func makeClearPassDescriptor() -> MTLRenderPassDescriptor {
        let pass = MTLRenderPassDescriptor()
        pass.colorAttachments[0].loadAction = .clear
        pass.colorAttachments[0].storeAction = .store
        pass.colorAttachments[0].clearColor = MTLClearColor(red: 0, green: 0, blue: 0, alpha: 0)
        return pass
    }

    static func makeClearPass(texture: MTLTexture) -> MTLRenderPassDescriptor {
        let pass = makeClearPassDescriptor()
        pass.colorAttachments[0].texture = texture
        return pass
    }

    /// Leave one drawable free so `nextDrawable` cannot block the shared present queue.
    static func shouldAcquireDrawable(inFlight: Int, maximumDrawableCount: Int) -> Bool {
        guard inFlight >= 0, maximumDrawableCount > 0 else { return false }
        if maximumDrawableCount == 1 {
            return inFlight == 0
        }
        return inFlight < maximumDrawableCount - 1
    }

    private nonisolated struct BatchedDraw: Sendable {
        let pipeline: MetalAlphaPipeline
        let layer: MetalHandle<CAMetalLayer?>
        let viewport: SIMD2<Float>?
        let checkout: MetalVertexPool.Checkout?
        let vertexCount: Int
        let pool: MetalVertexPool?
        let onCommitted: (@Sendable () -> Void)?
    }

    private nonisolated struct FrameBatchState {
        var depth = 0
        var pending: [BatchedDraw] = []
    }

    private static let frameBatch = Mutex(FrameBatchState())

    /// Coalesces multiple Metal layer encodes from one vsync tick into one queue dispatch
    /// and one shared `MTLCommandBuffer` (single `commit()`).
    @MainActor
    static func withFrameBatch(_ body: () -> Void) {
        frameBatch.withLock { $0.depth += 1 }
        defer {
            let draws = frameBatch.withLock { state -> [BatchedDraw] in
                state.depth -= 1
                guard state.depth == 0, !state.pending.isEmpty else { return [] }
                let out = state.pending
                state.pending.removeAll(keepingCapacity: true)
                return out
            }
            if !draws.isEmpty {
                Self.runOnPresentQueue {
                    var commandBuffer: MTLCommandBuffer?
                    for draw in draws {
                        if commandBuffer == nil {
                            commandBuffer = draw.pipeline.commandQueue.makeCommandBuffer()
                        }
                        if let cb = commandBuffer {
                            _ = draw.pipeline.encodeTrianglesInto(
                                commandBuffer: cb,
                                to: draw.layer.value,
                                viewport: draw.viewport,
                                checkout: draw.checkout,
                                vertexCount: draw.vertexCount,
                                pool: draw.pool,
                                onCommitted: draw.onCommitted
                            )
                        } else if let checkout = draw.checkout, let pool = draw.pool {
                            pool.recycle(checkout.id)
                        }
                    }
                    commandBuffer?.commit()
                }
            }
        }
        body()
    }

    @discardableResult
    func encodeTriangles(
        to metal: CAMetalLayer?,
        viewport: SIMD2<Float>? = nil,
        checkout: MetalVertexPool.Checkout? = nil,
        vertexCount: Int = 0,
        pool: MetalVertexPool? = nil,
        onCommitted: (@Sendable () -> Void)? = nil
    ) -> Bool {
        if !Self.onPresentQueue {
            let layer = MetalHandle(metal)
            if Thread.isMainThread {
                let queued = Self.frameBatch.withLock { state -> Bool in
                    guard state.depth > 0 else { return false }
                    state.pending.append(BatchedDraw(
                        pipeline: self,
                        layer: layer,
                        viewport: viewport,
                        checkout: checkout,
                        vertexCount: vertexCount,
                        pool: pool,
                        onCommitted: onCommitted
                    ))
                    return true
                }
                if queued { return true }
            }
            Self.runOnPresentQueue {
                _ = encodeTriangles(
                    to: layer.value,
                    viewport: viewport,
                    checkout: checkout,
                    vertexCount: vertexCount,
                    pool: pool,
                    onCommitted: onCommitted
                )
            }
            return true
        }
        guard let commandBuffer = commandQueue.makeCommandBuffer() else {
            if let checkout, let pool { pool.recycle(checkout.id) }
            return false
        }
        let ok = encodeTrianglesInto(
            commandBuffer: commandBuffer,
            to: metal,
            viewport: viewport,
            checkout: checkout,
            vertexCount: vertexCount,
            pool: pool,
            onCommitted: onCommitted
        )
        if ok {
            commandBuffer.commit()
        }
        return ok
    }

    @discardableResult
    private func encodeTrianglesInto(
        commandBuffer: MTLCommandBuffer,
        to metal: CAMetalLayer?,
        viewport: SIMD2<Float>? = nil,
        checkout: MetalVertexPool.Checkout? = nil,
        vertexCount: Int = 0,
        pool: MetalVertexPool? = nil,
        onCommitted: (@Sendable () -> Void)? = nil
    ) -> Bool {
        var recycledOnCompletion = false
        var holdCheckout = false
        var committedFlight = false
        var flight: (ObjectIdentifier, UInt64)?
        defer {
            if !recycledOnCompletion, !holdCheckout, let checkout, let pool {
                pool.recycle(checkout.id)
            }
            if !committedFlight, let flight {
                Self.drawableFlights.end(id: flight.0, ticket: flight.1, retry: false)?.recycle()
            }
        }
        guard let metal,
              metal.superlayer != nil,
              metal.drawableSize.width > 1,
              metal.drawableSize.height > 1
        else { return false }
        let id = ObjectIdentifier(metal)
        let drawableCap = Int(metal.maximumDrawableCount)
        guard Self.shouldAcquireDrawable(inFlight: 0, maximumDrawableCount: drawableCap) else {
            return false
        }
        guard let ticket = Self.drawableFlights.tryBegin(id: id, maximumDrawableCount: drawableCap) else {
            holdCheckout = true
            let redraw = makePendingRedraw(
                for: MetalHandle(metal),
                id: id,
                viewport: viewport,
                checkout: checkout,
                vertexCount: vertexCount,
                pool: pool,
                onCommitted: onCommitted
            )
            if let immediate = Self.drawableFlights.setPending(id: id, redraw: redraw) {
                immediate.redraw()
            }
            return false
        }
        flight = (id, ticket)
        guard let drawable = metal.nextDrawable(),
              let encoder = commandBuffer.makeRenderCommandEncoder(
                  descriptor: Self.makeClearPass(texture: drawable.texture)
              ) else {
            return false
        }
        encoder.setRenderPipelineState(pipeline)
        var resolvedViewport = viewport ?? SIMD2<Float>(
            Float(metal.drawableSize.width),
            Float(metal.drawableSize.height)
        )
        encoder.setVertexBytes(&resolvedViewport, length: MemoryLayout<SIMD2<Float>>.stride, index: 1)
        if vertexCount >= 3, let checkout {
            encoder.setVertexBuffer(checkout.buffer, offset: 0, index: 0)
            encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: vertexCount)
            if let pool {
                pool.recycleWhenComplete(checkout.id, commandBuffer: commandBuffer)
                recycledOnCompletion = true
            }
        }
        encoder.endEncoding()
        attachPresentedHandler(
            to: drawable,
            commandBuffer: commandBuffer,
            id: id,
            ticket: ticket,
            drawableCap: drawableCap
        )
        commandBuffer.present(drawable)
        committedFlight = true
        onCommitted?()
        return true
    }

    private func makePendingRedraw(
        for layer: MetalHandle<CAMetalLayer>,
        id: ObjectIdentifier,
        viewport: SIMD2<Float>?,
        checkout: MetalVertexPool.Checkout?,
        vertexCount: Int,
        pool: MetalVertexPool?,
        onCommitted: (@Sendable () -> Void)?
    ) -> MetalDrawableRedraw {
        MetalDrawableRedraw(
            epoch: Self.drawableFlights.epoch(of: id),
            recycle: {
                if let checkout, let pool {
                    pool.recycle(checkout.id)
                }
            },
            redraw: {
                _ = encodeTriangles(
                    to: layer.value,
                    viewport: viewport,
                    checkout: checkout,
                    vertexCount: vertexCount,
                    pool: pool,
                    onCommitted: onCommitted
                )
            }
        )
    }

    private func attachPresentedHandler(
        to drawable: CAMetalDrawable,
        commandBuffer: MTLCommandBuffer,
        id: ObjectIdentifier,
        ticket: UInt64,
        drawableCap: Int
    ) {
        let releaseGuard = MetalFlightReleaseGuard()
        let releaseFlight: @Sendable (Bool) -> Void = { retry in
            guard releaseGuard.claim(), let pending = Self.drawableFlights.end(
                id: id,
                ticket: ticket,
                retry: retry,
                maximumDrawableCount: drawableCap
            ) else { return }
            Self.presentQueue.async {
                if !retry || Self.drawableFlights.epoch(of: id) != pending.epoch {
                    pending.recycle()
                    return
                }
                pending.redraw()
            }
        }
        drawable.addPresentedHandler { _ in
            releaseFlight(true)
        }
        // Release the ticket if Metal fails the command buffer before a present callback can arrive.
        commandBuffer.addCompletedHandler { buffer in
            if buffer.status == .error {
                releaseFlight(false)
            }
        }
    }

    static func resetDrawableFlights(for layerIDs: [ObjectIdentifier]) {
        guard !layerIDs.isEmpty else { return }
        presentQueue.async {
            let dropped = drawableFlights.reset(layerIDs: layerIDs)
            for item in dropped {
                item.recycle()
            }
        }
    }

    static let presentQueue: DispatchQueue = {
        let queue = DispatchQueue(label: "com.quantap.meter-present", qos: .userInitiated)
        queue.setSpecific(key: presentQueueKey, value: 1)
        return queue
    }()

    static var onPresentQueue: Bool {
        DispatchQueue.getSpecific(key: presentQueueKey) != nil
    }

    static func runOnPresentQueue(_ body: @escaping @Sendable () -> Void) {
        if onPresentQueue { body() } else { presentQueue.async(execute: body) }
    }

    static func syncOnPresentQueue<T>(_ body: () -> T) -> T {
        onPresentQueue ? body() : presentQueue.sync(execute: body)
    }

    private static let pixelSpaceTriangleShader = """
    #include <metal_stdlib>
    using namespace metal;
    struct AlphaVertex { float x; float y; float r; float g; float b; float a; };
    struct AlphaOut { float4 position [[position]]; float4 color; };
    vertex AlphaOut quantap_alpha_vertex(
        uint vid [[vertex_id]], const device AlphaVertex *verts [[buffer(0)]], constant float2 &viewport [[buffer(1)]]
    ) {
        AlphaVertex v = verts[vid];
        float2 vp = max(viewport, float2(1.0));
        AlphaOut out;
        out.position = float4(v.x / vp.x * 2.0 - 1.0, 1.0 - v.y / vp.y * 2.0, 0.0, 1.0);
        out.color = float4(v.r, v.g, v.b, v.a);
        return out;
    }
    fragment float4 quantap_alpha_fragment(AlphaOut in [[stage_in]]) { return in.color; }
    """
}

private let presentQueueKey = DispatchSpecificKey<UInt8>()

private final class MetalFlightReleaseGuard: Sendable {
    private let released = Atomic<Bool>(false)

    func claim() -> Bool {
        released.compareExchange(
            expected: false,
            desired: true,
            ordering: .acquiringAndReleasing
        ).exchanged
    }
}

struct MetalDrawableRedraw {
    let epoch: UInt64
    let recycle: @Sendable () -> Void
    let redraw: @Sendable () -> Void
}

final class MetalDrawableFlightLedger: Sendable {
    private struct FlightSlot: Sendable {
        var count = 0, t0: UInt64 = 0, t1: UInt64 = 0, t2: UInt64 = 0
        mutating func append(_ ticket: UInt64) {
            if count == 0 { t0 = ticket } else if count == 1 { t1 = ticket } else { t2 = ticket }
            count += 1
        }

        mutating func remove(_ ticket: UInt64) -> Bool {
            if count >= 1, t0 == ticket { t0 = t1; t1 = t2; t2 = 0; count -= 1; return true }
            if count >= 2, t1 == ticket { t1 = t2; t2 = 0; count -= 1; return true }
            if count >= 3, t2 == ticket { t2 = 0; count -= 1; return true }
            return false
        }
    }

    private struct State: Sendable {
        var tickets: [ObjectIdentifier: FlightSlot] = [:]
        var nextTicket: UInt64 = 1
        var epoch: [ObjectIdentifier: UInt64] = [:]
        var pending: [ObjectIdentifier: MetalDrawableRedraw] = [:]
    }

    private let state = Mutex(State())

    func epoch(of id: ObjectIdentifier) -> UInt64 {
        state.withLock { $0.epoch[id] ?? 0 }
    }

    func tryBegin(id: ObjectIdentifier, maximumDrawableCount: Int) -> UInt64? {
        state.withLock { s in
            let slot = s.tickets[id] ?? FlightSlot()
            guard MetalAlphaPipeline.shouldAcquireDrawable(
                inFlight: slot.count,
                maximumDrawableCount: maximumDrawableCount
            ), slot.count < 3 else { return nil }
            s.epoch[id, default: 0] &+= 1
            let ticket = s.nextTicket
            s.nextTicket &+= 1
            var updated = slot
            updated.append(ticket)
            s.tickets[id] = updated
            return ticket
        }
    }

    func setPending(id: ObjectIdentifier, redraw: MetalDrawableRedraw) -> MetalDrawableRedraw? {
        enum Outcome {
            case notBusy
            case replaced(MetalDrawableRedraw?)
        }
        let outcome = state.withLock { s -> Outcome in
            let busy = (s.tickets[id]?.count ?? 0) > 0
            if !busy {
                return .notBusy
            }
            return .replaced(s.pending.updateValue(redraw, forKey: id))
        }
        switch outcome {
        case .notBusy:
            return redraw
        case .replaced(let previous):
            previous?.recycle()
            return nil
        }
    }

    func end(
        id: ObjectIdentifier,
        ticket: UInt64,
        retry: Bool,
        maximumDrawableCount: Int = 3
    ) -> MetalDrawableRedraw? {
        state.withLock { s in
            guard var slot = s.tickets[id], slot.remove(ticket) else { return nil }
            if slot.count == 0 {
                s.tickets.removeValue(forKey: id)
            } else {
                s.tickets[id] = slot
            }
            if !retry {
                return slot.count == 0 ? s.pending.removeValue(forKey: id) : nil
            }
            guard MetalAlphaPipeline.shouldAcquireDrawable(
                inFlight: slot.count,
                maximumDrawableCount: maximumDrawableCount
            ) else { return nil }
            return s.pending.removeValue(forKey: id)
        }
    }

    func reset(layerIDs: [ObjectIdentifier]) -> [MetalDrawableRedraw] {
        state.withLock { s in
            layerIDs.compactMap { id -> MetalDrawableRedraw? in
                let hadTickets = s.tickets.removeValue(forKey: id) != nil
                let dropped = s.pending.removeValue(forKey: id)
                if hadTickets || dropped != nil {
                    s.epoch[id, default: 0] &+= 1
                } else {
                    s.epoch.removeValue(forKey: id)
                }
                return dropped
            }
        }
    }
}

private extension MetalAlphaPipeline { static let drawableFlights = MetalDrawableFlightLedger() }
