import Foundation
import Observation
import os

@MainActor
@Observable
final class SessionGridHuntController {
    @ObservationIgnored weak var session: StreamSession!

    var trackIdentity: TrackRateIdentity?
    @ObservationIgnored var seedIdentity: TrackRateIdentity?
    @ObservationIgnored var parkSeedHz: Double?
    @ObservationIgnored var pendingLockHz: Double?
    @ObservationIgnored var pendingLockAt: Date?
    @ObservationIgnored private let teardownBag = DeinitTeardownBag()
    @ObservationIgnored var pendingSpawn: (() async -> Void)?
    @ObservationIgnored var signalPathHadProvenLock = false

    var useTrackSampleRateHistory = TrackRateRace.historyEnabledDefault
    var useAlbumBadgeHuntHint = AlbumBadgeLookup.enabledDefault
    var albumBadgeHint: AlbumBadgeHint = .none
    var orderPreset: GridHuntOrderPreset = .production
    var orderCustom: [GridHuntRate] = GridHuntOrder.productionRates
    var srcClearOutWindows: [String: Int] = [:]

    var gridHuntTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "gridHunt") }
        set { teardownBag.storeTask(newValue, forKey: "gridHunt") }
    }

    var cadenceWaitTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "cadenceWait") }
        set { teardownBag.storeTask(newValue, forKey: "cadenceWait") }
    }

    func restoreStartupSettings(defaults: UserDefaults = AppSettingsStore.defaults) {
        if let stored = defaults.object(forKey: StreamSession.useTrackSampleRateHistoryKey) as? Bool {
            useTrackSampleRateHistory = stored
        }
        if let stored = defaults.object(forKey: StreamSession.useAlbumBadgeHuntHintKey) as? Bool {
            useAlbumBadgeHuntHint = stored
        } else {
            useAlbumBadgeHuntHint = AlbumBadgeLookup.enabledDefault
        }
        let orderLoaded = GridHuntOrder.load(from: defaults)
        orderPreset = orderLoaded.preset
        orderCustom = orderLoaded.custom
        _ = GridHuntOrder.apply(preset: orderLoaded.preset, custom: orderLoaded.custom)
        IOProcAllowance.applyStored(defaults.dictionary(forKey: StreamSession.srcClearOutWindowsKey))
        srcClearOutWindows = IOProcAllowance.snapshot()
        refreshAlbumBadgeHuntHint()
    }

    func resetListeningDefaults() {
        useTrackSampleRateHistory = TrackRateRace.historyEnabledDefault
        useAlbumBadgeHuntHint = AlbumBadgeLookup.enabledDefault
        AlbumBadgeHuntHint.clear()
        albumBadgeHint = .none
        teardownBag.cancelTask(forKey: "albumBadge")
        orderPreset = .production
        orderCustom = GridHuntOrder.productionRates
        _ = GridHuntOrder.apply(preset: .production, custom: orderCustom)
        IOProcAllowance.reset()
        srcClearOutWindows = IOProcAllowance.snapshot()
    }

    func clearPendingLock() {
        pendingLockHz = nil
        pendingLockAt = nil
    }

    func clearHistorySeedAndPendingLock() {
        clearPendingLock()
        parkSeedHz = nil
        seedIdentity = nil
    }

    func cancelRunningTasks() {
        teardownBag.cancelAllTasks()
        pendingSpawn = nil
    }

    func applyPreset(
        _ preset: GridHuntOrderPreset,
        persist: Bool,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) -> Bool {
        guard orderPreset != preset else { return false }
        orderPreset = preset
        if persist {
            defaults.set(preset.rawValue, forKey: StreamSession.gridHuntOrderPresetKey)
        }
        _ = GridHuntOrder.apply(preset: preset, custom: orderCustom)
        return true
    }

    func applyCustomOrder(
        _ order: [GridHuntRate],
        persist: Bool,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) -> Bool {
        guard GridHuntOrder.decodeCustom(order.map { Int($0.rawValue) }) != nil else {
            return false
        }
        orderCustom = order
        orderPreset = .custom
        if persist {
            defaults.set(GridHuntOrderPreset.custom.rawValue, forKey: StreamSession.gridHuntOrderPresetKey)
            defaults.set(order.map(\.rawValue), forKey: StreamSession.gridHuntOrderCustomKey)
        }
        _ = GridHuntOrder.apply(preset: .custom, custom: order)
        return true
    }

    func resetOrderToProduction(
        persist: Bool,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) -> Bool {
        let production = GridHuntOrder.productionRates
        guard !(orderPreset == .production && orderCustom == production) else {
            return false
        }
        orderCustom = production
        orderPreset = .production
        if persist {
            defaults.set(GridHuntOrderPreset.production.rawValue, forKey: StreamSession.gridHuntOrderPresetKey)
            defaults.set(production.map(\.rawValue), forKey: StreamSession.gridHuntOrderCustomKey)
        }
        _ = GridHuntOrder.apply(preset: .production, custom: production)
        return true
    }

    func setIOProcAllowance(
        hz: Double,
        dial: IOProcDial,
        count: Int,
        persist: Bool,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) -> Bool {
        guard GridHuntRate.from(hz: hz) != nil else { return false }
        IOProcAllowance.set(hz: hz, dial: dial, count: count)
        srcClearOutWindows = IOProcAllowance.snapshot()
        if persist {
            defaults.set(srcClearOutWindows, forKey: StreamSession.srcClearOutWindowsKey)
        }
        return true
    }

    struct BadgeQueryFields: Equatable, Sendable {
        var artist: String
        var title: String
        var album: String
        var durationMs: Int
    }

    static func resolveBadgeQueryFields(
        trackKey: String?,
        track: NowPlayingTrack?,
        lastTrackKey: String?,
        musicTrackTitle: String,
        album: String?,
        pendingAlbum: String?,
        musicAlbumName: String,
        durationMs: Int,
        lastTrackDurationMs: Int
    ) -> BadgeQueryFields {
        func splitTrackKey(_ raw: String?) -> (artist: String, title: String)? {
            guard let raw, !raw.isEmpty else { return nil }
            let parts = raw.split(separator: "\u{1e}", maxSplits: 1, omittingEmptySubsequences: false)
            guard parts.count == 2 else { return nil }
            let artist = String(parts[0])
            let title = String(parts[1])
            guard !artist.isEmpty, !title.isEmpty else { return nil }
            return (artist, title)
        }

        let artist: String
        let title: String
        if let pair = splitTrackKey(trackKey) {
            artist = pair.artist
            title = pair.title
        } else if let track, !track.artist.isEmpty, !track.name.isEmpty {
            artist = track.artist
            title = track.name
        } else if let pair = splitTrackKey(lastTrackKey) {
            artist = pair.artist
            title = pair.title
        } else if let parsed = MusicInsightQuery.parseCardLine(musicTrackTitle) {
            artist = parsed.artist
            title = parsed.title
        } else {
            artist = ""
            title = ""
        }

        let resolvedAlbum = if let album, !album.isEmpty {
            album
        } else if let pendingAlbum, !pendingAlbum.isEmpty {
            pendingAlbum
        } else {
            musicAlbumName
        }

        let resolvedDurationMs = durationMs > 0 ? durationMs : lastTrackDurationMs
        return BadgeQueryFields(
            artist: artist,
            title: title,
            album: resolvedAlbum,
            durationMs: resolvedDurationMs
        )
    }

    func refreshAlbumBadgeHuntHint(trackKey: String? = nil, album: String? = nil, durationMs: Int = 0) {
        teardownBag.cancelTask(forKey: "albumBadge")
        AlbumBadgeHuntHint.clear()
        albumBadgeHint = .none
        guard useAlbumBadgeHuntHint, let session else { return }
        if session.music.track?.hasLocalFile == true { return }
        let fields = Self.resolveBadgeQueryFields(
            trackKey: trackKey,
            track: session.music.track,
            lastTrackKey: session.music.lastTrackKey,
            musicTrackTitle: session.music.musicTrackTitle,
            album: album,
            pendingAlbum: session.music.pendingTrackChrome?.album,
            musicAlbumName: session.music.musicAlbumName,
            durationMs: durationMs,
            lastTrackDurationMs: session.music.lastTrackDurationMs
        )
        let identity = trackIdentity
        let task = Task { [weak self] in
            let outcome = await AlbumBadgeLookup.lookupOutcome(
                artist: fields.artist,
                title: fields.title,
                album: fields.album,
                durationMs: fields.durationMs
            )
            guard !Task.isCancelled else { return }
            await MainActor.run {
                guard let self, self.useAlbumBadgeHuntHint, self.trackIdentity == identity else { return }
                switch outcome {
                case .failed:
                    AlbumBadgeHuntHint.apply(.none)
                    self.albumBadgeHint = .none
                    self.session?.log(
                        .info,
                        "album-badge lookup failed track=\(fields.artist) — \(fields.title)"
                    )
                case .hint(let hint):
                    AlbumBadgeHuntHint.apply(hint)
                    self.albumBadgeHint = hint
                    let label = switch hint {
                    case .lossless: "lossless"
                    case .hiResLossless: "hi-res"
                    case .none: "none"
                    }
                    self.session?.log(.info, "album-badge lookup hint=\(label) track=\(fields.artist) — \(fields.title)")
                }
            }
        }
        teardownBag.storeTask(task, forKey: "albumBadge")
    }
}
