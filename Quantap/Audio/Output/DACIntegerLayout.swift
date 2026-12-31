import AudioToolbox
import CoreAudio
import Foundation

struct DACIntegerLayout: Equatable, Sendable {
    var planar: Bool
    var containerBytes: Int
    var bits: Int
    var payloadBits: Int = 0
    var alignedHigh: Bool
    var channels: Int

    var clientLabel: String {
        let planarTag = planar ? " planar" : ""
        let payload = payloadBits >= 16 ? payloadBits : bits
        if bits >= 32 {
            if payload >= 32 { return "int32\(planarTag)" }
            return (payload <= 16 ? "16-in-int32" : "24-in-int32") + planarTag
        }
        if bits == 16 { return "int16\(planarTag)" }
        if bits == 24 { return "int24\(planarTag)" }
        if containerBytes == 3 { return "int24\(planarTag)" }
        return "int\(bits)\(planarTag)"
    }
}

typealias DACHALClientKind = QuantapDACHALClientKind
typealias HPTPDFDither = QuantapHPTPDFDither

extension QuantapDACHALClientKind: Equatable {
    public static func == (lhs: Self, rhs: Self) -> Bool {
        guard lhs.kindCode == rhs.kindCode else { return false }
        guard lhs.kindCode == quantapDACHALClientInteger else { return true }
        return lhs.layout.planar == rhs.layout.planar
            && lhs.layout.containerBytes == rhs.layout.containerBytes
            && lhs.layout.bits == rhs.layout.bits
            && lhs.layout.payloadBits == rhs.layout.payloadBits
            && lhs.layout.alignedHigh == rhs.layout.alignedHigh
            && lhs.layout.channels == rhs.layout.channels
    }

    static let idle = makeKind(Int32(quantapDACHALClientIdle))
    static let float32 = makeKind(Int32(quantapDACHALClientFloat32))
    static let float32Declined = makeKind(Int32(quantapDACHALClientFloat32Declined))

    private static func makeKind(_ code: Int32) -> QuantapDACHALClientKind {
        var kind = QuantapDACHALClientKind()
        kind.kindCode = code
        return kind
    }

    var isIdle: Bool {
        kindCode == Int32(quantapDACHALClientIdle)
    }

    var isFloat32Declined: Bool {
        kindCode == Int32(quantapDACHALClientFloat32Declined)
    }

    var isInteger: Bool {
        kindCode == Int32(quantapDACHALClientInteger)
    }

    static func integer(_ layout: DACIntegerLayout) -> QuantapDACHALClientKind {
        var kind = QuantapDACHALClientKind()
        kind.kindCode = Int32(quantapDACHALClientInteger)
        kind.layout.planar = layout.planar ? 1 : 0
        kind.layout.containerBytes = Int32(layout.containerBytes)
        kind.layout.bits = Int32(layout.bits)
        kind.layout.payloadBits = Int32(layout.payloadBits)
        kind.layout.alignedHigh = layout.alignedHigh ? 1 : 0
        kind.layout.channels = Int32(layout.channels)
        return kind
    }

    var integerLayout: DACIntegerLayout? {
        guard isInteger else { return nil }
        return DACIntegerLayout(
            planar: layout.planar != 0,
            containerBytes: Int(layout.containerBytes),
            bits: Int(layout.bits),
            payloadBits: Int(layout.payloadBits),
            alignedHigh: layout.alignedHigh != 0,
            channels: Int(layout.channels)
        )
    }

    var shortLabel: String {
        if isInteger, let layout = integerLayout { return layout.clientLabel }
        if isIdle { return "—" }
        if isFloat32Declined { return "float32 · integer declined" }
        return "float32"
    }
}

extension QuantapHPTPDFDither: Equatable {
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
