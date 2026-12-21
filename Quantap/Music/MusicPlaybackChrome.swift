import Foundation

typealias TrackRateIdentity = QuantapTrackRateIdentity

extension QuantapTrackRateIdentity: Equatable {
    public static func == (lhs: QuantapTrackRateIdentity, rhs: QuantapTrackRateIdentity) -> Bool {
        lhs.storageKey == rhs.storageKey
    }

    static func make(persistentID: String?, trackKey: String?) -> TrackRateIdentity? {
        var out = QuantapTrackRateIdentity()
        let ok = persistentID.withOptionalCString { pid in
            trackKey.withOptionalCString { key in
                quantap_track_rate_identity_make(pid, key, &out)
            }
        }
        return ok != 0 && out.valid != 0 ? out : nil
    }

    var storageKey: String {
        quantapBridgedFixedCString(storageKeyBuf)
    }

    var keyKind: Int32 {
        storageKey.withCString { quantap_track_rate_key_kind($0) }
    }

    var keyKindLabel: String {
        QuantapCString.fill(8) { _ = quantap_track_rate_key_kind_label(keyKind, $0, $1) }
    }

    var integerKey: Int64 {
        Self.fnv1a64(storageKey.utf8)
    }

    static func fnv1a64(_ bytes: some Sequence<UInt8>) -> Int64 {
        if let result = bytes.withContiguousStorageIfAvailable({
            quantap_fnv1a64($0.baseAddress, Int32(clamping: $0.count))
        }) {
            return result
        }
        let array = Array(bytes)
        return array.withUnsafeBufferPointer {
            quantap_fnv1a64($0.baseAddress, Int32(clamping: $0.count))
        }
    }
}

enum MusicAudioQuality: Int32, CaseIterable, Equatable, Sendable {
    case highQuality = 10
    case lossless = 15
    case hiResLossless = 20

    var label: String {
        switch self {
        case .highQuality: "High Quality"
        case .lossless: "Lossless"
        case .hiResLossless: "Hi-Res Lossless"
        }
    }
}

enum MusicAtmosMode: Int32, CaseIterable, Equatable, Sendable {
    case automatic = 10
    case alwaysOn = 20
    case off = 30

    var label: String {
        switch self {
        case .automatic: "Automatic"
        case .alwaysOn: "Always On"
        case .off: "Off"
        }
    }
}

enum MusicPlaybackConflictKind: Int32, CaseIterable, Equatable, Sendable {
    case lossless = 0
    case stream = 1
    case atmos = 2
    case soundCheck = 3
    case eq = 4
    case volume = 5
    case soundEnhancer = 6
    case transitions = 7

    var persistName: String {
        switch self {
        case .lossless: "lossless"
        case .stream: "stream"
        case .atmos: "atmos"
        case .soundCheck: "soundCheck"
        case .eq: "eq"
        case .volume: "volume"
        case .soundEnhancer: "soundEnhancer"
        case .transitions: "transitions"
        }
    }

    func chrome(found: String) -> String {
        switch self {
        case .stream: "Streaming \(found)"
        case .atmos: "Atmos \(found)"
        case .volume: "Volume \(found)"
        case .soundCheck: "Sound Check on"
        case .eq: "EQ on"
        case .lossless: "Lossless off"
        case .soundEnhancer: "Sound Enhancer on"
        case .transitions: "Song Transitions on"
        }
    }

    func paint(found: String = "") -> (persist: String, chrome: String) {
        (persistName, chrome(found: found))
    }

    init?(rawValue: String) {
        guard let match = Self.allCases.first(where: { $0.persistName == rawValue }) else { return nil }
        self = match
    }
}

struct MusicPlaybackConflict: Equatable, Sendable, Identifiable {
    var kind: MusicPlaybackConflictKind
    var found: String
    var want: String
    var logLine: String
    var id: String {
        kind.persistName
    }

    var key: String {
        kind.persistName
    }
}

enum MusicRateOrigin: Equatable, Sendable, CaseIterable {
    case hunt
    case remembered
}

enum MusicCardStatusChrome: String, Equatable, Sendable, CaseIterable {
    case playing
    case paused
    case noTrack

    static func resolve(musicPlaying: Bool, trackKnown: Bool) -> Self {
        if !trackKnown { return .noTrack }
        if musicPlaying { return .playing }
        return .paused
    }

    var label: String {
        switch self {
        case .playing: "Playing"
        case .paused: "Paused"
        case .noTrack: "No track"
        }
    }

    var help: String? {
        nil
    }

    var usesPlayingTone: Bool {
        self == .playing
    }

    var isUnknownTrackTone: Bool {
        self == .noTrack
    }
}

enum MusicCardSettingsChrome: String, Equatable, Sendable, CaseIterable {
    case ok
    case unverified
    case conflict

    static func resolve(conflictsEmpty: Bool, controlsVerified: Bool = true) -> Self {
        if !conflictsEmpty { return .conflict }
        return controlsVerified ? .ok : .unverified
    }

    static func resolve(conflicts: [MusicPlaybackConflict], controlsVerified: Bool = true) -> Self {
        resolve(conflictsEmpty: conflicts.isEmpty, controlsVerified: controlsVerified)
    }

    var badge: String {
        switch self {
        case .ok: "ok"
        case .unverified: "check vol"
        case .conflict: "Music settings"
        }
    }

    var usesClearTone: Bool {
        self == .ok
    }

    static let okHelp =
        "Music → Settings → Playback looks clear for bit-perfect Source."
    static let unverifiedHelp =
        "Apple Music's playback settings look bit-perfect, but Apple Music volume (100%) and EQ (off) could not be read. Allow Automation for Music or verify Music volume is 100% and EQ is off."

    static func help(conflicts: [MusicPlaybackConflict], controlsVerified: Bool = true) -> String {
        if !conflicts.isEmpty { return conflicts.map(\.logLine).joined(separator: "\n") }
        return controlsVerified ? okHelp : unverifiedHelp
    }

    var helpWhenClear: String? {
        switch self {
        case .ok: Self.okHelp
        case .unverified, .conflict: nil
        }
    }
}

struct MusicCardBody {
    var showsRateDepth: Bool
    var format: StreamFormat?
    var rows: [(String, String)]
    var rateOriginBadge: String?
    var status: MusicCardStatusChrome
    var settings: MusicCardSettingsChrome

    static func make(
        musicPlaying: Bool,
        trackKnown: Bool,
        conflicts: [MusicPlaybackConflict],
        controlsVerified: Bool = true
    ) -> MusicCardBody {
        MusicCardBody(
            showsRateDepth: false,
            format: nil,
            rows: [],
            rateOriginBadge: nil,
            status: MusicCardStatusChrome.resolve(musicPlaying: musicPlaying, trackKnown: trackKnown),
            settings: MusicCardSettingsChrome.resolve(conflicts: conflicts, controlsVerified: controlsVerified)
        )
    }
}

enum MusicCardLogPaint {
    /// File, DB, or Discovered on the Source card is the only rate origin.
    static var rateFormat: StreamFormat? {
        nil
    }

    static func invalidateOrigin(_ origin: MusicRateOrigin) -> MusicRateOrigin {
        switch origin {
        case .hunt: .remembered
        case .remembered: .remembered
        }
    }

    static func shouldInvalidateAfterFreeze(pendingInvalidate: Bool) -> Bool {
        pendingInvalidate
    }

    static var invalidateFlagAfterHuntLock: Bool {
        false
    }
}
