import Foundation

enum AlbumBadgeWebRoute {
    static func catalogSong(
        query: MusicInsightQuery.Request,
        country: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> (song: ITunesSong?, completed: Bool) {
        guard let searchURL = MusicInsightEndpoint.itunesSearch(query, country: country) else {
            return (nil, false)
        }
        let searchHTTP = await fetch(URLRequest(url: searchURL))
        guard let body = searchHTTP.ok else {
            return (nil, searchHTTP.status == 404 || searchHTTP.status == 410)
        }
        switch await MusicInsightClient.resolveItunesSong(
            query: query,
            country: country,
            primaryData: body,
            fetch: fetch
        ) {
        case .found(let song):
            return (song, true)
        case .missing:
            return (nil, true)
        case .failed:
            return (nil, false)
        }
    }

    static func albumPageHint(
        collectionID: Int,
        country: String,
        userAgent: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> (hint: AlbumBadgeHint, completed: Bool) {
        guard let pageRequest = MusicInsightEndpoint.appleMusicAlbumRequest(
            collectionID: collectionID,
            country: country,
            userAgent: userAgent
        ) else {
            return (.none, true)
        }
        let pageHTTP = await fetch(pageRequest)
        guard let pageBody = pageHTTP.ok else {
            return (.none, pageHTTP.status == 404 || pageHTTP.status == 410)
        }
        return (AlbumBadgeParse.hint(fromPage: pageBody), true)
    }
}
