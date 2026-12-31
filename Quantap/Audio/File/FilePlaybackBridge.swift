import AppKit
import Foundation

struct LocalAudioFileInfo: Equatable, Sendable {
    let sampleRate: Double
    let bitsPerSample: Int
    let channels: Int
    let totalFrames: UInt64
    let codec: String

    var durationSeconds: Double {
        guard sampleRate > 0 else { return 0 }
        return Double(totalFrames) / sampleRate
    }

    var formatSummary: String {
        let khz = StreamFormat.rateLabel(for: sampleRate)
        let ch = channels == 1 ? "mono" : "\(channels)ch"
        return "\(codec.isEmpty ? "PCM" : codec) · \(bitsPerSample)-bit · \(khz) · \(ch)"
    }

    var unsupportedReason: String? {
        if channels < 1 || channels > 2 {
            return loc("Unsupported channel count (\(channels)ch; max stereo)")
        }
        if sampleRate < 44_100 {
            return loc("Unsupported sample rate (\(StreamFormat.rateLabel(for: sampleRate)); min 44.1 kHz)")
        }
        if ![16, 24, 32].contains(bitsPerSample) {
            return loc("Unsupported bit depth (\(bitsPerSample)-bit)")
        }
        return nil
    }

    var isDSD: Bool {
        codec.hasPrefix("DSD")
    }

    static func dopCarrierRate(forCodec codec: String, sampleRate: Double = 0) -> Double? {
        DoPPolicy.carrierRate(forCodec: codec, sampleRate: sampleRate)
    }

    var dopCarrierRate: Double? {
        Self.dopCarrierRate(forCodec: codec, sampleRate: sampleRate)
    }

    var isSupportedForPlayback: Bool {
        unsupportedReason == nil
    }

    func frame(atSeconds seconds: Double) -> UInt64 {
        guard sampleRate > 0, seconds.isFinite, seconds > 0 else { return 0 }
        let raw = (seconds * sampleRate).rounded(.down)
        guard raw.isFinite, raw > 0 else { return 0 }
        guard raw < Double(totalFrames) else { return totalFrames }
        return UInt64(raw)
    }
}

struct LocalAudioTrackMetadata: Equatable, Sendable {
    let title: String
    let artist: String
    let album: String
    let albumArtist: String
    let year: String
    let genre: String
    let trackNumber: Int
    let trackTotal: Int
    let discNumber: Int
    let coverData: Data?
    let coverMime: String
    var replayGain: ReplayGainTags?
}

struct LocalFilePlaybackStatus: Equatable, Sendable {
    let active: Bool
    let paused: Bool
    let formatSwitchPending: Bool
    let reachedEOF: Bool
    let sampleRate: Double
    let currentFrame: UInt64
    let totalFrames: UInt64
    let transitionGen: UInt64
    var isDoP: Bool = false

    var currentSeconds: Double {
        guard sampleRate > 0 else { return 0 }
        return Double(currentFrame) / sampleRate
    }

    var durationSeconds: Double {
        guard sampleRate > 0 else { return 0 }
        return Double(totalFrames) / sampleRate
    }
}

enum FilePlaybackBridge {
    static let maxEmbeddedCoverBytes = 12 * 1_024 * 1_024

    static func supportsPath(_ path: String) -> Bool {
        path.withCString { quantap_file_supports_path($0) != 0 }
    }

    static func probeMetadata(path: String, loadCover: Bool = false) -> (info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata)? {
        var rawInfo = QuantapAudioFileInfo()
        var rawMeta = QuantapAudioFileMetadata()
        var coverData: Data?

        if loadCover {
            var buf = [UInt8](repeating: 0, count: 512 * 1_024)
            let ok = path.withCString { cPath in
                buf.withUnsafeMutableBufferPointer { ptr in
                    quantap_file_probe_metadata(cPath, &rawInfo, &rawMeta, ptr.baseAddress, UInt32(ptr.count), 1) != 0
                }
            }
            guard ok else { return nil }
            let expectedCover = Int(rawMeta.coverByteCount)
            if expectedCover > 0, expectedCover <= buf.count {
                coverData = Data(buf.prefix(expectedCover))
            } else if expectedCover > buf.count, expectedCover <= maxEmbeddedCoverBytes {
                var largeBuf = [UInt8](repeating: 0, count: expectedCover)
                let copied = path.withCString { cPath in
                    largeBuf.withUnsafeMutableBufferPointer { ptr in
                        quantap_file_probe_metadata(cPath, nil, nil, ptr.baseAddress, UInt32(expectedCover), 1) != 0
                    }
                }
                if copied {
                    coverData = Data(largeBuf)
                }
            }
        } else {
            let ok = path.withCString {
                quantap_file_probe_metadata($0, &rawInfo, &rawMeta, nil, 0, 0) != 0
            }
            guard ok else { return nil }
        }

        let info = makeInfo(from: rawInfo)
        let rg = ReplayGainTags(
            trackGainDb: rawMeta.hasReplayGainTrackDb != 0 ? Double(rawMeta.replayGainTrackDb) : nil,
            albumGainDb: rawMeta.hasReplayGainAlbumDb != 0 ? Double(rawMeta.replayGainAlbumDb) : nil,
            trackPeak: rawMeta.hasReplayGainTrackPeak != 0 ? Double(rawMeta.replayGainTrackPeak) : nil,
            albumPeak: rawMeta.hasReplayGainAlbumPeak != 0 ? Double(rawMeta.replayGainAlbumPeak) : nil
        )
        let meta = LocalAudioTrackMetadata(
            title: quantapBridgedFixedCString(rawMeta.title),
            artist: quantapBridgedFixedCString(rawMeta.artist),
            album: quantapBridgedFixedCString(rawMeta.album),
            albumArtist: quantapBridgedFixedCString(rawMeta.albumArtist),
            year: quantapBridgedFixedCString(rawMeta.year),
            genre: quantapBridgedFixedCString(rawMeta.genre),
            trackNumber: Int(rawMeta.trackNumber),
            trackTotal: Int(rawMeta.trackTotal),
            discNumber: Int(rawMeta.discNumber),
            coverData: coverData,
            coverMime: quantapBridgedFixedCString(rawMeta.coverMime),
            replayGain: rg.isEmpty ? nil : rg
        )
        return (info, meta)
    }

    static func setUpstreamSource(_ source: InputSourceMode) {
        let raw = source == .localFiles ? quantapUpstreamSourceFile.rawValue : quantapUpstreamSourceMusicTap.rawValue
        quantap_source_to_sink_set_upstream_source(Int32(raw))
    }

    static func start(
        path: String,
        nextPath: String?,
        outputDevice: UInt32,
        endpointBits: Int32,
        dspOn: Bool,
        multiplier: Int32,
        startFrame: UInt64 = 0,
        startPaused: Bool = false,
        dopEnabled: Bool = false,
        nextDopEnabled: Bool = false,
        dsdLowPassHz: Int32 = 0,
        dsdGainDb: Int32 = 0
    ) -> Bool {
        let control = SessionExecutionControl.activeLoop.controlLoopRef
        let dopFlag: Int32 = dopEnabled ? 1 : 0
        let nextDopFlag: Int32 = nextDopEnabled ? 1 : 0
        return path.withCString { cPath in
            if let nextPath, !nextPath.isEmpty {
                return nextPath.withCString { cNext in
                    quantap_source_to_sink_file_start(
                        control,
                        cPath,
                        cNext,
                        outputDevice,
                        endpointBits,
                        dspOn ? 1 : 0,
                        max(1, multiplier),
                        startFrame,
                        startPaused ? 1 : 0,
                        dopFlag,
                        nextDopFlag,
                        dsdLowPassHz,
                        dsdGainDb
                    ) != 0
                }
            }
            return quantap_source_to_sink_file_start(
                control,
                cPath,
                nil,
                outputDevice,
                endpointBits,
                dspOn ? 1 : 0,
                max(1, multiplier),
                startFrame,
                startPaused ? 1 : 0,
                dopFlag,
                nextDopFlag,
                dsdLowPassHz,
                dsdGainDb
            ) != 0
        }
    }

    @discardableResult
    static func setNext(
        _ nextPath: String?,
        dopEnabled: Bool = false,
        dsdLowPassHz: Int32 = 0,
        dsdGainDb: Int32 = 0
    ) -> Bool {
        let dopFlag: Int32 = dopEnabled ? 1 : 0
        guard let nextPath, !nextPath.isEmpty else {
            return quantap_source_to_sink_file_set_next(nil, dopFlag, dsdLowPassHz, dsdGainDb) != 0
        }
        return nextPath.withCString {
            quantap_source_to_sink_file_set_next($0, dopFlag, dsdLowPassHz, dsdGainDb) != 0
        }
    }

    static func setPaused(_ paused: Bool) {
        quantap_source_to_sink_file_set_paused(paused ? 1 : 0)
    }

    @discardableResult
    static func seek(frame: UInt64) -> Bool {
        quantap_source_to_sink_file_seek(frame) != 0
    }

    @discardableResult
    static func reconfigure(
        outputDevice: UInt32,
        endpointBits: Int32,
        dspOn: Bool,
        multiplier: Int32,
        dopEnabled: Bool = false
    ) -> Bool {
        quantap_source_to_sink_file_reconfigure(
            outputDevice,
            endpointBits,
            dspOn ? 1 : 0,
            max(1, multiplier),
            dopEnabled ? 1 : 0
        ) != 0
    }

    @discardableResult
    static func advanceFormatSwitch(endpointBits: Int32 = 0, multiplier: Int32 = 0, dopEnabled: Bool = false) -> Bool {
        quantap_source_to_sink_file_advance_format_switch(endpointBits, multiplier, dopEnabled ? 1 : 0) != 0
    }

    static func stop() {
        quantap_source_to_sink_file_stop()
    }

    static func status() -> LocalFilePlaybackStatus {
        var raw = QuantapFilePlaybackStatus()
        let active = quantap_source_to_sink_file_status(&raw) != 0
        return LocalFilePlaybackStatus(
            active: active,
            paused: raw.paused != 0,
            formatSwitchPending: raw.formatSwitchPending != 0,
            reachedEOF: raw.reachedEOF != 0,
            sampleRate: Double(raw.sampleRate),
            currentFrame: raw.currentFrame,
            totalFrames: raw.totalFrames,
            transitionGen: raw.transitionGen,
            isDoP: raw.isDoP != 0
        )
    }

    private static func makeInfo(from raw: QuantapAudioFileInfo) -> LocalAudioFileInfo {
        LocalAudioFileInfo(
            sampleRate: Double(raw.sampleRate),
            bitsPerSample: Int(raw.bitsPerSample),
            channels: Int(raw.channels),
            totalFrames: raw.totalFrames,
            codec: quantapBridgedFixedCString(raw.codec)
        )
    }
}
