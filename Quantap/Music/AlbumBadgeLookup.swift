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

    static func queryKey(for query: MusicInsightQuery.Request, country: String) -> String {
        "\(MusicInsightEndpoint.normalizedCountryCode(country))|\(MusicInsightQuery.editionCacheKey(query))"
    }

    static func badgeKey(collectionID: Int, country: String) -> String {
        "\(MusicInsightEndpoint.normalizedCountryCode(country))|\(collectionID)"
    }

    func currentGeneration() -> UInt64 {
        resetGeneration
    }

    func badge(for collectionID: Int, country: String) -> AlbumBadgeHint? {
        badges[Self.badgeKey(collectionID: collectionID, country: country)]
    }

    func coalesced(
        key: String,
        work: @escaping @Sendable (UInt64) async -> AlbumBadgeLookupOutcome
    ) async -> AlbumBadgeLookupOutcome {
        if let cached = queries[key] { return .hint(cached) }
        if let running = inFlight[key] { return await running.value }
        let gen = resetGeneration
        let task = Task { await work(gen) }
        inFlight[key] = task
        let outcome = await task.value
        if resetGeneration == gen {
            inFlight[key] = nil
        }
        return outcome
    }

    func remember(query key: String, collectionID: Int, country: String, hint: AlbumBadgeHint, generation: UInt64) {
        guard resetGeneration == generation else { return }
        MusicInsightLRU.insert(hint, key: key, cap: Self.cacheCap, order: &queryOrder, storage: &queries)
        if AppleMusicEditorialParse.acceptsCollectionID(collectionID) {
            MusicInsightLRU.insert(
                hint,
                key: Self.badgeKey(collectionID: collectionID, country: country),
                cap: Self.cacheCap,
                order: &badgeOrder,
                storage: &badges
            )
        }
    }

    func reset() {
        resetGeneration &+= 1
        badges.removeAll()
        badgeOrder.removeAll()
        queries.removeAll()
        queryOrder.removeAll()
        for task in inFlight.values {
            task.cancel()
        }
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
        let normalizedCountry = MusicInsightEndpoint.normalizedCountryCode(country)
        let key = AlbumBadgeLookupStore.queryKey(for: query, country: normalizedCountry)
        let agent = userAgent ?? defaultUserAgent()
        let useSharedCatalog = fetch == nil
        let resolvedFetch = fetch ?? { request in
            await MusicInsightURLFetch.data(for: request)
        }
        return await AlbumBadgeLookupStore.shared.coalesced(key: key) { gen in
            var outcome = await route(
                query: query,
                queryKey: key,
                country: normalizedCountry,
                userAgent: agent,
                useSharedCatalog: useSharedCatalog,
                generation: gen,
                fetch: resolvedFetch
            )
            if case .failed = outcome {
                guard !Task.isCancelled else { return outcome }
                // Bound retries on transient failures and skip retry after cancellation.
                try? await Task.sleep(for: .milliseconds(250))
                guard !Task.isCancelled else { return outcome }
                outcome = await route(
                    query: query,
                    queryKey: key,
                    country: normalizedCountry,
                    userAgent: agent,
                    useSharedCatalog: useSharedCatalog,
                    generation: gen,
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
        queryKey key: String,
        country: String,
        userAgent: String,
        useSharedCatalog: Bool,
        generation: UInt64,
        fetch: @escaping @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> AlbumBadgeLookupOutcome {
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
            await AlbumBadgeLookupStore.shared.remember(query: key, collectionID: 0, country: country, hint: .none, generation: generation)
            return .hint(.none)
        }
        if let cached = await AlbumBadgeLookupStore.shared.badge(for: song.collectionID, country: country) {
            await AlbumBadgeLookupStore.shared.remember(
                query: key,
                collectionID: song.collectionID,
                country: country,
                hint: cached,
                generation: generation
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
            country: country,
            hint: page.hint,
            generation: generation
        )
        return .hint(page.hint)
    }

    private static func defaultUserAgent() -> String {
        let version = QuantapVersion.current()?.markedVersion ?? "0"
        return "Quantap/\(version) (com.quantap.app)"
    }
}
