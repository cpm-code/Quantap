import Foundation

enum MusicInsightClient {
    static func load(
        _ query: MusicInsightQuery.Request,
        country: String,
        userAgent: String,
        useSharedCatalog: Bool = false,
        fetch: @escaping @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> MusicInsightLoad {
        let itunesOriginURL = MusicInsightEndpoint.itunesSearch(query, country: country)
        let trackOriginURL = MusicInsightEndpoint.audioDBTrack(query)
        let artistOriginURL = MusicInsightEndpoint.audioDBArtist(query)
        guard MusicInsightLoadBridge.primaryURLsReady(
                  hasItunes: itunesOriginURL != nil,
                  hasTrack: trackOriginURL != nil,
                  hasArtist: artistOriginURL != nil
              ),
              let itunesURL = itunesOriginURL,
              let trackURL = trackOriginURL,
              let artistURL = artistOriginURL else {
            return .transport(artist: query.artist, title: query.title)
        }
        let checkedFetch: @Sendable (URLRequest) async -> MusicInsightHTTP = { request in
            guard !Task.isCancelled else { return .failed }
            return await fetch(request)
        }
        async let grokipediaTask = grokipediaExtract(query: query, userAgent: userAgent, fetch: checkedFetch)
        async let sharedSongTask: MusicInsightCoverSongLookup? = useSharedCatalog
            ? MusicCatalogCoordinator.shared.resolveSong(query: query, country: country, fetch: checkedFetch)
            : nil
        guard let primary = await fetchPrimaryBodies(
            query: query,
            itunesURL: useSharedCatalog ? nil : itunesURL,
            trackURL: trackURL,
            artistURL: artistURL,
            userAgent: userAgent,
            checkedFetch: checkedFetch
        ) else {
            return .transport(artist: query.artist, title: query.title)
        }
        let song: ITunesSong?
        let itunesStatus: MusicInsightHTTP
        if let sharedLookup = await sharedSongTask {
            switch sharedLookup {
            case .found(let found):
                song = found
                itunesStatus = MusicInsightHTTP(status: 200, body: Data())
            case .missing:
                song = nil
                itunesStatus = MusicInsightHTTP(status: 200, body: Data())
            case .failed:
                song = nil
                itunesStatus = .failed
            }
        } else {
            song = await itunesSong(query: query, country: country, primaryData: primary.itunes.ok, fetch: checkedFetch)
            itunesStatus = primary.itunes
        }
        let audioTrack = AudioDBParse.track(from: primary.track.ok ?? Data())
        let audioArtist = AudioDBParse.artist(from: primary.artist.ok ?? Data())
        let recording = MusicBrainzParse.hit(from: primary.brain.ok ?? Data(), query: query)
        if Task.isCancelled {
            return .transport(artist: query.artist, title: query.title)
        }
        let merged = await fetchSecondaryAndMerge(
            query: query,
            country: country,
            userAgent: userAgent,
            useSharedCatalog: useSharedCatalog,
            song: song,
            audioTrack: audioTrack,
            audioArtist: audioArtist,
            recording: recording,
            grokipedia: grokipediaTask,
            checkedFetch: checkedFetch
        )
        guard let merged else {
            return .transport(artist: query.artist, title: query.title)
        }
        if case .unavailable = merged,
           !MusicInsightLoadBridge.cachesCompletedMiss([itunesStatus, primary.track, primary.artist]) {
            return .transport(artist: query.artist, title: query.title)
        }
        return merged
    }

    private static func fetchSecondaryAndMerge(
        query: MusicInsightQuery.Request,
        country: String,
        userAgent: String,
        useSharedCatalog: Bool,
        song: ITunesSong?,
        audioTrack: AudioDBTrack?,
        audioArtist: AudioDBArtist?,
        recording: MusicBrainzHit?,
        grokipedia: String,
        checkedFetch: @escaping @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> MusicInsightLoad? {
        let itunesCover = song.flatMap { MusicInsightArtwork.itunesDisplayURL($0.artwork) }
        let albumName = MusicInsightMerge.firstText(query.album, song?.album, recording?.album, audioTrack?.album)
        async let audioAlbumTask: AudioDBAlbum? = {
            guard let albumURL = MusicInsightEndpoint.audioDBAlbum(id: audioTrack?.albumID ?? "") else { return nil }
            let albumHTTP = await checkedFetch(URLRequest(url: albumURL))
            return AudioDBParse.album(from: albumHTTP.ok ?? Data())
        }()
        async let archivePackTask = archiveArtwork(
            releaseGroupID: recording?.releaseGroupID ?? "",
            releaseAlbum: query.album,
            needFrontProbe: itunesCover == nil,
            fetch: checkedFetch
        )
        async let wikiAlbumTask = wikipediaAlbumPage(
            artist: query.artist,
            album: albumName,
            releaseGroupID: recording?.releaseGroupID ?? "",
            userAgent: userAgent,
            fetch: checkedFetch
        )
        async let editorialTask: AppleMusicEditorial = {
            let cid = song?.collectionID ?? 0
            if useSharedCatalog {
                return await MusicCatalogCoordinator.shared.resolveAlbumPage(
                    collectionID: cid,
                    country: country,
                    userAgent: userAgent,
                    fetch: checkedFetch
                ).page.editorial
            }
            return await appleMusicEditorial(
                collectionID: cid,
                country: country,
                userAgent: userAgent,
                fetch: checkedFetch
            )
        }()
        async let songCreditsTask = appleMusicSongCredits(
            trackID: song?.trackID ?? 0,
            country: country,
            userAgent: userAgent,
            fetch: checkedFetch
        )
        async let relationsTask = musicBrainzRecordingRelations(
            recordingID: recording?.id ?? "",
            userAgent: userAgent,
            fetch: checkedFetch
        )
        async let deezerTask = MusicInsightFanartDeezerClient.deezerImages(
            query: query,
            userAgent: userAgent,
            fetch: checkedFetch
        )
        let relations = await relationsTask
        let wikiTrack = await wikipediaPage(
            query: query,
            recordingID: "",
            wikipediaTitle: relations.wikipediaTitle,
            userAgent: userAgent,
            fetch: checkedFetch
        )
        let audioAlbum = await audioAlbumTask
        let archivePack = await archivePackTask
        let wikiAlbum = await wikiAlbumTask
        let editorial = await editorialTask
        let appleCredits = await songCreditsTask
        let deezer = await deezerTask
        if Task.isCancelled {
            return nil
        }
        let creditLines = Self.buildCreditLines(
            song: song,
            appleCredits: appleCredits,
            recording: recording,
            relationCredits: relations.credits
        )
        return MusicInsightMerge.insight(
            query: query,
            itunes: song,
            track: audioTrack,
            artist: audioArtist,
            album: audioAlbum,
            recording: recording,
            archiveCover: archivePack.front,
            archiveImages: archivePack.images,
            background: wikiTrack.extract,
            grokipedia: grokipedia,
            albumBackground: wikiAlbum.extract,
            wikipediaImages: wikiTrack.images + wikiAlbum.images,
            editorial: editorial,
            creditLines: creditLines,
            deezerImages: deezer
        )
    }

    private static func buildCreditLines(
        song: ITunesSong?,
        appleCredits: [MusicInsightCreditLine],
        recording: MusicBrainzHit?,
        relationCredits: [MusicInsightCreditLine]
    ) -> [MusicInsightCreditLine] {
        // Credits: Apple only when iTunes song is album-same (match already gates);
        // MB only when recording notes identity is solid. Empty beats wrong-cut merge.
        let applePairs: [(MusicInsightCreditKind, String)] =
            MusicInsightLoadBridge.useAppleCredits(hasItunesSong: song != nil)
                ? MusicInsightCreditMerge.pairs(from: appleCredits)
                : []
        let brainzPairs: [(MusicInsightCreditKind, String)] =
            MusicInsightLoadBridge.useBrainzCredits(notesIdentitySolid: recording?.notesIdentitySolid == true)
                ? MusicInsightCreditMerge.pairs(from: relationCredits)
                : []
        return MusicInsightCreditMerge.lines(apple: applePairs, brainz: brainzPairs)
    }

    private static func fetchPrimaryBodies(
        query: MusicInsightQuery.Request,
        itunesURL: URL?,
        trackURL: URL,
        artistURL: URL,
        userAgent: String,
        checkedFetch: @escaping @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> (itunes: MusicInsightHTTP, track: MusicInsightHTTP, artist: MusicInsightHTTP, brain: MusicInsightHTTP)? {
        async let itunesHTTP: MusicInsightHTTP = {
            guard let itunesURL else { return .failed }
            return await checkedFetch(URLRequest(url: itunesURL))
        }()
        async let trackHTTP = checkedFetch(URLRequest(url: trackURL))
        async let artistHTTP = checkedFetch(URLRequest(url: artistURL))
        let brainRequest = MusicInsightEndpoint.musicBrainzRequest(query, userAgent: userAgent)
        async let brainHTTP: MusicInsightHTTP = {
            guard let brainRequest else { return .failed }
            return await MusicBrainzRateLimiter.shared.fetch(brainRequest, via: checkedFetch)
        }()
        let result = await (itunes: itunesHTTP, track: trackHTTP, artist: artistHTTP, brain: brainHTTP)
        return Task.isCancelled ? nil : result
    }
}

actor MusicBrainzRateLimiter {
    static let shared = MusicBrainzRateLimiter()
    static let maxRetryAfterSeconds: Double = 10.0

    private let minSpacingSeconds: Double
    private let now: @Sendable () -> ContinuousClock.Instant
    private let sleep: @Sendable (Duration) async -> Void
    private var nextAllowed: ContinuousClock.Instant?

    init(
        minSpacingSeconds: Double = 1.0,
        now: @escaping @Sendable () -> ContinuousClock.Instant = { ContinuousClock.now },
        sleep: @escaping @Sendable (Duration) async -> Void = { duration in
            try? await Task.sleep(for: duration)
        }
    ) {
        self.minSpacingSeconds = max(0, minSpacingSeconds)
        self.now = now
        self.sleep = sleep
    }

    static func isMusicBrainzURL(_ url: URL?) -> Bool {
        guard let host = url?.host?.lowercased() else { return false }
        return host == "musicbrainz.org" || host.hasSuffix(".musicbrainz.org")
    }

    static func retryAfterSeconds(
        from headerValue: String?,
        defaultSeconds: Double = 1.0,
        maxSeconds: Double = maxRetryAfterSeconds
    ) -> Double {
        let cap = max(0, maxSeconds)
        let fallback = min(max(0, defaultSeconds), cap)
        guard let trimmed = headerValue?.trimmingCharacters(in: .whitespacesAndNewlines),
              let parsed = Double(trimmed),
              parsed.isFinite,
              parsed >= 0 else {
            return fallback
        }
        return min(parsed, cap)
    }

    func fetch(
        _ request: URLRequest,
        retryAfter: @Sendable (MusicInsightHTTP) -> String? = { $0.retryAfter },
        via transport: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> MusicInsightHTTP {
        guard !Task.isCancelled else { return .failed }
        await acquireSlot()
        guard !Task.isCancelled else { return .failed }
        let first = await transport(request)
        guard first.status == 503 || first.status == 429, !Task.isCancelled else { return first }
        let delay = Self.retryAfterSeconds(
            from: retryAfter(first),
            defaultSeconds: minSpacingSeconds,
            maxSeconds: Self.maxRetryAfterSeconds
        )
        let delayDuration = Duration.seconds(delay)
        // Advance the shared slot so concurrent callers also honor the Retry-After backoff.
        advanceNextAllowed(to: now().advanced(by: delayDuration))
        if delayDuration > .zero {
            await sleep(delayDuration)
        }
        guard !Task.isCancelled else { return .failed }
        advanceNextAllowed(to: now().advanced(by: .seconds(minSpacingSeconds)))
        return await transport(request)
    }

    private func acquireSlot() async {
        let current = now()
        if let nextAllowed, current < nextAllowed {
            let wait = current.duration(to: nextAllowed)
            advanceNextAllowed(to: nextAllowed.advanced(by: .seconds(minSpacingSeconds)))
            if wait > .zero {
                await sleep(wait)
            }
        } else {
            advanceNextAllowed(to: current.advanced(by: .seconds(minSpacingSeconds)))
        }
    }

    private func advanceNextAllowed(to target: ContinuousClock.Instant) {
        if let existing = nextAllowed {
            if target > existing { nextAllowed = target }
        } else {
            nextAllowed = target
        }
    }
}
