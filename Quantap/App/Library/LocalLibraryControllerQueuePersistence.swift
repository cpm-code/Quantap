import AppKit
import Foundation
import ImageIO

extension LocalLibraryController {
    func persistQueueState() {
        guard persistsQueueState else { return }
        let resume = isPlaying ? currentSeconds : pendingResumeSeconds
        lastPersistedSeconds = resume
        let items = queue
        let idx = currentIndex
        let shuffle = shuffleEnabled
        let repeatMode = repeatMode
        let storeRef = store
        persistQueue.async {
            _ = storeRef.saveQueueState(
                items: items,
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

    struct RestoredQueuePayload: Sendable {
        let shuffleEnabled: Bool
        let repeatMode: LocalLibraryRepeatMode
        let items: [LocalQueueItem]
        let currentIndex: Int?
        let pendingResumeSeconds: Double
        let coverData: Data?
    }

    nonisolated static func buildRestoredQueue(from snapshot: LocalQueueSnapshot, requireFilesOnDisk: Bool) -> RestoredQueuePayload {
        var restored: [LocalQueueItem] = []
        var remappedIndex: Int?
        for (idx, entry) in snapshot.items.enumerated() {
            if requireFilesOnDisk, !FileManager.default.fileExists(atPath: entry.url.path) {
                continue
            }
            if snapshot.currentIndex == idx {
                remappedIndex = restored.count
            }
            restored.append(LocalQueueItem(
                url: entry.url,
                info: entry.info,
                metadata: entry.metadata,
                cueStartSeconds: entry.cueStartSeconds,
                cueEndSeconds: entry.cueEndSeconds
            ))
        }
        let resolvedIndex = remappedIndex ?? (restored.isEmpty ? nil : 0)
        let coverData = resolvedIndex.flatMap { restored.indices.contains($0) ? loadCoverData(for: restored[$0]) : nil }
        return RestoredQueuePayload(
            shuffleEnabled: snapshot.shuffleEnabled,
            repeatMode: snapshot.repeatMode,
            items: restored,
            currentIndex: resolvedIndex,
            pendingResumeSeconds: remappedIndex != nil ? snapshot.resumeSeconds : 0,
            coverData: coverData
        )
    }

    private nonisolated static func isDecodableImageData(_ data: Data) -> Bool {
        guard !data.isEmpty,
              let source = CGImageSourceCreateWithData(data as CFData, nil)
        else { return false }
        return CGImageSourceGetCount(source) > 0
    }

    nonisolated static func sidecarCoverURL(for item: LocalQueueItem) -> URL? {
        let dir = item.url.deletingLastPathComponent()
        for name in ["cover.jpg", "cover.jpeg", "cover.png", "folder.jpg", "folder.png"] {
            let candidate = dir.appendingPathComponent(name)
            guard let size = (try? candidate.resourceValues(forKeys: [.fileSizeKey]))?.fileSize,
                  size > 0,
                  size <= FilePlaybackBridge.maxEmbeddedCoverBytes
            else { continue }
            return candidate
        }
        return nil
    }

    nonisolated static func loadCoverData(for item: LocalQueueItem) -> Data? {
        if let data = item.metadata?.coverData, isDecodableImageData(data) {
            return data
        }
        if let candidate = sidecarCoverURL(for: item),
           let data = try? Data(contentsOf: candidate),
           isDecodableImageData(data) {
            return data
        }
        return nil
    }

    func applyRestoredQueue(_ payload: RestoredQueuePayload) {
        shuffleEnabled = payload.shuffleEnabled
        repeatMode = payload.repeatMode
        queue = payload.items
        currentIndex = payload.currentIndex
        pendingResumeSeconds = payload.pendingResumeSeconds
        currentSeconds = payload.pendingResumeSeconds
        durationSeconds = currentTrack?.effectiveDurationSeconds ?? 0
        setCurrentCoverData(payload.coverData)
        session?.syncReplayGainForActiveTrack()
    }

    func restoreQueueState(requireFilesOnDisk: Bool = true) {
        let snapshot = store.loadQueueState()
        applyRestoredQueue(Self.buildRestoredQueue(from: snapshot, requireFilesOnDisk: requireFilesOnDisk))
    }

    func setCurrentCoverData(_ data: Data?) {
        if data == currentCoverData, data == nil || currentCoverImage != nil || coverDecodeTask != nil || data == failedCoverData {
            return
        }
        currentCoverData = data
        failedCoverData = nil
        coverDecodeTask?.cancel()
        coverDecodeTask = nil
        guard let data, !data.isEmpty else {
            isDecodingCoverArt = false
            currentCoverImage = nil
            return
        }
        currentCoverImage = nil
        isDecodingCoverArt = true
        coverDecodeTask = Task { @MainActor [weak self] in
            let cgImage = await OffMainArtworkDecoder.decodeCGImage(data: data, maxPixelSize: 1_024)
            guard let self, !Task.isCancelled, currentCoverData == data else { return }
            coverDecodeTask = nil
            isDecodingCoverArt = false
            if let cgImage {
                currentCoverImage = NSImage(cgImage: cgImage, size: NSSize(width: cgImage.width, height: cgImage.height))
            } else {
                failedCoverData = data
                currentCoverImage = nil
            }
        }
    }

    func loadCoverArtAsync(for index: Int, path: String) {
        coverLoadTask?.cancel()
        coverLoadGeneration &+= 1
        let gen = coverLoadGeneration
        setLoadingCoverArt(true)
        coverLoadTask = Task { @MainActor [weak self] in
            defer {
                if let self, coverLoadGeneration == gen {
                    setLoadingCoverArt(false)
                }
            }
            let result = await runDetachedCancellable(priority: .utility) { () -> (info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata, coverData: Data?)? in
                guard let probed = FilePlaybackBridge.probeMetadata(path: path, loadCover: true) else { return nil }
                let item = LocalQueueItem(url: URL(fileURLWithPath: path), info: probed.info, metadata: probed.metadata)
                let coverData = Self.loadCoverData(for: item)
                return (probed.info, probed.metadata, coverData)
            }
            guard let self, !Task.isCancelled, coverLoadGeneration == gen, let result else { return }
            let rg = result.metadata.replayGain
            let storeRef = store
            persistQueue.async {
                _ = storeRef.updateReplayGain(path: path, tags: rg)
            }
            if queue.indices.contains(index), queue[index].url.path == path {
                queue[index].mergeProbed(info: result.info, metadata: result.metadata)
                if currentIndex == index {
                    setCurrentCoverData(result.coverData)
                    let trackDuration = queue[index].effectiveDurationSeconds
                    if trackDuration > 0 {
                        durationSeconds = trackDuration
                    }
                    session?.syncReplayGainForActiveTrack()
                    publishNowPlaying(force: true)
                }
            }
        }
    }
}
