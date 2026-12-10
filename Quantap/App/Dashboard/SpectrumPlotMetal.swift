import AppKit
import AudioToolbox
import CoreGraphics
import Foundation
import Metal
import QuartzCore
import Synchronization

struct SpectrumGPUPresent: Sendable {
    var store: SpectrumStore
    /// Presentation sequence from `SpectrumStore.presentTick` so panes on one refresh sample the same instant.
    var hop: UInt64
    var plotWidth: Double
    var plotHeight: Double
    var scale: Double
    var mode: SpectrumMode
    var deltaPlot: Bool
    var fMin: Double
    var fMax: Double
}

final nonisolated class SpectrumPlotMetalPresenter: Sendable {
    private static let gpu = MetalAlphaPipeline.shared

    private let queue = DispatchQueue(label: SpectrumGPUQueue.label, qos: .userInitiated)
    /// Native trace context used only on the serial `queue` so steady frames allocate nothing.
    private nonisolated(unsafe) let trace = SpectrumGPUTrace.makeTrace()
    private struct Gate: Sendable {
        var layer = MetalHandle<CAMetalLayer?>(nil)
        var slot = SpectrumGPUSlot<SpectrumGPUPresent>()
        var stagedCheckout: MetalVertexPool.Checkout?
        var stagedCount = 0
        var stagedPresent: SpectrumGPUPresent?
        var presentedGeneration: UInt64 = 0
        var hintVertexCap = 4_096
    }

    private let vertexPool = MetalVertexPool(device: SpectrumPlotMetalPresenter.gpu?.device)
    private let gate = Mutex(Gate())
    var presentedGeneration: UInt64 {
        gate.withLock { $0.presentedGeneration }
    }

    deinit {
        SpectrumGPUTrace.destroyTrace(trace)
    }

    func bind(_ metal: CAMetalLayer?) {
        if let metal, let gpu = Self.gpu {
            gpu.configureLayer(metal, framebufferOnly: true)
        }
        let nextLayer = MetalHandle<CAMetalLayer?>(metal)
        gate.withLock { $0.layer = nextLayer }
    }

    func detach() {
        let (dropped, detachedLayer) = gate.withLock { g -> (MetalVertexPool.Checkout?, CAMetalLayer?) in
            let prev = g.stagedCheckout
            let prevLayer = g.layer.value
            g.layer = MetalHandle(nil)
            g.slot = SpectrumGPUSlot()
            g.stagedCheckout = nil
            g.stagedCount = 0
            g.stagedPresent = nil
            return (prev, prevLayer)
        }
        if let detachedLayer {
            MetalAlphaPipeline.resetDrawableFlights(for: [ObjectIdentifier(detachedLayer)])
        }
        if let dropped, let pool = vertexPool {
            pool.recycle(dropped.id)
        }
    }

    func schedule(_ present: SpectrumGPUPresent) {
        guard Self.gpu != nil, present.plotWidth > 8, present.plotHeight > 8 else { return }
        let start = gate.withLock { $0.slot.offer(present) == .start }
        guard start else { return }
        queue.async { [weak self] in
            self?.prepare(present)
        }
    }

    private func prepare(_ present: SpectrumGPUPresent) {
        guard let pool = vertexPool else {
            continueAfterStage()
            return
        }
        let hint = gate.withLock { $0.hintVertexCap }
        let settings = SpectrumGPUTrace.settings(
            mode: present.mode,
            deltaPlot: present.deltaPlot,
            fMin: present.fMin,
            fMax: present.fMax,
            plotWidth: present.plotWidth,
            plotHeight: present.plotHeight,
            scale: present.scale
        )
        let built = present.store.buildTrace(trace, present: present.hop, settings: settings, into: pool, hintCapacity: hint)
        gate.withLock { $0.hintVertexCap = max($0.hintVertexCap, built.capacity) }
        stage(built.checkout, count: built.count, present: present)
    }

    /// Stages geometry for the next display-link tick and frees `slot` immediately so preparing the next hop does not wait on `presentStaged`.
    private func stage(_ checkout: MetalVertexPool.Checkout?, count: Int, present: SpectrumGPUPresent) {
        let dropped = gate.withLock { g -> MetalVertexPool.Checkout? in
            let prev = g.stagedCheckout
            g.stagedCheckout = checkout
            g.stagedCount = count
            g.stagedPresent = present
            return prev
        }
        if let dropped, let pool = vertexPool {
            pool.recycle(dropped.id)
        }
        continueAfterStage()
    }

    func presentStaged() {
        let staged = gate.withLock { g -> (checkout: MetalVertexPool.Checkout?, count: Int, present: SpectrumGPUPresent?) in
            let staged = (checkout: g.stagedCheckout, count: g.stagedCount, present: g.stagedPresent)
            g.stagedCheckout = nil
            g.stagedCount = 0
            g.stagedPresent = nil
            return staged
        }
        guard let present = staged.present else {
            if let dropped = staged.checkout, let pool = vertexPool {
                pool.recycle(dropped.id)
            }
            return
        }
        encode(staged.checkout, count: staged.count, present: present)
    }

    /// Single draw over every lane; Metal preserves primitive order for blending.
    private func encode(_ checkout: MetalVertexPool.Checkout?, count: Int, present: SpectrumGPUPresent) {
        guard let gpu = Self.gpu, let pool = vertexPool else {
            if let checkout { vertexPool?.recycle(checkout.id) }
            return
        }
        let metal = gate.withLock { $0.layer }.value
        let drawCheckout: MetalVertexPool.Checkout?
        let drawCount: Int
        if count >= 3, let checkout {
            drawCheckout = checkout
            drawCount = count
        } else {
            if let checkout { pool.recycle(checkout.id) }
            drawCheckout = nil
            drawCount = 0
        }
        let viewport = SIMD2<Float>(
            Float(max(present.plotWidth * present.scale, 1)),
            Float(max(present.plotHeight * present.scale, 1))
        )
        gpu.encodeTriangles(
            to: metal,
            viewport: viewport,
            checkout: drawCheckout,
            vertexCount: drawCount,
            pool: pool
        ) { [weak self] in
            self?.gate.withLock { $0.presentedGeneration &+= 1 }
        }
    }

    private func continueAfterStage() {
        let next = gate.withLock { $0.slot.finish() }
        guard let next else { return }
        queue.async { [weak self] in
            self?.prepare(next)
        }
    }

    static func capture(_ present: SpectrumGPUPresent) -> NSBitmapImageRep? {
        guard let gpu else { return nil }
        let width = max(Int((present.plotWidth * present.scale).rounded()), 1)
        let height = max(Int((present.plotHeight * present.scale).rounded()), 1)
        let descriptor = MTLTextureDescriptor.texture2DDescriptor(
            pixelFormat: .bgra8Unorm,
            width: width,
            height: height,
            mipmapped: false
        )
        descriptor.usage = [.renderTarget]
        descriptor.storageMode = .shared
        guard let texture = gpu.device.makeTexture(descriptor: descriptor),
              let commandBuffer = gpu.commandQueue.makeCommandBuffer() else { return nil }
        let handle = SpectrumGPUTrace.makeTrace()
        defer { SpectrumGPUTrace.destroyTrace(handle) }
        var verts: [QuantapSpectrumTraceVertex] = []
        let settings = SpectrumGPUTrace.settings(
            mode: present.mode,
            deltaPlot: present.deltaPlot,
            fMin: present.fMin,
            fMax: present.fMax,
            plotWidth: present.plotWidth,
            plotHeight: present.plotHeight,
            scale: present.scale
        )
        let count = Int(present.store.buildTrace(handle, present: present.hop, settings: settings, into: &verts).count)
        let pass = MetalAlphaPipeline.makeClearPass(texture: texture)
        guard let encoder = commandBuffer.makeRenderCommandEncoder(descriptor: pass) else { return nil }
        encoder.setRenderPipelineState(gpu.pipeline)
        var viewport = SIMD2<Float>(Float(width), Float(height))
        encoder.setVertexBytes(&viewport, length: MemoryLayout<SIMD2<Float>>.stride, index: 1)
        if count >= 3, count <= verts.count {
            let length = count * MemoryLayout<QuantapSpectrumTraceVertex>.stride
            let buffer = verts.withUnsafeBytes { raw -> MTLBuffer? in
                guard let base = raw.baseAddress else { return nil }
                return gpu.device.makeBuffer(bytes: base, length: length, options: .storageModeShared)
            }
            if let buffer {
                encoder.setVertexBuffer(buffer, offset: 0, index: 0)
                encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: count)
            }
        }
        encoder.endEncoding()
        commandBuffer.commit()
        commandBuffer.waitUntilCompleted()
        return SpectrumPlotNSView.traceBitmap(from: texture, width: width, height: height)
    }
}

extension QuantapMusicPlayerInfo: Equatable {
    public static func == (lhs: QuantapMusicPlayerInfo, rhs: QuantapMusicPlayerInfo) -> Bool {
        lhs.trackKey == rhs.trackKey
            && lhs.playing == rhs.playing
            && lhs.album == rhs.album
            && lhs.persistentID == rhs.persistentID
            && lhs.filePath == rhs.filePath
            && lhs.kind == rhs.kind
            && lhs.sampleRate == rhs.sampleRate
            && lhs.bitRate == rhs.bitRate
            && lhs.probedRate == rhs.probedRate
            && lhs.probedDepth == rhs.probedDepth
            && lhs.fileSeedHz == rhs.fileSeedHz
    }

    var trackKey: String? {
        get { hasTrackKey != 0 ? quantapBridgedFixedCString(trackKeyBuf) : nil }
        set {
            hasTrackKey = newValue != nil ? 1 : 0
            quantapBridgedCopyFixedCString(&trackKeyBuf, newValue ?? "")
        }
    }

    var playing: Bool? {
        get { playingCode < 0 ? nil : playingCode != 0 }
        set { playingCode = newValue.map { $0 ? 1 : 0 } ?? -1 }
    }

    var album: String? {
        get { hasAlbum != 0 ? quantapBridgedFixedCString(albumBuf) : nil }
        set {
            hasAlbum = newValue != nil ? 1 : 0
            quantapBridgedCopyFixedCString(&albumBuf, newValue ?? "")
        }
    }

    var persistentID: String? {
        get { hasPersistentID != 0 ? quantapBridgedFixedCString(persistentIDBuf) : nil }
        set {
            hasPersistentID = newValue != nil ? 1 : 0
            quantapBridgedCopyFixedCString(&persistentIDBuf, newValue ?? "")
        }
    }

    var filePath: String? {
        get { hasFilePath != 0 ? quantapBridgedFixedCString(filePathBuf) : nil }
        set {
            hasFilePath = newValue != nil ? 1 : 0
            quantapBridgedCopyFixedCString(&filePathBuf, newValue ?? "")
        }
    }

    var kind: String? {
        get { hasKind != 0 ? quantapBridgedFixedCString(kindBuf) : nil }
        set {
            hasKind = newValue != nil ? 1 : 0
            quantapBridgedCopyFixedCString(&kindBuf, newValue ?? "")
        }
    }

    init(trackKey: String? = nil, playing: Bool? = nil, album: String? = nil, persistentID: String? = nil) {
        self.init()
        playingCode = -1
        self.trackKey = trackKey
        self.playing = playing
        self.album = album
        self.persistentID = persistentID
    }
}
