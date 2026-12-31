import Foundation

extension LocalLibraryController {
    static let maxMetadataCacheEntries = 512

    func addFolderViaPanel() {
        QuantapFilePanel.openDirectory(prompt: loc("Add Folder")) { [weak self] url in
            guard let self, let added = bookmarks.addRoot(url) else { return }
            markRootsMutated()
            roots = bookmarks.roots()
            selectRoot(added)
            reindexReachableRoots()
        }
    }

    func removeRoot(_ root: LocalLibraryRoot) {
        markRootsMutated()
        indexTask?.cancel()
        isIndexing = false
        bookmarks.removeRoot(id: root.id)
        roots = bookmarks.roots()
        if currentRoot?.id == root.id {
            currentRoot = roots.first(where: \.isReachable)
            currentDirectory = currentRoot?.url
            reloadCurrentDirectory()
        }
        if runsStoreOpsSynchronously {
            store.deleteRoot(rootID: root.id)
            indexedTrackCount = store.totalTrackCount()
            refreshActiveSmartSection()
            if !roots.isEmpty { reindexReachableRoots() }
            if isSearching { updateSearch(query: searchQuery) }
            return
        }
        let rootID = root.id
        // Serialize deletions FIFO so a second removal never cancels the first.
        enqueueSerializedStoreOp({ storeRef -> Int in
            storeRef.deleteRoot(rootID: rootID)
            return storeRef.totalTrackCount()
        }) { controller, count in
            controller.indexedTrackCount = count
            controller.refreshActiveSmartSection()
            if !controller.roots.isEmpty { controller.reindexReachableRoots() }
            if controller.isSearching { controller.updateSearch(query: controller.searchQuery) }
        }
    }

    func selectRoot(_ root: LocalLibraryRoot) {
        if isSearching {
            updateSearch(query: "")
        }
        activeSection = .folders
        selectedPlaylistID = nil
        playlistEntries = []
        selectedAlbum = nil
        selectedArtist = nil
        sectionEntries = []
        currentRoot = root
        currentDirectory = root.url
        reloadCurrentDirectory()
    }

    func openDirectory(_ url: URL) {
        activeSection = .folders
        selectedPlaylistID = nil
        selectedAlbum = nil
        selectedArtist = nil
        currentDirectory = url
        reloadCurrentDirectory()
    }

    func reloadCurrentDirectory() {
        directoryLoadTask?.cancel()
        probeTask?.cancel()
        guard let dir = currentDirectory else {
            entries = []
            return
        }
        let storeRef = store
        directoryLoadTask = Task { [weak self] in
            let scanned = await runDetachedCancellable(priority: .userInitiated) {
                Self.scanDirectory(dir, store: storeRef)
            }
            guard let self, !Task.isCancelled, currentDirectory == dir else { return }

            var hydrated: [LocalLibraryEntry] = []
            hydrated.reserveCapacity(scanned.count)
            var mtimesByPath: [String: Date?] = [:]
            for item in scanned {
                var entry = item.entry
                if !entry.isDirectory {
                    mtimesByPath[entry.url.path] = item.mtime
                    if entry.cueStartSeconds == nil {
                        if let info = entry.info, let metadata = entry.metadata {
                            storeProbe((info, metadata), for: entry.url, mtime: item.mtime)
                        } else if let cached = cachedProbe(for: entry.url, mtime: item.mtime) {
                            entry.info = cached.info
                            entry.metadata = cached.metadata
                        }
                    }
                }
                hydrated.append(entry)
            }
            entries = hydrated

            var seenProbePaths: Set<String> = []
            let filesToProbe = hydrated.compactMap { entry -> URL? in
                guard !entry.isDirectory, entry.info == nil else { return nil }
                return seenProbePaths.insert(entry.url.path).inserted ? entry.url : nil
            }
            guard !filesToProbe.isEmpty else { return }
            probeTask = Task { [weak self] in
                let flushBatchSize = 16
                var pending: [(url: URL, probed: (info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata))] = []
                pending.reserveCapacity(flushBatchSize)
                @MainActor func flushPending() {
                    guard let self, !pending.isEmpty else { return }
                    let batch = pending
                    pending.removeAll(keepingCapacity: true)
                    var updated = entries
                    var changed = false
                    for item in batch {
                        for idx in updated.indices where updated[idx].url == item.url {
                            updated[idx].info = item.probed.info
                            if updated[idx].cueStartSeconds != nil, let existing = updated[idx].metadata {
                                updated[idx].metadata = LocalAudioTrackMetadata(
                                    title: existing.title, artist: existing.artist, album: existing.album, albumArtist: existing.albumArtist,
                                    year: existing.year, genre: existing.genre, trackNumber: existing.trackNumber, trackTotal: existing.trackTotal,
                                    discNumber: existing.discNumber, coverData: existing.coverData ?? item.probed.metadata.coverData,
                                    coverMime: existing.coverMime.isEmpty ? item.probed.metadata.coverMime : existing.coverMime,
                                    replayGain: existing.replayGain ?? item.probed.metadata.replayGain
                                )
                            } else {
                                updated[idx].metadata = item.probed.metadata
                            }
                            changed = true
                        }
                    }
                    if changed {
                        entries = updated
                    }
                }
                for url in filesToProbe {
                    if Task.isCancelled {
                        flushPending()
                        return
                    }
                    let probed = await runDetachedCancellable(priority: .utility) {
                        FilePlaybackBridge.probeMetadata(path: url.path, loadCover: false)
                    }
                    guard let self, !Task.isCancelled, let probed else { continue }
                    storeProbe(probed, for: url, mtime: mtimesByPath[url.path] ?? nil)
                    pending.append((url: url, probed: probed))
                    if pending.count >= flushBatchSize {
                        flushPending()
                    }
                }
                flushPending()
            }
        }
    }

    private nonisolated static func scanDirectory(_ dir: URL, store: LocalLibraryStore) -> [(entry: LocalLibraryEntry, mtime: Date?)] {
        let fm = FileManager.default
        let canonicalDir = Self.canonicalFileURL(dir)
        guard let urls = try? fm.contentsOfDirectory(
            at: canonicalDir,
            includingPropertiesForKeys: [.isDirectoryKey, .contentModificationDateKey],
            options: [.skipsHiddenFiles]
        ) else {
            return []
        }
        var dirs: [(entry: LocalLibraryEntry, mtime: Date?)] = []
        var fileItems: [(url: URL, mtime: Date?)] = []
        var cueURLs: [URL] = []
        for rawURL in urls {
            let url = Self.canonicalFileURL(rawURL)
            let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .contentModificationDateKey])
            if values?.isDirectory == true {
                dirs.append((LocalLibraryEntry(id: url.path, url: url, isDirectory: true, fileName: url.lastPathComponent), nil))
            } else if url.pathExtension.lowercased() == "cue" {
                cueURLs.append(url)
            } else if FilePlaybackBridge.supportsPath(url.path) {
                fileItems.append((url, values?.contentModificationDate))
            }
        }
        let indexed = store.tracksWithMtimeByPaths(fileItems.map(\.url.path))
        let fileURLByLowerName = Dictionary(fileItems.map { ($0.url.lastPathComponent.lowercased(), $0.url) }, uniquingKeysWith: { first, _ in first })
        let dirStd = canonicalDir
        var cueEntries: [(entry: LocalLibraryEntry, mtime: Date?)] = []
        var cueCoveredPaths: Set<String> = []
        for cueURL in cueURLs.sorted(by: { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }) {
            guard let sheet = CueSheetParser.parseFile(at: cueURL) else { continue }
            var probedByPath: [String: (info: LocalAudioFileInfo, replayGain: ReplayGainTags?)] = [:]
            for track in sheet.tracks {
                let resolvedURL = Self.canonicalFileURL(Self.resolveCueAudioURL(track.audioFileURL, in: dirStd, filesByLowerName: fileURLByLowerName))
                let path = resolvedURL.path
                guard fm.fileExists(atPath: path), FilePlaybackBridge.supportsPath(path) else { continue }
                let resolved: (info: LocalAudioFileInfo, replayGain: ReplayGainTags?)?
                if let cached = probedByPath[path] {
                    resolved = cached
                } else if let row = indexed[path] {
                    resolved = (row.info, row.metadata.replayGain)
                    probedByPath[path] = resolved
                } else if let probed = FilePlaybackBridge.probeMetadata(path: path) {
                    resolved = (probed.info, probed.metadata.replayGain)
                    probedByPath[path] = resolved
                } else {
                    resolved = nil
                }
                cueCoveredPaths.insert(path)
                let meta = LocalAudioTrackMetadata(
                    title: track.title, artist: track.performer, album: sheet.title, albumArtist: sheet.performer,
                    year: sheet.year, genre: sheet.genre, trackNumber: track.trackNumber, trackTotal: sheet.tracks.count,
                    discNumber: 1, coverData: nil, coverMime: "", replayGain: resolved?.replayGain
                )
                let entry = LocalLibraryEntry(
                    id: "\(cueURL.path)#track-\(track.trackNumber)", url: resolvedURL, isDirectory: false,
                    fileName: "\(String(format: "%02d", track.trackNumber)) - \(track.title)",
                    info: resolved?.info, metadata: meta, cueStartSeconds: track.startSeconds, cueEndSeconds: track.endSeconds
                )
                cueEntries.append((entry, nil))
            }
        }
        var files: [(entry: LocalLibraryEntry, mtime: Date?)] = fileItems
            .filter { !cueCoveredPaths.contains($0.url.path) }
            .map { item in
                let hit: (info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata)? = {
                    guard let row = indexed[item.url.path] else { return nil }
                    if let fsMtime = item.mtime?.timeIntervalSince1970, abs(row.mtime - fsMtime) >= 0.001 {
                        return nil
                    }
                    return (info: row.info, metadata: row.metadata)
                }()
                let entry = LocalLibraryEntry(
                    id: item.url.path,
                    url: item.url,
                    isDirectory: false,
                    fileName: item.url.lastPathComponent,
                    info: hit?.info,
                    metadata: hit?.metadata
                )
                return (entry, item.mtime)
            }
        dirs.sort { $0.entry.fileName.localizedStandardCompare($1.entry.fileName) == .orderedAscending }
        files.sort { $0.entry.fileName.localizedStandardCompare($1.entry.fileName) == .orderedAscending }
        return dirs + cueEntries + files
    }

    func makeQueueItem(for url: URL) -> LocalQueueItem {
        let cached = cachedProbe(for: url)
        return LocalQueueItem(url: url, info: cached?.info, metadata: cached?.metadata)
    }

    func cachedProbe(for url: URL, mtime: Date? = nil) -> (info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata)? {
        let key = url.path
        guard let entry = metadataCache[key] else { return nil }
        let resolvedMtime = mtime ?? (try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate
        guard entry.mtime == resolvedMtime else { return nil }
        touchMetadataCacheKey(key)
        return (entry.info, entry.metadata)
    }

    func storeProbe(_ probed: (info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata), for url: URL, mtime: Date? = nil) {
        let key = url.path
        let resolvedMtime = mtime ?? (try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate
        metadataCache[key] = (mtime: resolvedMtime, info: probed.info, metadata: probed.metadata)
        touchMetadataCacheKey(key)
        while metadataCacheOrder.count > Self.maxMetadataCacheEntries {
            let oldest = metadataCacheOrder.removeFirst()
            metadataCache.removeValue(forKey: oldest)
        }
    }

    private func touchMetadataCacheKey(_ key: String) {
        if let existing = metadataCacheOrder.firstIndex(of: key) {
            metadataCacheOrder.remove(at: existing)
        }
        metadataCacheOrder.append(key)
    }
}
