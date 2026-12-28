import Foundation

extension LocalLibraryController {
    func enqueueSerializedStoreOp<T: Sendable>(
        _ work: @escaping @Sendable (LocalLibraryStore) -> T,
        apply: @escaping @MainActor (LocalLibraryController, T) -> Void
    ) {
        let storeRef = store
        let prev = teardownBag.task(forKey: "playlistOps")
        let task = Task { @MainActor [weak self] in
            await prev?.value
            guard let self, !Task.isCancelled else { return }
            let result = await runDetachedCancellable(priority: .userInitiated) {
                work(storeRef)
            }
            guard !Task.isCancelled else { return }
            apply(self, result)
        }
        teardownBag.storeTask(task, forKey: "playlistOps")
    }

    func createPlaylist(name: String? = nil) {
        markPlaylistsMutated()
        let trimmed = name?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        let resolved = trimmed.isEmpty ? "Playlist \(playlists.count + 1)" : trimmed
        if runsStoreOpsSynchronously {
            guard let created = store.createPlaylist(name: resolved) else { return }
            playlists = store.loadPlaylists()
            selectPlaylist(created.id)
            return
        }
        enqueueSerializedStoreOp({ storeRef -> (LocalLibraryPlaylist, [LocalLibraryPlaylist])? in
            guard let created = storeRef.createPlaylist(name: resolved) else { return nil }
            return (created, storeRef.loadPlaylists())
        }) { controller, payload in
            guard let (created, loaded) = payload else { return }
            controller.playlists = loaded
            controller.selectPlaylist(created.id)
        }
    }

    func deletePlaylist(id: UUID) {
        markPlaylistsMutated()
        if runsStoreOpsSynchronously {
            guard store.deletePlaylist(id: id) else { return }
            playlists = store.loadPlaylists()
            if selectedPlaylistID == id {
                selectPlaylist(nil)
            }
            return
        }
        enqueueSerializedStoreOp({ storeRef -> [LocalLibraryPlaylist]? in
            guard storeRef.deletePlaylist(id: id) else { return nil }
            return storeRef.loadPlaylists()
        }) { controller, loaded in
            guard let loaded else { return }
            controller.playlists = loaded
            if controller.selectedPlaylistID == id {
                controller.selectPlaylist(nil)
            }
        }
    }

    func selectPlaylist(_ id: UUID?) {
        if isSearching {
            updateSearch(query: "")
        }
        selectedPlaylistID = id
        selectedAlbum = nil
        selectedArtist = nil
        sectionEntries = []
        guard let id else {
            teardownBag.cancelTask(forKey: "playlistLoad")
            playlistEntries = []
            if case .playlist = activeSection {
                activeSection = .folders
            }
            return
        }
        activeSection = .playlist(id)
        currentRoot = nil
        if runsStoreOpsSynchronously {
            playlistEntries = store.playlistEntries(id: id)
            return
        }
        playlistEntries = []
        let storeRef = store
        let pendingOps = teardownBag.task(forKey: "playlistOps")
        let task = Task { @MainActor [weak self] in
            await pendingOps?.value
            guard let self, !Task.isCancelled, selectedPlaylistID == id else { return }
            let loaded = await runDetachedCancellable(priority: .userInitiated) {
                storeRef.playlistEntries(id: id)
            }
            guard !Task.isCancelled, selectedPlaylistID == id else { return }
            playlistEntries = loaded
        }
        teardownBag.replaceTask(task, forKey: "playlistLoad")
    }

    func addToPlaylist(_ entry: LocalLibraryEntry, playlistID: UUID) {
        guard !entry.isDirectory else { return }
        markPlaylistsMutated()
        if runsStoreOpsSynchronously {
            guard store.addTrack(entry, toPlaylist: playlistID) else { return }
            if selectedPlaylistID == playlistID {
                playlistEntries = store.playlistEntries(id: playlistID)
            }
            return
        }
        enqueueSerializedStoreOp({ storeRef -> [LocalLibraryEntry]? in
            guard storeRef.addTrack(entry, toPlaylist: playlistID) else { return nil }
            return storeRef.playlistEntries(id: playlistID)
        }) { controller, updated in
            guard let updated, controller.selectedPlaylistID == playlistID else { return }
            controller.playlistEntries = updated
        }
    }

    func removeFromPlaylist(at index: Int, playlistID: UUID) {
        markPlaylistsMutated()
        if runsStoreOpsSynchronously {
            guard store.removeTrack(at: index, fromPlaylist: playlistID) else { return }
            if selectedPlaylistID == playlistID {
                playlistEntries = store.playlistEntries(id: playlistID)
            }
            return
        }
        enqueueSerializedStoreOp({ storeRef -> [LocalLibraryEntry]? in
            guard storeRef.removeTrack(at: index, fromPlaylist: playlistID) else { return nil }
            return storeRef.playlistEntries(id: playlistID)
        }) { controller, updated in
            guard let updated, controller.selectedPlaylistID == playlistID else { return }
            controller.playlistEntries = updated
        }
    }

    func playPlaylist(id: UUID, startingAt index: Int = 0) {
        if runsStoreOpsSynchronously {
            let items = store.playlistEntries(id: id)
            guard items.indices.contains(index) else { return }
            setQueue(
                items.map { LocalQueueItem(url: $0.url, info: $0.info, metadata: $0.metadata, cueStartSeconds: $0.cueStartSeconds, cueEndSeconds: $0.cueEndSeconds) },
                startingAt: index
            )
            return
        }
        let storeRef = store
        let pendingOps = teardownBag.task(forKey: "playlistOps")
        let task = Task { @MainActor [weak self] in
            await pendingOps?.value
            guard let self, !Task.isCancelled else { return }
            let items = await runDetachedCancellable(priority: .userInitiated) {
                storeRef.playlistEntries(id: id)
            }
            guard !Task.isCancelled, items.indices.contains(index) else { return }
            setQueue(
                items.map { LocalQueueItem(url: $0.url, info: $0.info, metadata: $0.metadata, cueStartSeconds: $0.cueStartSeconds, cueEndSeconds: $0.cueEndSeconds) },
                startingAt: index
            )
        }
        teardownBag.replaceTask(task, forKey: "playlistPlay")
    }
}
