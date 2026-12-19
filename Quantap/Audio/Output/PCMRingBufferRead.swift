import Darwin
import Foundation
import Synchronization

extension PCMRingBuffer {
    func clearOverflowCount() {
        overflowDrops.store(0, ordering: .relaxed)
    }

    func reset(to format: StreamFormat) {
        let wanted = Self.bytes(for: format, seconds: Self.holdSeconds)
        let target = Self.capacityTarget(wanted, format: format, ring: cRing)
        var applied = Self.applyCapacity(wanted, format: format, ring: cRing)
        var tries = 0
        while applied != target, tries < 8 {
            wipe()
            // Wait out a mid-flight write/read before the next capacity attempt.
            var spins = 0
            while quantap_pcm_ring_io_busy(cRing) != 0, spins < 64 {
                sched_yield()
                spins += 1
            }
            applied = Self.applyCapacity(wanted, format: format, ring: cRing)
            tries += 1
        }
        // Keep the previous published format if capacity resize stayed busy, so old-rate PCM is never mislabeled.
        guard applied == target else { return }

        let notify = gate.withLock { g -> (@Sendable () -> Void)? in
            publishFormat(format)
            writtenBytesSinceReset.store(0, ordering: .relaxed)
            overflowDrops.store(0, ordering: .relaxed)
            updateLiveCeiling(&g)
            clearPeakLatches()
            return g.onPackTransportChange
        }
        notify?()
    }

    func noteOverflowDrop() {
        _ = overflowDrops.wrappingAdd(1, ordering: .relaxed)
    }

    func updateLiveCeiling(_ gate: inout Gate) {
        let ceiling: Int = if gate.mode == .hold {
            capacityBytes
        } else {
            Self.bytes(for: format, seconds: gate.liveFillCeilingSeconds)
        }
        setProducerCeilingBytes(ceiling)
    }

    func publishFormat(_ format: StreamFormat) {
        quantap_pcm_ring_set_format(
            cRing,
            QuantapPCMRingFormat(
                sampleRate: format.sampleRate,
                bitDepth: pipeInt(format.bitDepth),
                channels: pipeInt(format.channels),
                isFloat: format.isFloat ? 1 : 0
            )
        )
    }

    func loadFormat() -> StreamFormat {
        let pub = quantap_pcm_ring_load_format(cRing)
        return StreamFormat(
            sampleRate: pub.sampleRate,
            bitDepth: Int(pub.bitDepth),
            channels: Int(pub.channels),
            isFloat: pub.isFloat != 0
        )
    }

    func trimToLive(_ gate: inout Gate) {
        let limit = Self.bytes(for: format, seconds: gate.liveTargetSeconds)
        let avail = availableBytes
        if avail > limit {
            _ = dropBytes(avail - limit)
        }
    }

    func clearPeakLatches() {
        quantap_pcm_ring_meter_reset(ringMeter)
    }

    func latchOutputPeaks(l: Float, r: Float) {
        noteOutput(l: l, r: r)
    }

    func readHTTPPump(
        into dest: UnsafeMutableRawPointer,
        maxLength: Int,
        contentBytesPerFrame: Int,
        ringBytesPerFrame: Int
    ) -> Int {
        guard maxLength > 0, let ring = rawRingPointer() else { return 0 }
        let fmt = format
        let bpf = max(contentBytesPerFrame, 1)
        let ringBpf = max(ringBytesPerFrame, 1)
        let channels = max(fmt.channels, 1)
        let outBits = max((bpf / channels) * 8, 16)
        var peakL: Float = 0
        var peakR: Float = 0
        let readBytes = Int(
            ringBpf == bpf
                ? quantap_pcm_ring_read(
                    ring,
                    dest,
                    Int32(maxLength),
                    Int32(bpf),
                    Int32(channels),
                    Int32(outBits),
                    fmt.isFloat ? 1 : 0,
                    &peakL,
                    &peakR
                )
                : quantap_pcm_ring_read_sink(
                    ring,
                    dest,
                    Int32(maxLength),
                    Int32(ringBpf),
                    Int32(bpf),
                    Int32(channels),
                    Int32(outBits),
                    fmt.isFloat ? 1 : 0,
                    &peakL,
                    &peakR
                )
        )
        if readBytes > 0 {
            latchOutputPeaks(l: peakL, r: peakR)
        }
        return readBytes
    }

    func noteIngest(l: Float, r: Float) {
        quantap_pcm_ring_meter_note_ingest(ringMeter, l, r)
    }

    func noteOutput(l: Float, r: Float) {
        quantap_pcm_ring_meter_note_output(ringMeter, l, r)
    }

    func seconds(for byteCount: Int) -> Double {
        let fmt = format
        let bpf = max(fmt.bytesPerFrame, 1)
        return Double(byteCount) / Double(bpf * fmt.framesPerSecond)
    }

    static func bytes(for format: StreamFormat, seconds: Double) -> Int {
        let bpf = max(format.bytesPerFrame, 1)
        let minFrames = Int(quantap_pcm_ring_bytes_min_frames())
        guard seconds.isFinite, format.sampleRate.isFinite, format.sampleRate > 0 else {
            return bpf * minFrames
        }
        let frames = max(Int((seconds * Double(format.framesPerSecond)).rounded(.up)), minFrames)
        return bpf * frames
    }
}

extension UPnPSOAPAction {
    static func unescape(_ value: String) -> String {
        let len = Int32(value.utf8.count), need = Int(quantap_upnp_xml_unescape(value, len, nil, 0))
        guard need > 1 else { return "" }
        return QuantapCString.fill(need) { _ = quantap_upnp_xml_unescape(value, len, $0, $1) }
    }

    static func tag(_ xml: String, _ name: String) -> String? {
        element(xml, localName: name)
    }

    static func element(_ xml: String, localName: String) -> String? {
        text(xml, localName) { quantap_upnp_xml_element($0, $1, $2, $3, $4) }
    }

    static func tag(_ xml: String, prefix: String) -> String? {
        text(xml, prefix) { quantap_upnp_xml_tag_prefix($0, $1, $2, $3, $4) }
    }

    static func tag(_ xmlBytes: Data, prefix: String) -> String? {
        guard !xmlBytes.isEmpty else { return nil }
        return xmlBytes.withUnsafeBytes { raw in
            guard let ptr = raw.baseAddress?.assumingMemoryBound(to: CChar.self) else { return nil }
            let len = Int32(xmlBytes.count)
            return prefix.withCString { pref in
                let needed = quantap_upnp_xml_tag_prefix(ptr, len, pref, nil, 0)
                if needed <= 0 { return needed < 0 ? nil : "" }
                return QuantapCString.fillIf(Int(needed) + 1) {
                    quantap_upnp_xml_tag_prefix(ptr, len, pref, $0, $1) >= 0
                }
            }
        }
    }

    private static func text(_ xml: String, _ name: String, _ read: (UnsafePointer<CChar>?, Int32, UnsafePointer<CChar>?, UnsafeMutablePointer<CChar>?, Int32) -> Int32) -> String? {
        let len = Int32(xml.utf8.count), needed = read(xml, len, name, nil, 0)
        if needed <= 0 { return needed < 0 ? nil : "" }
        return QuantapCString.fillIf(Int(needed) + 1) { read(xml, len, name, $0, $1) >= 0 }
    }
}

final nonisolated class PCMFanout: @unchecked Sendable {
    private let source: PCMRingBuffer
    private let httpRing: PCMRingBuffer
    private let fan: OpaquePointer

    var rawFanout: OpaquePointer {
        fan
    }

    init(source: PCMRingBuffer, httpRing: PCMRingBuffer) {
        self.source = source
        self.httpRing = httpRing
        fan = quantap_fanout_create(
            source.rawRingPointer(),
            httpRing.rawRingPointer()
        )!
        publishFormat(source.format)
    }

    deinit {
        quantap_fanout_destroy(fan)
    }

    func reset(to format: StreamFormat) {
        httpRing.reset(to: format)
        httpRing.setMode(.live)
        publishFormat(format)
    }

    func wipePlayPathWithBarrier(packRing: PCMRingBuffer) {
        quantap_fanout_begin_wipe_barrier(fan)
        packRing.wipe()
        httpRing.wipe()
        quantap_fanout_end_wipe_barrier(fan)
    }

    func resetPlayPathWithBarrier(packRing: PCMRingBuffer, format: StreamFormat) {
        quantap_fanout_begin_wipe_barrier(fan)
        packRing.reset(to: format)
        reset(to: format)
        quantap_fanout_end_wipe_barrier(fan)
    }

    func setEgressLead(frames: Int) {
        quantap_fanout_set_lead_frames(fan, Int32(max(0, frames)))
    }

    func start() {
        publishFormat(source.format)
        quantap_fanout_start(fan)
    }

    func stop() {
        quantap_fanout_stop(fan)
    }

    func rawFanoutHandle() -> OpaquePointer {
        fan
    }

    private func publishFormat(_ format: StreamFormat) {
        quantap_fanout_set_format(
            fan,
            Int32(max(format.bytesPerFrame, 1)),
            Int32(max(format.channels, 1)),
            Int32(format.bitDepth),
            format.isFloat ? 1 : 0,
            Int32(FanoutPump.maxChunkFrames),
            FanoutPump.emptyPollSeconds(sampleRate: format.sampleRate)
        )
    }
}
