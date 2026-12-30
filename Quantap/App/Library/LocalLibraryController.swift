import AppKit
import Foundation
import Observation

enum LocalLibraryPlaybackState: Equatable, Sendable {
    case stopped
    case playing
    case paused

    var isActive: Bool {
        self != .stopped
    }

    var isPaused: Bool {
        self == .paused
    }
}

enum LocalLibrarySuspendedPlayback: Equatable, Sendable {
    case playing
    case paused

    var startPaused: Bool {
        self == .paused
    }
}

enum LocalLibraryRecoveryState: Equatable, Sendable {
    case none
    case unexpectedStop(LocalLibrarySuspendedPlayback)
    case deviceChange(LocalLibrarySuspendedPlayback)
}

@MainActor
@Observable
final class LocalLibraryController {
    @ObservationIgnored weak var session: StreamSession?
    @ObservationIgnored let bookmarks: LocalLibraryBookmarks
    @ObservationIgnored let store: LocalLibraryStore
    @ObservationIgnored let nowPlaying: LocalLibraryNowPlayingController
    @ObservationIgnored var metadataCache: [String: (mtime: Date?, info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata)] = [:]
    @ObservationIgnored var metadataCacheOrder: [String] = []
    @ObservationIgnored var unshuffledQueue: [LocalQueueItem] = []
    @ObservationIgnored private(set) var lastObservedTransitionGen: UInt64 = 0
    @ObservationIgnored var cueAdvanceTriggeredGen: UInt64?
    struct PreArmedNext: Equatable, Sendable {
        let path: String
        let dopEnabled: Bool
        var dsdLowPassHz: Int32 = 0
        var dsdGainDb: Int32 = 0
    }

    @ObservationIgnored var preArmedNext: PreArmedNext?
    @ObservationIgnored var pendingDeferredVolumeSync = false
    @ObservationIgnored private var suppressDoPVolumeSync = false
    @ObservationIgnored let teardownBag = DeinitTeardownBag()
    @ObservationIgnored private(set) lazy var httpOutputLatestTask = LatestTask(bag: teardownBag, key: "httpOutput")
    @ObservationIgnored private(set) var startGeneration: UInt64 = 0
    @ObservationIgnored private(set) var stopGeneration: UInt64 = 0
    @ObservationIgnored private(set) var reconfigureGeneration: UInt64 = 0
    @ObservationIgnored var dopFallbackGeneration: UInt64?
    @ObservationIgnored private(set) var activeConfig: DownstreamPlaybackConfig?
    @ObservationIgnored private(set) var liveReconfigureCount: Int = 0
    @ObservationIgnored var coverLoadGeneration: UInt64 = 0
    @ObservationIgnored var failedCoverData: Data?
    var isDecodingCoverArt = false
    @ObservationIgnored var pendingResumeSeconds: Double = 0
    @ObservationIgnored private(set) var recoveryState: LocalLibraryRecoveryState = .none

    var wasPlayingBeforeDeviceChange: Bool {
        if case .deviceChange = recoveryState { return true }
        return false
    }

    var wasPausedBeforeDeviceChange: Bool {
        if case .deviceChange(.paused) = recoveryState { return true }
        return false
    }

    var wasPlayingBeforeUnexpectedStop: Bool {
        if case .unexpectedStop = recoveryState { return true }
        return false
    }

    var wasPausedBeforeUnexpectedStop: Bool {
        if case .unexpectedStop(.paused) = recoveryState { return true }
        return false
    }

    @ObservationIgnored var lastPersistedSeconds: Double = 0
    @ObservationIgnored var consecutiveSkipFailures: Int = 0
    @ObservationIgnored let fileControlQueue = DispatchQueue(label: "com.quantap.library.file-control", qos: .userInitiated)
    @ObservationIgnored var fileBridge = FilePlaybackControlBridge.live
    @ObservationIgnored let persistQueue = DispatchQueue(label: "com.quantap.library.persist", qos: .utility)
    @ObservationIgnored let searchDebounceMs: Int = 120
    @ObservationIgnored var persistsQueueState: Bool = true
    @ObservationIgnored var runsStoreOpsSynchronously: Bool = false
    @ObservationIgnored private(set) var didMutateRoots = false
    @ObservationIgnored private(set) var didMutatePlaylists = false
    @ObservationIgnored private(set) var didMutateQueue = false

    func markRootsMutated() {
        didMutateRoots = true
    }

    func markPlaylistsMutated() {
        didMutatePlaylists = true
    }

    func markQueueMutated() {
        didMutateQueue = true
    }

    var roots: [LocalLibraryRoot] = []
    var currentRoot: LocalLibraryRoot?
    var currentDirectory: URL?
    var entries: [LocalLibraryEntry] = []
    var queue: [LocalQueueItem] = []
    var currentIndex: Int?
    var shuffleEnabled = false
    var repeatMode: LocalLibraryRepeatMode = .off
    private(set) var playbackState: LocalLibraryPlaybackState = .stopped
    private(set) var isLoadingCoverArt = false

    var isPlaying: Bool {
        playbackState.isActive
    }

    var isPaused: Bool {
        playbackState.isPaused
    }

    var isDoPActive = false {
        didSet {
            if oldValue != isDoPActive, !suppressDoPVolumeSync {
                session?.volume.applyOutputVolume(allowClientRestart: false)
            }
        }
    }

    var artworkReloadToken: UInt64 = 0

    var currentSeconds: Double = 0
    var durationSeconds: Double = 0
    var currentCoverImage: NSImage?
    @ObservationIgnored var currentCoverData: Data?
    var lastError: String?

    var searchQuery = ""
    var searchResults: [LocalLibraryEntry] = []
    var isIndexing = false
    var indexedTrackCount = 0
    var playlists: [LocalLibraryPlaylist] = []
    var selectedPlaylistID: UUID?
    var playlistEntries: [LocalLibraryEntry] = []

    var activeSection: LocalLibrarySection = .folders
    var albums: [LocalLibraryAlbumSummary] = []
    var selectedAlbum: LocalLibraryAlbumSummary?
    var artists: [LocalLibraryArtistSummary] = []
    var selectedArtist: LocalLibraryArtistSummary?
    var sectionEntries: [LocalLibraryEntry] = []
    var hiResCodecFilter: String?

    init(
        bookmarks: LocalLibraryBookmarks? = nil,
        store: LocalLibraryStore? = nil,
        nowPlaying: LocalLibraryNowPlayingController? = nil
    ) {
        let isolatedPreviewOrTest = bookmarks == nil
            && (QuantapLog.isRunningUnderXCTest
                || ProcessInfo.processInfo.environment["XCODE_RUNNING_FOR_PREVIEWS"] == "1")
        self.bookmarks = bookmarks ?? LocalLibraryBookmarks()
        self.store = store ?? (isolatedPreviewOrTest ? LocalLibraryStore(url: URL(fileURLWithPath: ":memory:")) : .shared)
        self.nowPlaying = nowPlaying ?? LocalLibraryNowPlayingController()
        guard !isolatedPreviewOrTest else {
            persistsQueueState = store != nil
            return
        }
        if bookmarks != nil || store != nil || QuantapLog.isRunningUnderXCTest {
            runsStoreOpsSynchronously = QuantapLog.isRunningUnderXCTest
            roots = self.bookmarks.roots()
            playlists = self.store.loadPlaylists()
            indexedTrackCount = self.store.totalTrackCount()
            restoreQueueState()
            if let first = roots.first(where: \.isReachable) {
                selectRoot(first)
            }
            installVolumeObservers()
            if !roots.isEmpty {
                reindexReachableRoots()
            }
            return
        }
        installVolumeObservers()
        let pendingRecords = self.bookmarks.unresolvedRecords()
        let rootInputs = self.bookmarks.rootResolutionInputs()
        let storeRef = self.store
        let bootstrapTask = Task.detached(priority: .userInitiated) { [weak self] in
            let resolvedBookmarks = LocalLibraryBookmarks.resolveBookmarkRecords(pendingRecords)
            var handedOff = false
            defer {
                if !handedOff {
                    LocalLibraryBookmarks.stopAccess(for: resolvedBookmarks)
                }
            }
            guard !Task.isCancelled else { return }
            let resolvedByID = Dictionary(uniqueKeysWithValues: resolvedBookmarks.map { ($0.id, $0.url) })
            let mergedInputs = rootInputs.map { input -> LocalLibraryBookmarks.RootResolutionInput in
                if let resolvedURL = resolvedByID[input.id] {
                    return LocalLibraryBookmarks.RootResolutionInput(id: input.id, url: resolvedURL, isActiveSecurityScoped: true)
                }
                return input
            }
            let loadedRoots = LocalLibraryBookmarks.resolveRoots(mergedInputs)
            guard !Task.isCancelled else { return }
            let loadedPlaylists = storeRef.loadPlaylists()
            guard !Task.isCancelled else { return }
            let loadedTrackCount = storeRef.totalTrackCount()
            guard !Task.isCancelled else { return }
            let snapshot = storeRef.loadQueueState()
            let restoredQueue = LocalLibraryController.buildRestoredQueue(from: snapshot, requireFilesOnDisk: true)
            guard !Task.isCancelled else { return }
            handedOff = true
            await MainActor.run { [weak self] in
                guard let self, !Task.isCancelled else {
                    LocalLibraryBookmarks.stopAccess(for: resolvedBookmarks)
                    return
                }
                applyBootstrapResult(
                    resolvedBookmarks: resolvedBookmarks,
                    loadedRoots: loadedRoots,
                    loadedPlaylists: loadedPlaylists,
                    loadedTrackCount: loadedTrackCount,
                    restoredQueue: restoredQueue
                )
            }
        }
        teardownBag.replaceTask(bootstrapTask, forKey: "libraryBootstrap")
    }

    func applyBootstrapResult(
        resolvedBookmarks: [LocalLibraryBookmarks.ResolvedBookmarkUpdate] = [],
        loadedRoots: [LocalLibraryRoot],
        loadedPlaylists: [LocalLibraryPlaylist],
        loadedTrackCount: Int,
        restoredQueue: RestoredQueuePayload
    ) {
        bookmarks.applyResolvedBookmarks(resolvedBookmarks)
        if !didMutateRoots, roots.isEmpty {
            roots = loadedRoots
        }
        if !didMutatePlaylists, playlists.isEmpty {
            playlists = loadedPlaylists
        }
        if !didMutateRoots, indexedTrackCount == 0 {
            indexedTrackCount = loadedTrackCount
        }
        if !didMutateQueue, queue.isEmpty, currentIndex == nil, !isPlaying {
            applyRestoredQueue(restoredQueue)
        }
        if !didMutateRoots, currentRoot == nil, selectedPlaylistID == nil, activeSection == .folders, let first = roots.first(where: \.isReachable) {
            selectRoot(first)
        }
        if !didMutateRoots, !roots.isEmpty {
            reindexReachableRoots()
        }
    }

    deinit {
        teardownBag.tearDown()
    }

    func flushPendingPersistence() {
        persistQueue.sync {}
    }

    var currentTrack: LocalQueueItem? {
        guard let idx = currentIndex, queue.indices.contains(idx) else { return nil }
        return queue[idx]
    }

    var activeCodecLabel: String {
        guard let codec = currentTrack?.info?.codec, !codec.isEmpty else { return "LIBRARY" }
        return codec.uppercased()
    }

    var isSearching: Bool {
        !searchQuery.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    var displayedEntries: [LocalLibraryEntry] {
        if isSearching { return searchResults }
        switch activeSection {
        case .folders:
            return entries
        case .playlist:
            return playlistEntries
        case .albums, .artists, .hiRes:
            return sectionEntries
        }
    }

    var canPlayPrevious: Bool {
        guard let idx = currentIndex, !queue.isEmpty else { return false }
        return currentSeconds > 3.0 || idx > 0 || (repeatMode == .all && queue.count > 1)
    }

    var canPlayNext: Bool {
        guard let idx = currentIndex, !queue.isEmpty else { return false }
        return manualNextIndex(after: idx) != nil
    }

    nonisolated static func canonicalFileURL(_ url: URL) -> URL {
        if let resolved = url.path.withCString({ realpath($0, nil) }) {
            defer { free(resolved) }
            return URL(fileURLWithPath: String(cString: resolved))
        }
        return url.resolvingSymlinksInPath().standardizedFileURL
    }

    var breadcrumbs: [URL] {
        guard let dir = currentDirectory else { return [] }
        guard let root = currentRoot else { return [dir] }
        let rootURL = Self.canonicalFileURL(root.url)
        let dirURL = Self.canonicalFileURL(dir)
        let rootPath = rootURL.path
        let dirPath = dirURL.path
        guard dirPath == rootPath || dirPath.hasPrefix(rootPath == "/" ? "/" : rootPath + "/") else { return [dir] }
        var chain: [URL] = [rootURL]
        let relative = String(dirPath.dropFirst(rootPath.count))
        let components = relative.split(separator: "/").map(String.init)
        var cursor = rootURL
        for part in components {
            cursor = cursor.appendingPathComponent(part, isDirectory: true)
            chain.append(cursor)
        }
        return chain
    }

    func refreshRoots() {
        markRootsMutated()
        roots = bookmarks.refreshRoots()
    }

    func togglePlayPause() {
        switch playbackState {
        case .playing, .paused:
            let nextPaused = playbackState == .playing
            playbackState = nextPaused ? .paused : .playing
            if session?.isPreview != true {
                let bridge = fileBridge
                enqueueFileControl {
                    bridge.setPaused(nextPaused)
                }
                if nextPaused {
                    pauseOrStopHTTPOutput()
                } else {
                    scheduleHTTPOutputResume(generation: startGeneration)
                }
            }
            session?.log(.stream, "Library \(nextPaused ? "paused" : "resumed")")
            persistPlaybackPosition()
            publishNowPlaying(force: true)
            return
        case .stopped:
            break
        }
        if let idx = currentIndex, queue.indices.contains(idx) {
            consecutiveSkipFailures = 0
            let resume = pendingResumeSeconds
            pendingResumeSeconds = 0
            startQueueItem(at: idx, resumeSeconds: resume)
        } else if !queue.isEmpty {
            consecutiveSkipFailures = 0
            pendingResumeSeconds = 0
            startQueueItem(at: 0)
        }
    }

    func playNext() {
        guard let idx = currentIndex, let nextIdx = manualNextIndex(after: idx) else { return }
        pendingResumeSeconds = 0
        startQueueItem(at: nextIdx)
        persistQueueState()
    }

    func playPrevious() {
        if currentSeconds > 3.0 {
            seek(toSeconds: 0)
            return
        }
        guard let idx = currentIndex else {
            seek(toSeconds: 0)
            return
        }
        if idx > 0 {
            pendingResumeSeconds = 0
            startQueueItem(at: idx - 1)
            persistQueueState()
        } else if repeatMode == .all, queue.count > 1 {
            pendingResumeSeconds = 0
            startQueueItem(at: queue.count - 1)
            persistQueueState()
        } else {
            seek(toSeconds: 0)
        }
    }

    func seek(toSeconds seconds: Double) {
        guard isPlaying, let track = currentTrack else { return }
        let rate: Double = if isDoPActive {
            {
                let liveRate = fileBridge.status().sampleRate
                return liveRate > 0 ? liveRate : (track.info?.dopCarrierRate ?? track.info?.sampleRate ?? 0)
            }()
        } else {
            track.info?.sampleRate ?? 0
        }
        guard rate > 0 else { return }
        let clamped = max(0, min(seconds, durationSeconds))
        let targetFileSeconds = track.cueOffsetSeconds + clamped
        let frame = UInt64(max(0, (targetFileSeconds * rate).rounded(.down)))
        currentSeconds = clamped
        if session?.isPreview != true {
            let bridge = fileBridge
            enqueueFileControl {
                _ = bridge.seek(frame)
            }
        }
        persistPlaybackPosition()
        publishNowPlaying(force: true)
    }

    func stop() {
        let savedPosition = isPlaying ? currentSeconds : pendingResumeSeconds
        let wasDoP = isDoPActive
        clearRecoveryState()
        startGeneration &+= 1
        reconfigureGeneration &+= 1
        let prevStop = stopTask
        let prevStart = startTask
        let prevReconfigure = reconfigureTask
        let prevFormatSwitch = formatSwitchTask
        prevStart?.cancel()
        startTask = nil
        prevReconfigure?.cancel()
        reconfigureTask = nil
        prevFormatSwitch?.cancel()
        formatSwitchTask = nil
        coverLoadGeneration &+= 1
        coverLoadTask?.cancel()
        coverLoadTask = nil
        isLoadingCoverArt = false
        cancelHTTPOutputTask()
        let isPreview = session?.isPreview == true
        let bridge = fileBridge
        stopGeneration &+= 1
        let stopGen = stopGeneration
        stopTask = Task { @MainActor [weak self] in
            await prevStop?.value
            await prevStart?.value
            await prevReconfigure?.value
            await prevFormatSwitch?.value
            defer {
                if let self, stopGeneration == stopGen {
                    stopTask = nil
                }
            }
            guard let self, !isPreview else { return }
            await runFileControl {
                bridge.stop()
            }
            if wasDoP || pendingDeferredVolumeSync {
                pendingDeferredVolumeSync = false
                session?.volume.applyOutputVolume(allowClientRestart: false)
            }
        }
        if isPreview {
            flushDeferredVolumeSyncIfNeeded()
        }
        if !isPreview, let session, session.usesHTTPOut {
            session.output.beginChromeListenStop()
        }
        if isPlaying {
            session?.log(.stream, "Library stopped")
        }
        activeConfig = nil
        playbackState = .stopped
        setDoPActiveSilently(false)
        pendingResumeSeconds = savedPosition
        currentSeconds = savedPosition
        preArmedNext = nil
        persistPlaybackPosition()
        publishNowPlaying(force: true)
        session?.syncReplayGainForActiveTrack()
        session?.playbackEngine.noteSourceStopped(.localFiles)
    }

    func noteStoppedForDeviceChange() {
        let savedPosition = isPlaying ? currentSeconds : pendingResumeSeconds
        switch playbackState {
        case .playing:
            recoveryState = .deviceChange(.playing)
        case .paused:
            recoveryState = .deviceChange(.paused)
        case .stopped:
            if case .unexpectedStop(let prior) = recoveryState {
                recoveryState = .deviceChange(prior)
            } else {
                recoveryState = .none
            }
        }
        startGeneration &+= 1
        reconfigureGeneration &+= 1
        let prevStop = stopTask
        let prevStart = startTask
        let prevReconfigure = reconfigureTask
        let prevFormatSwitch = formatSwitchTask
        prevStart?.cancel()
        startTask = nil
        prevReconfigure?.cancel()
        reconfigureTask = nil
        prevFormatSwitch?.cancel()
        formatSwitchTask = nil
        isLoadingCoverArt = false
        cancelHTTPOutputTask()
        stopGeneration &+= 1
        let stopGen = stopGeneration
        stopTask = Task { @MainActor [weak self] in
            await prevStop?.value
            await prevStart?.value
            await prevReconfigure?.value
            await prevFormatSwitch?.value
            if let self, stopGeneration == stopGen {
                stopTask = nil
            }
        }
        activeConfig = nil
        playbackState = .stopped
        isDoPActive = false
        flushDeferredVolumeSyncIfNeeded()
        pendingResumeSeconds = savedPosition
        currentSeconds = savedPosition
        preArmedNext = nil
        persistQueueState()
        publishNowPlaying(force: true)
    }

    func resumeAfterDeviceChange() {
        guard case .deviceChange(let suspended) = recoveryState,
              playbackState == .stopped,
              let idx = currentIndex, queue.indices.contains(idx) else {
            clearRecoveryState()
            return
        }
        let resume = pendingResumeSeconds
        pendingResumeSeconds = 0
        clearRecoveryState()
        startQueueItem(at: idx, resumeSeconds: resume, startPaused: suspended.startPaused)
    }

    func recordUnexpectedStop() {
        switch playbackState {
        case .playing:
            recoveryState = .unexpectedStop(.playing)
        case .paused:
            recoveryState = .unexpectedStop(.paused)
        case .stopped:
            break
        }
    }

    func clearRecoveryState() {
        recoveryState = .none
    }

    func setLoadingCoverArt(_ loading: Bool) {
        isLoadingCoverArt = loading
    }

    private func setDoPActiveSilently(_ active: Bool) {
        suppressDoPVolumeSync = true
        isDoPActive = active
        suppressDoPVolumeSync = false
    }

    func invalidateArtworkMisses() {
        LocalLibraryAlbumArtCache.clearMisses()
        artworkReloadToken &+= 1
    }

    func setPlaybackActive(playing: Bool, paused: Bool, config: DownstreamPlaybackConfig?) {
        activeConfig = config
        playbackState = playing ? (paused ? .paused : .playing) : .stopped
        isDoPActive = playing ? (config?.dopEnabled ?? false) : false
    }

    func setPlaybackRunning(playing: Bool, paused: Bool) {
        playbackState = playing ? (paused ? .paused : .playing) : .stopped
        if !playing { isDoPActive = false }
    }

    func setPausedState(_ paused: Bool) {
        guard playbackState != .stopped else { return }
        playbackState = paused ? .paused : .playing
    }

    func setActiveConfig(_ config: DownstreamPlaybackConfig?) {
        activeConfig = config
        isDoPActive = isPlaying ? (config?.dopEnabled ?? false) : false
    }

    func bumpStartGeneration() -> UInt64 {
        startGeneration &+= 1
        return startGeneration
    }

    func bumpReconfigureGeneration() -> UInt64 {
        reconfigureGeneration &+= 1
        return reconfigureGeneration
    }

    func noteLiveReconfigure() {
        liveReconfigureCount += 1
    }

    func setLastObservedTransitionGen(_ gen: UInt64) {
        lastObservedTransitionGen = gen
    }

    func stopAllSecurityScope() {
        httpOutputLatestTask.cancel()
        teardownBag.tearDown()
        deactivateNowPlaying()
        bookmarks.stopAllAccess()
    }

    private func refreshRootsForVolumeEvent(isMount: Bool) {
        let applyVolumeEvent: @MainActor () -> Void = { [weak self] in
            guard let self else { return }
            if isMount {
                let hadReachable = Set(roots.filter(\.isReachable).map(\.id))
                let nowReachable = Set(roots.filter(\.isReachable).map(\.id))
                if !nowReachable.subtracting(hadReachable).isEmpty {
                    invalidateArtworkMisses()
                    reindexReachableRoots()
                }
            } else if isPlaying, let track = currentTrack, !FileManager.default.fileExists(atPath: track.url.path) {
                stop()
                lastError = "Volume disconnected"
            }
        }
        if runsStoreOpsSynchronously {
            let hadReachable = isMount ? Set(roots.filter(\.isReachable).map(\.id)) : []
            refreshRoots()
            if isMount {
                let nowReachable = Set(roots.filter(\.isReachable).map(\.id))
                if !nowReachable.subtracting(hadReachable).isEmpty {
                    invalidateArtworkMisses()
                    reindexReachableRoots()
                }
            } else {
                applyVolumeEvent()
            }
            return
        }
        let hadReachable = isMount ? Set(roots.filter(\.isReachable).map(\.id)) : []
        let pendingRecords = bookmarks.unresolvedRecords()
        let rootInputs = bookmarks.rootResolutionInputs()
        let task = Task.detached(priority: .userInitiated) { [weak self] in
            let resolvedBookmarks = LocalLibraryBookmarks.resolveBookmarkRecords(pendingRecords)
            var handedOff = false
            defer {
                if !handedOff {
                    LocalLibraryBookmarks.stopAccess(for: resolvedBookmarks)
                }
            }
            guard !Task.isCancelled else { return }
            let resolvedByID = Dictionary(uniqueKeysWithValues: resolvedBookmarks.map { ($0.id, $0.url) })
            let mergedInputs = rootInputs.map { input -> LocalLibraryBookmarks.RootResolutionInput in
                if let resolvedURL = resolvedByID[input.id] {
                    return LocalLibraryBookmarks.RootResolutionInput(id: input.id, url: resolvedURL, isActiveSecurityScoped: true)
                }
                return input
            }
            let loadedRoots = LocalLibraryBookmarks.resolveRoots(mergedInputs)
            guard !Task.isCancelled else { return }
            handedOff = true
            await MainActor.run { [weak self] in
                guard let self, !Task.isCancelled else {
                    LocalLibraryBookmarks.stopAccess(for: resolvedBookmarks)
                    return
                }
                bookmarks.applyResolvedBookmarks(resolvedBookmarks)
                markRootsMutated()
                roots = loadedRoots
                if isMount {
                    let nowReachable = Set(roots.filter(\.isReachable).map(\.id))
                    if !nowReachable.subtracting(hadReachable).isEmpty {
                        invalidateArtworkMisses()
                        reindexReachableRoots()
                    }
                } else {
                    applyVolumeEvent()
                }
            }
        }
        teardownBag.replaceTask(task, forKey: "volumeRefresh")
    }

    private func installVolumeObservers() {
        let center = NSWorkspace.shared.notificationCenter
        let mountToken = center.addObserver(forName: NSWorkspace.didMountNotification, object: nil, queue: .main) { [weak self] _ in
            Task { @MainActor [weak self] in
                self?.refreshRootsForVolumeEvent(isMount: true)
            }
        }
        let unmountToken = center.addObserver(forName: NSWorkspace.didUnmountNotification, object: nil, queue: .main) { [weak self] _ in
            Task { @MainActor [weak self] in
                self?.refreshRootsForVolumeEvent(isMount: false)
            }
        }
        teardownBag.addObserver(mountToken, center: center)
        teardownBag.addObserver(unmountToken, center: center)
    }
}
