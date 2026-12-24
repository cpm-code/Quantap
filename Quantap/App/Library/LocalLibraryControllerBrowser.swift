import AppKit
import Foundation

extension LocalLibraryController {
    static let maxMetadataCacheEntries = 512

    func updateSearch(query: String) {
        searchQuery = query
        searchTask?.cancel()
        guard isSearching else {
            searchResults = []
            return
        }
        let storeRef = store
        let capturedQuery = query
        let debounceMs = searchDebounceMs
        searchTask = Task { [weak self] in
            if debounceMs > 0 {
                try? await Task.sleep(for: .milliseconds(debounceMs))
            }
            guard !Task.isCancelled else { return }
            let results = await Task.detached(priority: .userInitiated) {
                storeRef.search(query: capturedQuery)
            }.value
            guard let self, !Task.isCancelled, searchQuery == capturedQuery else { return }
            searchResults = results
        }
    }

    func reindexReachableRoots() {
        indexTask?.cancel()
        let reachable = roots.filter(\.isReachable)
        guard !reachable.isEmpty else {
            isIndexing = false
            return
        }
        isIndexing = true
        let storeRef = store
        indexTask = Task { [weak self] in
            await Task.detached(priority: .utility) {
                for root in reachable {
                    if Task.isCancelled { return }
                    root.index(into: storeRef)
                }
            }.value
            guard let self, !Task.isCancelled else { return }
            isIndexing = false
            indexedTrackCount = store.totalTrackCount()
            if isSearching {
                let query = searchQuery
                let results = await Task.detached(priority: .userInitiated) {
                    storeRef.search(query: query)
                }.value
                if !Task.isCancelled, searchQuery == query {
                    searchResults = results
                }
            }
            if let playlistID = selectedPlaylistID {
                playlistEntries = store.playlistEntries(id: playlistID)
            }
        }
    }

    func createPlaylist(name: String? = nil) {
        let trimmed = name?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        let resolved = trimmed.isEmpty ? "Playlist \(playlists.count + 1)" : trimmed
        guard let created = store.createPlaylist(name: resolved) else { return }
        playlists = store.loadPlaylists()
        selectPlaylist(created.id)
    }

    func renamePlaylist(id: UUID, name: String) {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, store.renamePlaylist(id: id, name: trimmed) else { return }
        playlists = store.loadPlaylists()
    }

    func deletePlaylist(id: UUID) {
        store.deletePlaylist(id: id)
        playlists = store.loadPlaylists()
        if selectedPlaylistID == id {
            selectedPlaylistID = nil
            playlistEntries = []
        }
    }

    func selectPlaylist(_ id: UUID?) {
        selectedPlaylistID = id
        if let id {
            currentRoot = nil
            playlistEntries = store.playlistEntries(id: id)
        } else {
            playlistEntries = []
        }
    }

    func addToPlaylist(_ entry: LocalLibraryEntry, playlistID: UUID) {
        guard !entry.isDirectory else { return }
        store.addTrack(path: entry.url.path, toPlaylist: playlistID)
        if selectedPlaylistID == playlistID {
            playlistEntries = store.playlistEntries(id: playlistID)
        }
    }

    func removeFromPlaylist(at index: Int, playlistID: UUID) {
        store.removeTrack(at: index, fromPlaylist: playlistID)
        if selectedPlaylistID == playlistID {
            playlistEntries = store.playlistEntries(id: playlistID)
        }
    }

    func playPlaylist(id: UUID, startingAt index: Int = 0) {
        let items = store.playlistEntries(id: id)
        guard items.indices.contains(index) else { return }
        setQueue(
            items.map { LocalQueueItem(url: $0.url, info: $0.info, metadata: $0.metadata) },
            startingAt: index
        )
    }

    func addFolderViaPanel() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = false
        panel.canChooseDirectories = true
        panel.allowsMultipleSelection = false
        panel.prompt = "Add Folder"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        if let added = bookmarks.addRoot(url) {
            roots = bookmarks.roots()
            selectRoot(added)
            reindexReachableRoots()
        }
    }

    func addDroppedURLs(_ urls: [URL]) {
        guard !urls.isEmpty else { return }
        var addedFiles: [URL] = []
        var addedRoot = false
        for url in urls {
            var isDir: ObjCBool = false
            guard FileManager.default.fileExists(atPath: url.path, isDirectory: &isDir) else { continue }
            if isDir.boolValue {
                if let root = bookmarks.addRoot(url) {
                    roots = bookmarks.roots()
                    addedRoot = true
                    if currentRoot == nil { selectRoot(root) }
                }
            } else if FilePlaybackDoor.supportsPath(url.path) {
                addedFiles.append(url)
            }
        }
        if addedRoot {
            reindexReachableRoots()
        }
        if !addedFiles.isEmpty {
            let items = addedFiles.map { makeQueueItem(for: $0) }
            if queue.isEmpty {
                setQueue(items, startingAt: 0)
            } else {
                queue.append(contentsOf: items)
                if shuffleEnabled {
                    unshuffledQueue.append(contentsOf: items)
                }
                syncPreArmedNext()
                persistQueueState()
            }
        }
    }

    func removeRoot(_ root: LocalLibraryRoot) {
        bookmarks.removeRoot(id: root.id)
        store.deleteRoot(rootID: root.id)
        indexedTrackCount = store.totalTrackCount()
        roots = bookmarks.roots()
        if isSearching {
            updateSearch(query: searchQuery)
        }
        if currentRoot?.id == root.id {
            currentRoot = roots.first(where: \.isReachable)
            currentDirectory = currentRoot?.url
            reloadCurrentDirectory()
        }
    }

    func selectRoot(_ root: LocalLibraryRoot) {
        selectedPlaylistID = nil
        playlistEntries = []
        currentRoot = root
        currentDirectory = root.url
        reloadCurrentDirectory()
    }

    func openDirectory(_ url: URL) {
        selectedPlaylistID = nil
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
            let scanned = await Task.detached(priority: .userInitiated) {
                Self.scanDirectory(dir, store: storeRef)
            }.value
            guard let self, !Task.isCancelled, currentDirectory == dir else { return }

            var hydrated: [LocalLibraryEntry] = []
            hydrated.reserveCapacity(scanned.count)
            var mtimesByPath: [String: Date?] = [:]
            for item in scanned {
                var entry = item.entry
                if !entry.isDirectory {
                    mtimesByPath[entry.url.path] = item.mtime
                    if let info = entry.info, let metadata = entry.metadata {
                        storeProbe((info, metadata), for: entry.url, mtime: item.mtime)
                    } else if let cached = cachedProbe(for: entry.url, mtime: item.mtime) {
                        entry.info = cached.info
                        entry.metadata = cached.metadata
                    }
                }
                hydrated.append(entry)
            }
            entries = hydrated

            let filesToProbe = hydrated.filter { !$0.isDirectory && $0.info == nil }.map(\.url)
            guard !filesToProbe.isEmpty else { return }
            probeTask = Task { [weak self] in
                for url in filesToProbe {
                    if Task.isCancelled { return }
                    let probed = await Task.detached(priority: .utility) {
                        FilePlaybackDoor.probeMetadata(path: url.path, loadCover: false)
                    }.value
                    guard let self, !Task.isCancelled, let probed else { continue }
                    storeProbe(probed, for: url, mtime: mtimesByPath[url.path] ?? nil)
                    if let idx = entries.firstIndex(where: { $0.url == url }) {
                        entries[idx].info = probed.info
                        entries[idx].metadata = probed.metadata
                    }
                }
            }
        }
    }

    private nonisolated static func scanDirectory(_ dir: URL, store: LocalLibraryStore) -> [(entry: LocalLibraryEntry, mtime: Date?)] {
        let fm = FileManager.default
        guard let urls = try? fm.contentsOfDirectory(
            at: dir,
            includingPropertiesForKeys: [.isDirectoryKey, .contentModificationDateKey],
            options: [.skipsHiddenFiles]
        ) else {
            return []
        }
        var dirs: [(entry: LocalLibraryEntry, mtime: Date?)] = []
        var fileItems: [(url: URL, mtime: Date?)] = []
        for url in urls {
            let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .contentModificationDateKey])
            if values?.isDirectory == true {
                dirs.append((LocalLibraryEntry(id: url.path, url: url, isDirectory: true, fileName: url.lastPathComponent), nil))
            } else if FilePlaybackDoor.supportsPath(url.path) {
                fileItems.append((url, values?.contentModificationDate))
            }
        }
        let indexed = store.tracksWithMtimeByPaths(fileItems.map(\.url.path))
        var files: [(entry: LocalLibraryEntry, mtime: Date?)] = fileItems.map { item in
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
        return dirs + files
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
