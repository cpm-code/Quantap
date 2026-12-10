import Dispatch
import Foundation
import Metal
import QuartzCore
import Synchronization

enum SpectrumGPUQueue {
    static let label = "com.quantap.spectrum.gpu"

    static func blocksTapVU(_ label: String) -> Bool {
        label == SpectrumPumpLane.tapVU.queueLabel || label == SpectrumPumpLane.fft.queueLabel
    }
}

/// Metal objects are not `Sendable`. This alias restricts which types can cross a lock via the initializers below.
typealias MetalHandle<Value> = UncheckedSendableBox<Value>

extension MetalHandle where Value == CAMetalLayer {
    init(_ value: Value) {
        self.init(wrapping: value)
    }
}

extension MetalHandle where Value == CAMetalLayer? {
    init(_ value: Value) {
        self.init(wrapping: value)
    }
}

extension MetalHandle where Value == any MTLBuffer {
    init(_ value: Value) {
        self.init(wrapping: value)
    }
}

extension MetalHandle where Value == any MTLTexture {
    init(_ value: Value) {
        self.init(wrapping: value)
    }
}

extension MetalHandle where Value == any MTLCommandBuffer {
    init(_ value: Value) {
        self.init(wrapping: value)
    }
}

extension MetalHandle where Value == (any MTLRenderCommandEncoder)? {
    init(_ value: Value) {
        self.init(wrapping: value)
    }
}

extension MetalHandle where Value == MTLRenderPassDescriptor {
    init(_ value: Value) {
        self.init(wrapping: value)
    }
}

final nonisolated class MetalVertexPool: Sendable {
    static let minimumBytes = 65_536

    struct Checkout: Sendable {
        let id: Int
        private let storage: MetalHandle<MTLBuffer>

        var buffer: MTLBuffer {
            storage.value
        }

        init(id: Int, buffer: MTLBuffer) {
            self.id = id
            storage = MetalHandle(buffer)
        }
    }

    private struct Gate: Sendable {
        var free: [Int: [MetalHandle<MTLBuffer>]] = [:]
        var inflight: [Int: MetalHandle<MTLBuffer>] = [:]
        var nextID = 0

        mutating func takeID(_ buffer: MTLBuffer) -> Int {
            let id = nextID
            nextID &+= 1
            inflight[id] = MetalHandle(buffer)
            return id
        }
    }

    private let gate = Mutex(Gate())
    private let device: MTLDevice
    let minimumBytes: Int

    init?(device: MTLDevice?, minimumBytes: Int = MetalVertexPool.minimumBytes) {
        guard let device else { return nil }
        self.device = device
        self.minimumBytes = max(minimumBytes, 4_096)
    }

    private func makeBuffer(length: Int) -> MTLBuffer? {
        device.makeBuffer(length: length, options: .storageModeShared)
    }

    static func capacity(for length: Int, minimumBytes: Int = MetalVertexPool.minimumBytes) -> Int {
        let floorBytes = max(minimumBytes, 4_096)
        let need = max(length, floorBytes)
        var cap = floorBytes
        while cap < need {
            if cap > Int.max / 2 { return need }
            cap *= 2
        }
        return cap
    }

    func checkout(byteCount: Int) -> Checkout? {
        let cap = Self.capacity(for: byteCount, minimumBytes: minimumBytes)
        if let reused = gate.withLock({ g -> Checkout? in
            guard let buf = g.free[cap]?.popLast() else { return nil }
            return Checkout(id: g.takeID(buf.value), buffer: buf.value)
        }) {
            return reused
        }
        guard let made = makeBuffer(length: cap) else { return nil }
        return gate.withLock { g in
            Checkout(id: g.takeID(made), buffer: made)
        }
    }

    func store(_ verts: [some Any], byteCount: Int, in checkout: Checkout) -> Bool {
        guard byteCount > 0, byteCount <= checkout.buffer.length else { return false }
        return verts.withUnsafeBytes { src in
            guard let base = src.baseAddress, src.count >= byteCount else { return false }
            checkout.buffer.contents().copyMemory(from: base, byteCount: byteCount)
            return true
        }
    }

    func recycle(_ id: Int) {
        gate.withLock { g in
            guard let buf = g.inflight.removeValue(forKey: id) else { return }
            g.free[buf.value.length, default: []].append(buf)
        }
    }

    /// Captures the integer `id` rather than `MTLBuffer` to satisfy `@Sendable`.
    func recycleWhenComplete(_ id: Int, commandBuffer: MTLCommandBuffer) {
        commandBuffer.addCompletedHandler { [weak self] _ in
            self?.recycle(id)
        }
    }
}

struct SpectrumGPUSlot<Job: Sendable>: Sendable {
    private(set) var busy = false
    private var pending: Job?

    mutating func offer(_ job: Job) -> SpectrumGPUGateAction {
        if busy {
            pending = job
            return .coalesce
        }
        busy = true
        pending = nil
        return .start
    }

    mutating func finish() -> Job? {
        if let job = pending {
            pending = nil
            busy = true
            return job
        }
        busy = false
        return nil
    }
}

enum SpectrumGPUGateAction: String, CaseIterable, Equatable, Sendable {
    case start
    case coalesce
}

enum SpectrumGPUTrace {
    static func makeTrace() -> OpaquePointer {
        quantap_spectrum_trace_create()
    }

    static func destroyTrace(_ trace: OpaquePointer?) {
        quantap_spectrum_trace_destroy(trace)
    }

    /// Pane settings for `quantap_spectrum_trace_build`: stored settings and pane geometry only.
    static func settings(
        mode: SpectrumMode,
        deltaPlot: Bool,
        fMin: Double,
        fMax: Double,
        plotWidth: Double,
        plotHeight: Double,
        scale: Double
    ) -> QuantapSpectrumTraceSettings {
        var bits: UInt32 = 0
        if mode.shows(.tap) { bits |= UInt32(quantapSpectrumTraceShowTap) }
        if mode.shows(.dsp) { bits |= UInt32(quantapSpectrumTraceShowDSP) }
        if mode.shows(.shaped) { bits |= UInt32(quantapSpectrumTraceShowShaped) }
        if mode.shows(.bypassHold) { bits |= UInt32(quantapSpectrumTraceShowBypassHold) }
        if mode.shows(.tone) { bits |= UInt32(quantapSpectrumTraceShowTone) }
        if mode.shows(.soloDelta) { bits |= UInt32(quantapSpectrumTraceShowSoloDelta) }
        if mode.shows(.peak) { bits |= UInt32(quantapSpectrumTraceShowPeak) }
        if mode.shows(.underlay) { bits |= UInt32(quantapSpectrumTraceShowUnderlay) }
        if mode.showsDelta(.above) { bits |= UInt32(quantapSpectrumTraceShowDeltaAbove) }
        if mode.showsDelta(.below) { bits |= UInt32(quantapSpectrumTraceShowDeltaBelow) }
        var s = QuantapSpectrumTraceSettings()
        s.showBits = bits
        s.deltaPlot = deltaPlot ? 1 : 0
        s.underlaySeparateLane = mode.channel.drawsUnderlay ? 1 : 0
        s.plotFloorKind = Int32(mode.plotFloor.rawValue)
        s.meteringIsDBFS = mode.metering == .dbfs ? 1 : 0
        s.meteringFloorDb = mode.metering.floorDb
        s.ceilingDb = mode.metering.ceilingDb
        s.fMin = fMin
        s.fMax = fMax
        s.pixels = Int32(max(Int(plotWidth.rounded(.up)), 1))
        s.plotWidth = plotWidth
        s.plotHeight = plotHeight
        s.scale = scale
        return s
    }
}

enum SpectrumAxis {
    static func t(hz: Double, fMin: Double, fMax: Double) -> Double {
        quantap_spectrum_axis_t(hz, fMin, fMax)
    }

    static func hz(t: Double, fMin: Double, fMax: Double) -> Double {
        quantap_spectrum_axis_hz(t, fMin, fMax)
    }

    static let frequencyMarks: [Double] = [
        20, 50, 100, 200, 500, 1_000, 2_000, 5_000, 10_000, 20_000, 40_000, 80_000,
    ]
}
