import AppKit
import CoreGraphics
import Foundation
import Metal
import QuartzCore
import SwiftUI
import Synchronization

/// Encode and present on the dedicated meter-present queue, never the main thread.
private func quantapRunOnPresentQueue(_ body: @escaping @Sendable () -> Void) {
    MetalAlphaPipeline.runOnPresentQueue(body)
}

struct VUMeterGPUPresent: Equatable, Sendable {
    var left: Float
    var right: Float
    var holdLeft: Float
    var holdRight: Float
    var trackL: VUMeterGPUMesh.Track
    var trackR: VUMeterGPUMesh.Track
    var scale: Double
    var floorDB: Double = VUMeterGPUMesh.minDB
    var ceilingDB: Double = 0

    var barsInput: QuantapVUMeterBarsIn {
        QuantapVUMeterBarsIn(
            left: left, right: right, holdLeft: holdLeft, holdRight: holdRight,
            trackL: trackL, trackR: trackR, scale: scale, floor: floorDB, ceiling: ceilingDB
        )
    }
}

final nonisolated class MetalSlotPresenter<Payload: Sendable>: Sendable {
    typealias EncodeFn = @Sendable (Payload, CAMetalLayer?, MetalAlphaPipeline, MetalVertexPool) -> Void

    private static var gpu: MetalAlphaPipeline? {
        MetalAlphaPipeline.shared
    }

    private struct Gate: Sendable {
        var layer = MetalHandle<CAMetalLayer?>(nil)
        var slot = SpectrumGPUSlot<Payload>()
        var lastScheduled: Payload?
        var scheduledCount: UInt64 = 0
    }

    private let vertexPool = MetalVertexPool(device: MetalAlphaPipeline.shared?.device, minimumBytes: 4_096)
    private let gate = Mutex(Gate())
    var scheduledCount: UInt64 {
        gate.withLock { $0.scheduledCount }
    }

    func bind(_ metal: CAMetalLayer?) {
        if let metal, let gpu = Self.gpu {
            gpu.configureLayer(metal, framebufferOnly: true)
        }
        let nextLayer = MetalHandle<CAMetalLayer?>(metal)
        gate.withLock { g in
            g.layer = nextLayer
            g.lastScheduled = nil
        }
    }

    func detach() {
        let prevLayer = gate.withLock { g -> CAMetalLayer? in
            let prev = g.layer.value
            g.layer = MetalHandle(nil)
            g.slot = SpectrumGPUSlot()
            g.lastScheduled = nil
            return prev
        }
        if let prevLayer {
            MetalAlphaPipeline.resetDrawableFlights(for: [ObjectIdentifier(prevLayer)])
        }
    }

    enum ScheduleAction {
        case skip
        case seedOnly
        case enqueue
    }

    func schedule(
        _ payload: Payload,
        action: (Payload?, Payload) -> ScheduleAction,
        encode: @escaping EncodeFn
    ) {
        guard Self.gpu != nil else { return }
        let start = gate.withLock { g -> Bool in
            switch action(g.lastScheduled, payload) {
            case .skip:
                return false
            case .seedOnly:
                g.lastScheduled = payload
                return false
            case .enqueue:
                g.lastScheduled = payload
                g.scheduledCount &+= 1
                return g.slot.offer(payload) == .start
            }
        }
        guard start else { return }
        quantapRunOnPresentQueue { [weak self] in
            self?.runEncode(payload, encode: encode)
        }
    }

    @discardableResult
    func syncEncodeForTest(
        _ payload: Payload,
        encode: (Payload, CAMetalLayer?, MetalAlphaPipeline, MetalVertexPool) -> Bool
    ) -> Bool {
        guard let gpu = Self.gpu, let pool = vertexPool else { return false }
        let metal = gate.withLock { $0.layer }.value
        return MetalAlphaPipeline.syncOnPresentQueue {
            encode(payload, metal, gpu, pool)
        }
    }

    private func runEncode(_ payload: Payload, encode: @escaping EncodeFn) {
        defer { continueAfterPresent(encode: encode) }
        guard let gpu = Self.gpu, let pool = vertexPool else { return }
        let metal = gate.withLock { $0.layer }.value
        encode(payload, metal, gpu, pool)
    }

    private func continueAfterPresent(encode: @escaping EncodeFn) {
        let next = gate.withLock { $0.slot.finish() }
        guard let next else { return }
        quantapRunOnPresentQueue { [weak self] in
            self?.runEncode(next, encode: encode)
        }
    }
}

final nonisolated class VUMeterMetalPresenter: Sendable {
    private let core = MetalSlotPresenter<VUMeterGPUPresent>()

    var scheduledCount: UInt64 {
        core.scheduledCount
    }

    func bind(_ metal: CAMetalLayer?) {
        core.bind(metal)
    }

    func detach() {
        core.detach()
    }

    func schedule(_ present: VUMeterGPUPresent) {
        guard present.scale > 0 else { return }
        core.schedule(present, action: { $0 == $1 ? .skip : .enqueue }) { present, metal, gpu, pool in
            let byteCount = Int(quantapVUMeterBarsMaxVertices) * MemoryLayout<VUMeterGPUVertex>.stride
            guard let checkout = pool.checkout(byteCount: byteCount) else { return }
            let count = VUMeterGPUMesh.write(present.barsInput, into: checkout.buffer.contents(), byteCapacity: checkout.buffer.length)
            var viewport: SIMD2<Float>?
            if let metal, metal.drawableSize.width <= 1 || metal.drawableSize.height <= 1 {
                viewport = SIMD2<Float>(
                    Float(max(present.trackL.width, present.trackR.width, 1) * present.scale),
                    Float(1)
                )
            }
            gpu.encodeTriangles(to: metal, viewport: viewport, checkout: checkout, vertexCount: count, pool: pool)
        }
    }
}

enum DelayFillPaint {
    static func resolvedMultiplier(live: Int, fallback: Int) -> Int {
        Int(quantap_dsp_delay_paint_multiplier(Int32(live), Int32(fallback)))
    }

    static func fraction(frames: Int, multiplier: Int, taps: Int) -> Double {
        quantap_delay_fill_fraction(Int32(frames), Int32(multiplier), Int32(taps))
    }

    static func syncFill(seconds: Double, target: Double) -> Double {
        quantap_delay_fill_sync(seconds, target)
    }
}

final nonisolated class FillBarMetalPresenter: Sendable {
    private let core = MetalSlotPresenter<[VUMeterGPUVertex]>()

    var scheduledCount: UInt64 {
        core.scheduledCount
    }

    private static func verticesMatch(_ lhs: [VUMeterGPUVertex]?, _ rhs: [VUMeterGPUVertex]) -> Bool {
        guard let lhs, lhs.count == rhs.count else { return false }
        if lhs.isEmpty { return true }
        return lhs.withUnsafeBytes { lRaw in
            rhs.withUnsafeBytes { rRaw in
                guard let lBase = lRaw.baseAddress, let rBase = rRaw.baseAddress else { return false }
                return memcmp(lBase, rBase, lRaw.count) == 0
            }
        }
    }

    func bind(_ metal: CAMetalLayer?) {
        core.bind(metal)
    }

    func detach() {
        core.detach()
    }

    func schedule(_ verts: [VUMeterGPUVertex]) {
        core.schedule(verts, action: { lhs, rhs in
            if lhs == nil, rhs.isEmpty { return .seedOnly }
            return Self.verticesMatch(lhs, rhs) ? .skip : .enqueue
        }) { verts, metal, gpu, pool in
            _ = Self.encodePass(verts, metal: metal, gpu: gpu, pool: pool)
        }
    }

    @discardableResult
    func encodeNowForTest(_ verts: [VUMeterGPUVertex]) -> Bool {
        core.syncEncodeForTest(verts) { verts, metal, gpu, pool in
            Self.encodePass(verts, metal: metal, gpu: gpu, pool: pool)
        }
    }

    private static func encodePass(
        _ verts: [VUMeterGPUVertex],
        metal: CAMetalLayer?,
        gpu: MetalAlphaPipeline,
        pool: MetalVertexPool
    ) -> Bool {
        if verts.count < 3 {
            return gpu.encodeTriangles(to: metal)
        }
        let length = verts.count * MemoryLayout<VUMeterGPUVertex>.stride
        guard let checkout = pool.checkout(byteCount: length) else { return false }
        guard pool.store(verts, byteCount: length, in: checkout) else {
            pool.recycle(checkout.id)
            return false
        }
        return gpu.encodeTriangles(to: metal, checkout: checkout, vertexCount: verts.count, pool: pool)
    }
}
