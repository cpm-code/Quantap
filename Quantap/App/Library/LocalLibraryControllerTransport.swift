import AppKit
import Foundation

extension LocalLibraryController {
    func togglePlayPause() {
        switch playbackState {
        case .playing, .paused:
            let nextPaused = playbackState == .playing
            setPausedState(nextPaused)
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
        _ = bumpStartGeneration()
        _ = bumpReconfigureGeneration()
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
        setLoadingCoverArt(false)
        cancelHTTPOutputTask()
        let isPreview = session?.isPreview == true
        let bridge = fileBridge
        let stopGen = bumpStopGeneration()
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
        setPlaybackActive(playing: false, paused: false, config: nil)
        setDoPActiveSilently(false)
        pendingResumeSeconds = savedPosition
        currentSeconds = savedPosition
        preArmedNext = nil
        persistPlaybackPosition()
        publishNowPlaying(force: true)
        session?.syncReplayGainForActiveTrack()
        session?.stageSourceToSinkTrackPreGain()
        session?.playbackEngine.noteSourceStopped(.localFiles)
    }

    func noteStoppedForDeviceChange() {
        let savedPosition = isPlaying ? currentSeconds : pendingResumeSeconds
        switch playbackState {
        case .playing:
            setRecoveryState(.deviceChange(.playing))
        case .paused:
            setRecoveryState(.deviceChange(.paused))
        case .stopped:
            if case .unexpectedStop(let prior) = recoveryState {
                setRecoveryState(.deviceChange(prior))
            } else {
                clearRecoveryState()
            }
        }
        _ = bumpStartGeneration()
        _ = bumpReconfigureGeneration()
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
        setLoadingCoverArt(false)
        cancelHTTPOutputTask()
        let stopGen = bumpStopGeneration()
        stopTask = Task { @MainActor [weak self] in
            await prevStop?.value
            await prevStart?.value
            await prevReconfigure?.value
            await prevFormatSwitch?.value
            if let self, stopGeneration == stopGen {
                stopTask = nil
            }
        }
        setPlaybackActive(playing: false, paused: false, config: nil)
        isDoPActive = false
        flushDeferredVolumeSyncIfNeeded()
        pendingResumeSeconds = savedPosition
        currentSeconds = savedPosition
        preArmedNext = nil
        session?.stageSourceToSinkTrackPreGain()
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
            setRecoveryState(.unexpectedStop(.playing))
        case .paused:
            setRecoveryState(.unexpectedStop(.paused))
        case .stopped:
            break
        }
    }

    func installVolumeObservers() {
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
                lastError = loc("Volume disconnected")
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
}
