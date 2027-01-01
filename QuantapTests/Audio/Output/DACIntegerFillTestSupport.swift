import AudioToolbox
import CoreAudio
import Foundation
@testable import Quantap

enum DACIntegerFill {
    static func floatClient(rate: Double, channels: UInt32 = 2) -> AudioStreamBasicDescription {
        AudioTapCanonical.planarFloat32(sampleRate: rate, channels: channels)
    }

    static func clientCandidates(
        physical: AudioStreamBasicDescription,
        rate: Double
    ) -> [AudioStreamBasicDescription] {
        var physical = physical
        return QuantapCBuffer.fill(2, default: AudioStreamBasicDescription()) { raw, cap in
            quantap_dac_integer_client_candidates(&physical, rate, raw, cap)
        }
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
}

extension HopWidth {
    static func physical(_ asbd: AudioStreamBasicDescription) -> HopWidth {
        physical(asbd, softwareVolume: false)
    }

    static func physical(_ asbd: AudioStreamBasicDescription, softwareVolume: Bool) -> HopWidth {
        let code = quantap_hop_width_physical(
            asbd.mFormatFlags & kAudioFormatFlagIsFloat != 0 ? 1 : 0,
            asbd.mFormatFlags & kAudioFormatFlagIsNonInterleaved != 0 ? 1 : 0,
            Int32(asbd.mChannelsPerFrame), Int32(asbd.mBytesPerFrame),
            Int32(asbd.mBitsPerChannel), softwareVolume ? 1 : 0
        )
        if code >= 0 { return fromNative(code) ?? .unknown }
        let device = HALDeviceVolume.integerPCMBitDepth(asbd)
            ?? DACIntegerFill.layout(from: asbd).map(\.bits)
            ?? 0
        guard device >= 16 else { return .unknown }
        return USBPhysicalMatrix.deviceHop(device)
    }
}

struct DeadlineTransportSnapshot: Equatable {
    var sampleRate: Double
    var bytesPerFrame: Int32
    var clientIsFloat: Int32
    var containerBytes: Int32
}

extension LocalDACClock {
    private static func roundHz(_ rate: Double) -> Int {
        Int(rate + (rate >= 0 ? 0.5 : -0.5))
    }

    private static func offRate(_ a: Double, _ b: Double) -> Bool {
        a >= 1 && b >= 1 && !rateMatches(a, b)
    }

    static func dacFormatText(_ a: AudioStreamBasicDescription?) -> String {
        guard let a, a.mSampleRate > 0 else { return "-" }
        let encoding = (a.mFormatFlags & kAudioFormatFlagIsFloat != 0) ? "float" : "int"
        return "\(roundHz(a.mSampleRate))/\(a.mBitsPerChannel)b/\(a.mBytesPerFrame)B/\(a.mChannelsPerFrame)ch/\(encoding)"
    }

    static func dacFormatMismatches(
        nominal: Double?,
        physical: AudioStreamBasicDescription?,
        client: AudioStreamBasicDescription?,
        xport: DeadlineTransportSnapshot?,
        ring: StreamFormat?,
        ringFormat: StreamFormat
    ) -> [String] {
        guard let xport else { return ["xport"] }
        var out: [String] = []
        let xr = xport.sampleRate
        if let nominal, offRate(nominal, xr) { out.append("nominalR") }
        if let physical, offRate(physical.mSampleRate, xr) { out.append("physR") }
        if let client, client.mSampleRate > 0 {
            if offRate(client.mSampleRate, xr) { out.append("clientR") }
            let clientIsFloat = (client.mFormatFlags & kAudioFormatFlagIsFloat) != 0
            if clientIsFloat != (xport.clientIsFloat != 0) { out.append("clientFloat") }
            let ch = client.mChannelsPerFrame
            let clientBytesPerSample = ch > 0 ? Int32(client.mBytesPerFrame / ch) : 0
            if clientBytesPerSample > 0, clientBytesPerSample != xport.containerBytes {
                out.append("clientBps")
            }
        }
        if let ring {
            if offRate(ring.sampleRate, xr) { out.append("ringR") }
            if Int32(ring.bytesPerFrame) != xport.bytesPerFrame { out.append("ringBpf") }
        }
        if offRate(ringFormat.sampleRate, xr) { out.append("ringFmtR") }
        if Int32(ringFormat.bytesPerFrame) != xport.bytesPerFrame { out.append("ringFmtBpf") }
        return out
    }
}

typealias DACDeviceGrid = QuantapDACDeviceGrid
typealias HPTPDFDither = QuantapHPTPDFDither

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
}

extension QuantapHPTPDFDither: @retroactive Equatable {
    public static func == (lhs: Self, rhs: Self) -> Bool {
        lhs.state == rhs.state && lhs.prevL == rhs.prevL && lhs.prevR == rhs.prevR
    }

    init(seed: UInt32 = 0x5EED_A11D) {
        self.init()
        state = seed
        prevL = 0
        prevR = 0
    }

    mutating func withLiveDitherState<R>(
        _ body: (
            UnsafeMutablePointer<UInt32>,
            UnsafeMutablePointer<Double>,
            UnsafeMutablePointer<Double>
        ) throws -> R
    ) rethrows -> R {
        try withUnsafeMutablePointer(to: &state) { s in
            try withUnsafeMutablePointer(to: &prevL) { l in
                try withUnsafeMutablePointer(to: &prevR) { r in
                    try body(s, l, r)
                }
            }
        }
    }

    mutating func gridWord(_ x: Double, block: Int32, pipeBytes: Int32, channel: Int32) -> Int32 {
        quantap_grid_word(x, block, pipeBytes, &state, &prevL, &prevR, channel)
    }

    mutating func fillIntegerSlice(
        abl: UnsafeMutablePointer<AudioBufferList>,
        packed: UnsafePointer<UInt8>,
        frames: Int32,
        gotFrames: Int32,
        pipeBytesPerSample: Int32,
        containerBytes: Int32,
        bits: Int32,
        alignedHigh: Int32,
        gain: Float,
        gainEnd: Float
    ) -> QuantapDACFillPeaks {
        quantap_dac_fill_integer(
            abl, packed, frames, gotFrames, pipeBytesPerSample,
            containerBytes, bits, alignedHigh, gain, gainEnd,
            &state, &prevL, &prevR
        )
    }
}
