import Foundation
import SQLite3

enum TrackRateRace {
    static let historyEnabledDefault = false

    static func mayUseStore(historyEnabled: Bool) -> Bool {
        quantap_music_may_use_store(historyEnabled ? 1 : 0) != 0
    }

    static func maySeedFromStore(
        identity: TrackRateIdentity?,
        identityTrusted: Bool,
        historyEnabled: Bool = historyEnabledDefault
    ) -> Bool {
        quantap_music_may_seed_from_store(historyEnabled ? 1 : 0, identity != nil ? 1 : 0, identityTrusted ? 1 : 0) != 0
    }

    static func parkSeedHz(
        explicitDbHz: Double?,
        identity: TrackRateIdentity?,
        identityTrusted: Bool,
        historyEnabled: Bool = historyEnabledDefault,
        lookupHz: (TrackRateIdentity) -> Double?
    ) -> Double? {
        var lookup = 0.0
        var hasLookup = 0
        // Skip store lookup when explicitDbHz is provided or store seeding is disallowed.
        if explicitDbHz == nil,
           maySeedFromStore(identity: identity, identityTrusted: identityTrusted, historyEnabled: historyEnabled),
           let identity,
           let hz = lookupHz(identity) {
            hasLookup = 1
            lookup = hz
        }
        var out = 0.0
        guard quantap_music_park_seed_hz(
            historyEnabled ? 1 : 0,
            explicitDbHz != nil ? 1 : 0, explicitDbHz ?? 0,
            identity != nil ? 1 : 0, identityTrusted ? 1 : 0,
            Int32(hasLookup), lookup,
            &out
        ) != 0 else { return nil }
        return out
    }

    static func musicFileSeedHz(track: NowPlayingTrack?) -> Double? {
        guard let track, track.hasLocalFile else { return nil }
        var out = 0.0
        let ok = track.kind.withCString { kindC in
            quantap_music_file_seed_hz(
                kindC,
                track.sampleRate != nil ? 1 : 0, track.sampleRate ?? 0,
                track.bitRate != nil ? 1 : 0, Int32(track.bitRate ?? 0),
                track.probedBitDepth != nil ? 1 : 0, Int32(track.probedBitDepth ?? 0),
                track.probedSampleRate != nil ? 1 : 0, track.probedSampleRate ?? 0,
                &out
            )
        }
        return ok != 0 ? out : nil
    }

    static func notifySeedHz(
        storedHz: Double?,
        musicFileHz: Double?,
        ownsLockRate: Bool,
        contentHz: Double? = nil
    ) -> Double? {
        var out = 0.0
        guard quantap_music_notify_seed_hz(
            storedHz != nil ? 1 : 0, storedHz ?? 0,
            musicFileHz != nil ? 1 : 0, musicFileHz ?? 0,
            ownsLockRate ? 1 : 0,
            contentHz != nil ? 1 : 0, contentHz ?? 0,
            &out
        ) != 0 else { return nil }
        return out
    }

    static func trustAfterDropRehunt() -> Bool {
        quantap_music_trust_after_drop_rehunt() != 0
    }

    static func trustAfterNotifyBind() -> Bool {
        quantap_music_trust_after_notify_bind() != 0
    }

    enum LockAction: Equatable, Sendable {
        case remember(TrackRateIdentity)
        case buffer
        case ignore
    }

    static func lockAction(
        identity: TrackRateIdentity?,
        identityTrusted: Bool,
        rateHz: Double,
        historyEnabled: Bool = historyEnabledDefault,
        hasMusicFile: Bool = false
    ) -> LockAction {
        switch Int(quantap_music_lock_action(
            historyEnabled ? 1 : 0,
            identity != nil ? 1 : 0,
            identityTrusted ? 1 : 0,
            rateHz,
            hasMusicFile ? 1 : 0
        )) {
        case Int(quantapMusicLockRemember):
            guard let identity else { return .buffer }
            return .remember(identity)
        case Int(quantapMusicLockBuffer):
            return .buffer
        default:
            return .ignore
        }
    }

    static func mayWriteStore(historyEnabled: Bool, hasMusicFile: Bool = false) -> Bool {
        quantap_music_may_write_store(historyEnabled ? 1 : 0, hasMusicFile ? 1 : 0) != 0
    }

    static func shouldWriteStoreRate(
        identity: TrackRateIdentity?,
        identityTrusted: Bool,
        rateHz: Double,
        historyEnabled: Bool,
        hasMusicFile: Bool,
        confirm16: Int,
        confirm24: Int,
        modified24: Bool,
        requirePlaying: Bool,
        isPlaying: Bool,
        isNewTrack: Bool
    ) -> Bool {
        quantap_music_should_write_store_rate(
            historyEnabled ? 1 : 0,
            identity != nil ? 1 : 0,
            identityTrusted ? 1 : 0,
            rateHz,
            hasMusicFile ? 1 : 0,
            Int32(confirm16),
            Int32(confirm24),
            modified24 ? 1 : 0,
            requirePlaying ? 1 : 0,
            isPlaying ? 1 : 0,
            isNewTrack ? 1 : 0
        ) != 0
    }

    static func shouldLookupStore(
        hasFile: Bool,
        historyEnabled: Bool,
        identity: TrackRateIdentity?
    ) -> Bool {
        quantap_music_should_lookup_store(hasFile ? 1 : 0, historyEnabled ? 1 : 0, identity != nil ? 1 : 0) != 0
    }

    enum NotifyAction: Equatable, Sendable {
        case ignore
        case adopt(flushPending: Bool)
        case adoptNewTrackIdle
        case switchTrackKeepLock(flushPendingToNew: Bool)
        case switchTrackRepark(flushPendingToNew: Bool)
    }

    static func mayKeepLockAcrossTrack(
        huntState: GridMixHuntState,
        lockedHz: Double?
    ) -> Bool {
        var hasLocked = 0
        var hz = 0.0
        if let lockedHz {
            hasLocked = 1
            hz = lockedHz
        }
        return quantap_track_rate_may_keep_lock_across_track(TrackRateRace.sessionPhase(huntState), hz, Int32(hasLocked)) != 0
    }

    static func gridCleanForPendingFlush(
        confirm16: Int,
        confirm24: Int,
        modified24: Bool
    ) -> Bool {
        quantap_track_rate_grid_clean_for_pending_flush(Int32(confirm16), Int32(confirm24), modified24 ? 1 : 0) != 0
    }

    static func gridBitPerfectForStore(
        confirm16: Int,
        confirm24: Int,
        modified24: Bool
    ) -> Bool {
        quantap_track_rate_grid_bit_perfect_for_store(Int32(confirm16), Int32(confirm24), modified24 ? 1 : 0) != 0
    }

    static func maySnapCrossTrackNotifyOnEntry(action: NotifyAction) -> Bool {
        quantap_track_rate_may_snap_cross_track_notify(notifyActionCode(action)) != 0
    }

    private static func notifyActionCode(_ action: NotifyAction) -> Int32 {
        switch action {
        case .ignore: Int32(quantapTrackRateNotifyIgnore)
        case .adopt: Int32(quantapTrackRateNotifyAdopt)
        case .adoptNewTrackIdle: Int32(quantapTrackRateNotifyAdoptNewTrackIdle)
        case .switchTrackKeepLock: Int32(quantapTrackRateNotifySwitchTrackKeepLock)
        case .switchTrackRepark: Int32(quantapTrackRateNotifySwitchTrackRepark)
        }
    }

    static func maySoftCrossTrackKeepLock(
        bitPerfectAtNotify: Bool,
        gridCleanAtNotify: Bool = false,
        cadenceAliveAtLock: Bool = false,
        sessionOwnsLockRate: Bool = false,
        lockedHz: Double?,
        nextSeedHz: Double?,
        previous: TrackRateIdentity?,
        next: TrackRateIdentity?,
        albumUnchanged: Bool
    ) -> Bool {
        TrackRateRace.softKeepPlan(
            bitPerfectAtNotify: bitPerfectAtNotify,
            gridCleanAtNotify: gridCleanAtNotify,
            cadenceAliveAtLock: cadenceAliveAtLock,
            sessionOwnsLockRate: sessionOwnsLockRate,
            lockedHz: lockedHz,
            nextSeedHz: nextSeedHz,
            previous: previous,
            next: next,
            albumUnchanged: albumUnchanged
        ).softCrossTrackKeep != 0
    }

    static func mayGaplessAlbumKeepLock(
        previous: TrackRateIdentity?,
        next: TrackRateIdentity?,
        gridTrustedAtNotify: Bool,
        albumUnchanged: Bool
    ) -> Bool {
        TrackRateRace.softKeepPlan(
            bitPerfectAtNotify: gridTrustedAtNotify,
            gridCleanAtNotify: gridTrustedAtNotify,
            cadenceAliveAtLock: false,
            sessionOwnsLockRate: false,
            lockedHz: nil,
            nextSeedHz: nil,
            previous: previous,
            next: next,
            albumUnchanged: albumUnchanged
        ).gaplessAlbumKeep != 0
    }

    static var unboundPendingFlushMaxAgeSeconds: TimeInterval {
        quantap_track_rate_unbound_pending_flush_max_age_seconds()
    }

    static func firstIdentityWhileActiveAction(
        gridClean: Bool,
        pendingAgeSeconds: TimeInterval?,
        pendingLockHz: Double?
    ) -> NotifyAction {
        var input = QuantapTrackRateNotifyInput()
        input.hasNextIdentity = 1
        input.gridClean = gridClean ? 1 : 0
        if let pendingLockHz {
            input.hasPendingLockHz = 1
            input.pendingLockHz = pendingLockHz
        }
        if let pendingAgeSeconds {
            input.hasPendingAge = 1
            input.pendingAgeSeconds = pendingAgeSeconds
        }
        var decision = QuantapTrackRateNotifyDecision()
        quantap_track_rate_first_identity_while_active(&input, &decision)
        return TrackRateRace.mapNotifyDecision(decision)
    }

    static func trustedWalkSeedHz(_ hz: Double?) -> Double? {
        var out = 0.0
        guard quantap_music_trusted_walk_seed_hz(
            hz != nil ? 1 : 0, hz ?? 0, &out
        ) != 0 else { return nil }
        return out
    }

    static func softRideLeavePreferredHz(
        parkSeedHz: Double?,
        track: NowPlayingTrack?,
        historyEnabled: Bool,
        identity: TrackRateIdentity?,
        lookupHz: (TrackRateIdentity) -> Double? = { TrackRateStore.shared.lookupHz($0) }
    ) -> Double? {
        let file = musicFileSeedHz(track: track)
        var lookup = 0.0
        var hasLookup = 0
        if shouldLookupStore(hasFile: file != nil, historyEnabled: historyEnabled, identity: identity),
           let identity,
           let hz = lookupHz(identity) {
            hasLookup = 1
            lookup = hz
        }
        var out = 0.0
        guard quantap_music_soft_ride_leave_preferred_hz(
            file != nil ? 1 : 0, file ?? 0,
            parkSeedHz != nil ? 1 : 0, parkSeedHz ?? 0,
            historyEnabled ? 1 : 0,
            identity != nil ? 1 : 0,
            Int32(hasLookup), lookup,
            &out
        ) != 0 else { return nil }
        return out
    }

    static func softKeepStashParkSeedHz(
        nextNotifySeedHz: Double?,
        lockedHz: Double,
        track: NowPlayingTrack?
    ) -> Double? {
        let file = musicFileSeedHz(track: track)
        var out = 0.0
        guard quantap_music_soft_keep_stash_park_seed_hz(
            nextNotifySeedHz != nil ? 1 : 0, nextNotifySeedHz ?? 0,
            lockedHz,
            file != nil ? 1 : 0, file ?? 0,
            &out
        ) != 0 else { return nil }
        return out
    }
}
