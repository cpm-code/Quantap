import AppKit
import Foundation
import Observation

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
    @ObservationIgnored var lastObservedTransitionGen: UInt64 = 0
    @ObservationIgnored var preArmedNextPath: String?
    @ObservationIgnored var probeTask: Task<Void, Never>?
    @ObservationIgnored var directoryLoadTask: Task<Void, Never>?
    @ObservationIgnored var searchTask: Task<Void, Never>?
    @ObservationIgnored var indexTask: Task<Void, Never>?
    @ObservationIgnored var startTask: Task<Void, Never>?
    @ObservationIgnored var stopTask: Task<Void, Never>?
    @ObservationIgnored var reconfigureTask: Task<Void, Never>?
    @ObservationIgnored var formatSwitchTask: Task<Void, Never>?
    @ObservationIgnored var coverLoadTask: Task<Void, Never>?
    @ObservationIgnored var httpOutputTask: Task<Void, Never>?
    @ObservationIgnored var startGeneration: UInt64 = 0
    @ObservationIgnored var reconfigureGeneration: UInt64 = 0
    @ObservationIgnored var volumeObservers: [NSObjectProtocol] = []
    @ObservationIgnored var activeConfig: DownstreamPlaybackConfig?
    @ObservationIgnored var liveReconfigureCount: Int = 0
    @ObservationIgnored var pendingResumeSeconds: Double = 0
    @ObservationIgnored var wasPlayingBeforeDeviceChange = false
    @ObservationIgnored var wasPausedBeforeDeviceChange = false
    @ObservationIgnored var lastPersistedSeconds: Double = 0
    @ObservationIgnored var consecutiveSkipFailures: Int = 0
    @ObservationIgnored let fileControlQueue = DispatchQueue(label: "com.quantap.library.file-control", qos: .userInitiated)
    @ObservationIgnored var fileDoor = FilePlaybackControlDoor.live
    @ObservationIgnored let persistQueue = DispatchQueue(label: "com.quantap.library.persist", qos: .utility)
    @ObservationIgnored var searchDebounceMs: Int = 120
    @ObservationIgnored var persistsQueueState: Bool = true

    var roots: [LocalLibraryRoot] = []
    var currentRoot: LocalLibraryRoot?
    var currentDirectory: URL?
    var entries: [LocalLibraryEntry] = []
    var queue: [LocalQueueItem] = []
    var currentIndex: Int?
    var shuffleEnabled = false
    var repeatMode: LocalLibraryRepeatMode = .off
    var isPlaying = false
    var isPaused = false
    var currentSeconds: Double = 0
    var durationSeconds: Double = 0
    var currentCoverImage: NSImage?
    var lastError: String?

    var searchQuery = ""
    var searchResults: [LocalLibraryEntry] = []
    var isIndexing = false
    var indexedTrackCount = 0
    var playlists: [LocalLibraryPlaylist] = []
    var selectedPlaylistID: UUID?
    var playlistEntries: [LocalLibraryEntry] = []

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
        if selectedPlaylistID != nil { return playlistEntries }
        return entries
    }

    var canPlayPrevious: Bool {
        guard let idx = currentIndex, !queue.isEmpty else { return false }
        return currentSeconds > 3.0 || idx > 0 || (repeatMode == .all && queue.count > 1)
    }

    var canPlayNext: Bool {
        guard let idx = currentIndex, !queue.isEmpty else { return false }
        return manualNextIndex(after: idx) != nil
    }

    var breadcrumbs: [URL] {
        guard let dir = currentDirectory else { return [] }
        guard let root = currentRoot else { return [dir] }
        let rootPath = root.url.standardizedFileURL.path
        let dirPath = dir.standardizedFileURL.path
        guard dirPath.hasPrefix(rootPath) else { return [dir] }
        var chain: [URL] = [root.url.standardizedFileURL]
        let relative = String(dirPath.dropFirst(rootPath.count))
        let components = relative.split(separator: "/").map(String.init)
        var cursor = root.url.standardizedFileURL
        for part in components {
            cursor = cursor.appendingPathComponent(part, isDirectory: true)
            chain.append(cursor)
        }
        return chain
    }

    func refreshRoots() {
        roots = bookmarks.refreshRoots()
    }

    func togglePlayPause() {
        if isPlaying {
            let nextPaused = !isPaused
            isPaused = nextPaused
            if session?.isPreview != true {
                let door = fileDoor
                enqueueFileControl {
                    door.setPaused(nextPaused)
                }
                if nextPaused {
                    pauseOrStopHTTPOutput()
                } else {
                    scheduleHTTPOutputResume(generation: startGeneration)
                }
            }
            session?.music.musicPlaying = !nextPaused
            session?.log(.stream, "Library \(nextPaused ? "paused" : "resumed")")
            persistPlaybackPosition()
            publishNowPlaying(force: true)
            return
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
        guard isPlaying, let track = currentTrack, let rate = track.info?.sampleRate, rate > 0 else { return }
        let clamped = max(0, min(seconds, durationSeconds))
        let frame = UInt64((clamped * rate).rounded(.down))
        currentSeconds = clamped
        if session?.isPreview != true {
            let door = fileDoor
            enqueueFileControl {
                _ = door.seek(frame)
            }
        }
        persistPlaybackPosition()
        publishNowPlaying(force: true)
    }

    func stop() {
        let savedPosition = isPlaying ? currentSeconds : pendingResumeSeconds
        wasPlayingBeforeDeviceChange = false
        wasPausedBeforeDeviceChange = false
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
        coverLoadTask?.cancel()
        coverLoadTask = nil
        cancelHTTPOutputTask()
        let isPreview = session?.isPreview == true
        let door = fileDoor
        stopTask = Task { @MainActor [weak self] in
            await prevStop?.value
            await prevStart?.value
            await prevReconfigure?.value
            await prevFormatSwitch?.value
            guard let self, !isPreview else { return }
            await runFileControl {
                door.stop()
            }
        }
        if !isPreview, let session, session.usesHTTPOut {
            session.output.beginChromeListenStop()
        }
        if isPlaying {
            session?.log(.stream, "Library stopped")
        }
        activeConfig = nil
        isPlaying = false
        isPaused = false
        pendingResumeSeconds = savedPosition
        currentSeconds = savedPosition
        preArmedNextPath = nil
        persistPlaybackPosition()
        publishNowPlaying(force: true)
        session?.playbackEngine.noteSourceStopped(.localFiles)
    }

    func noteStoppedForDeviceChange() {
        let savedPosition = isPlaying ? currentSeconds : pendingResumeSeconds
        wasPlayingBeforeDeviceChange = isPlaying
        wasPausedBeforeDeviceChange = isPlaying ? isPaused : false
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
        cancelHTTPOutputTask()
        stopTask = Task { @MainActor in
            await prevStop?.value
            await prevStart?.value
            await prevReconfigure?.value
            await prevFormatSwitch?.value
        }
        activeConfig = nil
        isPlaying = false
        isPaused = false
        pendingResumeSeconds = savedPosition
        currentSeconds = savedPosition
        preArmedNextPath = nil
        persistQueueState()
        publishNowPlaying(force: true)
    }

    func resumeAfterDeviceChange() {
        guard wasPlayingBeforeDeviceChange, !isPlaying, let idx = currentIndex, queue.indices.contains(idx) else {
            wasPlayingBeforeDeviceChange = false
            wasPausedBeforeDeviceChange = false
            return
        }
        let resume = pendingResumeSeconds
        let paused = wasPausedBeforeDeviceChange
        pendingResumeSeconds = 0
        wasPlayingBeforeDeviceChange = false
        wasPausedBeforeDeviceChange = false
        startQueueItem(at: idx, resumeSeconds: resume, startPaused: paused)
    }

    func resolvedPipeFormat(for info: LocalAudioFileInfo, config: DownstreamPlaybackConfig) -> StreamFormat {
        let rate = config.dspOn
            ? info.sampleRate * Double(max(Int(config.multiplier), 1))
            : info.sampleRate
        let bits: Int = {
            if config.dspOn {
                return session?.liveDSPOutputBits ?? Int(config.endpointBits)
            }
            if session?.dsp.always32BitPipe == true { return 32 }
            if session?.dsp.always24BitPipe == true { return 24 }
            return max(info.bitsPerSample, 16)
        }()
        return StreamFormat(sampleRate: rate, bitDepth: bits, channels: info.channels, isFloat: false)
    }

    func refreshIdlePipeFormatChrome() {
        guard let info = currentTrack?.info else { return }
        let inputFmt = StreamFormat(
            sampleRate: info.sampleRate,
            bitDepth: info.bitsPerSample,
            channels: info.channels,
            isFloat: false
        )
        let cfg = activeConfig ?? currentPlaybackConfig(forSampleRate: info.sampleRate)
        let pipeFmt = resolvedPipeFormat(for: info, config: cfg)
        session?.inputFormat = inputFmt
        session?.format = pipeFmt
        session?.lan.dlnaFormat = pipeFmt
    }

    func reconfigureActivePlaybackIfNeeded() {
        guard isPlaying, let idx = currentIndex, queue.indices.contains(idx) else { return }
        let item = queue[idx]
        let next = currentPlaybackConfig(forSampleRate: item.info?.sampleRate)
        if let prev = activeConfig, prev == next {
            if next.dspOn {
                session?.playbackEngine.applyLiveDSPSettingsToActiveFilePlayback()
            }
            return
        }
        if session?.isPreview == true {
            activeConfig = next
            liveReconfigureCount += 1
            updateNowPlayingChrome(for: item, config: next)
            return
        }
        if session?.usesLocalDAC == true, next.outputDevice == 0 {
            let resumeSeconds = currentSeconds
            let wasPaused = isPaused
            startQueueItem(at: idx, resumeSeconds: resumeSeconds, startPaused: wasPaused)
            return
        }
        let gen = startGeneration
        reconfigureGeneration &+= 1
        let reconfGen = reconfigureGeneration
        let prevStop = stopTask
        let prevStart = startTask
        let prevReconfigure = reconfigureTask
        prevReconfigure?.cancel()
        let prevConfig = activeConfig
        reconfigureTask = Task { @MainActor [weak self] in
            await prevStop?.value
            await prevStart?.value
            await prevReconfigure?.value
            guard let self, gen == startGeneration, reconfGen == reconfigureGeneration, !Task.isCancelled,
                  isPlaying, currentIndex == idx, queue.indices.contains(idx) else { return }
            defer {
                if gen == startGeneration, reconfGen == reconfigureGeneration {
                    reconfigureTask = nil
                }
            }

            if let session, session.usesHTTPOut, let info = queue[idx].info {
                let pipeFmt = resolvedPipeFormat(for: info, config: next)
                session.format = pipeFmt
                session.lan.dlnaFormat = pipeFmt
                session.httpAdoptPackedPipe(pipeFmt)
                session.output.attachOutputRings(format: pipeFmt)
                do {
                    try await session.output.ensureMediaServerRunning(format: pipeFmt)
                } catch {
                    session.log(.error, "Library media server failed — \(error.localizedDescription)")
                }
                guard gen == startGeneration, !Task.isCancelled else { return }
            }

            session?.stageSourceToSinkControlDSPIfOwned(dspOn: next.dspOn)
            let door = fileDoor
            let ok = await runFileControl {
                door.reconfigure(next.outputDevice, next.endpointBits, next.dspOn, next.multiplier)
            }
            guard gen == startGeneration, !Task.isCancelled else { return }
            guard ok else {
                startQueueItem(at: idx, resumeSeconds: currentSeconds, startPaused: isPaused)
                return
            }

            lastError = nil
            activeConfig = next
            liveReconfigureCount += 1
            updateNowPlayingChrome(for: queue[idx], config: next)
            if let session, session.usesHTTPOut {
                session.output.noteHTTPIdleRearmMusic()
                let outputChanged = prevConfig?.outputMode != next.outputMode
                    || prevConfig?.remoteRendererID != next.remoteRendererID
                    || prevConfig?.dspOn != next.dspOn
                    || prevConfig?.multiplier != next.multiplier
                    || prevConfig?.endpointBits != next.endpointBits
                if outputChanged {
                    let pausedNow = isPaused
                    if session.usesLocalRenderer {
                        do {
                            try await session.output.armLocalTestRenderer(play: !pausedNow)
                        } catch {
                            if !AVTransport.isCancellationError(error) {
                                session.log(.error, "Library local renderer failed — \(error.localizedDescription)")
                            }
                        }
                    } else if session.usesRemoteHTTP, !session.output.httpSinkIdle, !pausedNow {
                        await session.output.playRemoteHTTP()
                    }
                }
                guard gen == startGeneration, !Task.isCancelled else { return }
            }
            session?.log(
                .stream,
                "Library reconfigure — out=\(next.outputDevice) endpointBits=\(next.endpointBits) dsp=\(next.dspOn) mult=\(next.multiplier)"
            )
            publishNowPlaying(force: true)
        }
    }

    private func currentPlaybackConfig(forSampleRate sampleRate: Double? = nil) -> DownstreamPlaybackConfig {
        session?.playbackEngine.resolveFilePlaybackConfig(forSampleRate: sampleRate)
            ?? DownstreamPlaybackConfig(outputDevice: 0, endpointBits: 24, dspOn: false, multiplier: 1)
    }

    func pollPlaybackStatus() {
        guard isPlaying else { return }
        let st = fileDoor.status()
        if !st.active {
            pendingResumeSeconds = currentSeconds
            activeConfig = nil
            isPlaying = false
            isPaused = false
            persistPlaybackPosition()
            publishNowPlaying(force: true)
            session?.playbackEngine.noteSourceStopped(.localFiles)
            return
        }
        isPaused = st.paused
        currentSeconds = st.currentSeconds
        if st.durationSeconds > 0 {
            durationSeconds = st.durationSeconds
        }
        if abs(currentSeconds - lastPersistedSeconds) >= 5.0 {
            persistPlaybackPosition()
        }
        if st.transitionGen != lastObservedTransitionGen {
            lastObservedTransitionGen = st.transitionGen
            if let idx = currentIndex, let nextIdx = nextAutoAdvanceIndex(after: idx) {
                currentIndex = nextIdx
                updateNowPlayingChrome(for: queue[nextIdx])
                loadCoverArtAsync(for: nextIdx, path: queue[nextIdx].url.path)
                syncPreArmedNext()
                persistQueueState()
            }
        }
        if st.formatSwitchPending, formatSwitchTask == nil {
            guard let idx = currentIndex, let nextIdx = nextAutoAdvanceIndex(after: idx) else {
                stop()
                return
            }
            let nextPath = queue[nextIdx].url.path
            let gen = startGeneration
            let prevReconfigure = reconfigureTask
            formatSwitchTask = Task { @MainActor [weak self] in
                await prevReconfigure?.value
                guard let self, gen == startGeneration, !Task.isCancelled else { return }
                defer { if gen == startGeneration { formatSwitchTask = nil } }
                if queue.indices.contains(nextIdx), queue[nextIdx].info == nil {
                    let probed = await Task.detached(priority: .userInitiated) {
                        FilePlaybackDoor.probeMetadata(path: nextPath, loadCover: false)
                    }.value
                    if let probed {
                        guard gen == startGeneration, !Task.isCancelled, queue.indices.contains(nextIdx) else { return }
                        queue[nextIdx].info = probed.info
                        queue[nextIdx].metadata = probed.metadata
                    }
                }
                guard gen == startGeneration, !Task.isCancelled, queue.indices.contains(nextIdx) else { return }
                let nextCfg = currentPlaybackConfig(forSampleRate: queue[nextIdx].info?.sampleRate)
                if let info = queue[nextIdx].info {
                    await prepareHTTPOutput(for: info, config: nextCfg, generation: gen)
                    guard gen == startGeneration, !Task.isCancelled else { return }
                }
                session?.stageSourceToSinkControlDSPIfOwned(dspOn: nextCfg.dspOn)
                let door = fileDoor
                let ok = await runFileControl {
                    door.advanceFormatSwitch(nextCfg.endpointBits, nextCfg.multiplier)
                }
                guard gen == startGeneration, !Task.isCancelled else { return }
                if ok, queue.indices.contains(nextIdx) {
                    consecutiveSkipFailures = 0
                    activeConfig = nextCfg
                    currentIndex = nextIdx
                    updateNowPlayingChrome(for: queue[nextIdx], config: nextCfg)
                    loadCoverArtAsync(for: nextIdx, path: nextPath)
                    syncPreArmedNext()
                    await startHTTPOutput(play: !isPaused, generation: gen)
                    guard gen == startGeneration, !Task.isCancelled else { return }
                    persistQueueState()
                } else {
                    let name = queue.indices.contains(nextIdx) ? queue[nextIdx].url.lastPathComponent : URL(fileURLWithPath: nextPath).lastPathComponent
                    handleTrackOpenFailure(at: nextIdx, fileName: name, reason: "format-switch failed")
                }
            }
        }
        if st.reachedEOF, !st.formatSwitchPending {
            if let idx = currentIndex, let nextIdx = nextAutoAdvanceIndex(after: idx) {
                startQueueItem(at: nextIdx)
                persistQueueState()
            } else {
                pendingResumeSeconds = 0
                currentSeconds = 0
                stop()
            }
        } else {
            publishNowPlaying(force: false)
        }
    }

    func stopAllSecurityScope() {
        let center = NSWorkspace.shared.notificationCenter
        for token in volumeObservers {
            center.removeObserver(token)
        }
        volumeObservers.removeAll()
        startTask?.cancel()
        formatSwitchTask?.cancel()
        coverLoadTask?.cancel()
        cancelHTTPOutputTask()
        indexTask?.cancel()
        probeTask?.cancel()
        directoryLoadTask?.cancel()
        searchTask?.cancel()
        deactivateNowPlaying()
        bookmarks.stopAllAccess()
    }

    private func installVolumeObservers() {
        let center = NSWorkspace.shared.notificationCenter
        let mountToken = center.addObserver(forName: NSWorkspace.didMountNotification, object: nil, queue: .main) { [weak self] _ in
            Task { @MainActor [weak self] in
                guard let self else { return }
                let hadReachable = Set(roots.filter(\.isReachable).map(\.id))
                refreshRoots()
                let nowReachable = Set(roots.filter(\.isReachable).map(\.id))
                if !nowReachable.subtracting(hadReachable).isEmpty {
                    reindexReachableRoots()
                }
            }
        }
        let unmountToken = center.addObserver(forName: NSWorkspace.didUnmountNotification, object: nil, queue: .main) { [weak self] _ in
            Task { @MainActor [weak self] in
                guard let self else { return }
                refreshRoots()
                if isPlaying, let track = currentTrack, !FileManager.default.fileExists(atPath: track.url.path) {
                    stop()
                    lastError = "Volume disconnected"
                }
            }
        }
        volumeObservers = [mountToken, unmountToken]
    }

    func startQueueItem(at index: Int, resumeSeconds: Double = 0, startPaused: Bool = false) {
        guard queue.indices.contains(index) else { return }
        startGeneration &+= 1
        let gen = startGeneration
        let prevStop = stopTask
        let prevStart = startTask
        let prevReconfigure = reconfigureTask
        let prevFormatSwitch = formatSwitchTask
        prevStart?.cancel()
        prevReconfigure?.cancel()
        reconfigureTask = nil
        prevFormatSwitch?.cancel()
        formatSwitchTask = nil
        coverLoadTask?.cancel()
        cancelHTTPOutputTask()

        let item = queue[index]
        let nextPath = nextAutoAdvanceIndex(after: index).flatMap { queue.indices.contains($0) ? queue[$0].url.path : nil }

        if session?.isPreview == true {
            let cfg = currentPlaybackConfig(forSampleRate: item.info?.sampleRate)
            activeConfig = cfg
            currentIndex = index
            isPlaying = true
            isPaused = startPaused
            currentSeconds = resumeSeconds
            durationSeconds = item.info?.durationSeconds ?? 0
            preArmedNextPath = nextPath
            updateNowPlayingChrome(for: item, config: cfg)
            return
        }

        let path = item.url.path
        let needProbe = item.info == nil
        startTask = Task { @MainActor [weak self] in
            await prevStop?.value
            await prevStart?.value
            await prevReconfigure?.value
            await prevFormatSwitch?.value
            guard let self, gen == startGeneration, !Task.isCancelled else { return }
            defer {
                if gen == startGeneration { startTask = nil }
            }
            var resolvedItem = item
            if needProbe {
                let probed = await Task.detached(priority: .userInitiated) {
                    FilePlaybackDoor.probeMetadata(path: path, loadCover: true)
                }.value
                guard gen == startGeneration, !Task.isCancelled else { return }
                if let probed {
                    resolvedItem.info = probed.info
                    resolvedItem.metadata = probed.metadata
                    if queue.indices.contains(index), queue[index].url.path == path {
                        queue[index] = resolvedItem
                    }
                }
            }

            let cfg = currentPlaybackConfig(forSampleRate: resolvedItem.info?.sampleRate)
            if session?.usesLocalDAC == true, cfg.outputDevice == 0 {
                let msg = "Select a Local DAC in Outputs"
                lastError = msg
                session?.log(.error, "Library play failed — \(msg)")
                isPlaying = false
                isPaused = false
                return
            }

            if let info = resolvedItem.info {
                await prepareHTTPOutput(for: info, config: cfg, generation: gen)
                guard gen == startGeneration, !Task.isCancelled else { return }
            }

            session?.stageSourceToSinkControlDSPIfOwned(dspOn: cfg.dspOn)
            let startFrame = resumeSeconds > 0 ? (resolvedItem.info?.frame(atSeconds: resumeSeconds) ?? 0) : 0
            let door = fileDoor
            let started = await runFileControl {
                door.start(
                    path, nextPath, cfg.outputDevice,
                    cfg.endpointBits, cfg.dspOn, cfg.multiplier,
                    startFrame, startPaused
                )
            }
            guard gen == startGeneration, !Task.isCancelled else {
                if started, startTask == nil, stopTask == nil {
                    await runFileControl { door.stop() }
                }
                return
            }
            guard started else {
                let reason = resolvedItem.info?.unsupportedReason ?? "out=\(cfg.outputDevice) bits=\(cfg.endpointBits) dsp=\(cfg.dspOn) mult=\(cfg.multiplier)"
                handleTrackOpenFailure(at: index, fileName: resolvedItem.url.lastPathComponent, reason: reason)
                return
            }
            consecutiveSkipFailures = 0
            session?.log(
                .stream,
                "Library play — \(resolvedItem.url.lastPathComponent) (\(resolvedItem.formatSummary)) out=\(cfg.outputDevice) endpointBits=\(cfg.endpointBits) dsp=\(cfg.dspOn) mult=\(cfg.multiplier)"
            )
            lastError = nil
            activeConfig = cfg
            currentIndex = index
            preArmedNextPath = nextPath
            lastObservedTransitionGen = door.status().transitionGen
            isPlaying = true
            isPaused = startPaused
            currentSeconds = resumeSeconds
            durationSeconds = resolvedItem.info?.durationSeconds ?? 0
            session?.isStreaming = true
            session?.music.musicPlaying = !startPaused
            updateNowPlayingChrome(for: resolvedItem, config: cfg)
            if resolvedItem.metadata?.coverData == nil {
                loadCoverArtAsync(for: index, path: path)
            }
            await startHTTPOutput(play: !startPaused, generation: gen)
            guard gen == startGeneration, !Task.isCancelled else { return }
            persistQueueState()
            publishNowPlaying(force: true)
        }
    }

    private func loadCoverArtAsync(for index: Int, path: String) {
        coverLoadTask?.cancel()
        coverLoadTask = Task { @MainActor [weak self] in
            let probed = await Task.detached(priority: .utility) {
                FilePlaybackDoor.probeMetadata(path: path, loadCover: true)
            }.value
            guard let self, !Task.isCancelled, let probed else { return }
            if queue.indices.contains(index), queue[index].url.path == path {
                queue[index].info = probed.info
                queue[index].metadata = probed.metadata
                if currentIndex == index {
                    currentCoverImage = queue[index].loadCoverImage()
                    publishNowPlaying(force: true)
                }
            }
        }
    }

    func syncPreArmedNext() {
        let nextPath = currentIndex.flatMap { idx -> String? in
            guard let nextIdx = nextAutoAdvanceIndex(after: idx), queue.indices.contains(nextIdx) else { return nil }
            return queue[nextIdx].url.path
        }
        guard nextPath != preArmedNextPath else { return }
        preArmedNextPath = nextPath
        if isPlaying, session?.isPreview != true {
            let door = fileDoor
            enqueueFileControl {
                _ = door.setNext(nextPath)
            }
        }
    }

    private func updateNowPlayingChrome(for item: LocalQueueItem, config: DownstreamPlaybackConfig? = nil) {
        if let info = item.info {
            let inputFmt = StreamFormat(
                sampleRate: info.sampleRate,
                bitDepth: info.bitsPerSample,
                channels: info.channels,
                isFloat: false
            )
            let cfg = config ?? activeConfig ?? currentPlaybackConfig(forSampleRate: info.sampleRate)
            let pipeFmt = resolvedPipeFormat(for: info, config: cfg)
            session?.inputFormat = inputFmt
            session?.format = pipeFmt
            session?.lan.dlnaFormat = pipeFmt
            durationSeconds = info.durationSeconds
        }
        let artist = item.displayArtist
        let title = item.displayTitle
        let cardLine = artist.isEmpty ? title : "\(artist) — \(title)"
        session?.playbackEngine.publishTrackMetadata(
            AudioSourceMetadata(
                title: cardLine,
                album: item.displayAlbum,
                artist: artist,
                trackKey: item.url.path,
                codecLabel: activeCodecLabel
            ),
            playing: isPlaying && !isPaused
        )
        currentCoverImage = item.loadCoverImage()
        publishNowPlaying(force: true)
    }

    static func loadCoverImage(for item: LocalQueueItem) -> NSImage? {
        item.loadCoverImage()
    }
}
