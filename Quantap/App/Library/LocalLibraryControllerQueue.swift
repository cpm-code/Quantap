import AppKit
import Foundation
import SwiftUI

struct FilePlaybackControlDoor: Sendable {
    var start: @Sendable (String, String?, UInt32, Int32, Bool, Int32, UInt64, Bool) -> Bool
    var stop: @Sendable () -> Void
    var setPaused: @Sendable (Bool) -> Void
    var seek: @Sendable (UInt64) -> Bool
    var reconfigure: @Sendable (UInt32, Int32, Bool, Int32) -> Bool
    var advanceFormatSwitch: @Sendable (Int32, Int32) -> Bool
    var setNext: @Sendable (String?) -> Bool
    var status: @Sendable () -> LocalFilePlaybackStatus

    static let live = FilePlaybackControlDoor(
        start: { path, nextPath, outputDevice, endpointBits, dspOn, multiplier, startFrame, startPaused in
            FilePlaybackDoor.start(
                path: path,
                nextPath: nextPath,
                outputDevice: outputDevice,
                endpointBits: endpointBits,
                dspOn: dspOn,
                multiplier: multiplier,
                startFrame: startFrame,
                startPaused: startPaused
            )
        },
        stop: { FilePlaybackDoor.stop() },
        setPaused: { FilePlaybackDoor.setPaused($0) },
        seek: { FilePlaybackDoor.seek(frame: $0) },
        reconfigure: { outputDevice, endpointBits, dspOn, multiplier in
            FilePlaybackDoor.reconfigure(
                outputDevice: outputDevice,
                endpointBits: endpointBits,
                dspOn: dspOn,
                multiplier: multiplier
            )
        },
        advanceFormatSwitch: { endpointBits, multiplier in
            FilePlaybackDoor.advanceFormatSwitch(endpointBits: endpointBits, multiplier: multiplier)
        },
        setNext: { FilePlaybackDoor.setNext($0) },
        status: { FilePlaybackDoor.status() }
    )
}

extension LocalLibraryController {
    func enqueueFileControl(_ work: @escaping @Sendable () -> Void) {
        fileControlQueue.async(execute: work)
    }

    func runFileControl<T: Sendable>(_ work: @escaping @Sendable () -> T) async -> T {
        await withCheckedContinuation { continuation in
            fileControlQueue.async {
                continuation.resume(returning: work())
            }
        }
    }

    func setQueue(_ items: [LocalQueueItem], startingAt index: Int) {
        guard items.indices.contains(index) else { return }
        pendingResumeSeconds = 0
        if shuffleEnabled {
            unshuffledQueue = items
            let chosen = items[index]
            var rest = items
            rest.remove(at: index)
            rest.shuffle()
            queue = [chosen] + rest
            if let session, session.inputSource != .localFiles {
                session.setInputSource(.localFiles)
            }
            startQueueItem(at: 0)
        } else {
            unshuffledQueue = []
            queue = items
            if let session, session.inputSource != .localFiles {
                session.setInputSource(.localFiles)
            }
            startQueueItem(at: index)
        }
        persistQueueState()
    }

    func playTrackFromDisplayedList(_ entry: LocalLibraryEntry, orderedEntries: [LocalLibraryEntry]? = nil) {
        guard !entry.isDirectory else {
            openDirectory(entry.url)
            return
        }
        let source = orderedEntries ?? displayedEntries
        let audioEntries = source.filter { !$0.isDirectory }
        guard let targetIdx = audioEntries.firstIndex(where: { $0.id == entry.id }) else { return }
        let items = audioEntries.map { LocalQueueItem(url: $0.url, info: $0.info, metadata: $0.metadata) }
        setQueue(items, startingAt: targetIdx)
    }

    func playTrackFromCurrentDirectory(_ entry: LocalLibraryEntry) {
        playTrackFromDisplayedList(entry)
    }

    func enqueueNext(_ entry: LocalLibraryEntry) {
        guard !entry.isDirectory else { return }
        let item = LocalQueueItem(url: entry.url, info: entry.info, metadata: entry.metadata)
        if let idx = currentIndex, idx + 1 <= queue.count {
            queue.insert(item, at: idx + 1)
        } else {
            queue.append(item)
        }
        if shuffleEnabled {
            unshuffledQueue.append(item)
        }
        syncPreArmedNext()
        persistQueueState()
    }

    func appendToQueue(_ entry: LocalLibraryEntry) {
        guard !entry.isDirectory else { return }
        let item = LocalQueueItem(url: entry.url, info: entry.info, metadata: entry.metadata)
        queue.append(item)
        if shuffleEnabled {
            unshuffledQueue.append(item)
        }
        syncPreArmedNext()
        persistQueueState()
    }

    func removeFromQueue(at index: Int) {
        guard queue.indices.contains(index) else { return }
        let removedID = queue[index].id
        unshuffledQueue.removeAll { $0.id == removedID }
        if let cur = currentIndex {
            if index == cur {
                queue.remove(at: index)
                if queue.indices.contains(index) {
                    startQueueItem(at: index)
                } else if !queue.isEmpty {
                    startQueueItem(at: queue.count - 1)
                } else {
                    stop()
                    currentIndex = nil
                }
                persistQueueState()
                return
            }
            if index < cur {
                currentIndex = cur - 1
            }
        }
        queue.remove(at: index)
        syncPreArmedNext()
        persistQueueState()
    }

    func moveQueueItems(fromOffsets source: IndexSet, toOffset destination: Int) {
        guard !queue.isEmpty else { return }
        let activeID = currentTrack?.id
        queue.move(fromOffsets: source, toOffset: destination)
        if let activeID {
            currentIndex = queue.firstIndex(where: { $0.id == activeID })
        }
        if !shuffleEnabled {
            unshuffledQueue = []
        }
        syncPreArmedNext()
        persistQueueState()
    }

    func clearQueue() {
        guard let cur = currentTrack else {
            queue.removeAll()
            unshuffledQueue.removeAll()
            currentIndex = nil
            pendingResumeSeconds = 0
            preArmedNextPath = nil
            persistQueueState()
            publishNowPlaying(force: true)
            return
        }
        queue = [cur]
        unshuffledQueue = shuffleEnabled ? [cur] : []
        currentIndex = 0
        syncPreArmedNext()
        persistQueueState()
        publishNowPlaying(force: true)
    }

    func playQueueItem(at index: Int) {
        guard queue.indices.contains(index) else { return }
        pendingResumeSeconds = 0
        startQueueItem(at: index)
        persistQueueState()
    }

    func toggleShuffle() {
        setShuffleEnabled(!shuffleEnabled)
    }

    func setShuffleEnabled(_ enabled: Bool) {
        guard shuffleEnabled != enabled else { return }
        shuffleEnabled = enabled
        if enabled {
            unshuffledQueue = queue
            if let curIdx = currentIndex, queue.indices.contains(curIdx) {
                let current = queue[curIdx]
                var rest = queue
                rest.remove(at: curIdx)
                rest.shuffle()
                queue = [current] + rest
                currentIndex = 0
            } else {
                queue.shuffle()
            }
        } else if !unshuffledQueue.isEmpty {
            let activeID = currentTrack?.id
            let presentIDs = Set(queue.map(\.id))
            var restored = unshuffledQueue.filter { presentIDs.contains($0.id) }
            let restoredIDs = Set(restored.map(\.id))
            let extras = queue.filter { !restoredIDs.contains($0.id) }
            restored.append(contentsOf: extras)
            queue = restored
            if let activeID {
                currentIndex = queue.firstIndex(where: { $0.id == activeID })
            }
            unshuffledQueue = []
        }
        syncPreArmedNext()
        persistQueueState()
        publishNowPlaying(force: true)
    }

    func cycleRepeatMode() {
        repeatMode = repeatMode.next
        syncPreArmedNext()
        persistQueueState()
        publishNowPlaying(force: true)
    }

    func nextAutoAdvanceIndex(after index: Int) -> Int? {
        guard !queue.isEmpty else { return nil }
        switch repeatMode {
        case .one:
            return queue.indices.contains(index) ? index : nil
        case .all:
            return (index + 1) % queue.count
        case .off:
            return index + 1 < queue.count ? index + 1 : nil
        }
    }

    func manualNextIndex(after index: Int) -> Int? {
        guard !queue.isEmpty else { return nil }
        if index + 1 < queue.count {
            return index + 1
        }
        return repeatMode == .off ? nil : 0
    }

    func persistQueueState() {
        guard persistsQueueState else { return }
        let resume = isPlaying ? currentSeconds : pendingResumeSeconds
        lastPersistedSeconds = resume
        let paths = queue.map(\.url.path)
        let idx = currentIndex
        let shuffle = shuffleEnabled
        let repeatMode = repeatMode
        let storeRef = store
        persistQueue.async {
            _ = storeRef.saveQueueState(
                paths: paths,
                currentIndex: idx,
                resumeSeconds: resume,
                shuffleEnabled: shuffle,
                repeatMode: repeatMode
            )
        }
    }

    func persistPlaybackPosition() {
        guard persistsQueueState else { return }
        let resume = isPlaying ? currentSeconds : pendingResumeSeconds
        lastPersistedSeconds = resume
        let idx = currentIndex
        let storeRef = store
        persistQueue.async {
            _ = storeRef.savePlaybackPosition(currentIndex: idx, resumeSeconds: resume)
        }
    }

    func prepareHTTPOutput(for info: LocalAudioFileInfo, config: DownstreamPlaybackConfig, generation: UInt64) async {
        guard let session, session.usesHTTPOut else { return }
        let pipeFmt = resolvedPipeFormat(for: info, config: config)
        session.format = pipeFmt
        session.lan.dlnaFormat = pipeFmt
        session.httpAdoptPackedPipe(pipeFmt)
        session.output.attachOutputRings(format: pipeFmt)
        do {
            try await session.output.ensureMediaServerRunning(format: pipeFmt)
        } catch {
            session.log(.error, "Library media server failed — \(error.localizedDescription)")
        }
        guard generation == startGeneration, !Task.isCancelled else { return }
    }

    func cancelHTTPOutputTask() {
        httpOutputTask?.cancel()
        httpOutputTask = nil
    }

    func scheduleHTTPOutputResume(generation: UInt64) {
        httpOutputTask?.cancel()
        httpOutputTask = Task { @MainActor [weak self] in
            await self?.startHTTPOutput(play: true, generation: generation)
        }
    }

    func startHTTPOutput(play: Bool, generation: UInt64) async {
        guard let session, session.usesHTTPOut, generation == startGeneration, !Task.isCancelled else { return }
        if play {
            guard isPlaying, !isPaused else { return }
        }
        session.output.noteHTTPIdleRearmMusic()
        if session.usesLocalRenderer {
            do {
                try await session.output.armLocalTestRenderer(play: play)
            } catch {
                if !AVTransport.isCancellationError(error) {
                    session.log(.error, "Library local renderer failed — \(error.localizedDescription)")
                }
            }
        } else if session.usesRemoteHTTP, !session.output.httpSinkIdle, play {
            await session.output.playRemoteHTTP()
        }
        if play, !isPlaying || isPaused {
            session.output.beginChromeListenStop()
            return
        }
        guard generation == startGeneration, !Task.isCancelled else { return }
    }

    func pauseOrStopHTTPOutput() {
        cancelHTTPOutputTask()
        guard let session, session.usesHTTPOut else { return }
        session.output.beginChromeListenStop()
    }

    func handleTrackOpenFailure(at index: Int, fileName: String, reason: String) {
        let msg = "Unable to play \(fileName)"
        lastError = msg
        session?.log(.error, "Library play failed — \(msg) (\(reason))")
        consecutiveSkipFailures += 1
        let canSkip = queue.count > 1 && consecutiveSkipFailures < queue.count
        if canSkip, let nextIdx = nextAutoAdvanceIndex(after: index), nextIdx != index {
            session?.captureModel.status = "Skipped \(fileName)"
            startQueueItem(at: nextIdx)
            return
        }
        isPlaying = false
        isPaused = false
        session?.captureModel.status = msg
    }

    func restoreQueueState(requireFilesOnDisk: Bool = true) {
        let snapshot = store.loadQueueState()
        shuffleEnabled = snapshot.shuffleEnabled
        repeatMode = snapshot.repeatMode
        var restored: [LocalQueueItem] = []
        var remappedIndex: Int?
        for (idx, entry) in snapshot.items.enumerated() {
            if requireFilesOnDisk, !FileManager.default.fileExists(atPath: entry.url.path) {
                continue
            }
            if snapshot.currentIndex == idx {
                remappedIndex = restored.count
            }
            restored.append(LocalQueueItem(url: entry.url, info: entry.info, metadata: entry.metadata))
        }
        queue = restored
        currentIndex = remappedIndex ?? (restored.isEmpty ? nil : 0)
        pendingResumeSeconds = remappedIndex != nil ? snapshot.resumeSeconds : 0
        currentSeconds = pendingResumeSeconds
        durationSeconds = currentTrack?.info?.durationSeconds ?? 0
        if let track = currentTrack {
            currentCoverImage = track.loadCoverImage()
        }
    }

    func activateNowPlaying() {
        nowPlaying.activate { [weak self] action in
            guard let self else { return false }
            return handleRemoteCommand(action)
        }
        publishNowPlaying(force: true)
    }

    func deactivateNowPlaying() {
        nowPlaying.deactivate()
    }

    func publishNowPlaying(force: Bool = false) {
        guard nowPlaying.isActive else { return }
        guard let track = currentTrack else {
            nowPlaying.clear()
            return
        }
        let snapshot = NowPlayingSnapshot(
            title: track.displayTitle,
            artist: track.displayArtist,
            album: track.displayAlbum,
            durationSeconds: durationSeconds > 0 ? durationSeconds : (track.info?.durationSeconds ?? 0),
            elapsedSeconds: currentSeconds,
            isPlaying: isPlaying,
            isPaused: isPaused,
            artworkData: track.metadata?.coverData,
            canPlayNext: canPlayNext,
            canPlayPrevious: canPlayPrevious
        )
        nowPlaying.publish(snapshot, force: force)
    }

    func handleRemoteCommand(_ action: NowPlayingRemoteAction) -> Bool {
        switch action {
        case .play:
            if isPlaying {
                if isPaused { togglePlayPause() }
                return true
            }
            guard !queue.isEmpty else { return false }
            togglePlayPause()
            return true
        case .pause:
            guard isPlaying else { return false }
            if !isPaused { togglePlayPause() }
            return true
        case .togglePlayPause:
            guard isPlaying || !queue.isEmpty else { return false }
            togglePlayPause()
            return true
        case .nextTrack:
            guard canPlayNext else { return false }
            playNext()
            return true
        case .previousTrack:
            guard canPlayPrevious else { return false }
            playPrevious()
            return true
        case .seek(let seconds):
            guard isPlaying, durationSeconds > 0 else { return false }
            seek(toSeconds: seconds)
            return true
        }
    }
}
