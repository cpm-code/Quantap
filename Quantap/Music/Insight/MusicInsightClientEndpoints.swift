import Foundation

extension MusicInsightClient {
    static func appleMusicEditorial(
        collectionID: Int,
        country: String,
        userAgent: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> AppleMusicEditorial {
        guard let request = MusicInsightEndpoint.appleMusicAlbumRequest(
            collectionID: collectionID,
            country: country,
            userAgent: userAgent
        ) else {
            return .empty
        }
        let body = await fetch(request)
        return AppleMusicEditorialParse.fromPage(body.ok ?? Data())
    }

    static func appleMusicSongCredits(
        trackID: Int,
        country: String,
        userAgent: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> [MusicInsightCreditLine] {
        guard let request = MusicInsightEndpoint.appleMusicSongRequest(
            trackID: trackID,
            country: country,
            userAgent: userAgent
        ) else {
            return []
        }
        let body = await fetch(request)
        return AppleMusicCreditsParse.fromPage(body.ok ?? Data())
    }

    /// Work hop runs only when writing credits are missing (rate-limit friendly).
    static func musicBrainzRecordingRelations(
        recordingID: String,
        userAgent: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> (wikipediaTitle: String, credits: [MusicInsightCreditLine]) {
        guard let request = MusicInsightEndpoint.musicBrainzLookup(id: recordingID, userAgent: userAgent) else {
            return ("", [])
        }
        let body = await MusicBrainzRateLimiter.shared.fetch(request, via: fetch)
        let data = body.ok ?? Data()
        let title = MusicBrainzParse.wikipediaTitle(from: data)
        let recordingPairs = MusicBrainzParse.creditPairs(from: data)
        var credits = MusicInsightCreditMerge.lines(brainz: recordingPairs)
        if !MusicInsightCreditMerge.hasWriting(credits),
           let workID = MusicBrainzParse.workIDs(from: data).first,
           let workRequest = MusicInsightEndpoint.musicBrainzWork(id: workID, userAgent: userAgent) {
            let workBody = await MusicBrainzRateLimiter.shared.fetch(workRequest, via: fetch)
            let workPairs = MusicBrainzParse.creditPairs(from: workBody.ok ?? Data())
            credits = MusicInsightCreditMerge.lines(
                apple: MusicInsightCreditMerge.pairs(from: credits),
                brainz: workPairs
            )
        }
        return (title, credits)
    }

    static func archiveArtwork(
        releaseGroupID: String,
        releaseAlbum: String = "",
        needFrontProbe: Bool,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> (front: URL?, images: [MusicInsightImage]) {
        var images: [MusicInsightImage] = []
        if let list = MusicInsightArtwork.archiveList(releaseGroupID: releaseGroupID) {
            let body = await fetch(URLRequest(url: list))
            images = CoverArtArchiveParse.images(from: body.ok ?? Data(), releaseAlbum: releaseAlbum)
        }
        if !images.isEmpty {
            return (images.first(where: { $0.role == .cover })?.url ?? images.first?.url, images)
        }
        guard MusicInsightLoadBridge.archiveMayProbeFront(
                  needFrontProbe: needFrontProbe,
                  listingEmpty: true
              ),
              let cover = MusicInsightArtwork.archiveFront(releaseGroupID: releaseGroupID) else {
            return (nil, [])
        }
        let coverHTTP = await fetch(URLRequest(url: cover))
        if coverHTTP.ok != nil {
            return (
                cover,
                [MusicInsightImage(url: cover, role: .cover, source: .musicBrainz, releaseAlbum: releaseAlbum)]
            )
        }
        return (nil, [])
    }

    static func itunesSong(
        query: MusicInsightQuery.Request,
        country: String,
        primaryData: Data?,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> ITunesSong? {
        guard let primaryData else { return nil }
        if case .found(let song) = await resolveItunesSong(
            query: query,
            country: country,
            primaryData: primaryData,
            fetch: fetch
        ) {
            return song
        }
        return nil
    }

    static func cover(
        _ query: MusicInsightQuery.Request,
        country: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> MusicInsightCoverLookup {
        guard let url = MusicInsightEndpoint.itunesSearch(query, country: country) else { return .missing }
        let body = await fetch(URLRequest(url: url))
        guard let primary = body.ok else { return .failed }
        switch await resolveItunesSong(query: query, country: country, primaryData: primary, fetch: fetch) {
        case .found(let song):
            return coverLookup(for: song)
        case .missing:
            return .missing
        case .failed:
            return .failed
        }
    }

    static func coverWaterfall(
        _ query: MusicInsightQuery.Request,
        country: String,
        userAgent: String,
        sources: [MusicCardCoverSource] = MusicCardCoverSource.allCases,
        rateLimitMusicBrainz: Bool = true,
        fetch: @escaping @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> MusicInsightCoverLookup {
        let mbFetch: @Sendable (URLRequest) async -> MusicInsightHTTP = { request in
            if rateLimitMusicBrainz, MusicBrainzRateLimiter.isMusicBrainzURL(request.url) {
                return await MusicBrainzRateLimiter.shared.fetch(request, via: fetch)
            }
            return await fetch(request)
        }
        var sawCleanMiss = false
        var sawFailure = false
        var discoveredReleaseGroupID = ""

        for source in sources {
            guard !Task.isCancelled else { return .failed }
            switch source {
            case .itunes:
                var attempt = await cover(query, country: country, fetch: fetch)
                if case .failed = attempt, !Task.isCancelled {
                    attempt = await cover(query, country: country, fetch: fetch)
                }
                switch attempt {
                case .found(let url):
                    return .found(url)
                case .failed:
                    return .failed
                case .missing:
                    sawCleanMiss = true
                }
            case .musicBrainzArchive:
                guard let req = MusicInsightEndpoint.musicBrainzRequest(query, userAgent: userAgent) else {
                    continue
                }
                let http = await mbFetch(req)
                guard let data = http.ok else {
                    sawFailure = true
                    continue
                }
                sawCleanMiss = true
                if let hit = MusicBrainzParse.hit(from: data, query: query), !hit.releaseGroupID.isEmpty {
                    discoveredReleaseGroupID = hit.releaseGroupID
                    let pack = await archiveArtwork(
                        releaseGroupID: hit.releaseGroupID,
                        releaseAlbum: query.album,
                        needFrontProbe: true,
                        fetch: fetch
                    )
                    let candidates: [MusicInsightImage] = if !pack.images.isEmpty {
                        pack.images
                    } else if let front = pack.front {
                        [MusicInsightImage(url: front, role: .cover, source: .musicBrainz, releaseAlbum: query.album)]
                    } else {
                        []
                    }
                    let gated = MusicInsightArtGate.filterIdentity(candidates, queryAlbum: query.album)
                    if let url = MusicInsightArtwork.preferredCover(from: gated) {
                        return .found(url)
                    }
                }
            case .deezer:
                let images = await MusicInsightFanartDeezerClient.deezerImages(
                    query: query,
                    userAgent: userAgent,
                    fetch: fetch
                )
                if let url = images.first(where: { $0.role == .cover })?.url {
                    return .found(url)
                }
                sawCleanMiss = true
            case .audioDB:
                guard let trackURL = MusicInsightEndpoint.audioDBTrack(query) else {
                    continue
                }
                let trackHTTP = await fetch(URLRequest(url: trackURL))
                guard let trackData = trackHTTP.ok else {
                    sawFailure = true
                    continue
                }
                sawCleanMiss = true
                let track = AudioDBParse.track(from: trackData)
                var album: AudioDBAlbum?
                if let albumID = track?.albumID, !albumID.isEmpty,
                   let albumURL = MusicInsightEndpoint.audioDBAlbum(id: albumID) {
                    let albumHTTP = await fetch(URLRequest(url: albumURL))
                    album = AudioDBParse.album(from: albumHTTP.ok ?? Data())
                }
                let images = AudioDBParse.images(track: track, artist: nil, album: album, queryAlbum: query.album)
                if let url = images.first(where: { $0.role == .cover })?.url {
                    return .found(url)
                }
            case .wikipedia:
                let albumName = query.lookupAlbum.isEmpty ? query.album : query.lookupAlbum
                let albumPage = await wikipediaAlbumPage(
                    artist: query.artist,
                    album: albumName,
                    releaseGroupID: discoveredReleaseGroupID,
                    userAgent: userAgent,
                    fetch: mbFetch
                )
                if let url = albumPage.images.first?.url {
                    return .found(url)
                }
                let trackPage = await wikipediaPage(
                    query: query,
                    recordingID: "",
                    wikipediaTitle: "",
                    userAgent: userAgent,
                    fetch: fetch
                )
                if let url = trackPage.images.first?.url {
                    return .found(url)
                }
                sawCleanMiss = true
            }
        }
        return sawCleanMiss ? .missing : (sawFailure ? .failed : .missing)
    }

    static func resolveItunesSong(
        query: MusicInsightQuery.Request,
        country: String,
        primaryData: Data,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> MusicInsightCoverSongLookup {
        let primarySongs = ITunesSearchParse.songs(from: primaryData)
        let primaryHit = ITunesSearchParse.match(primarySongs, query: query)
        if let primaryHit, ITunesSearchParse.hasExactEditionMatch(primaryHit, query: query) {
            return .found(primaryHit)
        }
        guard let albumURL = MusicInsightEndpoint.itunesAlbumSearch(query, country: country) else {
            return primaryHit.map(MusicInsightCoverSongLookup.found) ?? .missing
        }
        let albumHTTP = await fetch(URLRequest(url: albumURL))
        guard let albumBody = albumHTTP.ok else {
            return primaryHit.map(MusicInsightCoverSongLookup.found) ?? .failed
        }
        let albumSongs = ITunesSearchParse.songs(from: albumBody)
        if let albumHit = ITunesSearchParse.match(albumSongs, query: query) {
            return .found(betterMatch(primaryHit, albumHit, query: query))
        }
        if let collectionID = ITunesSearchParse.matchingCollectionID(albumSongs + primarySongs, query: query),
           let lookupURL = MusicInsightEndpoint.itunesAlbumLookup(collectionID: collectionID, country: country) {
            let lookupHTTP = await fetch(URLRequest(url: lookupURL))
            if let lookupBody = lookupHTTP.ok,
               let lookupHit = ITunesSearchParse.match(ITunesSearchParse.songs(from: lookupBody), query: query) {
                return .found(betterMatch(primaryHit, lookupHit, query: query))
            }
            if primaryHit == nil, lookupHTTP.ok == nil {
                return .failed
            }
        }
        return primaryHit.map(MusicInsightCoverSongLookup.found) ?? .missing
    }

    private static func betterMatch(
        _ primary: ITunesSong?,
        _ candidate: ITunesSong,
        query: MusicInsightQuery.Request
    ) -> ITunesSong {
        guard let primary else { return candidate }
        let primaryScore = ITunesSearchParse.matchScore(primary, query: query)
        let candidateScore = ITunesSearchParse.matchScore(candidate, query: query)
        return candidateScore > primaryScore ? candidate : primary
    }

    private static func coverLookup(for song: ITunesSong) -> MusicInsightCoverLookup {
        if let url = MusicInsightArtwork.itunesDisplayURL(song.artwork) {
            return .found(url)
        }
        return .missing
    }

    static func grokipediaExtract(
        query: MusicInsightQuery.Request,
        userAgent: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> String {
        guard let search = MusicInsightEndpoint.grokipediaSearch(query, userAgent: userAgent) else { return "" }
        let searchBody = await fetch(search)
        let hits = GrokipediaParse.searchHits(from: searchBody.ok ?? Data())
        let slug = GrokipediaParse.matchingSlug(hits: hits, query: query)
        guard let page = MusicInsightEndpoint.grokipediaPage(slug: slug, userAgent: userAgent) else { return "" }
        let pageBody = await fetch(page)
        let content = GrokipediaParse.pageContent(from: pageBody.ok ?? Data())
        guard GrokipediaParse.acceptsResponse(content, query: query) else { return "" }
        return GrokipediaParse.lead(from: content)
    }

    static func wikipediaAlbumPage(
        artist: String,
        album: String,
        releaseGroupID: String,
        userAgent: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> (extract: String, images: [MusicInsightImage]) {
        let name = album.trimmingCharacters(in: .whitespacesAndNewlines)
        let groupID = name.isEmpty ? releaseGroupID : ""
        let mbLookup = MusicInsightEndpoint.musicBrainzReleaseGroup(id: groupID, userAgent: userAgent)
        let mayFetchMB = MusicInsightLoadBridge.wikipediaAlbumMayFetchMB(
            albumNameEmpty: name.isEmpty,
            hasReleaseGroupURL: mbLookup != nil
        )
        if name.isEmpty, !mayFetchMB {
            return ("", [])
        }
        let searchRequest = name.isEmpty
            ? nil
            : MusicInsightEndpoint.wikipediaSearch(term: "\(artist) \(name) album", userAgent: userAgent)
        let limitedFetch: @Sendable (URLRequest) async -> MusicInsightHTTP = { request in
            if MusicBrainzRateLimiter.isMusicBrainzURL(request.url) {
                return await MusicBrainzRateLimiter.shared.fetch(request, via: fetch)
            }
            return await fetch(request)
        }
        guard let result = await fetchWikipediaSummary(
            mbLookup: mbLookup,
            searchRequest: searchRequest,
            releaseAlbum: name,
            userAgent: userAgent,
            fetch: limitedFetch
        ) else {
            return ("", [])
        }
        if name.isEmpty { return (result.extract, result.images) }
        guard MusicInsightLoadBridge.wikipediaAlbumAcceptsSummary(
            albumsSame: MusicInsightQuery.same(WikipediaParse.summaryTitle(from: result.data), name)
        ) else { return ("", []) }
        return (result.extract, result.images)
    }
}
