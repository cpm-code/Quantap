import AudioToolbox
import CoreAudio
import Foundation

enum DACIntegerFill {
    static func floatClient(rate: Double, channels: UInt32 = 2) -> AudioStreamBasicDescription {
        AudioTapCanonical.planarFloat32(sampleRate: rate, channels: channels)
    }

    static func clientCandidates(
        physical: AudioStreamBasicDescription,
        rate: Double
    ) -> [AudioStreamBasicDescription] {
        var physical = physical
        var buffer = [AudioStreamBasicDescription](
            repeating: AudioStreamBasicDescription(),
            count: 2
        )
        let count = buffer.withUnsafeMutableBufferPointer { raw in
            quantap_dac_integer_client_candidates(&physical, rate, raw.baseAddress, 2)
        }
        return Array(buffer.prefix(Int(count)))
    }

    static func layout(from asbd: AudioStreamBasicDescription) -> DACIntegerLayout? {
        var asbd = asbd
        var out = QuantapDACIntegerLayout()
        guard quantap_dac_integer_layout(&asbd, &out) != 0 else { return nil }
        return DACIntegerLayout(
            planar: out.planar != 0,
            containerBytes: Int(out.containerBytes),
            bits: Int(out.bits),
            payloadBits: Int(out.payloadBits),
            alignedHigh: out.alignedHigh != 0,
            channels: Int(out.channels)
        )
    }

    static func physicalMatchesClientRate(_ physical: AudioStreamBasicDescription, clock: Double) -> Bool {
        quantap_local_dac_rate_matches_pipe(physical.mSampleRate, clock) != 0
    }

    @discardableResult
    static func fill(
        abl: UnsafeMutableAudioBufferListPointer,
        packed: UnsafePointer<UInt8>,
        frames: Int,
        gotFrames: Int,
        pipeBytesPerSample: Int,
        layout: DACIntegerLayout,
        gain: Float
    ) -> (peakL: Float, peakR: Float) {
        var dither = HPTPDFDither()
        return fill(
            abl: abl,
            packed: packed,
            frames: frames,
            gotFrames: gotFrames,
            pipeBytesPerSample: pipeBytesPerSample,
            layout: layout,
            gain: gain,
            dither: &dither
        )
    }

    @discardableResult
    static func fill(
        abl: UnsafeMutableAudioBufferListPointer,
        packed: UnsafePointer<UInt8>,
        frames: Int,
        gotFrames: Int,
        pipeBytesPerSample: Int,
        layout: DACIntegerLayout,
        gain: Float,
        dither: inout HPTPDFDither
    ) -> (peakL: Float, peakR: Float) {
        fill(
            abl: abl,
            packed: packed,
            frames: frames,
            gotFrames: gotFrames,
            pipeBytesPerSample: pipeBytesPerSample,
            layout: layout,
            gain: gain,
            gainEnd: gain,
            dither: &dither
        )
    }

    @discardableResult
    static func fill(
        abl: UnsafeMutableAudioBufferListPointer,
        packed: UnsafePointer<UInt8>,
        frames: Int,
        gotFrames: Int,
        pipeBytesPerSample: Int,
        layout: DACIntegerLayout,
        gain: Float,
        gainEnd: Float,
        dither: inout HPTPDFDither
    ) -> (peakL: Float, peakR: Float) {
        let peaks = dither.fillIntegerSlice(
            abl: abl.unsafeMutablePointer,
            packed: packed,
            frames: Int32(frames),
            gotFrames: Int32(gotFrames),
            pipeBytesPerSample: Int32(pipeBytesPerSample),
            containerBytes: Int32(layout.containerBytes),
            bits: Int32(layout.bits),
            alignedHigh: layout.alignedHigh ? 1 : 0,
            gain: gain,
            gainEnd: gainEnd
        )
        return (peaks.peakL, peaks.peakR)
    }

    static func softwareVolumeScale(gain: Double, pipeBPS: Int, grid: DACDeviceGrid) -> Double {
        quantap_software_volume_scale(gain, Int32(pipeBPS), Int32(grid.bits))
    }

    static func softwareVolumeWord(
        _ sample: Int32,
        scale: Double,
        grid: DACDeviceGrid,
        dither: Double
    ) -> Int32 {
        quantap_software_volume_word(sample, scale, Int32(grid.bits), Int32(grid.placementShift), dither)
    }

    static func meterPeaks(
        abl: UnsafeMutableAudioBufferListPointer,
        frames: Int,
        layout: DACIntegerLayout
    ) -> (l: Float, r: Float) {
        let n = max(frames, 0)
        guard n > 0 else { return (0, 0) }
        if layout.planar, abl.count >= 2,
           let left = abl[0].mData?.assumingMemoryBound(to: UInt8.self),
           let right = abl[1].mData?.assumingMemoryBound(to: UInt8.self) {
            let peaks = quantap_meter_peaks(
                left, right, Int32(n), 1, Int32(layout.channels),
                Int32(layout.containerBytes), Int32(layout.bits),
                layout.alignedHigh ? 1 : 0
            )
            return (peaks.l, peaks.r)
        }
        guard let interleaved = abl.first?.mData?.assumingMemoryBound(to: UInt8.self) else {
            return (0, 0)
        }
        let peaks = quantap_meter_peaks(
            interleaved, nil, Int32(n), 0, Int32(layout.channels),
            Int32(layout.containerBytes), Int32(layout.bits),
            layout.alignedHigh ? 1 : 0
        )
        return (peaks.l, peaks.r)
    }

    static func readClient(_ src: UnsafePointer<UInt8>, index: Int, layout: DACIntegerLayout) -> Int32 {
        quantap_dac_integer_read_client(
            src,
            Int32(index),
            Int32(layout.containerBytes),
            Int32(layout.bits),
            layout.alignedHigh ? 1 : 0
        )
    }

    static func unityCopiesPackedBytes(pipeBPS: Int, layout: DACIntegerLayout) -> Bool {
        quantap_unity_copies_packed_bytes(Int32(pipeBPS), Int32(layout.containerBytes), Int32(layout.bits)) != 0
    }

    static func narrowedToInt16(_ sample: Int32, pipeBPS: Int) -> Int32 {
        quantap_narrowed_to_int16(sample, Int32(pipeBPS))
    }

    static func narrowedToInt24(_ sample: Int32) -> Int32 {
        quantap_narrowed_to_int24(sample)
    }

    static func signExtend24(_ v: Int32) -> Int32 {
        quantap_dac_integer_sign_extend_24(v)
    }
}

enum DACControlSnapshotDoor {
    static func read(_ loop: OpaquePointer?) -> QuantapDACControlSnapshot {
        guard let loop else { return QuantapDACControlSnapshot() }
        var snap = QuantapDACControlSnapshot()
        quantap_control_dac_snapshot(loop, &snap)
        return snap
    }

    static func ticketDone(_ ticket: UInt64, loop: OpaquePointer?) -> Bool {
        read(loop).doneTicket >= ticket
    }
}

struct DeadlineTransportSnapshot: Equatable {
    var ring: UnsafeMutableRawPointer?
    var sampleRate: Double
    var channels: Int32
    var bytesPerFrame: Int32
    var clientIsFloat: Int32
    var containerBytes: Int32
    var bits: Int32
    var alignedHigh: Int32
    var live: Int32
    var egressAccepting: Int32
    var usbPassthrough: Int32
}

typealias DACDeviceGrid = QuantapDACDeviceGrid

extension QuantapDACDeviceGrid {
    static func == (lhs: QuantapDACDeviceGrid, rhs: QuantapDACDeviceGrid) -> Bool {
        lhs.bitsCode == rhs.bitsCode && lhs.placementShiftCode == rhs.placementShiftCode
    }

    init(bits: Int, placementShift: Int) {
        self.init(bitsCode: Int32(bits), placementShiftCode: Int32(placementShift))
    }

    var bits: Int {
        Int(bitsCode)
    }

    var placementShift: Int {
        Int(placementShiftCode)
    }

    static func of(_ layout: DACIntegerLayout) -> DACDeviceGrid {
        var bits: Int32 = 0
        var shift: Int32 = 0
        quantap_dac_device_grid(Int32(layout.containerBytes), Int32(layout.bits), layout.alignedHigh ? 1 : 0, &bits, &shift)
        return DACDeviceGrid(bits: Int(bits), placementShift: Int(shift))
    }

    var maxValue: Double {
        quantap_dac_device_grid_max_value(Int32(bits))
    }

    var minValue: Double {
        quantap_dac_device_grid_min_value(Int32(bits))
    }
}
