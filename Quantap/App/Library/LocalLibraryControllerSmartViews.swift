import Foundation

extension LocalLibraryController {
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
            let results = await runDetachedCancellable(priority: .userInitiated) {
                storeRef.search(query: capturedQuery)
            }
            guard let self, !Task.isCancelled, searchQuery == capturedQuery else { return }
            searchResults = results
        }
    }

    func reindexReachableRoots() {
        indexTask?.cancel()
        let reachable = roots.filter(\.isReachable)
        guard !reachable.isEmpty else {
            isIndexing = false
            refreshActiveSmartSection()
            return
        }
        isIndexing = true
        let storeRef = store
        let playlistID = selectedPlaylistID
        indexTask = Task { [weak self] in
            let refreshed = await runDetachedCancellable(priority: .utility) { () -> (trackCount: Int, playlistEntries: [LocalLibraryEntry]?)? in
                for root in reachable {
                    if Task.isCancelled { return nil }
                    root.index(into: storeRef)
                }
                if Task.isCancelled { return nil }
                let count = storeRef.totalTrackCount()
                let entries = playlistID.map { storeRef.playlistEntries(id: $0) }
                return (count, entries)
            }
            guard let self, !Task.isCancelled, let refreshed else { return }
            isIndexing = false
            indexedTrackCount = refreshed.trackCount
            if isSearching {
                let query = searchQuery
                let results = await runDetachedCancellable(priority: .userInitiated) {
                    storeRef.search(query: query)
                }
                if !Task.isCancelled, searchQuery == query {
                    searchResults = results
                }
            }
            if let playlistID, selectedPlaylistID == playlistID, let entries = refreshed.playlistEntries {
                playlistEntries = entries
            }
            invalidateArtworkMisses()
            refreshActiveSmartSection()
        }
    }

    func selectSection(_ section: LocalLibrarySection) {
        if isSearching {
            updateSearch(query: "")
        }
        switch section {
        case .folders:
            activeSection = .folders
            selectedPlaylistID = nil
            playlistEntries = []
            selectedAlbum = nil
            selectedArtist = nil
            sectionEntries = []
            teardownBag.cancelTask(forKey: "sectionLoad")
        case .albums:
            activeSection = .albums
            selectedPlaylistID = nil
            currentRoot = nil
            selectedAlbum = nil
            selectedArtist = nil
            sectionEntries = []
            loadAlbums()
        case .artists:
            activeSection = .artists
            selectedPlaylistID = nil
            currentRoot = nil
            selectedAlbum = nil
            selectedArtist = nil
            sectionEntries = []
            loadArtists()
        case .hiRes:
            activeSection = .hiRes
            selectedPlaylistID = nil
            currentRoot = nil
            selectedAlbum = nil
            selectedArtist = nil
            loadHiResTracks(codecFilter: hiResCodecFilter)
        case .playlist(let id):
            selectPlaylist(id)
        }
    }

    func openAlbum(_ album: LocalLibraryAlbumSummary) {
        activeSection = .albums
        selectedPlaylistID = nil
        selectedArtist = nil
        selectedAlbum = album
        if runsStoreOpsSynchronously {
            sectionEntries = store.tracksForAlbum(album: album.album, artist: album.artist)
            return
        }
        sectionEntries = []
        let storeRef = store
        let task = Task { @MainActor [weak self] in
            let loaded = await runDetachedCancellable(priority: .userInitiated) {
                storeRef.tracksForAlbum(album: album.album, artist: album.artist)
            }
            guard let self, !Task.isCancelled, selectedAlbum?.id == album.id else { return }
            sectionEntries = loaded
        }
        teardownBag.replaceTask(task, forKey: "sectionLoad")
    }

    func playAlbum(_ album: LocalLibraryAlbumSummary) {
        if runsStoreOpsSynchronously {
            let items = store.tracksForAlbum(album: album.album, artist: album.artist)
            guard !items.isEmpty else { return }
            setQueue(
                items.map { LocalQueueItem(url: $0.url, info: $0.info, metadata: $0.metadata) },
                startingAt: 0
            )
            return
        }
        let storeRef = store
        let task = Task { @MainActor [weak self] in
            let items = await runDetachedCancellable(priority: .userInitiated) {
                storeRef.tracksForAlbum(album: album.album, artist: album.artist)
            }
            guard let self, !Task.isCancelled, !items.isEmpty else { return }
            setQueue(
                items.map { LocalQueueItem(url: $0.url, info: $0.info, metadata: $0.metadata) },
                startingAt: 0
            )
        }
        teardownBag.replaceTask(task, forKey: "sectionPlay")
    }

    func openArtist(_ artist: LocalLibraryArtistSummary) {
        activeSection = .artists
        selectedPlaylistID = nil
        selectedAlbum = nil
        selectedArtist = artist
        if runsStoreOpsSynchronously {
            sectionEntries = store.tracksForArtist(artist.artist)
            return
        }
        sectionEntries = []
        let storeRef = store
        let task = Task { @MainActor [weak self] in
            let loaded = await runDetachedCancellable(priority: .userInitiated) {
                storeRef.tracksForArtist(artist.artist)
            }
            guard let self, !Task.isCancelled, selectedArtist?.id == artist.id else { return }
            sectionEntries = loaded
        }
        teardownBag.replaceTask(task, forKey: "sectionLoad")
    }

    func setHiResCodecFilter(_ codec: String?) {
        hiResCodecFilter = codec
        guard activeSection == .hiRes else { return }
        loadHiResTracks(codecFilter: codec)
    }

    func clearSectionDetail() {
        teardownBag.cancelTask(forKey: "sectionLoad")
        selectedAlbum = nil
        selectedArtist = nil
        sectionEntries = []
        switch activeSection {
        case .albums: loadAlbums()
        case .artists: loadArtists()
        case .folders, .hiRes, .playlist: break
        }
    }

    private func loadAlbums() {
        if runsStoreOpsSynchronously {
            albums = store.albums()
            return
        }
        let storeRef = store
        let task = Task { @MainActor [weak self] in
            let loaded = await runDetachedCancellable(priority: .userInitiated) {
                storeRef.albums()
            }
            guard let self, !Task.isCancelled, activeSection == .albums else { return }
            albums = loaded
        }
        teardownBag.replaceTask(task, forKey: "sectionLoad")
    }

    private func loadArtists() {
        if runsStoreOpsSynchronously {
            artists = store.artists()
            return
        }
        let storeRef = store
        let task = Task { @MainActor [weak self] in
            let loaded = await runDetachedCancellable(priority: .userInitiated) {
                storeRef.artists()
            }
            guard let self, !Task.isCancelled, activeSection == .artists else { return }
            artists = loaded
        }
        teardownBag.replaceTask(task, forKey: "sectionLoad")
    }

    private func loadHiResTracks(codecFilter: String?) {
        if runsStoreOpsSynchronously {
            sectionEntries = store.hiResTracks(codecFilter: codecFilter)
            return
        }
        let storeRef = store
        let task = Task { @MainActor [weak self] in
            let loaded = await runDetachedCancellable(priority: .userInitiated) {
                storeRef.hiResTracks(codecFilter: codecFilter)
            }
            guard let self, !Task.isCancelled, activeSection == .hiRes, hiResCodecFilter == codecFilter else { return }
            sectionEntries = loaded
        }
        teardownBag.replaceTask(task, forKey: "sectionLoad")
    }

    func refreshActiveSmartSection() {
        switch activeSection {
        case .albums:
            if let album = selectedAlbum {
                openAlbum(album)
            } else {
                loadAlbums()
            }
        case .artists:
            if let artist = selectedArtist {
                openArtist(artist)
            } else {
                loadArtists()
            }
        case .hiRes:
            loadHiResTracks(codecFilter: hiResCodecFilter)
        case .folders, .playlist:
            break
        }
    }
}
