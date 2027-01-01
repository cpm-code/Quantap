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
        var preGainDb: Double?

        func sameFeederTarget(as other: PreArmedNext?) -> Bool {
            guard let other else { return false }
            return path == other.path
                && dopEnabled == other.dopEnabled
                && dsdLowPassHz == other.dsdLowPassHz
                && dsdGainDb == other.dsdGainDb
        }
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
            let loadedRoots = LocalLibraryController.resolveRootsMerging(rootInputs, resolvedBookmarks: resolvedBookmarks)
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

    func setRecoveryState(_ state: LocalLibraryRecoveryState) {
        recoveryState = state
    }

    func clearRecoveryState() {
        recoveryState = .none
    }

    func setLoadingCoverArt(_ loading: Bool) {
        isLoadingCoverArt = loading
    }

    func setDoPActiveSilently(_ active: Bool) {
        suppressDoPVolumeSync = true
        isDoPActive = active
        suppressDoPVolumeSync = false
    }

    func bumpStopGeneration() -> UInt64 {
        stopGeneration &+= 1
        return stopGeneration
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

    nonisolated static func resolveRootsMerging(
        _ rootInputs: [LocalLibraryBookmarks.RootResolutionInput],
        resolvedBookmarks: [LocalLibraryBookmarks.ResolvedBookmarkUpdate]
    ) -> [LocalLibraryRoot] {
        let resolvedByID = Dictionary(uniqueKeysWithValues: resolvedBookmarks.map { ($0.id, $0.url) })
        let mergedInputs = rootInputs.map { input -> LocalLibraryBookmarks.RootResolutionInput in
            if let resolvedURL = resolvedByID[input.id] {
                return LocalLibraryBookmarks.RootResolutionInput(id: input.id, url: resolvedURL, isActiveSecurityScoped: true)
            }
            return input
        }
        return LocalLibraryBookmarks.resolveRoots(mergedInputs)
    }

    func stopAllSecurityScope() {
        httpOutputLatestTask.cancel()
        teardownBag.tearDown()
        deactivateNowPlaying()
        bookmarks.stopAllAccess()
    }
}
