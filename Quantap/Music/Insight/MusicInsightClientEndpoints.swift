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
        let body = await fetch(request)
        let data = body.ok ?? Data()
        let title = MusicBrainzParse.wikipediaTitle(from: data)
        let recordingPairs = MusicBrainzParse.creditPairs(from: data)
        var credits = MusicInsightCreditMerge.lines(brainz: recordingPairs)
        if !MusicInsightCreditMerge.hasWriting(credits),
           let workID = MusicBrainzParse.workIDs(from: data).first,
           let workRequest = MusicInsightEndpoint.musicBrainzWork(id: workID, userAgent: userAgent) {
            let workBody = await fetch(workRequest)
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
        guard MusicInsightLoadDoor.archiveMayProbeFront(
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

    static func cover(
        _ query: MusicInsightQuery.Request,
        country: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> URL? {
        guard let url = MusicInsightEndpoint.itunesSearch(query, country: country) else { return nil }
        let body = await fetch(URLRequest(url: url))
        let song = ITunesSearchParse.match(ITunesSearchParse.songs(from: body.ok ?? Data()), query: query)
        return song.flatMap { MusicInsightArtwork.itunesDisplayURL($0.artwork) }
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
        let mayFetchMB = MusicInsightLoadDoor.wikipediaAlbumMayFetchMB(
            albumNameEmpty: name.isEmpty,
            hasReleaseGroupURL: MusicInsightEndpoint.musicBrainzReleaseGroup(
                id: groupID,
                userAgent: userAgent
            ) != nil
        )
        if name.isEmpty, !mayFetchMB {
            return ("", [])
        }
        var page = ""
        if let lookup = MusicInsightEndpoint.musicBrainzReleaseGroup(id: groupID, userAgent: userAgent) {
            let body = await fetch(lookup)
            page = MusicBrainzParse.wikipediaTitle(from: body.ok ?? Data())
        }
        if page.isEmpty, !name.isEmpty, let search = MusicInsightEndpoint.wikipediaSearch(term: "\(artist) \(name) album", userAgent: userAgent) {
            let body = await fetch(search)
            page = WikipediaParse.searchTitle(from: body.ok ?? Data())
        }
        guard let summary = MusicInsightEndpoint.wikipediaSummary(title: page, userAgent: userAgent) else {
            return ("", [])
        }
        let body = await fetch(summary)
        let data = body.ok ?? Data()
        let extract = WikipediaParse.extract(from: data)
        let images = WikipediaParse.images(from: data, releaseAlbum: name)
        if name.isEmpty { return (extract, images) }
        guard MusicInsightLoadDoor.wikipediaAlbumAcceptsSummary(
            albumsSame: MusicInsightQuery.same(WikipediaParse.summaryTitle(from: data), name)
        ) else { return ("", []) }
        return (extract, images)
    }
}
