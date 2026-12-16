import Foundation
import Synchronization

final class TrackRateStore: Sendable {
    static let fileName = "track-rate.sqlite"
    static let lookupLatencyP99BudgetMs: Double = 5.0
    private static let asyncWriteQueue = DispatchQueue(label: "com.quantap.track-rate-store.write", qos: .utility)
    private let lastRemembered = Mutex<(key: Int64, raw: Int64)?>(nil)

    static var busyTimeoutMs: Int32 {
        quantap_track_rate_store_busy_timeout_ms()
    }

    static let shared = TrackRateStore(url: defaultURL())

    private let handleBox: UncheckedSendableBox<OpaquePointer?>
    private var handle: OpaquePointer? {
        handleBox.value
    }

    static func defaultURL() -> URL {
        QuantapPaths.applicationSupportDirectory()
            .appendingPathComponent(fileName, isDirectory: false)
    }

    init(url: URL) {
        handleBox = UncheckedSendableBox(url.path.withCString { quantap_track_rate_store_create($0) })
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
        quantap_track_rate_store_remember(handle, identity.integerKey, Int64(rate.rawValue)) != 0
    }

    func rememberAsyncIfChanged(_ identity: TrackRateIdentity?, rateHz: Double) {
        guard let identity, let rate = GridHuntRate.from(hz: rateHz) else { return }
        let key = identity.integerKey
        let raw = Int64(rate.rawValue)
        let changed = lastRemembered.withLock { prev in
            if let prev, prev.key == key, prev.raw == raw { return false }
            prev = (key, raw)
            return true
        }
        guard changed else { return }
        Self.asyncWriteQueue.async { [self] in
            _ = remember(identity, rate: rate)
        }
    }

    func flushAsyncWrites() {
        Self.asyncWriteQueue.sync {}
    }

    @discardableResult
    func clearAll() -> Bool {
        lastRemembered.withLock { $0 = nil }
        return quantap_track_rate_store_clear_all(handle) != 0
    }

    @discardableResult
    func remove(_ identity: TrackRateIdentity?) -> Bool {
        guard let identity else { return false }
        let key = identity.integerKey
        lastRemembered.withLock { prev in
            if prev?.key == key { prev = nil }
        }
        return quantap_track_rate_store_remove(handle, key) != 0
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

extension MusicPlaybackSnapshot {
    static func fromPlist(_ dict: [String: Any]) -> MusicPlaybackSnapshot {
        func bool(_ key: String) -> Bool? {
            switch dict[key] { case let v as Bool: v; case let v as NSNumber: v.boolValue; default: nil }
        }
        func int(_ key: String) -> Int? {
            switch dict[key] { case let v as Int: v; case let v as NSNumber: v.intValue; default: nil }
        }
        return MusicPlaybackSnapshot(
            losslessEnabled: bool("losslessEnabled"),
            streamQuality: int("preferredStreamPlaybackAudioQuality").flatMap { MusicAudioQuality.knownCase($0) },
            downloadQuality: int("preferredDownloadAudioQuality").flatMap { MusicAudioQuality.knownCase($0) },
            atmos: int("preferredDolbyAtmosPlaySetting").flatMap { MusicAtmosMode.knownCase($0) },
            soundCheck: bool("optimizeSongVolume"),
            eqEnabled: nil,
            soundVolume: nil,
            soundEnhancer: bool("soundEnhancerEnabled") ?? (dict.isEmpty ? nil : false),
            transitions: bool("TransitionsEnabled") ?? bool("crossfadeEnabled") ?? bool("crossFadeEnabled")
        )
    }

    func merging(volume: Int?, eqEnabled: Bool?) -> MusicPlaybackSnapshot {
        var copy = self; if let volume { copy.soundVolume = volume }; if let eqEnabled { copy.eqEnabled = eqEnabled }; return copy
    }

    func preservingControls(from previous: MusicPlaybackSnapshot?) -> MusicPlaybackSnapshot {
        guard let previous else { return self }
        var copy = self
        if copy.soundVolume == nil { copy.soundVolume = previous.soundVolume }
        if copy.eqEnabled == nil { copy.eqEnabled = previous.eqEnabled }
        return copy
    }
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
