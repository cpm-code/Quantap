@testable import Quantap
import Testing

extension SyntheticTapPipelineTests {
    func bitExactPathSnap(
        source: BitExactDiagnosticSourceKind = .synthetic(
            depth: .int24,
            rateLabel: "44.1 kHz",
            stereo: .identical
        ),
        tapOut: HopWidth = .int24,
        tapQuality: String = "bit-perfect",
        handoff: HopWidth = .int24,
        packed: HopWidth = .int24,
        packedRate: String = "44.1 kHz",
        dspOn: Bool = false,
        always24: Bool = false,
        always24Parked: Bool = false,
        showsHTTP: Bool = false,
        httpSending: Bool = false,
        showsDAC: Bool = true,
        auhal: HopWidth = .int24,
        device: HopWidth = .int24,
        integerClient: Bool = true,
        integerDeclined: Bool = false,
        usbVolume: Bool = true,
        deviceName: String = "FiiO KA3",
        remaining: Int? = 4,
        active: Bool = true,
        ingestOn: Bool = true,
        musicPlaying: Bool = false
    ) -> BitExactPathSnapshot {
        AudioTestHelpers.bitExactPathSnap(
            source: source,
            tapOut: tapOut,
            tapQuality: tapQuality,
            handoff: handoff,
            packed: packed,
            packedRate: packedRate,
            dspOn: dspOn,
            always24: always24,
            always24Parked: always24Parked,
            showsHTTP: showsHTTP,
            httpSending: httpSending,
            showsDAC: showsDAC,
            auhal: auhal,
            device: device,
            integerClient: integerClient,
            integerDeclined: integerDeclined,
            usbVolume: usbVolume,
            deviceName: deviceName,
            remaining: remaining,
            active: active,
            ingestOn: ingestOn,
            musicPlaying: musicPlaying
        )
    }

    func makeWAV(
        rate: Int,
        depth: Int,
        pcm: Data,
        channels: Int = 2,
        audioFormat: UInt16 = 1,
        validBits: Int? = nil,
        containerBytes: Int? = nil,
        ieeeFloat: Bool = false
    ) -> Data {
        AudioTestHelpers.makeWAV(
            rate: rate,
            depth: depth,
            pcm: pcm,
            channels: channels,
            audioFormat: audioFormat,
            validBits: validBits,
            containerBytes: containerBytes,
            ieeeFloat: ieeeFloat
        )
    }

    func pad24To32(_ packed: Data, highAligned: Bool) -> Data {
        precondition(packed.count % 3 == 0)
        var out = Data(count: packed.count / 3 * 4)
        packed.withUnsafeBytes { srcRaw in
            out.withUnsafeMutableBytes { destRaw in
                guard let src = srcRaw.bindMemory(to: UInt8.self).baseAddress,
                      let dest = destRaw.bindMemory(to: UInt8.self).baseAddress else { return }
                let n = packed.count / 3
                for i in 0..<n {
                    let s = src.advanced(by: i * 3)
                    let d = dest.advanced(by: i * 4)
                    if highAligned {
                        d[0] = 0
                        d[1] = s[0]
                        d[2] = s[1]
                        d[3] = s[2]
                    } else {
                        d[0] = s[0]
                        d[1] = s[1]
                        d[2] = s[2]
                        d[3] = (s[2] & 0x80) != 0 ? 0xFF : 0
                    }
                }
            }
        }
        return out
    }

    func convertBlock(
        generator: inout SyntheticTestPatternGenerator,
        converter: CoreAudioIntegerToFloatConverter,
        frames: Int
    ) throws -> (left: [Float], right: [Float]) {
        let packed = generator.nextPackedFrames(frames)
        return try converter.convertPacked(packed, frames: frames)
    }

    func readI32LE(_ p: UnsafePointer<UInt8>) -> Int32 {
        let u = UInt32(p[0]) | UInt32(p[1]) << 8 | UInt32(p[2]) << 16 | UInt32(p[3]) << 24
        return Int32(bitPattern: u)
    }

    func withInterleavedABL(
        frames: Int,
        containerBytes: Int,
        body: (UnsafeMutableAudioBufferListPointer, UnsafeMutablePointer<UInt8>) -> Void
    ) {
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: containerBytes, body: body)
    }
}
