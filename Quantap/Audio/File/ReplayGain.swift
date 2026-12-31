import Foundation

enum ReplayGainMode: String, Codable, CaseIterable, Identifiable, Sendable {
    case off
    case auto
    case album
    case track

    var id: String {
        rawValue
    }

    var displayLabel: String {
        switch self {
        case .off: loc("Off (Bit-Perfect)")
        case .auto: loc("Auto (Album / Track)")
        case .album: loc("Album")
        case .track: loc("Track")
        }
    }

    var shortLabel: String {
        switch self {
        case .off: loc("Off")
        case .auto: loc("Auto")
        case .album: loc("Album")
        case .track: loc("Track")
        }
    }
}

struct ReplayGainTags: Equatable, Hashable, Sendable {
    var trackGainDb: Double?
    var albumGainDb: Double?
    var trackPeak: Double?
    var albumPeak: Double?

    var isEmpty: Bool {
        trackGainDb == nil && albumGainDb == nil && trackPeak == nil && albumPeak == nil
    }
}

enum ReplayGainMath {
    static let minGainDb: Double = -24.0
    static let maxGainDb: Double = 6.0

    static func resolvedMode(
        mode: ReplayGainMode,
        shuffleEnabled: Bool,
        adjacentSameAlbum: Bool
    ) -> ReplayGainMode {
        guard mode == .auto else { return mode }
        if shuffleEnabled { return .track }
        return adjacentSameAlbum ? .album : .track
    }

    static func effectiveGainDb(
        mode: ReplayGainMode,
        preventClipping: Bool,
        preampDb: Double = 0,
        shuffleEnabled: Bool = false,
        adjacentSameAlbum: Bool = false,
        tags: ReplayGainTags?
    ) -> Double? {
        let effectiveMode = resolvedMode(
            mode: mode,
            shuffleEnabled: shuffleEnabled,
            adjacentSameAlbum: adjacentSameAlbum
        )
        guard effectiveMode != .off, let tags else { return nil }
        let pair: (gain: Double, peak: Double?)? = switch effectiveMode {
        case .off, .auto:
            nil
        case .album:
            if let g = tags.albumGainDb, g.isFinite {
                (g, tags.albumPeak)
            } else if let g = tags.trackGainDb, g.isFinite {
                (g, tags.trackPeak)
            } else {
                nil
            }
        case .track:
            if let g = tags.trackGainDb, g.isFinite {
                (g, tags.trackPeak)
            } else if let g = tags.albumGainDb, g.isFinite {
                (g, tags.albumPeak)
            } else {
                nil
            }
        }
        guard let selected = pair else { return nil }
        var gain = selected.gain + (preampDb.isFinite ? preampDb : 0)
        if preventClipping, let peak = selected.peak, peak.isFinite, peak > 0 {
            gain = min(gain, -20.0 * log10(peak))
        }
        return min(maxGainDb, max(minGainDb, gain))
    }

    static func badgeText(appliedDb: Double?) -> String? {
        guard let db = appliedDb, db.isFinite else { return nil }
        let normalized = abs(db) < 0.05 ? 0.0 : db
        return String(format: "RG %+.1f dB", normalized)
    }
}
