import AppKit
import Foundation
import Observation
import os

@MainActor
@Observable
final class SessionMusicController {
    @ObservationIgnored weak var session: StreamSession?

    var track: NowPlayingTrack?
    var musicTrackTitle = ""
    var musicAlbumName = ""
    var musicPlaybackConflicts: [MusicPlaybackConflict] = []
    private(set) var musicPlaying = false
    var tapMusicPaused = false
    var musicOutputMuted = false
    private(set) var isMusicAppRunning = false
    private(set) var musicAppIcon: NSImage?
    var musicRateOrigin: MusicRateOrigin = .remembered
    /// Last sliding-grid confirmation of Apple Music depth (16 or 24). 0 until the first confirmation.
    var lastConfirmedMusicBits = 0

    func clearConfirmedMusicBits() {
        lastConfirmedMusicBits = 0
    }

    var lastMusicFormat: StreamFormat = .fallback {
        didSet {
            if let session {
                session.output.noteHTTPIdleRearmMusic()
                session.output.refreshHTTPIdleRearmFacts()
            }
        }
    }

    @ObservationIgnored var lastTrackKey: String?
    @ObservationIgnored var lastTrackDurationMs: Int = 0
    @ObservationIgnored var lastMusicPlaybackLog = ""

    @ObservationIgnored var pendingTrackChrome: PendingTrackChrome?
    @ObservationIgnored var heldPlayerInfo: MusicPlayerInfo?
    @ObservationIgnored private var applyingHeldPlayerInfo = false
    var lastMusicPlaybackSnapshot: MusicPlaybackSnapshot?
    @ObservationIgnored var lastMusicSettingsReadAt = Date.distantPast
    @ObservationIgnored private let teardownBag = DeinitTeardownBag()
    @ObservationIgnored var watchedMusicPID: pid_t = 0

    private func replaceSettingsRefreshTask(_ next: Task<Void, Never>?) {
        teardownBag.replaceTask(next, forKey: "settingsRefresh")
    }

    private func replaceLaunchWait(_ next: Task<Void, Never>?) {
        teardownBag.replaceTask(next, forKey: "musicLaunch")
    }

    static func icon(for app: NSRunningApplication) -> NSImage? {
        if let icon = app.icon {
            return icon
        }
        if let url = app.bundleURL {
            return NSWorkspace.shared.icon(forFile: url.path)
        }
        return nil
    }

    func setMusicPlaying(_ playing: Bool) {
        guard musicPlaying != playing else { return }
        musicPlaying = playing
    }

    func handlePlaybackChange(playing: Bool) {
        guard let session, session.playbackEngine.activeSourceKind == .appleMusic else { return }
        let wasPaused = tapMusicPaused
        session.noteMusicPaused(!playing)
        setMusicPlaying(playing)
        if playing, wasPaused {
            session.analyser.restoreMusicCardHuntOriginIfLocked()
        }
    }

    func setMusicAppRunning(_ running: Bool, icon: NSImage?) {
        isMusicAppRunning = running
        musicAppIcon = running ? icon : nil
    }

    func refreshMusicAppRunningState(launchedPID: pid_t? = nil) {
        if session?.isPreview == true {
            return
        }
        let runningApp: NSRunningApplication? = {
            if let launchedPID,
               let app = NSRunningApplication(processIdentifier: launchedPID),
               !app.isTerminated,
               app.activationPolicy == .regular,
               StreamSession.isMusicBundle(app.bundleIdentifier) {
                return app
            }
            return NSWorkspace.shared.runningApplications.first {
                !$0.isTerminated && $0.activationPolicy == .regular && StreamSession.isMusicBundle($0.bundleIdentifier)
            }
        }()
        setMusicAppRunning(runningApp != nil, icon: runningApp.flatMap(Self.icon(for:)))
    }

    var isWatchingMusicLifecycle: Bool {
        teardownBag.hasObservers
    }

    func watchLifecycle(
        onLaunch: @escaping @MainActor (pid_t) async -> Void,
        onQuit: @escaping @MainActor (pid_t) async -> Void,
        onAppActive: @escaping @MainActor () -> Void
    ) {
        guard !teardownBag.hasObservers else { return }
        refreshMusicAppRunningState()
        let center = NSWorkspace.shared.notificationCenter
        let launchObserver = center.addObserver(forName: NSWorkspace.didLaunchApplicationNotification, object: nil, queue: .main) { [weak self] note in
            guard let app = note.userInfo?[NSWorkspace.applicationUserInfoKey] as? NSRunningApplication,
                  app.activationPolicy == .regular,
                  StreamSession.isMusicBundle(app.bundleIdentifier)
            else { return }
            let pid = app.processIdentifier
            Task { @MainActor [weak self] in
                guard let self else { return }
                refreshMusicAppRunningState(launchedPID: pid)
                let wait = Task { @MainActor in
                    let result = await SessionExecutionControl.active.wait(
                        timeout: HostWait.nanoseconds(.musicLaunch)
                    )
                    if result == .cancelled { return }
                    await onLaunch(pid)
                }
                replaceLaunchWait(wait)
            }
        }
        let terminateObserver = center.addObserver(forName: NSWorkspace.didTerminateApplicationNotification, object: nil, queue: .main) { [weak self] note in
            guard let app = note.userInfo?[NSWorkspace.applicationUserInfoKey] as? NSRunningApplication,
                  StreamSession.isMusicBundle(app.bundleIdentifier)
            else { return }
            let pid = app.processIdentifier
            Task { @MainActor [weak self] in
                guard let self else { return }
                refreshMusicAppRunningState()
                await onQuit(pid)
            }
        }
        let activeObserver = NotificationCenter.default.addObserver(
            forName: NSApplication.didBecomeActiveNotification,
            object: nil,
            queue: .main
        ) { [weak self] _ in
            Task { @MainActor [weak self] in
                guard let self else { return }
                refreshMusicAppRunningState()
                onAppActive()
            }
        }
        teardownBag.addObserver(launchObserver, center: center)
        teardownBag.addObserver(terminateObserver, center: center)
        teardownBag.addObserver(activeObserver, center: .default)
    }

    func applyPlayerInfoTitle(_ title: String, http: PCMHTTPServer) {
        let parts = title.split(separator: " — ", maxSplits: 1).map(String.init)
        if parts.count == 2 {
            http.didlArtist = parts[0]
            http.didlTitle = parts[1]
        } else {
            http.didlTitle = title
        }
        if musicTrackTitle != title {
            musicTrackTitle = title
        }
    }

    func flushPendingTrackChrome(http: PCMHTTPServer, onInvalidateLog: () -> Void) {
        guard let pending = pendingTrackChrome else { return }
        pendingTrackChrome = nil
        if pending.clearAlbum {
            musicAlbumName = ""
        }
        if let album = pending.album, album != musicAlbumName {
            musicAlbumName = album
        }
        if let title = pending.title {
            applyPlayerInfoTitle(title, http: http)
        }
        if MusicCardLogPaint.shouldInvalidateAfterFreeze(pendingInvalidate: pending.invalidateMusicLog) {
            onInvalidateLog()
        }
    }

    func applyPlaybackSnapshot(_ snap: MusicPlaybackSnapshot, log: (SessionEvent.Kind, String) -> Void) {
        if lastMusicPlaybackSnapshot != snap {
            lastMusicPlaybackSnapshot = snap
        }
        let conflicts = snap.conflicts
        if musicPlaybackConflicts != conflicts {
            musicPlaybackConflicts = conflicts
        }
        let signature = conflicts.map(\.key).joined(separator: ",")
        guard signature != lastMusicPlaybackLog else { return }
        lastMusicPlaybackLog = signature
        if conflicts.isEmpty {
            if snap.looksConfirmedHiRes {
                log(.info, "Music Playback is set for bit-perfect Hi-Res (Atmos off, Hi-Res Lossless, Sound Check off, EQ off, volume 100).")
            } else if snap.looksConfirmedLossless {
                log(.info, "Music Playback is set for bit-perfect lossless (Atmos off, Sound Check off, EQ off, volume 100).")
            }
            return
        }
        for item in conflicts {
            log(.error, item.logLine)
        }
    }

    func handlePlayerInfo(_ info: MusicPlayerInfo) {
        guard let session, session.playbackEngine.activeSourceKind == .appleMusic else { return }
        if !applyingHeldPlayerInfo, holdPlayerInfo(info) {
            heldPlayerInfo = info
            return
        }
        heldPlayerInfo = nil
        let trackKey = info.trackKey
        let persistentChanged = info.persistentID.map { !$0.isEmpty && track != nil && $0 != track?.persistentID } ?? false
        let newTrack = (trackKey != nil && trackKey != lastTrackKey) || persistentChanged
        let nextTrack = NowPlayingTrack.updating(from: info, previous: newTrack ? nil : track)
        if track != nextTrack {
            track = nextTrack
        }
        let fileHz = TrackRateRace.musicFileSeedHz(track: track)
        let hasFile = fileHz != nil
        lastTrackDurationMs = info.durationMs ?? (newTrack ? 0 : lastTrackDurationMs)
        let identity = TrackRateIdentity.make(persistentID: info.persistentID, trackKey: trackKey)
        if newTrack || identity != session.gridHunt.trackIdentity {
            session.gridHunt.applyHuntTrackIdentity(
                identity,
                album: info.album,
                trackKey: trackKey,
                durationMs: lastTrackDurationMs
            )
        }
        if let identity, TrackRateRace.shouldWriteStoreRate(
            identity: identity,
            identityTrusted: session.gridHuntIdentityTrusted,
            rateHz: session.gridLockedHz,
            historyEnabled: session.gridHunt.useTrackSampleRateHistory,
            hasMusicFile: hasFile,
            confirm16: session.telemetry.tapGridConfirm16,
            confirm24: session.telemetry.tapGridConfirm24,
            modified24: session.telemetry.tapModified24,
            requirePlaying: true,
            isPlaying: session.gridHuntState == .playing,
            isNewTrack: newTrack
        ) {
            TrackRateStore.shared.rememberAsyncIfChanged(identity, rateHz: session.gridLockedHz)
        }
        let title = trackKey.flatMap { StreamSession.displayTrackKey($0) }
        let titleChanged = title.map { $0 != musicTrackTitle } ?? false
        let albumChanged = info.album.map { $0 != musicAlbumName } ?? false
        if !newTrack, !titleChanged, !albumChanged {
            TapProbeLog.shared.logMusicNotify(trackKey: trackKey, playing: info.playing, newTrack: false)
            return
        }
        if newTrack {
            LiveScroll.pauseForTrackChange()
        }
        TapProbeLog.shared.logMusicNotify(trackKey: trackKey, playing: info.playing, newTrack: newTrack)
        if info.playing == true {
            var stored = 0.0
            if TrackRateRace.shouldLookupStore(
                hasFile: hasFile,
                historyEnabled: session.gridHunt.useTrackSampleRateHistory,
                identity: identity
            ), let identity, let hz = TrackRateStore.shared.lookupHz(identity) {
                stored = hz
            }
            quantap_music_apply_play_kick(hasFile ? 1 : 0, fileHz ?? 0, session.gridHunt.useTrackSampleRateHistory ? 1 : 0, stored)
        }
        if newTrack {
            pendingTrackChrome = PendingTrackChrome(
                title: title,
                album: info.album,
                clearAlbum: info.album == nil,
                invalidateMusicLog: true
            )
            if let key = trackKey { lastTrackKey = key }
            return
        }
        if let album = info.album, album != musicAlbumName {
            musicAlbumName = album
        }
        if let key = trackKey {
            lastTrackKey = key
            if let title, titleChanged {
                applyPlayerInfoTitle(title, http: session.http)
            }
        }
    }

    func flushHeldPlayerInfo() {
        guard session?.playbackEngine.activeSourceKind == .appleMusic else {
            heldPlayerInfo = nil
            return
        }
        guard let held = heldPlayerInfo, !holdPlayerInfo(held) else { return }
        heldPlayerInfo = nil
        applyingHeldPlayerInfo = true
        handlePlayerInfo(held)
        applyingHeldPlayerInfo = false
    }

    private func holdPlayerInfo(_ info: MusicPlayerInfo) -> Bool {
        guard let session else { return false }
        let identity = TrackRateIdentity.make(persistentID: info.persistentID, trackKey: info.trackKey)
        let distinct = identity != nil && identity != session.gridHunt.trackIdentity
        let albumUnchanged = info.album.map { $0 == musicAlbumName } ?? false
        return quantap_music_notify_hold_while_delivering(
            TrackRateRace.sessionPhase(session.gridHuntState),
            distinct ? 1 : 0,
            albumUnchanged ? 1 : 0,
            session.telemetry.tapCadenceMeasuredHz,
            session.telemetry.tapCadenceLost ? 1 : 0,
            session.gridLockedHz
        ) != 0
    }
}

extension SessionMusicController {
    func watchMusicLifecycle() {
        watchLifecycle(
            onLaunch: { [weak self] pid in await self?.handleMusicLaunch(pid) },
            onQuit: { [weak self] pid in await self?.handleMusicQuit(pid) },
            onAppActive: { [weak self] in self?.session?.output.noteAppBecameActive() }
        )
    }

    func cancelSettingsRefreshTask() {
        teardownBag.cancelTask(forKey: "settingsRefresh")
    }

    func refreshMusicPlaybackSettings(force: Bool = false) {
        guard let session, !session.isPreview, session.playbackEngine.activeSourceKind == .appleMusic, TapLifecycle.mayRefreshMusicSettings(
            force: force,
            lastReadAt: lastMusicSettingsReadAt
        ) else { return }
        lastMusicSettingsReadAt = Date()
        let previous = lastMusicPlaybackSnapshot
        let task = Task { [weak self] in
            let snap = await runDetachedCancellable {
                var volume: Int?
                var eqEnabled: Bool?
                if NSRunningApplication.runningApplications(withBundleIdentifier: QuantapMusicAutomationProbe.musicBundleID)
                    .contains(where: { !$0.isTerminated && $0.activationPolicy == .regular }) {
                    let access = QuantapMusicAutomationProbe.musicAutomationAccess(askUserIfNeeded: false)
                    if access == .granted {
                        var vol: Int32 = -1
                        var eq: Int32 = -1
                        quantap_music_automation_read_controls(access.code, &vol, &eq)
                        if vol >= 0 { volume = Int(vol) }
                        if eq >= 0 { eqEnabled = eq != 0 }
                    }
                }
                return MusicPlaybackSettings.snapshot(volume: volume, eqEnabled: eqEnabled, previous: previous)
            }
            guard !Task.isCancelled, let self, let session = self.session, session.playbackEngine.activeSourceKind == .appleMusic else { return }
            applyMusicPlaybackSnapshot(snap)
        }
        replaceSettingsRefreshTask(task)
    }

    func handleMusicLaunch(_ pid: pid_t) async {
        guard let session, session.playbackEngine.activeSourceKind == .appleMusic else { return }
        if session.captureModel.tapIOStartArmed {
            if watchedMusicPID == 0 { watchedMusicPID = pid }
            return
        }
        watchedMusicPID = pid
        refreshMusicPlaybackSettings(force: true)
    }

    func handleMusicQuit(_ pid: pid_t) async {
        replaceSettingsRefreshTask(nil)
        guard let session, session.playbackEngine.activeSourceKind == .appleMusic else { return }
        session.devices.refreshCaptureSources()
        let musicStillLive = (session.devices.captureSources.first(where: \.isMusic) ?? .music).resolvedPID() != nil
        switch MusicAutomation.action(
            for: .musicQuit,
            snapshot: MusicAutomationSnapshot(musicAlreadyLive: musicStillLive)
        ) {
        case .skip:
            return
        case .dropTap:
            break
        }
        if watchedMusicPID != 0, pid != watchedMusicPID, musicStillLive { return }
        switch TapLifecycle.action(for: .musicQuit, snapshot: session.tapLifecycleSnapshot()) {
        case .destroy:
            break
        default:
            return
        }
        watchedMusicPID = 0
        await session.dropMusicTap(reason: "Music quit")
    }

    func flushPendingTrackChrome() {
        guard let session else { return }
        flushPendingTrackChrome(http: session.http) { session.analyser.invalidateMusicLogForNewTrack() }
    }

    func applyMusicPlaybackSnapshot(_ snap: MusicPlaybackSnapshot) {
        applyPlaybackSnapshot(snap) { [weak self] kind, msg in self?.session?.log(kind, msg) }
    }
}
