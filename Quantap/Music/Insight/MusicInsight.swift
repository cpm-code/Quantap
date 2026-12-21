import Foundation

enum MusicInsightCText {
    static func flag(_ value: Bool) -> Int32 {
        value ? 1 : 0
    }

    static func fill(_ cap: Int, _ body: (UnsafeMutablePointer<CChar>, Int32) -> Void) -> String {
        QuantapCString.fill(max(cap, 1), body)
    }
}

struct MusicInsight: Equatable, Sendable {
    var artist: String
    var title: String
    var album: String
    var year: String
    var label: String
    var genre: String
    var style: String
    var mood: String
    var position: String
    var biography: String
    var albumNotes: String
    /// Song prose precedence: Grokipedia lead, else Wikipedia extract, else track note.
    var background: String = ""
    var backgroundSource: MusicInsightSource?
    var editorialNotes: String = ""
    var trackEditorial: String = ""
    var disambiguation: String = ""
    var creditLines: [MusicInsightCreditLine] = []
    var coverURL: URL?
    var fanartURL: URL?
    var images: [MusicInsightImage] = []
    var sources: [MusicInsightSource]

    var metaLine: String {
        [year, label, genre].filter { !$0.isEmpty }.joined(separator: " · ")
    }

    var hasBody: Bool {
        coverURL != nil || fanartURL != nil || !images.isEmpty || !album.isEmpty || !year.isEmpty || !label.isEmpty
            || !genre.isEmpty || !style.isEmpty || !mood.isEmpty || !position.isEmpty
            || !biography.isEmpty || !albumNotes.isEmpty || !background.isEmpty || !editorialNotes.isEmpty
            || !trackEditorial.isEmpty || !disambiguation.isEmpty
            || !creditLines.isEmpty
    }

    var creditsText: String {
        MusicInsightCreditsChrome.text(creditLines)
    }
}

enum MusicInsightSource: String, CaseIterable, Equatable, Sendable {
    case itunes = "Apple Music catalog"
    case audioDB = "TheAudioDB"
    case musicBrainz = "MusicBrainz"
    case grokipedia = "Grokipedia"
    case wikipedia = "Wikipedia"
    case onDevice = "Apple Intelligence"
    case deezer = "Deezer"
}

enum MusicInsightLoad: Equatable, Sendable {
    case ready(MusicInsight)
    case unavailable(artist: String, title: String)
    /// Status 0 or empty body; not cached as a completed miss.
    case transport(artist: String, title: String)
}

enum MusicInsightPhase: Equatable, Sendable {
    case idle
    case loading(MusicInsightQuery.Request)
    case ready(MusicInsight)
    case unavailable(artist: String, title: String)
}

struct ITunesSong: Equatable, Sendable {
    var artist: String
    var title: String
    var album: String
    var genre: String
    var releaseDate: String
    var trackNumber: Int
    var trackCount: Int
    var artwork: String
    var collectionID: Int = 0
    var trackID: Int = 0
    var durationMs: Int = 0
}

struct AudioDBArtist: Equatable, Sendable {
    var biography: String
    var fanart: String
    var gallery: [String] = []
    var genre: String
    var style: String
    var mood: String
}

struct AudioDBTrack: Equatable, Sendable {
    var albumID: String
    var album: String
    var description: String
    var thumb: String
}

enum MusicInsightJSON {
    static func object(_ data: Data) -> [String: Any]? {
        guard !data.isEmpty, let raw = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return nil }
        return raw
    }

    static func dictionaries(_ value: Any?) -> [[String: Any]] {
        guard let list = value as? [Any] else { return [] }
        return list.compactMap { $0 as? [String: Any] }
    }

    static func text(_ value: Any?) -> String {
        switch value {
        case let string as String:
            let trimmed = string.trimmingCharacters(in: .whitespacesAndNewlines)
            if trimmed.isEmpty || trimmed.caseInsensitiveCompare("null") == .orderedSame { return "" }
            return trimmed
        case let number as NSNumber:
            return number.stringValue
        default:
            return ""
        }
    }

    static func whole(_ value: Any?) -> Int {
        switch value {
        case let number as NSNumber:
            return number.intValue
        case let string as String:
            let t = string.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !t.isEmpty, let v = Int(t), abs(v) <= 2_000_000_000 else { return 0 }
            return v
        default:
            return 0
        }
    }
}

enum MusicInsightLoadDoor {
    static func primaryURLsReady(hasItunes: Bool, hasTrack: Bool, hasArtist: Bool) -> Bool {
        hasItunes && hasTrack && hasArtist
    }

    static func useAppleCredits(hasItunesSong: Bool) -> Bool {
        hasItunesSong
    }

    static func useBrainzCredits(notesIdentitySolid: Bool) -> Bool {
        notesIdentitySolid
    }

    static func wikipediaAlbumMayFetchMB(albumNameEmpty: Bool, hasReleaseGroupURL: Bool) -> Bool {
        albumNameEmpty && hasReleaseGroupURL
    }

    static func wikipediaAlbumAcceptsSummary(albumsSame: Bool) -> Bool {
        albumsSame
    }

    static func archiveMayProbeFront(needFrontProbe: Bool, listingEmpty: Bool) -> Bool {
        needFrontProbe && listingEmpty
    }

    static func fetchCarriesSecret(hasAuthHeader: Bool, hasApiKeyQuery: Bool) -> Bool {
        hasAuthHeader || hasApiKeyQuery
    }

    static func cachesCompletedMiss(_ responses: [MusicInsightHTTP]) -> Bool {
        guard !responses.isEmpty else { return false }
        return responses.allSatisfy { $0.status != 0 && !$0.body.isEmpty }
    }

    static func persists(_ load: MusicInsightLoad) -> Bool {
        switch load {
        case .transport:
            false
        case .ready, .unavailable:
            true
        }
    }
}

enum MusicInsightURLFetch {
    static let queue = DispatchQueue(label: "com.quantap.insight.fetch", attributes: .concurrent)

    struct Wire: Equatable, Sendable {
        var isPost: Bool
        var headers: String
    }

    static func wire(_ request: URLRequest) -> Wire {
        var lines = ""
        if let headers = request.allHTTPHeaderFields {
            for key in headers.keys.sorted() {
                lines += "\(key): \(headers[key] ?? "")\r\n"
            }
        }
        return Wire(isPost: request.httpMethod?.uppercased() == "POST", headers: lines)
    }

    static func carriesSecret(_ request: URLRequest) -> Bool {
        let hasAuth = request.value(forHTTPHeaderField: "Authorization") != nil
        let items = request.url.flatMap { URLComponents(url: $0, resolvingAgainstBaseURL: false)?.queryItems } ?? []
        let hasKey = items.contains { $0.name.lowercased() == "api_key" }
        return MusicInsightLoadDoor.fetchCarriesSecret(hasAuthHeader: hasAuth, hasApiKeyQuery: hasKey)
    }

    static func data(for request: URLRequest) async -> MusicInsightHTTP {
        if Task.isCancelled { return .failed }
        guard let url = request.url else { return .failed }
        var made = request
        made.timeoutInterval = TrackNoteTimeout.interval(request.timeoutInterval)
        let wire = wire(made)
        let maxBytes = 8_000_000
        let headers = wire.headers.isEmpty ? nil : wire.headers
        let noRedirect = carriesSecret(made)
        let result: HTTPFetchDoor.Result = if wire.isPost {
            await HTTPFetchDoor.post(
                url: url,
                headers: headers,
                body: made.httpBody ?? Data(),
                timeout: made.timeoutInterval,
                maxBytes: maxBytes,
                noRedirect: noRedirect,
                queue: queue
            )
        } else {
            await HTTPFetchDoor.get(
                url: url,
                headers: headers,
                timeout: made.timeoutInterval,
                maxBytes: maxBytes,
                noRedirect: noRedirect,
                queue: queue
            )
        }
        if result.status > 0 {
            return MusicInsightHTTP(status: result.status, body: result.body)
        }
        return .failed
    }
}
