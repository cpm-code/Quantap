import CoreAudio
import Foundation

struct BitExactPlayFacts: Equatable, Sendable {
    var ingestOn: Bool
    var musicPlaying: Bool
    var holdCause: LocalDACHoldCause
    var isLocalDACMode: Bool
    var localDACLive: Bool
    var usbVolume: Bool
    var integerClient: Bool
    var integerDeclined: Bool
}

enum MixHuntReady {
    static func localDACMayUnmute(_ cadence: TapCadenceReady) -> Bool {
        quantap_mix_hunt_ready_may_unmute(cadence.matches ? 1 : 0, cadence.lost ? 1 : 0, cadence.measuredHz) != 0
    }

    static func localDACMayUnmute(
        tapCadenceMatches: Bool,
        cadenceLost: Bool,
        measuredHz: Double
    ) -> Bool {
        localDACMayUnmute(TapCadenceReady(matches: tapCadenceMatches, lost: cadenceLost, measuredHz: measuredHz))
    }
}

enum MixSwitchPlaybackAction: Equatable, Sendable, CaseIterable {
    case keepPlaying
    case restoreLevel
    case restampOutput
    case holdMuted

    var logName: String {
        switch self {
        case .keepPlaying: "keep"
        case .restoreLevel: "level"
        case .restampOutput: "restamp"
        case .holdMuted: "hold"
        }
    }

    init(cCode: Int32) {
        self = policyFromCode(cCode, unknown: .holdMuted)
    }

    static func fromNative(
        mayUnmute: Bool,
        packMatches: Bool,
        outputLive: Bool,
        pipeMatches: Bool,
        clockMatches: Bool,
        dacRendering: Bool,
        digitallySilent: Bool
    ) -> MixSwitchPlaybackAction {
        MixSwitchPlaybackAction(cCode: quantap_mix_switch_playback_action(
            mayUnmute ? 1 : 0,
            packMatches ? 1 : 0,
            outputLive ? 1 : 0,
            pipeMatches ? 1 : 0,
            clockMatches ? 1 : 0,
            dacRendering ? 1 : 0,
            digitallySilent ? 1 : 0
        ))
    }
}

enum GridHuntSnapshot {
    static func chrome(_ hunt: OpaquePointer?) -> QuantapGridHuntChrome {
        var status = QuantapGridHuntChrome()
        quantap_grid_hunt_chrome(hunt, &status)
        return status
    }

    static func isArmed(_ hunt: OpaquePointer?) -> Bool {
        chrome(hunt).armed != 0
    }

    static func lastDecision(_ hunt: OpaquePointer?) -> QuantapGridHuntDecision {
        chrome(hunt).lastDecision
    }

    static func triedMask(_ hunt: OpaquePointer?) -> UInt32 {
        chrome(hunt).triedMask
    }
}

enum MusicProcessTap: Equatable, Sendable {
    case deviceStream
    case none

    static func createLine(status: OSStatus, tapID: AudioObjectID) -> String {
        if status == noErr, tapID == kAudioObjectUnknown || tapID == 0 {
            return "create-tap noErr tapID=0 (invalid description)"
        }
        return "create-tap status=\(status) tapID=\(tapID)"
    }
}

typealias SyntheticBitDepth = QuantapSyntheticBitDepth
typealias SyntheticStereoMode = QuantapSyntheticStereoMode
typealias SyntheticTestPatternGenerator = QuantapSyntheticTestPatternGenerator

extension QuantapSyntheticBitDepth: Equatable, Hashable {
    var bytesPerSample: Int {
        Int(rawValue) / 8
    }
}

extension QuantapSyntheticStereoMode: Equatable, Hashable {
    var bitTestLabel: String {
        QuantapCString.decode(quantap_synthetic_stereo_bit_test_label(Int32(rawValue)))
    }
}

extension QuantapSyntheticTestPatternGenerator {
    var depth: SyntheticBitDepth {
        SyntheticBitDepth(rawValue: SyntheticBitDepth.RawValue(depthValue)) ?? .int24
    }

    var sampleRate: Double {
        sampleRateValue
    }

    var stereo: SyntheticStereoMode {
        SyntheticStereoMode(rawValue: SyntheticStereoMode.RawValue(stereoValue)) ?? .identical
    }

    var cycle: [Int32] {
        let count = max(0, Int(cycleCount))
        guard count > 0 else { return [] }
        return withUnsafePointer(to: cycleBuf) { ptr in
            ptr.withMemoryRebound(to: Int32.self, capacity: count) { base in
                Array(UnsafeBufferPointer(start: base, count: count))
            }
        }
    }

    init(
        depth: SyntheticBitDepth,
        sampleRate: Double = StreamFormat.cdRate,
        stereo: SyntheticStereoMode = .identical,
        cycle: [Int32]? = nil
    ) {
        self.init()
        let custom = cycle
        let count = custom?.count ?? 0
        let buf = UnsafeMutablePointer<Int32>.allocate(capacity: max(count, 1))
        defer { buf.deallocate() }
        if let custom {
            for i in 0..<count {
                buf[i] = custom[i]
            }
        }
        quantap_synthetic_generator_init(
            Int32(depth.rawValue),
            sampleRate,
            Int32(stereo.rawValue),
            custom == nil ? nil : buf,
            Int32(count),
            &self
        )
    }

    mutating func reset() {
        quantap_synthetic_generator_reset(&self)
    }

    mutating func nextPackedFrames(_ frames: Int) -> Data {
        let n = max(frames, 0)
        let bpp = depth.bytesPerSample
        var data = Data(count: n * 2 * bpp)
        guard n > 0 else { return data }
        let written = data.withUnsafeMutableBytes { raw -> Int32 in
            guard let base = raw.bindMemory(to: UInt8.self).baseAddress else { return 0 }
            return quantap_synthetic_generator_next_packed(&self, Int32(n), base, Int32(raw.count))
        }
        if written == 0 { return Data() }
        return data
    }

    mutating func nextIntegerFrames(_ frames: Int) -> [Int32] {
        let n = max(frames, 0)
        var out = [Int32](repeating: 0, count: n * 2)
        guard n > 0 else { return out }
        let written = out.withUnsafeMutableBufferPointer { buf in
            quantap_synthetic_generator_next_integer(&self, Int32(n), buf.baseAddress, Int32(buf.count))
        }
        return Array(out.prefix(Int(written)))
    }

    static func storePacked(_ code: Int32, bits: SyntheticBitDepth, dest: UnsafeMutablePointer<UInt8>) {
        quantap_synthetic_store_packed(code, Int32(bits.rawValue), dest)
    }

    static func lfsr16(count: Int, seed: UInt16 = 0xACE1) -> [Int16] {
        var out = [Int16](repeating: 0, count: max(count, 0))
        out.withUnsafeMutableBufferPointer { buf in
            guard let base = buf.baseAddress, buf.count > 0 else { return }
            quantap_synthetic_lfsr16(Int32(buf.count), seed, base)
        }
        return out
    }

    static func lfsr24(count: Int, seed: UInt32 = 0xAC_E1C3) -> [Int32] {
        var out = [Int32](repeating: 0, count: max(count, 0))
        out.withUnsafeMutableBufferPointer { buf in
            guard let base = buf.baseAddress, buf.count > 0 else { return }
            quantap_synthetic_lfsr24(Int32(buf.count), seed, base)
        }
        return out
    }

    static func lfsr32(count: Int, seed: UInt32 = 0xACE1_C0DE) -> [Int32] {
        var out = [Int32](repeating: 0, count: max(count, 0))
        out.withUnsafeMutableBufferPointer { buf in
            guard let base = buf.baseAddress, buf.count > 0 else { return }
            quantap_synthetic_lfsr32(Int32(buf.count), seed, base)
        }
        return out
    }
}
