import Foundation

enum MusicInsightEndpoint {
    static let audioDBKey = "123"

    private static func trimASCII(_ raw: String) -> String {
        raw.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    static func normalizedCountryCode(_ raw: String) -> String {
        countryCode(raw)
    }

    private static func countryCode(_ raw: String) -> String {
        let t = trimASCII(raw).uppercased()
        let bytes = Array(t.utf8)
        guard bytes.count == 2,
              bytes.allSatisfy({ ($0 >= 0x41 && $0 <= 0x5A) || ($0 >= 0x61 && $0 <= 0x7A) }) else {
            return "US"
        }
        return t
    }

    private static func pct(_ raw: String) -> String {
        var out = ""
        out.reserveCapacity(raw.utf8.count * 3)
        for byte in raw.utf8 {
            let isUnreserved = (byte >= 0x30 && byte <= 0x39)
                || (byte >= 0x41 && byte <= 0x5A)
                || (byte >= 0x61 && byte <= 0x7A)
                || byte == 0x2D || byte == 0x2E || byte == 0x5F || byte == 0x7E
            if isUnreserved {
                out.append(Character(UnicodeScalar(byte)))
            } else {
                out.append(String(format: "%%%02X", byte))
            }
        }
        return out
    }

    private static func q(_ key: String, _ value: String, first: Bool) -> String {
        "\(first ? "?" : "&")\(key)=\(pct(value))"
    }

    static func itunesSearch(_ query: MusicInsightQuery.Request, country: String) -> URL? {
        let term = "\(trimASCII(query.artist)) \(trimASCII(query.lookupTitle))"
        let url = "https://itunes.apple.com/search"
            + q("term", term, first: true)
            + q("entity", "song", first: false)
            + q("media", "music", first: false)
            + q("limit", "25", first: false)
            + q("country", countryCode(country), first: false)
        return URL(string: url)
    }

    static func itunesAlbumSearch(_ query: MusicInsightQuery.Request, country: String) -> URL? {
        let rawAlbum = trimASCII(query.album)
        guard !rawAlbum.isEmpty || !query.lookupAlbum.isEmpty else { return nil }
        let titlePart = trimASCII(query.title).isEmpty ? query.lookupTitle : trimASCII(query.title)
        let albumPart = rawAlbum.isEmpty ? query.lookupAlbum : rawAlbum
        let term = "\(trimASCII(query.artist)) \(titlePart) \(albumPart)"
        let url = "https://itunes.apple.com/search"
            + q("term", term, first: true)
            + q("entity", "song", first: false)
            + q("media", "music", first: false)
            + q("limit", "15", first: false)
            + q("country", countryCode(country), first: false)
        return URL(string: url)
    }

    static func itunesAlbumLookup(collectionID: Int, country: String) -> URL? {
        guard AppleMusicEditorialParse.acceptsCollectionID(collectionID) else { return nil }
        let url = "https://itunes.apple.com/lookup"
            + q("id", String(collectionID), first: true)
            + q("entity", "song", first: false)
            + q("country", countryCode(country), first: false)
        return URL(string: url)
    }

    static func appleMusicAlbum(collectionID: Int, country: String) -> URL? {
        guard AppleMusicEditorialParse.acceptsCollectionID(collectionID) else { return nil }
        let code = countryCode(country).lowercased()
        return URL(string: "https://music.apple.com/\(code)/album/\(collectionID)")
    }

    static func appleMusicAlbumRequest(collectionID: Int, country: String, userAgent: String) -> URLRequest? {
        guard let url = appleMusicAlbum(collectionID: collectionID, country: country) else { return nil }
        return identified(url, userAgent: userAgent)
    }

    static func appleMusicSong(trackID: Int, country: String) -> URL? {
        guard AppleMusicEditorialParse.acceptsTrackID(trackID) else { return nil }
        let code = countryCode(country).lowercased()
        return URL(string: "https://music.apple.com/\(code)/song/\(trackID)")
    }

    static func appleMusicSongRequest(trackID: Int, country: String, userAgent: String) -> URLRequest? {
        guard let url = appleMusicSong(trackID: trackID, country: country) else { return nil }
        return identified(url, userAgent: userAgent)
    }

    static func audioDBTrack(_ query: MusicInsightQuery.Request) -> URL? {
        let url = "https://www.theaudiodb.com/api/v1/json/\(audioDBKey)/searchtrack.php"
            + q("s", trimASCII(query.artist), first: true)
            + q("t", trimASCII(query.lookupTitle), first: false)
        return URL(string: url)
    }

    static func audioDBArtist(_ query: MusicInsightQuery.Request) -> URL? {
        let url = "https://www.theaudiodb.com/api/v1/json/\(audioDBKey)/search.php"
            + q("s", trimASCII(query.artist), first: true)
        return URL(string: url)
    }

    static func audioDBAlbum(id: String) -> URL? {
        let trimmed = trimASCII(id)
        guard !trimmed.isEmpty, trimmed.utf8.allSatisfy({ $0 >= 0x30 && $0 <= 0x39 }) else { return nil }
        return URL(string: "https://www.theaudiodb.com/api/v1/json/\(audioDBKey)/album.php" + q("m", trimmed, first: true))
    }

    static func musicBrainz(_ query: MusicInsightQuery.Request) -> URL? {
        var lucene = "recording:\(luceneQuoted(query.lookupTitle)) AND artist:\(luceneQuoted(query.artist))"
        let album = trimASCII(query.lookupAlbum)
        if !album.isEmpty {
            lucene += " AND release:\(luceneQuoted(album))"
        }
        let url = "https://musicbrainz.org/ws/2/recording/"
            + q("query", lucene, first: true)
            + q("fmt", "json", first: false)
            + q("limit", "10", first: false)
        return URL(string: url)
    }

    static func musicBrainzRequest(_ query: MusicInsightQuery.Request, userAgent: String) -> URLRequest? {
        guard let url = musicBrainz(query) else { return nil }
        return identified(url, userAgent: userAgent)
    }

    static func musicBrainzLookup(id: String, userAgent: String) -> URLRequest? {
        let trimmed = trimASCII(id).lowercased()
        guard MusicInsightArtwork.isReleaseGroupID(trimmed),
              let url = URL(string: "https://musicbrainz.org/ws/2/recording/\(trimmed)?inc=artist-rels+work-rels+url-rels&fmt=json") else {
            return nil
        }
        return identified(url, userAgent: userAgent)
    }

    static func musicBrainzWork(id: String, userAgent: String) -> URLRequest? {
        let trimmed = trimASCII(id).lowercased()
        guard MusicInsightArtwork.isReleaseGroupID(trimmed),
              let url = URL(string: "https://musicbrainz.org/ws/2/work/\(trimmed)?inc=artist-rels&fmt=json") else {
            return nil
        }
        return identified(url, userAgent: userAgent)
    }

    static func musicBrainzReleaseGroup(id: String, userAgent: String) -> URLRequest? {
        let trimmed = trimASCII(id).lowercased()
        guard MusicInsightArtwork.isReleaseGroupID(trimmed),
              let url = URL(string: "https://musicbrainz.org/ws/2/release-group/\(trimmed)?inc=url-rels&fmt=json") else {
            return nil
        }
        return identified(url, userAgent: userAgent)
    }

    static func grokipediaSearch(_ query: MusicInsightQuery.Request, userAgent: String) -> URLRequest? {
        let term = trimASCII("\(trimASCII(query.artist)) \(trimASCII(query.lookupTitle))")
        guard !term.isEmpty else { return nil }
        let urlString = "https://grokipedia.com/api/full-text-search"
            + q("query", term, first: true)
            + q("limit", "5", first: false)
            + q("offset", "0", first: false)
        return URL(string: urlString).map { identified($0, userAgent: userAgent) }
    }

    /// `(` and `)` stay percent-encoded. `URLQueryItem` leaves them raw, and a raw parenthesis returns `found: false`.
    static func grokipediaPage(slug: String, userAgent: String) -> URLRequest? {
        let trimmed = trimASCII(slug)
        guard !trimmed.isEmpty else { return nil }
        var encoded = ""
        for byte in trimmed.utf8 {
            let keep = (byte >= 0x30 && byte <= 0x39)
                || (byte >= 0x41 && byte <= 0x5A)
                || (byte >= 0x61 && byte <= 0x7A)
                || byte == 0x2D || byte == 0x2E || byte == 0x5F || byte == 0x7E
                || byte == 0x21 || byte == 0x2A || byte == 0x27
            if keep {
                encoded.append(Character(UnicodeScalar(byte)))
            } else {
                encoded.append(String(format: "%%%02X", byte))
            }
        }
        guard !encoded.isEmpty,
              let url = URL(string: "https://grokipedia.com/api/page-preview?slug=\(encoded)") else {
            return nil
        }
        return identified(url, userAgent: userAgent)
    }

    static func wikipediaSearch(_ query: MusicInsightQuery.Request, userAgent: String) -> URLRequest? {
        wikipediaSearch(term: "\(query.artist) \(query.lookupTitle)", userAgent: userAgent)
    }

    static func wikipediaSearch(term: String, userAgent: String) -> URLRequest? {
        let trimmed = trimASCII(term)
        guard !trimmed.isEmpty else { return nil }
        let urlString = "https://en.wikipedia.org/w/api.php"
            + q("action", "opensearch", first: true)
            + q("search", trimmed, first: false)
            + q("limit", "1", first: false)
            + q("namespace", "0", first: false)
            + q("format", "json", first: false)
        return URL(string: urlString).map { identified($0, userAgent: userAgent) }
    }

    static func wikipediaSummaryURL(title: String) -> URL? {
        let trimmed = trimASCII(title)
        guard !trimmed.isEmpty else { return nil }
        let slug = trimmed.replacingOccurrences(of: " ", with: "_")
        let encoded = pct(slug)
        guard !encoded.isEmpty else { return nil }
        return URL(string: "https://en.wikipedia.org/api/rest_v1/page/summary/\(encoded)")
    }

    static func wikipediaSummary(title: String, userAgent: String) -> URLRequest? {
        guard let url = wikipediaSummaryURL(title: title) else { return nil }
        return identified(url, userAgent: userAgent)
    }

    static func identified(_ url: URL, userAgent: String) -> URLRequest {
        var request = URLRequest(url: url)
        request.setValue(userAgent, forHTTPHeaderField: "User-Agent")
        request.setValue("application/json", forHTTPHeaderField: "Accept")
        return request
    }

    static func luceneQuoted(_ raw: String) -> String {
        var escaped = ""
        escaped.reserveCapacity(raw.count + 4)
        for ch in raw {
            if ch == "\\" || ch == "\"" { escaped.append("\\") }
            escaped.append(ch)
        }
        return "\"\(escaped)\""
    }
}

enum MusicCardCoverSource: String, CaseIterable, Equatable, Sendable {
    case itunes
    case musicBrainzArchive
    case deezer
    case audioDB
    case wikipedia
}

enum MusicInsightCoverLookup: Equatable, Sendable {
    case found(URL)
    case missing
    case failed
}

enum MusicInsightCoverSongLookup: Equatable, Sendable {
    case found(ITunesSong)
    case missing
    case failed
}

struct MusicInsightHTTP: Equatable, Sendable {
    var status: Int
    var body: Data
    var retryAfter: String?

    static let failed = MusicInsightHTTP(status: 0, body: Data())

    var ok: Data? {
        guard (200...299).contains(status), !body.isEmpty else { return nil }
        return body
    }
}

extension MusicInsightEndpoint {
    static func deezerAlbumSearch(artist: String, album: String, userAgent: String) -> URLRequest? {
        let a = trimASCII(artist)
        let al = trimASCII(album)
        guard !a.isEmpty, !al.isEmpty else { return nil }
        let urlString = "https://api.deezer.com/search/album"
            + q("q", "artist:\"\(a)\" album:\"\(al)\"", first: true)
            + q("limit", "5", first: false)
        return URL(string: urlString).map { identified($0, userAgent: userAgent) }
    }
}
