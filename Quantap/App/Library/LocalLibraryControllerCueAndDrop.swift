import Foundation
import Synchronization
import UniformTypeIdentifiers

enum LocalLibraryDropDecoder {
    nonisolated static func decodeProviderItem(_ item: NSSecureCoding?) -> URL? {
        let decoded = (item as? URL)
            ?? (item as? NSURL as URL?)
            ?? (item as? Data).flatMap { URL(dataRepresentation: $0, relativeTo: nil) }
        guard let url = decoded, url.isFileURL else { return nil }
        return (url as NSURL).filePathURL ?? url.standardizedFileURL
    }

    static func collectFileURLs(
        from providers: [NSItemProvider],
        completion: @escaping @MainActor ([URL]) -> Void
    ) {
        let typeID = UTType.fileURL.identifier
        let fileProviders = providers.filter { $0.hasItemConformingToTypeIdentifier(typeID) }
        guard !fileProviders.isEmpty else { return }
        let group = DispatchGroup()
        let collected = Mutex<[URL?]>(Array(repeating: nil, count: fileProviders.count))
        for (index, provider) in fileProviders.enumerated() {
            group.enter()
            provider.loadItem(forTypeIdentifier: typeID, options: nil) { item, _ in
                defer { group.leave() }
                guard let url = decodeProviderItem(item) else { return }
                collected.withLock { $0[index] = url }
            }
        }
        group.notify(queue: .main) {
            let urls = collected.withLock { $0.compactMap { $0 } }
            guard !urls.isEmpty else { return }
            Task { @MainActor in
                completion(urls)
            }
        }
    }
}

extension LocalLibraryController {
    private struct DropPayload: Sendable {
        let directoryURLs: [URL]
        let addedItems: [LocalQueueItem]
    }

    private nonisolated static func prepareDroppedURLs(_ urls: [URL]) -> DropPayload {
        let fm = FileManager.default
        var directoryURLs: [URL] = []
        var cueURLs: [URL] = []
        var audioURLs: [URL] = []
        for rawURL in urls {
            let url = canonicalFileURL(rawURL)
            var isDir: ObjCBool = false
            guard fm.fileExists(atPath: url.path, isDirectory: &isDir) else { continue }
            if isDir.boolValue {
                directoryURLs.append(url)
            } else if url.pathExtension.lowercased() == "cue" {
                cueURLs.append(url)
            } else if FilePlaybackBridge.supportsPath(url.path) {
                audioURLs.append(url)
            }
        }
        var addedItems: [LocalQueueItem] = []
        var cueCoveredPaths: Set<String> = []
        for cueURL in cueURLs {
            let cueItems = buildCueQueueItems(for: cueURL)
            for item in cueItems {
                cueCoveredPaths.insert(canonicalFileURL(item.url).path)
            }
            addedItems.append(contentsOf: cueItems)
        }
        for url in audioURLs where !cueCoveredPaths.contains(url.path) {
            let probed = FilePlaybackBridge.probeMetadata(path: url.path, loadCover: false)
            addedItems.append(LocalQueueItem(url: url, info: probed?.info, metadata: probed?.metadata))
        }
        return DropPayload(directoryURLs: directoryURLs, addedItems: addedItems)
    }

    private func applyDropPayload(_ payload: DropPayload) {
        var addedRoot = false
        for dirURL in payload.directoryURLs {
            if let root = bookmarks.addRoot(dirURL) {
                addedRoot = true
                if currentRoot == nil { selectRoot(root) }
            }
        }
        if addedRoot {
            markRootsMutated()
            roots = bookmarks.roots()
            reindexReachableRoots()
        }
        if !payload.addedItems.isEmpty {
            markQueueMutated()
            if queue.isEmpty {
                setQueue(payload.addedItems, startingAt: 0)
            } else {
                queue.append(contentsOf: payload.addedItems)
                if shuffleEnabled {
                    unshuffledQueue.append(contentsOf: payload.addedItems)
                }
                syncPreArmedNext()
                session?.syncReplayGainForActiveTrack()
                persistQueueState()
            }
        }
    }

    func addDroppedURLs(_ urls: [URL]) {
        guard !urls.isEmpty else { return }
        if runsStoreOpsSynchronously {
            let fm = FileManager.default
            var addedItems: [LocalQueueItem] = []
            var addedRoot = false
            var cueURLs: [URL] = []
            var audioURLs: [URL] = []
            for rawURL in urls {
                let url = Self.canonicalFileURL(rawURL)
                var isDir: ObjCBool = false
                guard fm.fileExists(atPath: url.path, isDirectory: &isDir) else { continue }
                if isDir.boolValue {
                    if let root = bookmarks.addRoot(url) {
                        addedRoot = true
                        if currentRoot == nil { selectRoot(root) }
                    }
                } else if url.pathExtension.lowercased() == "cue" {
                    cueURLs.append(url)
                } else if FilePlaybackBridge.supportsPath(url.path) {
                    audioURLs.append(url)
                }
            }
            var cueCoveredPaths: Set<String> = []
            for cueURL in cueURLs {
                let cueItems = makeCueQueueItems(for: cueURL)
                for item in cueItems {
                    cueCoveredPaths.insert(Self.canonicalFileURL(item.url).path)
                }
                addedItems.append(contentsOf: cueItems)
            }
            for url in audioURLs where !cueCoveredPaths.contains(url.path) {
                addedItems.append(makeQueueItem(for: url))
            }
            if addedRoot {
                markRootsMutated()
                roots = bookmarks.roots()
                reindexReachableRoots()
            }
            if !addedItems.isEmpty {
                markQueueMutated()
                if queue.isEmpty {
                    setQueue(addedItems, startingAt: 0)
                } else {
                    queue.append(contentsOf: addedItems)
                    if shuffleEnabled {
                        unshuffledQueue.append(contentsOf: addedItems)
                    }
                    syncPreArmedNext()
                    session?.syncReplayGainForActiveTrack()
                    persistQueueState()
                }
            }
            return
        }
        let task = Task { @MainActor [weak self] in
            let payload = await runDetachedCancellable(priority: .userInitiated) {
                Self.prepareDroppedURLs(urls)
            }
            guard let self, !Task.isCancelled else { return }
            applyDropPayload(payload)
        }
        teardownBag.replaceTask(task, forKey: "drop")
    }

    nonisolated static func directoryFilesByLowerName(in dir: URL) -> [String: URL] {
        guard let urls = try? FileManager.default.contentsOfDirectory(
            at: dir,
            includingPropertiesForKeys: nil,
            options: [.skipsHiddenFiles]
        ) else { return [:] }
        return Dictionary(
            urls.map { ($0.lastPathComponent.lowercased(), $0) },
            uniquingKeysWith: { first, _ in first }
        )
    }

    nonisolated static func resolveCueAudioURL(
        _ audioFileURL: URL,
        in directory: URL,
        filesByLowerName: [String: URL]
    ) -> URL {
        guard LocalLibraryController.canonicalFileURL(audioFileURL.deletingLastPathComponent()).path
            == LocalLibraryController.canonicalFileURL(directory).path
        else {
            return audioFileURL
        }
        return filesByLowerName[audioFileURL.lastPathComponent.lowercased()] ?? audioFileURL
    }

    private nonisolated static func buildCueQueueItems(for cueURL: URL) -> [LocalQueueItem] {
        guard let sheet = CueSheetParser.parseFile(at: cueURL) else { return [] }
        let fm = FileManager.default
        var filesByDir: [String: [String: URL]] = [:]
        var probedByPath: [String: (info: LocalAudioFileInfo, replayGain: ReplayGainTags?)] = [:]
        var out: [LocalQueueItem] = []
        for track in sheet.tracks {
            let parent = canonicalFileURL(track.audioFileURL.deletingLastPathComponent())
            let dirMap: [String: URL]
            if let cached = filesByDir[parent.path] {
                dirMap = cached
            } else {
                let built = directoryFilesByLowerName(in: parent)
                filesByDir[parent.path] = built
                dirMap = built
            }
            let resolvedURL = canonicalFileURL(resolveCueAudioURL(track.audioFileURL, in: parent, filesByLowerName: dirMap))
            let path = resolvedURL.path
            guard fm.fileExists(atPath: path), FilePlaybackBridge.supportsPath(path) else { continue }
            let resolved: (info: LocalAudioFileInfo, replayGain: ReplayGainTags?)?
            if let cached = probedByPath[path] {
                resolved = cached
            } else if let probed = FilePlaybackBridge.probeMetadata(path: path, loadCover: false) {
                resolved = (probed.info, probed.metadata.replayGain)
                probedByPath[path] = resolved
            } else {
                resolved = nil
            }
            let meta = LocalAudioTrackMetadata(
                title: track.title, artist: track.performer, album: sheet.title, albumArtist: sheet.performer,
                year: sheet.year, genre: sheet.genre, trackNumber: track.trackNumber, trackTotal: sheet.tracks.count,
                discNumber: 1, coverData: nil, coverMime: "", replayGain: resolved?.replayGain
            )
            out.append(LocalQueueItem(url: resolvedURL, info: resolved?.info, metadata: meta, cueStartSeconds: track.startSeconds, cueEndSeconds: track.endSeconds))
        }
        return out
    }

    func makeCueQueueItems(for cueURL: URL) -> [LocalQueueItem] {
        guard let sheet = CueSheetParser.parseFile(at: cueURL) else { return [] }
        let fm = FileManager.default
        var filesByDir: [String: [String: URL]] = [:]
        var probedByPath: [String: (info: LocalAudioFileInfo, replayGain: ReplayGainTags?)] = [:]
        var out: [LocalQueueItem] = []
        for track in sheet.tracks {
            let parent = Self.canonicalFileURL(track.audioFileURL.deletingLastPathComponent())
            let dirMap: [String: URL]
            if let cached = filesByDir[parent.path] {
                dirMap = cached
            } else {
                let built = Self.directoryFilesByLowerName(in: parent)
                filesByDir[parent.path] = built
                dirMap = built
            }
            let resolvedURL = Self.canonicalFileURL(Self.resolveCueAudioURL(track.audioFileURL, in: parent, filesByLowerName: dirMap))
            let path = resolvedURL.path
            guard fm.fileExists(atPath: path), FilePlaybackBridge.supportsPath(path) else { continue }
            let resolved: (info: LocalAudioFileInfo, replayGain: ReplayGainTags?)?
            if let cached = probedByPath[path] {
                resolved = cached
            } else if let cachedProbe = cachedProbe(for: resolvedURL) {
                resolved = (cachedProbe.info, cachedProbe.metadata.replayGain)
                probedByPath[path] = resolved
            } else if let probed = FilePlaybackBridge.probeMetadata(path: path, loadCover: false) {
                resolved = (probed.info, probed.metadata.replayGain)
                probedByPath[path] = resolved
            } else {
                resolved = nil
            }
            let meta = LocalAudioTrackMetadata(
                title: track.title, artist: track.performer, album: sheet.title, albumArtist: sheet.performer,
                year: sheet.year, genre: sheet.genre, trackNumber: track.trackNumber, trackTotal: sheet.tracks.count,
                discNumber: 1, coverData: nil, coverMime: "", replayGain: resolved?.replayGain
            )
            out.append(LocalQueueItem(url: resolvedURL, info: resolved?.info, metadata: meta, cueStartSeconds: track.startSeconds, cueEndSeconds: track.endSeconds))
        }
        return out
    }
}
