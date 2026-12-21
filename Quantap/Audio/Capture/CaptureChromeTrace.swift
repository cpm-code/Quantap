import AppKit
import AudioToolbox
import CoreAudio
import Foundation

enum AudioTapCanonical {
    static func planarFloat32(sampleRate: Double, channels: UInt32 = 2) -> AudioStreamBasicDescription {
        var asbd = AudioStreamBasicDescription()
        quantap_audio_tap_canonical_planar_float32(sampleRate, channels, &asbd)
        return asbd
    }
}

struct SyntheticTapClip {
    let format: AudioStreamBasicDescription
    let left: [Float]
    let right: [Float]

    static func generator(_ gen: SyntheticTestPatternGenerator, sampleRate: Double) throws -> SyntheticTapClip {
        var gen = gen
        let frames = gen.cycle.count
        let packed = gen.nextPackedFrames(frames)
        let converter = try CoreAudioIntegerToFloatConverter(
            sampleRate: sampleRate,
            channels: 2,
            bitsPerChannel: Int(gen.depth.rawValue)
        )
        let (left, right) = try converter.convertPacked(packed, frames: frames)
        let format = AudioTapCanonical.planarFloat32(sampleRate: sampleRate)
        return SyntheticTapClip(format: format, left: left, right: right)
    }

    static func wav(_ file: BitExactWAVFile) throws -> SyntheticTapClip {
        let frames = file.pcm.count / file.format.bytesPerFrame
        guard frames > 0 else {
            throw AudioTapSourceError.converterUnavailable
        }
        let converter = try CoreAudioIntegerToFloatConverter(
            sampleRate: file.format.sampleRate,
            channels: UInt32(file.format.channels),
            bitsPerChannel: file.format.bitDepth
        )
        let (left, right) = try converter.convertPacked(file.pcm, frames: frames)
        let format = AudioTapCanonical.planarFloat32(sampleRate: file.format.sampleRate)
        return SyntheticTapClip(format: format, left: left, right: right)
    }
}

enum AudioTapSourceError: LocalizedError {
    case osStatus(String, OSStatus)
    case converterUnavailable

    var errorDescription: String? {
        switch self {
        case .osStatus(let what, let status):
            "\(what) failed (\(status))"
        case .converterUnavailable:
            "AudioConverterRef could not be created for integer→Float32"
        }
    }
}

final class CoreAudioIntegerToFloatConverter {
    let bitsPerChannel: Int
    let sampleRate: Double
    let channels: UInt32
    private var converter: AudioConverterRef?
    private var usesPackedSource = true
    private var interleavedFloat = [Float]()
    private var unpacked32 = [Int32]()

    init(sampleRate: Double, channels: UInt32 = 2, bitsPerChannel: Int) throws {
        self.sampleRate = sampleRate
        self.channels = max(channels, 1)
        self.bitsPerChannel = bitsPerChannel
        let made = try Self.makeConverter(
            sampleRate: sampleRate,
            channels: self.channels,
            bitsPerChannel: bitsPerChannel
        )
        converter = made.converter
        usesPackedSource = made.packed
    }

    deinit {
        if let converter {
            _ = quantap_audio_converter_dispose(converter)
        }
    }

    func convertPacked(
        _ packed: Data,
        frames: Int
    ) throws -> (left: [Float], right: [Float]) {
        var left = [Float](repeating: 0, count: frames)
        var right = [Float](repeating: 0, count: frames)
        try packed.withUnsafeBytes { raw in
            guard let src = raw.baseAddress else {
                throw AudioTapSourceError.converterUnavailable
            }
            try left.withUnsafeMutableBufferPointer { lBuf in
                try right.withUnsafeMutableBufferPointer { rBuf in
                    guard let lp = lBuf.baseAddress, let rp = rBuf.baseAddress else {
                        throw AudioTapSourceError.converterUnavailable
                    }
                    try convertPackedInterleaved(source: src, frames: frames, left: lp, right: rp)
                }
            }
        }
        return (left, right)
    }

    func convertPackedInterleaved(
        source: UnsafeRawPointer,
        frames: Int,
        left: UnsafeMutablePointer<Float>,
        right: UnsafeMutablePointer<Float>
    ) throws {
        guard frames > 0, let converter else {
            throw AudioTapSourceError.converterUnavailable
        }
        let ch = Int(channels)
        let needed = frames * ch
        if interleavedFloat.count < needed {
            interleavedFloat = [Float](repeating: 0, count: needed)
        }
        if !usesPackedSource, unpacked32.count < needed {
            unpacked32 = [Int32](repeating: 0, count: needed)
        }
        let status: OSStatus = interleavedFloat.withUnsafeMutableBufferPointer { dest in
            guard let destBase = dest.baseAddress else {
                return OSStatus(kAudioHardwareIllegalOperationError)
            }
            if usesPackedSource {
                return quantap_audio_converter_convert_packed_to_planar(
                    converter,
                    1,
                    Int32(bitsPerChannel),
                    channels,
                    source,
                    UInt32(frames),
                    left,
                    right,
                    destBase,
                    UInt32(needed),
                    nil,
                    0
                )
            }
            return unpacked32.withUnsafeMutableBufferPointer { unpack in
                guard let unpackBase = unpack.baseAddress else {
                    return OSStatus(kAudioHardwareIllegalOperationError)
                }
                return quantap_audio_converter_convert_packed_to_planar(
                    converter,
                    0,
                    Int32(bitsPerChannel),
                    channels,
                    source,
                    UInt32(frames),
                    left,
                    right,
                    destBase,
                    UInt32(needed),
                    unpackBase,
                    UInt32(needed)
                )
            }
        }
        if status != noErr {
            throw AudioTapSourceError.osStatus("AudioConverter integer→float", status)
        }
    }

    private static func makeConverter(
        sampleRate: Double,
        channels: UInt32,
        bitsPerChannel: Int
    ) throws -> (converter: AudioConverterRef, packed: Bool) {
        var converter: AudioConverterRef?
        var packed: Int32 = 0
        let status = quantap_audio_converter_new_integer_to_float(sampleRate, channels, Int32(bitsPerChannel), &converter, &packed)
        guard status == noErr, let converter else {
            throw AudioTapSourceError.converterUnavailable
        }
        return (converter, packed != 0)
    }
}

extension QuantapMusicPlayerInfo {
    private static func packedUserInfo(_ userInfo: [AnyHashable: Any]) -> [CChar] {
        var blob = Data()
        func append(_ s: String) {
            blob.append(contentsOf: s.utf8)
            blob.append(0)
        }
        for (key, value) in userInfo {
            guard let keyText = key as? String else { continue }
            let text: String
            if let s = value as? String {
                text = s
            } else if let n = value as? NSNumber {
                text = n.stringValue
            } else if let i = value as? Int64 {
                text = String(i)
            } else if let i = value as? Int {
                text = String(i)
            } else if let d = value as? Double {
                text = String(d)
            } else {
                continue
            }
            append(keyText)
            append(text)
        }
        blob.append(0)
        return blob.withUnsafeBytes { raw in
            Array(raw.bindMemory(to: CChar.self))
        }
    }

    static func trackKey(userInfo: [AnyHashable: Any]) -> String? {
        let packed = packedUserInfo(userInfo)
        return QuantapCString.fillIf(512) { buf, cap in
            quantap_music_player_info_track_key(packed, Int32(packed.count), buf, cap) > 0
        }
    }

    static func album(userInfo: [AnyHashable: Any]) -> String? {
        let packed = packedUserInfo(userInfo)
        return QuantapCString.fillIf(512) { buf, cap in
            quantap_music_player_info_album(packed, Int32(packed.count), buf, cap) > 0
        }
    }

    static func persistentID(userInfo: [AnyHashable: Any]) -> String? {
        let packed = packedUserInfo(userInfo)
        return QuantapCString.fillIf(128) { buf, cap in
            quantap_music_player_info_persistent_id(packed, Int32(packed.count), buf, cap) > 0
        }
    }

    static func playing(userInfo: [AnyHashable: Any]) -> Bool? {
        let packed = packedUserInfo(userInfo)
        let code = quantap_music_player_info_playing(packed, Int32(packed.count))
        if code < 0 { return nil }
        return code != 0
    }

    static func playbackPosition(userInfo: [AnyHashable: Any]) -> Double? {
        let packed = packedUserInfo(userInfo)
        var seconds: Double = 0
        let ok = quantap_music_player_info_playback_position(packed, Int32(packed.count), &seconds)
        return ok != 0 ? seconds : nil
    }

    static func totalTimeMs(userInfo: [AnyHashable: Any]) -> Int? {
        let packed = packedUserInfo(userInfo)
        var ms: Int64 = 0
        let ok = quantap_music_player_info_total_time_ms(packed, Int32(packed.count), &ms)
        return ok != 0 ? Int(clamping: ms) : nil
    }

    static func notePlaybackPosition(_ seconds: Double?) {
        if let seconds, seconds.isFinite, seconds >= 0 {
            quantap_music_player_position_note(seconds)
        } else {
            quantap_music_player_position_note(-1)
        }
    }

    static func makeTrackKey(artist: String, name: String) -> String {
        let need = max(artist.utf8.count + name.utf8.count + 4, 8)
        return QuantapCString.fill(need) { buf, cap in
            artist.withCString { a in
                name.withCString { n in
                    _ = quantap_music_player_make_track_key(a, n, buf, cap)
                }
            }
        }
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
            && lhs.hasTotalTimeMs == rhs.hasTotalTimeMs
            && lhs.totalTimeMs == rhs.totalTimeMs
    }

    var durationMs: Int? {
        get { hasTotalTimeMs != 0 ? Int(clamping: totalTimeMs) : nil }
        set {
            if let newValue, newValue > 0, newValue < 86_400_000 {
                hasTotalTimeMs = 1
                totalTimeMs = Int64(newValue)
            } else {
                hasTotalTimeMs = 0
                totalTimeMs = 0
            }
        }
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
