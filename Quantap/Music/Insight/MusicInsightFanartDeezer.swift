import Foundation

enum DeezerParse {
    static func matchingAlbum(
        from data: Data,
        query: MusicInsightQuery.Request
    ) -> (id: Int, title: String, coverURL: URL?)? {
        guard let root = MusicInsightJSON.object(data) else { return nil }
        let want = query.lookupAlbum.isEmpty ? query.album : query.lookupAlbum
        let wantTrim = want.trimmingCharacters(in: .whitespacesAndNewlines)
        for row in MusicInsightJSON.dictionaries(root["data"]) {
            let title = MusicInsightJSON.text(row["title"])
            let artistObj = row["artist"] as? [String: Any]
            let artist = MusicInsightJSON.text(artistObj?["name"])
            guard MusicInsightQuery.same(artist, query.artist) else { continue }
            if !wantTrim.isEmpty {
                guard MusicInsightQuery.same(title, wantTrim) else { continue }
            } else {
                // No album on Now Playing — omit Deezer packaging (empty over wrong).
                continue
            }
            let id = MusicInsightJSON.whole(row["id"])
            guard id > 0 else { continue }
            let cover = MusicInsightArtwork.httpURL(MusicInsightJSON.text(row["cover_xl"]))
                ?? MusicInsightArtwork.httpURL(MusicInsightJSON.text(row["cover_big"]))
                ?? MusicInsightArtwork.httpURL(MusicInsightJSON.text(row["cover_medium"]))
            return (id, title, cover)
        }
        return nil
    }

    static func coverImage(url: URL?, releaseAlbum: String) -> [MusicInsightImage] {
        guard let url else { return [] }
        return [MusicInsightImage(url: url, role: .cover, source: .deezer, releaseAlbum: releaseAlbum)]
    }
}

enum MusicInsightFanartDeezerClient {
    static func deezerImages(
        query: MusicInsightQuery.Request,
        userAgent: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> [MusicInsightImage] {
        let album = query.lookupAlbum.isEmpty ? query.album : query.lookupAlbum
        guard let req = MusicInsightEndpoint.deezerAlbumSearch(
            artist: query.artist,
            album: album,
            userAgent: userAgent
        ) else { return [] }
        let body = await fetch(req)
        guard let hit = DeezerParse.matchingAlbum(from: body.ok ?? Data(), query: query) else {
            return []
        }
        return DeezerParse.coverImage(url: hit.coverURL, releaseAlbum: hit.title)
    }
}

enum WikipediaParse {
    static func pageTitle(from resource: String) -> String? {
        let trimmedURL = resource.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let schemeRange = trimmedURL.range(of: "://") else { return nil }
        let hostStart = schemeRange.upperBound
        guard let slash = trimmedURL[hostStart...].firstIndex(of: "/") else { return nil }
        let host = trimmedURL[hostStart..<slash].lowercased()
        guard host == "en.wikipedia.org" || host.hasSuffix(".wikipedia.org") else { return nil }
        let path = trimmedURL[slash...]
        guard let marker = path.range(of: "/wiki/") else { return nil }
        var slug = String(path[marker.upperBound...])
        if let qpos = slug.firstIndex(where: { $0 == "?" || $0 == "#" }) {
            slug = String(slug[..<qpos])
        }
        let spaced = slug.replacingOccurrences(of: "_", with: " ")
        let decoded = (spaced.removingPercentEncoding ?? spaced).trimmingCharacters(in: .whitespacesAndNewlines)
        guard !decoded.isEmpty, decoded.caseInsensitiveCompare("null") != .orderedSame else { return nil }
        return decoded
    }

    static func extract(from data: Data) -> String {
        guard let root = MusicInsightJSON.object(data) else { return "" }
        if MusicInsightJSON.text(root["type"]) == "disambiguation" { return "" }
        return MusicInsightJSON.text(root["extract"])
    }

    /// Prefer the full-resolution Commons/Wikipedia still from the page summary.
    static func imageURL(from data: Data) -> URL? {
        guard let root = MusicInsightJSON.object(data) else { return nil }
        if MusicInsightJSON.text(root["type"]) == "disambiguation" { return nil }
        let original = root["originalimage"] as? [String: Any]
        let thumb = root["thumbnail"] as? [String: Any]
        return MusicInsightArtwork.httpURL(MusicInsightJSON.text(original?["source"]))
            ?? MusicInsightArtwork.httpURL(MusicInsightJSON.text(thumb?["source"]))
    }

    static func images(from data: Data, releaseAlbum: String = "") -> [MusicInsightImage] {
        guard let url = imageURL(from: data) else { return [] }
        return [MusicInsightImage(url: url, role: .photo, source: .wikipedia, releaseAlbum: releaseAlbum)]
    }

    static func summaryTitle(from data: Data) -> String {
        guard let root = MusicInsightJSON.object(data) else { return "" }
        return MusicInsightJSON.text(root["title"])
    }

    static func searchTitle(from data: Data) -> String {
        guard let raw = try? JSONSerialization.jsonObject(with: data) as? [Any], raw.count >= 2, let titles = raw[1] as? [String] else { return "" }
        return titles.first?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
    }

    static func summaryURL(title: String) -> URL? {
        MusicInsightEndpoint.wikipediaSummaryURL(title: title)
    }
}

extension MusicInsightClient {
    static func fetchWikipediaSummary(
        initialTitle: String = "",
        mbLookup: URLRequest?,
        searchRequest: URLRequest?,
        releaseAlbum: String,
        userAgent: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> (data: Data, extract: String, images: [MusicInsightImage])? {
        var page = initialTitle.trimmingCharacters(in: .whitespacesAndNewlines)
        if page.isEmpty, let lookup = mbLookup {
            let body = await fetch(lookup)
            page = MusicBrainzParse.wikipediaTitle(from: body.ok ?? Data())
        }
        if page.isEmpty, let search = searchRequest {
            let body = await fetch(search)
            page = WikipediaParse.searchTitle(from: body.ok ?? Data())
        }
        guard let summary = MusicInsightEndpoint.wikipediaSummary(title: page, userAgent: userAgent) else {
            return nil
        }
        let body = await fetch(summary)
        let data = body.ok ?? Data()
        return (data, WikipediaParse.extract(from: data), WikipediaParse.images(from: data, releaseAlbum: releaseAlbum))
    }

    static func wikipediaPage(
        query: MusicInsightQuery.Request,
        recordingID: String,
        wikipediaTitle: String = "",
        userAgent: String,
        fetch: @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> (extract: String, images: [MusicInsightImage]) {
        guard let result = await fetchWikipediaSummary(
            initialTitle: wikipediaTitle,
            mbLookup: MusicInsightEndpoint.musicBrainzLookup(id: recordingID, userAgent: userAgent),
            searchRequest: MusicInsightEndpoint.wikipediaSearch(query, userAgent: userAgent),
            releaseAlbum: query.lookupAlbum.isEmpty ? query.album : query.lookupAlbum,
            userAgent: userAgent,
            fetch: fetch
        ) else {
            return ("", [])
        }
        var images = result.images
        // Require >=2 of artist/album/track in title+extract so ambiguous track images are omitted.
        if !images.isEmpty {
            let hay = [WikipediaParse.summaryTitle(from: result.data), result.extract]
                .filter { !$0.isEmpty }
                .joined(separator: "\n")
            if !GrokipediaParse.acceptsResponse(hay, query: query) {
                images = []
            }
        }
        return (result.extract, images)
    }
}

enum ITunesSearchParse {
    static func songs(from data: Data) -> [ITunesSong] {
        guard let root = MusicInsightJSON.object(data) else { return [] }
        return MusicInsightJSON.dictionaries(root["results"]).compactMap(song)
    }

    static func song(_ row: [String: Any]) -> ITunesSong? {
        let artist = MusicInsightJSON.text(row["artistName"])
        let title = MusicInsightJSON.text(row["trackName"])
        if artist.isEmpty || title.isEmpty { return nil }
        return ITunesSong(
            artist: artist,
            title: title,
            album: MusicInsightJSON.text(row["collectionName"]),
            genre: MusicInsightJSON.text(row["primaryGenreName"]),
            releaseDate: MusicInsightJSON.text(row["releaseDate"]),
            trackNumber: MusicInsightJSON.whole(row["trackNumber"]),
            trackCount: MusicInsightJSON.whole(row["trackCount"]),
            artwork: MusicInsightJSON.text(row["artworkUrl100"]),
            collectionID: AppleMusicEditorialParse.collectionID(row["collectionId"]),
            trackID: AppleMusicEditorialParse.trackID(row["trackId"]),
            durationMs: MusicInsightJSON.whole(row["trackTimeMillis"])
        )
    }

    typealias MatchScore = (
        artistRank: Int,
        rawAlbumExact: Int,
        rawTitleExact: Int,
        durationBucket: Int,
        durationNegDiff: Int
    )

    static func matchScore(_ song: ITunesSong, query: MusicInsightQuery.Request) -> MatchScore {
        let qArtist = MusicInsightQuery.normalized(query.artist)
        let qRawAlbum = MusicInsightQuery.rawNormalized(query.album)
        let qRawTitle = MusicInsightQuery.rawNormalized(query.title)
        let artistRank = artistMatchRank(songArtist: song.artist, queryArtist: query.artist, qArtist: qArtist)
        let rawAlbumExact = !qRawAlbum.isEmpty && MusicInsightQuery.rawNormalized(song.album) == qRawAlbum ? 1 : 0
        let rawTitleExact = !qRawTitle.isEmpty && MusicInsightQuery.rawNormalized(song.title) == qRawTitle ? 1 : 0
        let durationBucket: Int
        let durationNegDiff: Int
        if query.durationMs > 0, song.durationMs > 0 {
            let diff = abs(song.durationMs - query.durationMs)
            durationBucket = diff <= 2_500 ? 2 : (diff <= 6_000 ? 1 : 0)
            durationNegDiff = -diff
        } else {
            durationBucket = 0
            durationNegDiff = Int.min
        }
        return (artistRank, rawAlbumExact, rawTitleExact, durationBucket, durationNegDiff)
    }

    static func hasExactEditionMatch(_ song: ITunesSong, query: MusicInsightQuery.Request) -> Bool {
        let qAlbum = MusicInsightQuery.normalized(query.album)
        let qRawAlbum = MusicInsightQuery.rawNormalized(query.album)
        let albumHasEdition = !qRawAlbum.isEmpty && qRawAlbum != qAlbum
        if albumHasEdition, MusicInsightQuery.rawNormalized(song.album) != qRawAlbum {
            return false
        }
        let qTitle = MusicInsightQuery.normalized(query.title)
        let qRawTitle = MusicInsightQuery.rawNormalized(query.title)
        let titleHasEdition = !qRawTitle.isEmpty && qRawTitle != qTitle
        if titleHasEdition, MusicInsightQuery.rawNormalized(song.title) != qRawTitle {
            return false
        }
        return true
    }

    static func match(_ songs: [ITunesSong], query: MusicInsightQuery.Request) -> ITunesSong? {
        guard !songs.isEmpty else { return nil }
        let qArtist = MusicInsightQuery.normalized(query.artist)
        let qTitle = MusicInsightQuery.normalized(query.title)
        let qAlbum = MusicInsightQuery.normalized(query.album)
        guard !qArtist.isEmpty, !qTitle.isEmpty else { return nil }
        var bestSong: ITunesSong?
        var bestScore: MatchScore?
        for song in songs {
            guard MusicInsightQuery.normalized(song.title) == qTitle else { continue }
            let rank = artistMatchRank(songArtist: song.artist, queryArtist: query.artist, qArtist: qArtist)
            guard rank > 0 else { continue }
            if !qAlbum.isEmpty, !albumMatches(songAlbum: song.album, qAlbum: qAlbum, qArtist: qArtist) {
                continue
            }
            let score = matchScore(song, query: query)
            if let current = bestScore {
                if score > current {
                    bestSong = song
                    bestScore = score
                }
            } else {
                bestSong = song
                bestScore = score
            }
        }
        return bestSong
    }

    static func matchingCollectionID(_ songs: [ITunesSong], query: MusicInsightQuery.Request) -> Int? {
        let qArtist = MusicInsightQuery.normalized(query.artist)
        let qAlbum = MusicInsightQuery.normalized(query.album)
        guard !qArtist.isEmpty, !qAlbum.isEmpty else { return nil }
        let qRawAlbum = MusicInsightQuery.rawNormalized(query.album)
        var bestID: Int?
        var bestRank: (artist: Int, rawAlbumExact: Int)?
        for song in songs where AppleMusicEditorialParse.acceptsCollectionID(song.collectionID) {
            let artistRank = artistMatchRank(songArtist: song.artist, queryArtist: query.artist, qArtist: qArtist)
            guard artistRank > 0, albumMatches(songAlbum: song.album, qAlbum: qAlbum, qArtist: qArtist) else { continue }
            let rawExact = !qRawAlbum.isEmpty && MusicInsightQuery.rawNormalized(song.album) == qRawAlbum ? 1 : 0
            let rank = (artistRank, rawExact)
            if let current = bestRank {
                if rank > current {
                    bestID = song.collectionID
                    bestRank = rank
                }
            } else {
                bestID = song.collectionID
                bestRank = rank
            }
        }
        return bestID
    }

    private static func artistTokens(_ raw: String) -> [String] {
        let separated = raw
            .replacingOccurrences(of: " and ", with: ",", options: .caseInsensitive)
            .replacingOccurrences(of: "&", with: ",")
        return separated
            .split(separator: ",")
            .map { MusicInsightQuery.normalized(String($0)) }
            .filter { !$0.isEmpty }
    }

    private static func artistMatchRank(songArtist: String, queryArtist: String, qArtist: String) -> Int {
        let sArtist = MusicInsightQuery.normalized(songArtist)
        if sArtist == qArtist { return 2 }
        if artistTokens(songArtist).contains(qArtist) || artistTokens(queryArtist).contains(sArtist) {
            return 1
        }
        return 0
    }

    private static func albumMatches(songAlbum: String, qAlbum: String, qArtist: String) -> Bool {
        let sAlbum = MusicInsightQuery.normalized(songAlbum)
        if sAlbum == qAlbum { return true }
        guard !qArtist.isEmpty else { return false }
        return sAlbum == "\(qAlbum) \(qArtist)" || qAlbum == "\(sAlbum) \(qArtist)"
    }
}

enum AudioDBParse {
    static func track(from data: Data) -> AudioDBTrack? {
        guard let root = MusicInsightJSON.object(data), let row = MusicInsightJSON.dictionaries(root["track"]).first else { return nil }
        let made = AudioDBTrack(
            albumID: MusicInsightJSON.text(row["idAlbum"]),
            album: MusicInsightJSON.text(row["strAlbum"]),
            description: MusicInsightJSON.text(row["strDescriptionEN"]),
            thumb: MusicInsightJSON.text(row["strTrackThumb"])
        )
        if recordEmpty([made.albumID, made.album, made.description, made.thumb]) {
            return nil
        }
        return made
    }

    static func artist(from data: Data) -> AudioDBArtist? {
        guard let root = MusicInsightJSON.object(data), let row = MusicInsightJSON.dictionaries(root["artists"]).first else { return nil }
        let fanart = MusicInsightJSON.text(row["strArtistFanart"])
        let gallery = [
            MusicInsightJSON.text(row["strArtistFanart2"]),
            MusicInsightJSON.text(row["strArtistFanart3"]),
            MusicInsightJSON.text(row["strArtistThumb"]),
        ].filter { !$0.isEmpty && $0 != fanart }
        let made = AudioDBArtist(
            biography: MusicInsightJSON.text(row["strBiographyEN"]),
            fanart: fanart,
            gallery: gallery,
            genre: MusicInsightJSON.text(row["strGenre"]),
            style: MusicInsightJSON.text(row["strStyle"]),
            mood: MusicInsightJSON.text(row["strMood"])
        )
        if recordEmpty([made.biography, made.fanart] + made.gallery + [made.genre, made.style, made.mood]) {
            return nil
        }
        return made
    }

    static func album(from data: Data) -> AudioDBAlbum? {
        guard let root = MusicInsightJSON.object(data), let row = MusicInsightJSON.dictionaries(root["album"]).first else { return nil }
        let thumb = MusicInsightJSON.text(row["strAlbumThumb"])
        let gallery = [
            MusicInsightJSON.text(row["strAlbumThumbHQ"]),
            MusicInsightJSON.text(row["strAlbumCDart"]),
            MusicInsightJSON.text(row["strAlbumSpine"]),
        ].filter { !$0.isEmpty && $0 != thumb }
        let made = AudioDBAlbum(
            title: MusicInsightJSON.text(row["strAlbum"]),
            description: MusicInsightJSON.text(row["strDescriptionEN"]),
            thumb: thumb,
            gallery: gallery,
            label: MusicInsightJSON.text(row["strLabel"]),
            year: MusicInsightJSON.text(row["intYearReleased"]),
            genre: MusicInsightJSON.text(row["strGenre"]),
            style: MusicInsightJSON.text(row["strStyle"]),
            mood: MusicInsightJSON.text(row["strMood"])
        )
        if recordEmpty(
            [made.title, made.description, made.thumb] + made.gallery
                + [made.label, made.year, made.genre, made.style, made.mood]
        ) {
            return nil
        }
        return made
    }

    /// Emits packaging art only when album metadata matches `queryAlbum`; artist fanart is always allowed.
    static func images(
        track: AudioDBTrack?,
        artist: AudioDBArtist?,
        album: AudioDBAlbum?,
        queryAlbum: String = ""
    ) -> [MusicInsightImage] {
        var list: [MusicInsightImage] = []
        func append(_ raw: String, role: MusicInsightImageRole, releaseAlbum: String) {
            guard let url = MusicInsightArtwork.httpURL(raw) else { return }
            list.append(MusicInsightImage(
                url: url,
                role: role,
                source: .audioDB,
                releaseAlbum: releaseAlbum
            ))
        }
        let want = queryAlbum.trimmingCharacters(in: .whitespacesAndNewlines)
        let albumOK = want.isEmpty
            || MusicInsightQuery.same(album?.title ?? "", want)
        let trackAlbum = track?.album ?? ""
        let trackOK = want.isEmpty
            || (!trackAlbum.isEmpty && MusicInsightQuery.same(trackAlbum, want))
        let albumBind = album?.title ?? ""
        let trackBind = trackAlbum
        if albumOK {
            if let thumb = album?.thumb, !thumb.isEmpty {
                append(thumb, role: .cover, releaseAlbum: albumBind)
            } else if trackOK, let thumb = track?.thumb, !thumb.isEmpty {
                append(thumb, role: .cover, releaseAlbum: trackBind)
            }
            for raw in album?.gallery ?? [] {
                let lane = raw.lowercased()
                let role: MusicInsightImageRole = if lane.contains("spine") {
                    .spine
                } else if lane.contains("cdart") || lane.contains("cd") {
                    .medium
                } else {
                    .cover
                }
                append(raw, role: role, releaseAlbum: albumBind)
            }
        } else if trackOK, let thumb = track?.thumb, !thumb.isEmpty {
            append(thumb, role: .cover, releaseAlbum: trackBind)
        }
        if let fanart = artist?.fanart, !fanart.isEmpty {
            append(fanart, role: .fanart, releaseAlbum: "")
        }
        for raw in artist?.gallery ?? [] {
            append(raw, role: .fanart, releaseAlbum: "")
        }
        return list
    }

    private static func recordEmpty(_ fields: [String]) -> Bool {
        fields.allSatisfy { $0.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty }
    }
}

struct AudioDBAlbum: Equatable, Sendable {
    var title: String = ""
    var description: String
    var thumb: String
    var gallery: [String] = []
    var label: String
    var year: String
    var genre: String
    var style: String
    var mood: String
}
