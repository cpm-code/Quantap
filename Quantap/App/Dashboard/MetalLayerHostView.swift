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
        layer.framebufferOnly = true
        layer.isOpaque = false
        layer.allowsNextDrawableTimeout = true
        layer.maximumDrawableCount = 3
        return layer
    }()

    private nonisolated let metalLayerID: ObjectIdentifier

    override init(frame frameRect: NSRect) {
        metalLayerID = ObjectIdentifier(metalLayer)
        super.init(frame: frameRect)
        wantsLayer = true
        if layer !== metalLayer {
            layer = metalLayer
        }
        layerContentsRedrawPolicy = .never
    }

    deinit {
        MetalAlphaPipeline.evictDrawableFlights(for: [metalLayerID])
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

    private nonisolated struct FrameBatchState {
        var depth = 0
        var pendingWork: [@Sendable () -> Void] = []
        var presentBatchOpen = false
        var presentBatchBuffers: [ObjectIdentifier: MetalHandle<MTLCommandBuffer>] = [:]
    }

    private static let frameBatch = Mutex(FrameBatchState())

    /// Coalesces multiple Metal layer encodes from one vsync tick into one queue dispatch
    /// and one shared `MTLCommandBuffer` per command queue (single `commit()`).
    @MainActor
    static func withFrameBatch(_ body: () -> Void) {
        frameBatch.withLock { $0.depth += 1 }
        defer {
            let work = frameBatch.withLock { state -> [@Sendable () -> Void] in
                state.depth -= 1
                guard state.depth == 0, !state.pendingWork.isEmpty else { return [] }
                let out = state.pendingWork
                state.pendingWork.removeAll(keepingCapacity: true)
                return out
            }
            if !work.isEmpty {
                presentQueue.async {
                    frameBatch.withLock { state in
                        state.presentBatchOpen = true
                        state.presentBatchBuffers.removeAll(keepingCapacity: true)
                    }
                    for item in work {
                        item()
                    }
                    let buffers = frameBatch.withLock { state -> [MetalHandle<MTLCommandBuffer>] in
                        state.presentBatchOpen = false
                        let out = Array(state.presentBatchBuffers.values)
                        state.presentBatchBuffers.removeAll(keepingCapacity: true)
                        return out
                    }
                    for cb in buffers {
                        cb.value.commit()
                    }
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
        var standaloneBuffer: MTLCommandBuffer?
        let ok = encodeTrianglesInto(
            commandBufferProvider: {
                let batched = Self.frameBatch.withLock { state -> MetalHandle<MTLCommandBuffer>? in
                    guard state.presentBatchOpen else { return nil }
                    let key = ObjectIdentifier(commandQueue)
                    if let existing = state.presentBatchBuffers[key] { return existing }
                    guard let created = commandQueue.makeCommandBuffer() else { return nil }
                    let wrapped = MetalHandle(created)
                    state.presentBatchBuffers[key] = wrapped
                    return wrapped
                }
                if let batched { return batched.value }
                if standaloneBuffer == nil {
                    standaloneBuffer = commandQueue.makeCommandBuffer()
                }
                return standaloneBuffer
            },
            to: metal,
            viewport: viewport,
            checkout: checkout,
            vertexCount: vertexCount,
            pool: pool,
            onCommitted: onCommitted
        )
        if ok, let standaloneBuffer {
            standaloneBuffer.commit()
        }
        return ok
    }

    @discardableResult
    private func encodeTrianglesInto(
        commandBufferProvider: () -> MTLCommandBuffer?,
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
            if let immediate = Self.drawableFlights.setPending(id: id, redraw: redraw, maximumDrawableCount: drawableCap) {
                immediate.redraw()
            }
            return false
        }
        flight = (id, ticket)
        guard let drawable = metal.nextDrawable(),
              let commandBuffer = commandBufferProvider(),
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
        // Release on GPU error immediately; otherwise record GPU completion timestamp so tryBegin
        // reaps wedged tickets if CoreAnimation drops addPresentedHandler (without spawning per-frame timers).
        commandBuffer.addCompletedHandler { buffer in
            if buffer.status == .error {
                releaseFlight(false)
                return
            }
            let nowNs = DispatchTime.now().uptimeNanoseconds
            Self.drawableFlights.markCompleted(
                id: id,
                ticket: ticket,
                atNs: nowNs,
                maximumDrawableCount: drawableCap
            )
        }
    }

    static func resetDrawableFlights(for layerIDs: [ObjectIdentifier]) {
        guard !layerIDs.isEmpty else { return }
        let dropped = drawableFlights.reset(layerIDs: layerIDs)
        guard !dropped.isEmpty else { return }
        presentQueue.async {
            for item in dropped {
                item.recycle()
            }
        }
    }

    static func evictDrawableFlights(for layerIDs: [ObjectIdentifier]) {
        guard !layerIDs.isEmpty else { return }
        // Evict synchronously while caller still owns the layer address so ObjectIdentifier reuse cannot race.
        let dropped = drawableFlights.evict(layerIDs: layerIDs)
        guard !dropped.isEmpty else { return }
        presentQueue.async {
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
        if onPresentQueue {
            body()
            return
        }
        if Thread.isMainThread {
            let queued = frameBatch.withLock { state -> Bool in
                guard state.depth > 0 else { return false }
                state.pendingWork.append(body)
                return true
            }
            if queued { return }
        }
        presentQueue.async(execute: body)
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
    static let completedFlightTimeoutNs: UInt64 = 250_000_000

    private struct FlightSlot: Sendable {
        var count = 0
        var t0: UInt64 = 0, t1: UInt64 = 0, t2: UInt64 = 0
        var c0: UInt64 = 0, c1: UInt64 = 0, c2: UInt64 = 0

        mutating func append(_ ticket: UInt64) {
            if count == 0 { t0 = ticket; c0 = 0 }
            else if count == 1 { t1 = ticket; c1 = 0 }
            else { t2 = ticket; c2 = 0 }
            count += 1
        }

        mutating func remove(_ ticket: UInt64) -> Bool {
            if count >= 1, t0 == ticket { t0 = t1; c0 = c1; t1 = t2; c1 = c2; t2 = 0; c2 = 0; count -= 1; return true }
            if count >= 2, t1 == ticket { t1 = t2; c1 = c2; t2 = 0; c2 = 0; count -= 1; return true }
            if count >= 3, t2 == ticket { t2 = 0; c2 = 0; count -= 1; return true }
            return false
        }

        mutating func markCompleted(_ ticket: UInt64, atNs: UInt64) -> Bool {
            let stamp = max(atNs, 1)
            if count >= 1, t0 == ticket { c0 = stamp; return true }
            if count >= 2, t1 == ticket { c1 = stamp; return true }
            if count >= 3, t2 == ticket { c2 = stamp; return true }
            return false
        }

        var hasCompleted: Bool {
            (count >= 1 && c0 != 0) || (count >= 2 && c1 != 0) || (count >= 3 && c2 != 0)
        }

        func nextRemainingTimeoutNs(nowNs: UInt64, timeoutNs: UInt64) -> UInt64? {
            var best: UInt64?
            for idx in 0..<count {
                let completedAt = idx == 0 ? c0 : (idx == 1 ? c1 : c2)
                guard completedAt != 0 else { continue }
                let remaining: UInt64
                if nowNs >= completedAt {
                    let elapsed = nowNs - completedAt
                    remaining = elapsed >= timeoutNs ? 0 : (timeoutNs - elapsed)
                } else {
                    remaining = timeoutNs
                }
                best = best.map { min($0, remaining) } ?? remaining
            }
            return best
        }

        mutating func reapExpired(nowNs: UInt64, timeoutNs: UInt64) {
            var idx = 0
            while idx < count {
                let completedAt = idx == 0 ? c0 : (idx == 1 ? c1 : c2)
                if completedAt != 0, nowNs >= completedAt, nowNs - completedAt >= timeoutNs {
                    let ticket = idx == 0 ? t0 : (idx == 1 ? t1 : t2)
                    _ = remove(ticket)
                } else {
                    idx += 1
                }
            }
        }
    }

    private struct State: Sendable {
        var tickets: [ObjectIdentifier: FlightSlot] = [:]
        var nextTicket: UInt64 = 1
        var epoch: [ObjectIdentifier: UInt64] = [:]
        var pending: [ObjectIdentifier: MetalDrawableRedraw] = [:]
        var watchdogs: [ObjectIdentifier: Task<Void, Never>] = [:]
    }

    private let state = Mutex(State())

    func epoch(of id: ObjectIdentifier) -> UInt64 {
        state.withLock { $0.epoch[id] ?? 0 }
    }

    func tryBegin(
        id: ObjectIdentifier,
        maximumDrawableCount: Int,
        nowNs: UInt64 = DispatchTime.now().uptimeNanoseconds
    ) -> UInt64? {
        state.withLock { s in
            var slot = s.tickets[id] ?? FlightSlot()
            slot.reapExpired(nowNs: nowNs, timeoutNs: Self.completedFlightTimeoutNs)
            guard MetalAlphaPipeline.shouldAcquireDrawable(
                inFlight: slot.count,
                maximumDrawableCount: maximumDrawableCount
            ), slot.count < 3 else {
                if slot.count == 0 {
                    s.tickets.removeValue(forKey: id)
                } else {
                    s.tickets[id] = slot
                }
                return nil
            }
            s.epoch[id, default: 0] &+= 1
            let ticket = s.nextTicket
            s.nextTicket &+= 1
            slot.append(ticket)
            s.tickets[id] = slot
            return ticket
        }
    }

    /// Records GPU completion for `ticket`; schedules a single watchdog only if a pending redraw is waiting.
    func markCompleted(id: ObjectIdentifier, ticket: UInt64, atNs: UInt64, maximumDrawableCount: Int = 3) {
        state.withLock { s in
            guard var slot = s.tickets[id], slot.markCompleted(ticket, atNs: atNs) else { return }
            s.tickets[id] = slot
            armWatchdogLocked(&s, for: id, maximumDrawableCount: maximumDrawableCount)
        }
    }

    private func armWatchdogLocked(
        _ s: inout State,
        for id: ObjectIdentifier,
        maximumDrawableCount: Int,
        delayNs: UInt64 = completedFlightTimeoutNs
    ) {
        guard s.tickets[id] != nil, s.pending[id] != nil, s.watchdogs[id] == nil else { return }
        let clampedDelayNs = max(delayNs, 1_000_000)
        s.watchdogs[id] = Task(priority: .utility) { [weak self] in
            // SuspendingClock shares CLOCK_UPTIME_RAW with DispatchTime.now().uptimeNanoseconds.
            try? await Task.sleep(for: .nanoseconds(clampedDelayNs), clock: .suspending)
            guard let self, !Task.isCancelled else { return }
            let nowNs = DispatchTime.now().uptimeNanoseconds
            guard let pending = reapExpiredPending(id: id, nowNs: nowNs, maximumDrawableCount: maximumDrawableCount) else {
                return
            }
            MetalAlphaPipeline.presentQueue.async {
                if self.epoch(of: id) != pending.epoch {
                    pending.recycle()
                    return
                }
                pending.redraw()
            }
        }
    }

    func reapExpiredPending(id: ObjectIdentifier, nowNs: UInt64, maximumDrawableCount: Int) -> MetalDrawableRedraw? {
        let (pending, oldWatchdog) = state.withLock { s -> (MetalDrawableRedraw?, Task<Void, Never>?) in
            let prevWd = s.watchdogs.removeValue(forKey: id)
            guard var slot = s.tickets[id] else { return (s.pending.removeValue(forKey: id), prevWd) }
            slot.reapExpired(nowNs: nowNs, timeoutNs: Self.completedFlightTimeoutNs)
            if slot.count == 0 {
                s.tickets.removeValue(forKey: id)
            } else {
                s.tickets[id] = slot
            }
            if MetalAlphaPipeline.shouldAcquireDrawable(
                inFlight: slot.count,
                maximumDrawableCount: maximumDrawableCount
            ) {
                return (s.pending.removeValue(forKey: id), prevWd)
            }
            if s.pending[id] != nil,
               let remaining = slot.nextRemainingTimeoutNs(nowNs: nowNs, timeoutNs: Self.completedFlightTimeoutNs) {
                armWatchdogLocked(&s, for: id, maximumDrawableCount: maximumDrawableCount, delayNs: remaining)
            }
            return (nil, prevWd)
        }
        oldWatchdog?.cancel()
        return pending
    }

    func setPending(
        id: ObjectIdentifier,
        redraw: MetalDrawableRedraw,
        maximumDrawableCount: Int = 3
    ) -> MetalDrawableRedraw? {
        enum Outcome {
            case notBusy
            case replaced(MetalDrawableRedraw?)
        }
        let outcome = state.withLock { s -> Outcome in
            guard let slot = s.tickets[id], slot.count > 0 else {
                return .notBusy
            }
            let prev = s.pending.updateValue(redraw, forKey: id)
            if slot.hasCompleted {
                armWatchdogLocked(&s, for: id, maximumDrawableCount: maximumDrawableCount)
            }
            return .replaced(prev)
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
        let (pending, watchdog) = state.withLock { s -> (MetalDrawableRedraw?, Task<Void, Never>?) in
            guard var slot = s.tickets[id], slot.remove(ticket) else { return (nil, nil) }
            if slot.count == 0 {
                s.tickets.removeValue(forKey: id)
            } else {
                s.tickets[id] = slot
            }
            if !retry {
                let dropped = slot.count == 0 ? s.pending.removeValue(forKey: id) : nil
                let wd = (slot.count == 0 || dropped != nil) ? s.watchdogs.removeValue(forKey: id) : nil
                return (dropped, wd)
            }
            guard MetalAlphaPipeline.shouldAcquireDrawable(
                inFlight: slot.count,
                maximumDrawableCount: maximumDrawableCount
            ) else { return (nil, nil) }
            let next = s.pending.removeValue(forKey: id)
            let wd = (slot.count == 0 || next != nil) ? s.watchdogs.removeValue(forKey: id) : nil
            return (next, wd)
        }
        watchdog?.cancel()
        return pending
    }

    func reset(layerIDs: [ObjectIdentifier]) -> [MetalDrawableRedraw] {
        let (dropped, watchdogs) = state.withLock { s -> ([MetalDrawableRedraw], [Task<Void, Never>]) in
            var items: [MetalDrawableRedraw] = []
            var tasks: [Task<Void, Never>] = []
            for id in layerIDs {
                let hadTickets = s.tickets.removeValue(forKey: id) != nil
                let item = s.pending.removeValue(forKey: id)
                if let wd = s.watchdogs.removeValue(forKey: id) { tasks.append(wd) }
                if hadTickets || item != nil {
                    s.epoch[id, default: 0] &+= 1
                } else {
                    s.epoch.removeValue(forKey: id)
                }
                if let item { items.append(item) }
            }
            return (items, tasks)
        }
        for wd in watchdogs {
            wd.cancel()
        }
        return dropped
    }

    func evict(layerIDs: [ObjectIdentifier]) -> [MetalDrawableRedraw] {
        let (dropped, watchdogs) = state.withLock { s -> ([MetalDrawableRedraw], [Task<Void, Never>]) in
            var items: [MetalDrawableRedraw] = []
            var tasks: [Task<Void, Never>] = []
            for id in layerIDs {
                s.tickets.removeValue(forKey: id)
                s.epoch.removeValue(forKey: id)
                if let wd = s.watchdogs.removeValue(forKey: id) { tasks.append(wd) }
                if let item = s.pending.removeValue(forKey: id) { items.append(item) }
            }
            return (items, tasks)
        }
        for wd in watchdogs {
            wd.cancel()
        }
        return dropped
    }
}

private extension MetalAlphaPipeline { static let drawableFlights = MetalDrawableFlightLedger() }
