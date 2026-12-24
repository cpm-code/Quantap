import Foundation

enum AlbumBadgeLookupOutcome: Equatable, Sendable {
    case hint(AlbumBadgeHint)
    case failed
}

actor AlbumBadgeLookupStore {
    static let shared = AlbumBadgeLookupStore()

    private static let cacheCap = 128
    private var badges: [String: AlbumBadgeHint] = [:]
    private var badgeOrder: [String] = []
    private var queries: [String: AlbumBadgeHint] = [:]
    private var queryOrder: [String] = []
    private var inFlight: [String: Task<AlbumBadgeLookupOutcome, Never>] = [:]
    private var resetGeneration: UInt64 = 0

    func badge(for collectionID: Int) -> AlbumBadgeHint? {
        badges[String(collectionID)]
    }

    func coalesced(
        key: String,
        work: @escaping @Sendable () async -> AlbumBadgeLookupOutcome
    ) async -> AlbumBadgeLookupOutcome {
        if let cached = queries[key] { return .hint(cached) }
        if let running = inFlight[key] { return await running.value }
        let gen = resetGeneration
        let task = Task { await work() }
        inFlight[key] = task
        let outcome = await task.value
        if resetGeneration == gen {
            inFlight[key] = nil
        }
        return outcome
    }

    func remember(query key: String, collectionID: Int, hint: AlbumBadgeHint) {
        MusicInsightLRU.insert(hint, key: key, cap: Self.cacheCap, order: &queryOrder, storage: &queries)
        if AppleMusicEditorialParse.acceptsCollectionID(collectionID) {
            MusicInsightLRU.insert(hint, key: String(collectionID), cap: Self.cacheCap, order: &badgeOrder, storage: &badges)
        }
    }

    func reset() {
        resetGeneration &+= 1
        badges.removeAll()
        badgeOrder.removeAll()
        queries.removeAll()
        queryOrder.removeAll()
        inFlight.removeAll()
    }
}

enum AlbumBadgeLookup {
    static let enabledDefault = true

    static func lookup(
        artist: String,
        title: String,
        album: String,
        durationMs: Int = 0,
        country: String = Locale.current.region?.identifier ?? "US",
        userAgent: String? = nil,
        fetch: (@Sendable (URLRequest) async -> MusicInsightHTTP)? = nil
    ) async -> AlbumBadgeHint {
        switch await lookupOutcome(
            artist: artist,
            title: title,
            album: album,
            durationMs: durationMs,
            country: country,
            userAgent: userAgent,
            fetch: fetch
        ) {
        case .hint(let hint):
            hint
        case .failed:
            .none
        }
    }

    static func lookupOutcome(
        artist: String,
        title: String,
        album: String,
        durationMs: Int = 0,
        country: String = Locale.current.region?.identifier ?? "US",
        userAgent: String? = nil,
        fetch: (@Sendable (URLRequest) async -> MusicInsightHTTP)? = nil
    ) async -> AlbumBadgeLookupOutcome {
        guard let query = MusicInsightQuery.request(
            artist: artist,
            title: title,
            cardLine: "",
            album: album,
            durationMs: durationMs
        ) else {
            return .hint(.none)
        }
        let key = MusicInsightQuery.editionCacheKey(query)
        let agent = userAgent ?? defaultUserAgent()
        let useSharedCatalog = fetch == nil
        let resolvedFetch = fetch ?? { request in
            await MusicInsightURLFetch.data(for: request)
        }
        return await AlbumBadgeLookupStore.shared.coalesced(key: key) {
            var outcome = await route(
                query: query,
                country: country,
                userAgent: agent,
                useSharedCatalog: useSharedCatalog,
                fetch: resolvedFetch
            )
            if case .failed = outcome {
                outcome = await route(
                    query: query,
                    country: country,
                    userAgent: agent,
                    useSharedCatalog: useSharedCatalog,
                    fetch: resolvedFetch
                )
            }
            return outcome
        }
    }

    static func resetForTests() async {
        await AlbumBadgeLookupStore.shared.reset()
    }

    private static func route(
        query: MusicInsightQuery.Request,
        country: String,
        userAgent: String,
        useSharedCatalog: Bool,
        fetch: @escaping @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> AlbumBadgeLookupOutcome {
        let key = MusicInsightQuery.editionCacheKey(query)
        let songResult: (song: ITunesSong?, completed: Bool) = if useSharedCatalog {
            switch await MusicCatalogCoordinator.shared.resolveSong(query: query, country: country, fetch: fetch) {
            case .found(let song):
                (song, true)
            case .missing:
                (nil, true)
            case .failed:
                (nil, false)
            }
        } else {
            await AlbumBadgeWebRoute.catalogSong(query: query, country: country, fetch: fetch)
        }
        guard songResult.completed else { return .failed }
        guard let song = songResult.song,
              AppleMusicEditorialParse.acceptsCollectionID(song.collectionID) else {
            await AlbumBadgeLookupStore.shared.remember(query: key, collectionID: 0, hint: .none)
            return .hint(.none)
        }
        if let cached = await AlbumBadgeLookupStore.shared.badge(for: song.collectionID) {
            await AlbumBadgeLookupStore.shared.remember(
                query: key,
                collectionID: song.collectionID,
                hint: cached
            )
            return .hint(cached)
        }
        let page: (hint: AlbumBadgeHint, completed: Bool)
        if useSharedCatalog {
            let shared = await MusicCatalogCoordinator.shared.resolveAlbumPage(
                collectionID: song.collectionID,
                country: country,
                userAgent: userAgent,
                fetch: fetch
            )
            page = (shared.page.hint, shared.completed)
        } else {
            page = await AlbumBadgeWebRoute.albumPageHint(
                collectionID: song.collectionID,
                country: country,
                userAgent: userAgent,
                fetch: fetch
            )
        }
        guard page.completed else { return .failed }
        await AlbumBadgeLookupStore.shared.remember(
            query: key,
            collectionID: song.collectionID,
            hint: page.hint
        )
        return .hint(page.hint)
    }

    private static func defaultUserAgent() -> String {
        let version = QuantapVersion.current()?.markedVersion ?? "0"
        return "Quantap/\(version) (com.quantap.app)"
    }
}
