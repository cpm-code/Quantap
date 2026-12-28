import Foundation
import Synchronization

final class TrackRateStore: Sendable {
    static let fileName = "quantap.sqlite"
    static let legacyFileName = "track-rate.sqlite"
    static let lookupLatencyP99BudgetMs: Double = 5.0
    private static let asyncWriteQueue = DispatchQueue(label: "com.quantap.track-rate-store.write", qos: .utility)
    private struct WriteState: Sendable {
        var lastRemembered: (key: Int64, raw: Int64)?
        var resetGeneration: UInt64 = 0
    }

    private let writeState = Mutex(WriteState())

    static var busyTimeoutMs: Int32 {
        quantap_track_rate_store_busy_timeout_ms()
    }

    static let shared = TrackRateStore(url: defaultURL())

    private let handleBox: SendableOpaquePointer?
    private var handle: OpaquePointer? {
        handleBox?.pointer
    }

    static func defaultURL() -> URL {
        let dir = QuantapPaths.applicationSupportDirectory()
        migrateLegacyDatabaseIfNeeded(in: dir)
        return dir.appendingPathComponent(fileName, isDirectory: false)
    }

    static func migrateLegacyDatabaseIfNeeded(in directory: URL) {
        let fm = FileManager.default
        let target = directory.appendingPathComponent(fileName, isDirectory: false)
        let legacy = directory.appendingPathComponent(legacyFileName, isDirectory: false)
        guard !fm.fileExists(atPath: target.path), fm.fileExists(atPath: legacy.path) else { return }
        for suffix in ["", "-wal", "-shm"] {
            let src = directory.appendingPathComponent(legacyFileName + suffix, isDirectory: false)
            let dst = directory.appendingPathComponent(fileName + suffix, isDirectory: false)
            if fm.fileExists(atPath: src.path), !fm.fileExists(atPath: dst.path) {
                try? fm.moveItem(at: src, to: dst)
            }
        }
    }

    init(url: URL) {
        handleBox = url.path.withCString { quantap_track_rate_store_create($0) }.map(SendableOpaquePointer.init)
    }

    deinit {
        quantap_track_rate_store_close(handle)
    }

    @discardableResult
    func warmOpen() -> Bool {
        quantap_track_rate_store_warm_open(handle) != 0
    }

    var isReady: Bool {
        quantap_track_rate_store_is_ready(handle) != 0
    }

    func lookupHz(_ identity: TrackRateIdentity?) -> Double? {
        guard let identity, let rate = lookup(identity) else { return nil }
        return rate.hz
    }

    func lookup(_ identity: TrackRateIdentity) -> GridHuntRate? {
        guard let raw = lookupRaw(identity) else { return nil }
        return GridHuntRate.from(raw: raw)
    }

    private func lookupRaw(_ identity: TrackRateIdentity) -> Int64? {
        var raw: Int64 = 0
        guard quantap_track_rate_store_lookup(handle, identity.integerKey, &raw) != 0 else {
            return nil
        }
        return raw
    }

    @discardableResult
    func remember(_ identity: TrackRateIdentity?, rateHz: Double) -> Bool {
        guard let identity, let rate = GridHuntRate.from(hz: rateHz) else {
            return false
        }
        return remember(identity, rate: rate)
    }

    @discardableResult
    func remember(_ identity: TrackRateIdentity, rate: GridHuntRate) -> Bool {
        Self.asyncWriteQueue.sync {
            rememberOnQueue(identity, rate: rate)
        }
    }

    private func rememberOnQueue(
        _ identity: TrackRateIdentity,
        rate: GridHuntRate,
        expectedGeneration: UInt64? = nil
    ) -> Bool {
        dispatchPrecondition(condition: .onQueue(Self.asyncWriteQueue))
        let key = identity.integerKey
        let raw = Int64(rate.rawValue)
        if let expectedGeneration {
            let current = writeState.withLock { $0.resetGeneration }
            guard current == expectedGeneration else { return false }
        }
        let ok = quantap_track_rate_store_remember(handle, key, raw) != 0
        if ok {
            writeState.withLock { state in
                if expectedGeneration == nil || state.resetGeneration == expectedGeneration {
                    state.lastRemembered = (key, raw)
                }
            }
        }
        return ok
    }

    func rememberAsyncIfChanged(_ identity: TrackRateIdentity?, rateHz: Double) {
        guard let identity, let rate = GridHuntRate.from(hz: rateHz) else { return }
        let key = identity.integerKey
        let raw = Int64(rate.rawValue)
        let capturedGen: UInt64? = writeState.withLock { state in
            if let prev = state.lastRemembered, prev.key == key, prev.raw == raw {
                return nil
            }
            state.lastRemembered = (key, raw)
            return state.resetGeneration
        }
        guard let gen = capturedGen else { return }
        Self.asyncWriteQueue.async { [self] in
            _ = rememberOnQueue(identity, rate: rate, expectedGeneration: gen)
        }
    }

    func flushAsyncWrites() {
        Self.asyncWriteQueue.sync {}
    }

    @discardableResult
    func clearAll() -> Bool {
        Self.asyncWriteQueue.sync {
            writeState.withLock { state in
                state.lastRemembered = nil
                state.resetGeneration &+= 1
            }
            return quantap_track_rate_store_clear_all(handle) != 0
        }
    }

    @discardableResult
    func remove(_ identity: TrackRateIdentity?) -> Bool {
        guard let identity else { return false }
        let key = identity.integerKey
        return Self.asyncWriteQueue.sync {
            writeState.withLock { state in
                if state.lastRemembered?.key == key { state.lastRemembered = nil }
                state.resetGeneration &+= 1
            }
            return quantap_track_rate_store_remove(handle, key) != 0
        }
    }

    static func recreatesAfterOpenFailure(_ code: Int32) -> Bool {
        quantap_track_rate_store_recreates_after_open_failure(code) != 0
    }
}

enum MusicVolumeForceScript {
    struct Result: Equatable, Sendable { var outcome: MusicVolumeForce.Outcome; var volume: Int?; var didWrite: Bool }
    static func forceAndConfirm(automation: MusicAutomationAccess) -> Result {
        var outcome = Int32(quantapMusicVolumeOutcomeScriptFailed), volume: Int32 = -1, didWrite: Int32 = 0
        quantap_music_automation_force_volume(
            automation.code, Int32(MusicVolumeForce.targetVolume), &outcome, &volume, &didWrite, nil, nil
        )
        return Result(outcome: map(outcome), volume: volume >= 0 ? Int(volume) : nil, didWrite: didWrite != 0)
    }

    private static func map(_ code: Int32) -> MusicVolumeForce.Outcome {
        switch code {
        case Int32(quantapMusicVolumeOutcomeAllowOnceDenied): .allowOnceDenied
        case Int32(quantapMusicVolumeOutcomeAutomationDenied): .automationDenied
        case Int32(quantapMusicVolumeOutcomeAlreadyMax): .alreadyMax
        case Int32(quantapMusicVolumeOutcomeSetConfirmed): .setConfirmed
        case Int32(quantapMusicVolumeOutcomeSetUnconfirmed): .setUnconfirmed
        default: .scriptFailed
        }
    }
}

struct NowPlayingTrack: Equatable, Sendable {
    var name: String
    var artist: String
    var sampleRate: Double?
    var bitRate: Int?
    var kind: String
    var persistentID: String
    var filePath: String?
    var probedBitDepth: Int?
    var probedSampleRate: Double?
    // periphery:ignore - part of Equatable NowPlayingTrack
    var isPlaying: Bool = true

    var hasLocalFile: Bool {
        if let path = filePath, !path.isEmpty { return true }
        return probedSampleRate != nil
    }

    static func updating(from info: MusicPlayerInfo, previous: NowPlayingTrack?) -> NowPlayingTrack? {
        let hasFileFields = info.hasFilePath != 0 || info.hasKind != 0 || info.hasSampleRate != 0
            || info.hasBitRate != 0 || info.hasProbedRate != 0 || info.hasFileSeed != 0
        if !hasFileFields, previous == nil { return nil }
        var track = previous ?? NowPlayingTrack(
            name: "",
            artist: "",
            kind: info.kind ?? "",
            persistentID: info.persistentID ?? ""
        )
        if let key = info.trackKey, !key.isEmpty {
            let parts = key.split(separator: "\u{1e}", maxSplits: 1, omittingEmptySubsequences: false)
            if parts.count == 2 {
                let artist = String(parts[0])
                let title = String(parts[1])
                if !artist.isEmpty { track.artist = artist }
                if !title.isEmpty { track.name = title }
            }
        }
        if let id = info.persistentID, !id.isEmpty { track.persistentID = id }
        if info.hasKind != 0 { track.kind = info.kind ?? track.kind }
        if info.hasSampleRate != 0 { track.sampleRate = info.sampleRate }
        if info.hasBitRate != 0 { track.bitRate = Int(info.bitRate) }
        if info.hasProbedRate != 0 { track.probedSampleRate = info.probedRate }
        if info.hasProbedDepth != 0 { track.probedBitDepth = Int(info.probedDepth) }
        if info.hasFilePath != 0 { track.filePath = info.filePath }
        if let playing = info.playing { track.isPlaying = playing }
        return track
    }
}

enum MusicAppleScript {
    static let queue = DispatchQueue(label: "com.quantap.music.playerinfo", qos: .utility)
}

typealias MusicPlayerState = QuantapMusicPlayerState
extension QuantapMusicPlayerState: Equatable, Hashable {
    public static func == (lhs: QuantapMusicPlayerState, rhs: QuantapMusicPlayerState) -> Bool {
        lhs.kind == rhs.kind && lhs.otherToken == rhs.otherToken
    }

    public func hash(into hasher: inout Hasher) {
        hasher.combine(kind); hasher.combine(otherToken)
    }

    static let playing = Self.known(Int32(quantapMusicPlayerStatePlaying))
    static let paused = Self.known(Int32(quantapMusicPlayerStatePaused))
    static let stopped = Self.known(Int32(quantapMusicPlayerStateStopped))
    static let fastForwarding = Self.known(Int32(quantapMusicPlayerStateFastForwarding))
    static let rewinding = Self.known(Int32(quantapMusicPlayerStateRewinding))
    static let boolTrue = Self.known(Int32(quantapMusicPlayerStateBoolTrue))
    static let boolFalse = Self.known(Int32(quantapMusicPlayerStateBoolFalse))
    static let knownCases: [MusicPlayerState] = [.playing, .paused, .stopped, .fastForwarding, .rewinding, .boolTrue, .boolFalse]
    var otherToken: String {
        kind == Int32(quantapMusicPlayerStateOther) ? quantapBridgedFixedCString(otherBuf) : ""
    }

    var isPlaying: Bool {
        quantap_music_player_state_is_playing(kind) != 0
    }

    static func parse(_ raw: String) -> MusicPlayerState {
        var out = QuantapMusicPlayerState()
        quantap_music_player_state_parse(raw, &out)
        return out
    }

    private static func known(_ kind: Int32) -> MusicPlayerState {
        var out = QuantapMusicPlayerState(); out.kind = kind; return out
    }
}
