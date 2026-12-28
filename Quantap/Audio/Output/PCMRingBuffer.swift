import Foundation
import Synchronization

final nonisolated class PCMRingBuffer: Sendable {
    enum Mode: Equatable, Sendable {
        case live
        case hold
    }

    static let holdSeconds = quantap_pcm_ring_hold_seconds()
    static let holdBoundFormat = StreamFormat(sampleRate: StreamFormat.dvdTimes8, bitDepth: 32, channels: 2)
    static let minLiveSeconds = quantap_pcm_ring_min_live_seconds()
    static let liveSlackSeconds = quantap_pcm_ring_live_slack_seconds()
    static func dspLiveSeconds(tapRate: Double) -> Double {
        quantap_clock_domain_leftover_seconds(tapRate)
    }

    struct Gate: Sendable {
        var mode: Mode = .live
        var liveTargetSeconds = PCMRingBuffer.minLiveSeconds
        var liveFillCeilingSeconds = PCMRingBuffer.minLiveSeconds + PCMRingBuffer.liveSlackSeconds
        var onPackTransportChange: (@Sendable () -> Void)?
    }

    let gate = Mutex(Gate())
    let writtenBytesSinceReset = Atomic<Int>(0)
    let overflowDrops = Atomic<UInt64>(0)

    private let cRingHandle: SendableOpaquePointer?
    var cRing: OpaquePointer? {
        cRingHandle?.pointer
    }

    func rawRingPointer() -> UnsafeMutableRawPointer? {
        quantap_pcm_ring_storage_raw(cRing)
    }

    func setProducerCeilingBytes(_ ceiling: Int) {
        quantap_pcm_ring_storage_set_producer_ceiling(cRing, Int32(ceiling))
    }

    func tapPackBinding() -> (ring: UnsafeMutableRawPointer?, bytesPerFrame: Int, ceiling: Int, sampleRate: Double) {
        let fmt = format
        return (
            rawRingPointer(),
            max(fmt.bytesPerFrame, 1),
            producerCeilingBytes,
            fmt.sampleRate
        )
    }

    var onPackTransportChange: (@Sendable () -> Void)? {
        get { gate.withLock { $0.onPackTransportChange } }
        set { gate.withLock { $0.onPackTransportChange = newValue } }
    }

    var format: StreamFormat {
        loadFormat()
    }

    var capacityBytes: Int {
        Int(quantap_pcm_ring_storage_capacity(cRing))
    }

    private(set) var mode: Mode {
        get { gate.withLock { $0.mode } }
        set { gate.withLock { $0.mode = newValue } }
    }

    var liveFillCeilingSeconds: Double {
        gate.withLock { $0.liveFillCeilingSeconds }
    }

    private let ringMeterHandle: SendableOpaquePointer?
    var ringMeter: OpaquePointer? {
        ringMeterHandle?.pointer
    }

    var liveSeconds: Double {
        gate.withLock { $0.liveTargetSeconds }
    }

    func setLiveSeconds(_ seconds: Double, trimIfReduced: Bool = true, fillCeiling: Double? = nil) {
        let notify = gate.withLock { g -> (@Sendable () -> Void)? in
            guard seconds.isFinite, capacityBytes > 0 else { return nil }
            var newValue = 0.0
            var ceiling = 0.0
            var reducedFlag: Int32 = 0
            let previous = g.liveTargetSeconds
            if let fillCeiling, fillCeiling.isFinite {
                quantap_pcm_ring_set_live_seconds_plan(seconds, fillCeiling, 1, previous, &newValue, &ceiling, &reducedFlag)
            } else {
                quantap_pcm_ring_set_live_seconds_plan(seconds, 0, 0, previous, &newValue, &ceiling, &reducedFlag)
            }
            let reduced = reducedFlag != 0
            g.liveTargetSeconds = newValue
            g.liveFillCeilingSeconds = ceiling
            updateLiveCeiling(&g)
            if trimIfReduced, reduced, g.mode == .live {
                trimToLive(&g)
            }
            return g.onPackTransportChange
        }
        notify?()
    }

    var writtenSecondsSinceReset: Double {
        seconds(for: writtenBytesSinceReset.load(ordering: .relaxed))
    }

    init(capacitySeconds: Double = holdSeconds, format: StreamFormat = .fallback) {
        let physical = Self.bytes(for: Self.holdBoundFormat, seconds: Self.holdSeconds)
        let ring = Self.createNativeRing(physicalBytes: physical)
        cRingHandle = ring.map(SendableOpaquePointer.init)
        ringMeterHandle = (ring == nil ? nil : Self.createNativeRingMeter()).map(SendableOpaquePointer.init)
        guard ring != nil else { return }
        publishFormat(format)
        let wanted = Self.bytes(for: format, seconds: capacitySeconds)
        _ = Self.applyCapacity(wanted, format: format, ring: ring)
        let ceiling = Self.bytes(for: format, seconds: quantap_pcm_ring_default_live_fill_ceiling_seconds())
        setProducerCeilingBytes(ceiling)
    }

    static func destroyNativeRingMeter(_ meter: OpaquePointer?) {
        quantap_pcm_ring_meter_destroy(meter)
    }

    static func destroyNativeRing(_ ring: OpaquePointer?) {
        quantap_pcm_ring_storage_destroy(ring)
    }

    deinit {
        Self.destroyNativeRingMeter(ringMeter)
        Self.destroyNativeRing(cRing)
    }

    static func createNativeRing(physicalBytes: Int) -> OpaquePointer? {
        quantap_pcm_ring_storage_create(physicalBytes)
    }

    static func createNativeRingMeter() -> OpaquePointer? {
        quantap_pcm_ring_meter_create()
    }

    static func physicalCapacity(of ring: OpaquePointer?) -> Int {
        Int(quantap_pcm_ring_storage_physical_capacity(ring))
    }

    var physicalCapacityBytes: Int {
        Self.physicalCapacity(of: cRing)
    }

    static func capacityTarget(_ wanted: Int, format: StreamFormat, ring: OpaquePointer?) -> Int {
        let bpf = max(format.bytesPerFrame, 1)
        let physical = physicalCapacity(of: ring)
        let bound = (physical / bpf) * bpf
        let aligned = (max(wanted, bpf) / bpf) * bpf
        return bound > 0 ? min(aligned, bound) : aligned
    }

    static func applyCapacity(_ wanted: Int, format: StreamFormat, ring: OpaquePointer?) -> Int {
        let target = capacityTarget(wanted, format: format, ring: ring)
        return Int(quantap_pcm_ring_storage_set_capacity(ring, target))
    }

    var availableBytes: Int {
        Int(quantap_pcm_ring_storage_available(cRing))
    }

    @discardableResult
    func dropBytes(_ n: Int) -> Int {
        Int(quantap_pcm_ring_storage_drop(cRing, n))
    }

    var producerCeilingBytes: Int {
        Int(quantap_pcm_ring_storage_producer_ceiling(cRing))
    }

    var bufferedSeconds: Double {
        seconds(for: availableBytes)
    }

    var capacitySeconds: Double {
        seconds(for: capacityBytes)
    }

    var overflowDropCount: UInt64 {
        overflowDrops.load(ordering: .relaxed)
    }

    func tryStats() -> (fill: Double, seconds: Double, holding: Bool)? {
        let queued = Int(quantap_pcm_ring_storage_published(cRing))
        let fill = capacityBytes > 0 ? Double(queued) / Double(capacityBytes) : 0
        return (fill, seconds(for: queued), gate.withLock { $0.mode == .hold })
    }

    func setMode(_ mode: Mode) {
        let notify = gate.withLock { g -> (@Sendable () -> Void)? in
            let becameLive = mode == .live && g.mode != .live
            g.mode = mode
            updateLiveCeiling(&g)
            if becameLive {
                let avail = availableBytes
                let ceiling = producerCeilingBytes
                if ceiling > 0, avail > ceiling {
                    _ = dropBytes(avail - ceiling)
                }
            }
            return g.onPackTransportChange
        }
        notify?()
    }

    func dropAvailable() {
        let n = availableBytes
        if n > 0 { _ = dropBytes(n) }
    }

    func discardNewest(frames: Int) {
        let bpf = max(format.bytesPerFrame, 1)
        let bytes = max(0, frames) * bpf
        if bytes > 0 { _ = quantap_pcm_ring_storage_discard_newest(cRing, bytes) }
    }

    func wipe() {
        quantap_pcm_ring_storage_wipe(cRing)
        noteExternalWipe()
    }

    func noteExternalWipe() {
        writtenBytesSinceReset.store(0, ordering: .relaxed)
        clearPeakLatches()
    }

    func resetForSetup(format: StreamFormat) {
        reset(to: format)
        setMode(.hold)
    }

    func dropToLive() {
        gate.withLock { trimToLive(&$0) }
    }

    func dropToSeconds(_ seconds: Double) {
        gate.withLock { _ in
            let keep = Self.bytes(for: format, seconds: quantap_pcm_ring_clamp_live_seconds(seconds))
            let avail = availableBytes
            if avail > keep {
                _ = dropBytes(avail - keep)
            }
        }
    }

    func ingestPeaks() -> (peakL: Float, peakR: Float) {
        var l: Float = 0
        var r: Float = 0
        quantap_pcm_ring_meter_peek_ingest_slices(ringMeter, &l, &r)
        return (peakL: l, peakR: r)
    }

    func takeIngestPeaks() -> (peakL: Float, peakR: Float) {
        var l: Float = 0
        var r: Float = 0
        quantap_pcm_ring_meter_take_ingest(ringMeter, &l, &r)
        return (peakL: l, peakR: r)
    }

    func takeDisplayPeaks() -> (peakL: Float, peakR: Float) {
        var l: Float = 0
        var r: Float = 0
        quantap_pcm_ring_meter_take_display(ringMeter, &l, &r)
        return (peakL: l, peakR: r)
    }

    func ingestHasSignal() -> Bool {
        let peaks = ingestPeaks()
        return quantap_pcm_ring_ingest_has_signal(peaks.peakL, peaks.peakR) != 0
    }

    func write(_ bytes: Data) {
        bytes.withUnsafeBytes { raw in
            if let base = raw.baseAddress {
                write(bytes: base, length: raw.count)
            }
        }
    }

    func write(bytes: UnsafeRawPointer, length: Int) {
        write(bytes: bytes, length: length, peakL: nil, peakR: nil)
    }

    func write(bytes: UnsafeRawPointer, length: Int, peakL: Float?, peakR: Float?, countOverflow: Bool = true) {
        guard length > 0 else { return }
        let fmt = format
        let bpf = max(fmt.bytesPerFrame, 1)
        var dropped: Int32 = 0
        var probedL: Float = 0
        var probedR: Float = 0
        let written = quantap_pcm_ring_write(
            rawRingPointer(),
            bytes,
            Int32(length),
            Int32(bpf),
            Int32(max(fmt.channels, 1)),
            Int32(fmt.bitDepth),
            fmt.isFloat ? 1 : 0,
            &dropped,
            &probedL,
            &probedR
        )
        if countOverflow, dropped != 0 { noteOverflowDrop() }
        if written > 0 {
            if let peakL, let peakR {
                noteIngest(l: peakL, r: peakR)
            } else {
                noteIngest(l: probedL, r: probedR)
            }
        }
        if written > 0 {
            _ = writtenBytesSinceReset.wrappingAdd(Int(written), ordering: .relaxed)
        }
    }
}

extension PCMRingBuffer {
    func read(maxLength: Int) -> Data {
        let cap = max(maxLength, 0)
        guard cap > 0 else { return Data() }
        var out = Data(count: cap)
        let copied = out.withUnsafeMutableBytes { dest -> Int in
            guard let base = dest.baseAddress else { return 0 }
            return read(into: base, maxLength: cap)
        }
        if copied <= 0 { return Data() }
        if copied < cap {
            out.removeLast(cap - copied)
        }
        return out
    }

    func read(into dest: UnsafeMutableRawPointer, maxLength: Int) -> Int {
        guard capacityBytes > 0, maxLength > 0 else { return 0 }
        let fmt = format
        var peakL: Float = 0
        var peakR: Float = 0
        let readBytes = Int(quantap_pcm_ring_read(
            rawRingPointer(),
            dest,
            Int32(maxLength),
            Int32(max(fmt.bytesPerFrame, 1)),
            Int32(max(fmt.channels, 1)),
            Int32(fmt.bitDepth),
            fmt.isFloat ? 1 : 0,
            &peakL,
            &peakR
        ))
        if readBytes > 0 {
            noteOutput(l: peakL, r: peakR)
        }
        return readBytes
    }
}
