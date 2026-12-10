@testable import Quantap
import XCTest

extension MusicInsightTests {}

actor OnDevicePromptBox {
    private(set) var prompts: [String] = []
    func add(_ prompt: String) {
        prompts.append(prompt)
    }
}

actor FetchStub {
    var bodies: [String: MusicInsightHTTP] = [:]
    private(set) var urls: [String] = []
    private(set) var sawMusicBrainzAgent = false

    func set(_ key: String, _ value: MusicInsightHTTP) {
        bodies[key] = value
    }

    func fetch(_ request: URLRequest) -> MusicInsightHTTP {
        let url = request.url?.absoluteString ?? ""
        urls.append(url)
        if url.contains("musicbrainz.org") {
            sawMusicBrainzAgent = request.value(forHTTPHeaderField: "User-Agent")?.contains("Quantap/") == true
        }
        if url.contains("coverartarchive.org") {
            if url.contains("front-1200") { return bodies["cover"] ?? .failed }
            return bodies["archive"] ?? bodies["cover"] ?? .failed
        }
        if url.contains("musicbrainz.org"), url.contains("/release-group/") { return bodies["group"] ?? .failed }
        if url.contains("musicbrainz.org"), url.contains("/work/") { return bodies["work"] ?? .failed }
        // Recording deepen: artist-rels + work-rels + url-rels (Wikipedia + credits).
        // Release-group album Wikipedia still uses plain inc=url-rels (matched above).
        if url.contains("artist-rels+work-rels+url-rels") || url.contains("inc=url-rels") {
            return bodies["lookup"] ?? .failed
        }
        if url.contains("musicbrainz.org") { return bodies["mb"] ?? .failed }
        if url.contains("opensearch") { return bodies["wikisearch"] ?? .failed }
        if url.contains("page/summary") {
            if url.contains("(song)") || url.contains("%28song%29") {
                return bodies["wiki"] ?? .failed
            }
            if bodies["albumwiki"] != nil, url.contains("Echoes_of_Silence") {
                return bodies["albumwiki"] ?? .failed
            }
            return bodies["wiki"] ?? .failed
        }
        if url.contains("album.php") { return bodies["album"] ?? .failed }
        if url.contains("searchtrack.php") { return bodies["track"] ?? .failed }
        if url.contains("search.php") { return bodies["artist"] ?? .failed }
        if url.contains("itunes.apple.com") { return bodies["itunes"] ?? .failed }
        if url.contains("music.apple.com") {
            if url.contains("/song/") { return bodies["song"] ?? .failed }
            return bodies["editorial"] ?? .failed
        }
        if url.contains("api.discogs.com/database/search") { return bodies["discogs-search"] ?? .failed }
        if url.contains("api.discogs.com/releases/") { return bodies["discogs-release"] ?? .failed }
        if url.contains("grokipedia.com") {
            if url.contains("page-preview") { return bodies["grok-page"] ?? .failed }
            if url.contains("full-text-search") { return bodies["grok-search"] ?? .failed }
            return .failed
        }
        return .failed
    }
}

extension MusicInsightTests {
    func testFollowUsesTheCacheAndSkipsARepeatLoad() {
        let request = query
        let ready = MusicInsight(
            artist: request.artist, title: request.title, album: "Trilogy", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "", coverURL: nil, fanartURL: nil, sources: [.itunes]
        )
        let cached = MusicInsightFollow.begin(phase: .idle, query: request, cached: .ready(ready))
        XCTAssertEqual(cached.0, .ready(ready))
        XCTAssertFalse(cached.fetch)
        let missing = MusicInsightFollow.begin(phase: .loading(request), query: request, cached: .unavailable(artist: "A", title: "B"))
        XCTAssertEqual(missing.0, .unavailable(artist: "A", title: "B"))
        XCTAssertFalse(missing.fetch)
        let again = MusicInsightFollow.begin(phase: .loading(request), query: request, cached: nil)
        XCTAssertEqual(again.0, .loading(request))
        XCTAssertFalse(again.fetch)
        let fresh = MusicInsightFollow.begin(phase: .idle, query: request, cached: nil)
        XCTAssertEqual(fresh.0, .loading(request))
        XCTAssertTrue(fresh.fetch)
        let idle = MusicInsightFollow.begin(phase: .ready(ready), query: nil, cached: nil)
        XCTAssertEqual(idle.0, .idle)
        XCTAssertFalse(idle.fetch)
        XCTAssertNil(MusicInsightFollow.apply(load: .ready(ready), query: request, shown: nil))
        XCTAssertNil(MusicInsightFollow.apply(load: .ready(ready), query: request, shown: MusicInsightQuery.Request(artist: "Other", title: "Song")))
        XCTAssertEqual(MusicInsightFollow.apply(load: .ready(ready), query: request, shown: request), .ready(ready))
        XCTAssertEqual(
            MusicInsightFollow.apply(load: .unavailable(artist: "A", title: "B"), query: request, shown: request),
            .unavailable(artist: "A", title: "B")
        )
    }

    func testFollowKeepsArtworkAcrossSameAlbumTrackSwitch() throws {
        let cover = try XCTUnwrap(URL(string: "https://example.com/trilogy-cover.jpg"))
        let frame = MusicInsightImage(url: cover, role: .cover, source: .itunes)
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "High For This", album: "Trilogy")
        let second = MusicInsightQuery.Request(artist: "The Weeknd", title: "House Of Balloons / Glass Table Girls", album: "Trilogy")
        let ready = MusicInsight(
            artist: first.artist, title: first.title, album: first.album, year: "2012", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: cover, fanartURL: nil, images: [frame], sources: [.itunes]
        )
        let kept = MusicInsightFollow.begin(phase: .ready(ready), query: second, cached: nil)
        XCTAssertTrue(kept.fetch, "same-album skip still refreshes track prose")
        guard case .ready(let insight) = kept.0 else {
            return XCTFail("expected keep-until-replace ready, got \(kept.0)")
        }
        XCTAssertEqual(insight.title, second.title)
        XCTAssertEqual(insight.artist, second.artist)
        XCTAssertEqual(insight.coverURL, cover)
        XCTAssertEqual(insight.images, [frame])
        XCTAssertEqual(MusicInsightQuery.releaseKey(first), MusicInsightQuery.releaseKey(second))
        XCTAssertTrue(MusicInsightQuery.sharesRelease(first, second))
    }

    func testFollowClearsArtworkOnAlbumChange() throws {
        let cover = try XCTUnwrap(URL(string: "https://example.com/trilogy-cover.jpg"))
        let frame = MusicInsightImage(url: cover, role: .cover, source: .itunes)
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "High For This", album: "Trilogy")
        let other = MusicInsightQuery.Request(artist: "The Weeknd", title: "Blinding Lights", album: "After Hours")
        let ready = MusicInsight(
            artist: first.artist, title: first.title, album: first.album, year: "2012", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: cover, fanartURL: nil, images: [frame], sources: [.itunes]
        )
        let cleared = MusicInsightFollow.begin(phase: .ready(ready), query: other, cached: nil)
        XCTAssertEqual(cleared.0, .loading(other))
        XCTAssertTrue(cleared.fetch)
        XCTAssertFalse(MusicInsightQuery.sharesRelease(first, other))
    }

    func testFollowDoesNotKeepArtworkWhenAlbumUnknown() throws {
        let cover = try XCTUnwrap(URL(string: "https://example.com/mystery.jpg"))
        let frame = MusicInsightImage(url: cover, role: .cover, source: .itunes)
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "High For This", album: "")
        let second = MusicInsightQuery.Request(artist: "The Weeknd", title: "The Morning", album: "")
        let ready = MusicInsight(
            artist: first.artist, title: first.title, album: "", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: cover, fanartURL: nil, images: [frame], sources: [.itunes]
        )
        let wiped = MusicInsightFollow.begin(phase: .ready(ready), query: second, cached: nil)
        XCTAssertEqual(wiped.0, .loading(second), "empty album must not keep art across tracks")
        XCTAssertTrue(wiped.fetch)
        XCTAssertEqual(MusicInsightQuery.releaseKey(first), "")
        XCTAssertFalse(MusicInsightQuery.sharesRelease(first, second))
    }

    func testApplyKeepsPriorArtWhenNewLoadEmptySameAlbum() throws {
        let cover = try XCTUnwrap(URL(string: "https://example.com/trilogy-cover.jpg"))
        let frame = MusicInsightImage(url: cover, role: .cover, source: .itunes)
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "High For This", album: "Trilogy")
        let second = MusicInsightQuery.Request(artist: "The Weeknd", title: "The Morning", album: "Trilogy")
        let prior = MusicInsight(
            artist: first.artist, title: first.title, album: first.album, year: "2012", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: cover, fanartURL: nil, images: [frame], sources: [.itunes]
        )
        let empty = MusicInsight(
            artist: second.artist, title: second.title, album: second.album, year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: nil, fanartURL: nil, images: [], sources: [.itunes]
        )
        let applied = MusicInsightFollow.apply(
            load: .ready(empty),
            query: second,
            shown: second,
            previous: .ready(MusicInsightFollow.retitled(prior, to: second))
        )
        guard case .ready(let insight) = applied else {
            return XCTFail("expected ready with carried art")
        }
        XCTAssertEqual(insight.title, second.title)
        XCTAssertEqual(insight.coverURL, cover)
        XCTAssertEqual(insight.images, [frame])
    }

    func testWikipediaBackgroundPrefersTheSongPage() throws {
        XCTAssertEqual(
            WikipediaParse.pageTitle(from: "https://en.wikipedia.org/wiki/Come_Together"),
            "Come Together"
        )
        XCTAssertEqual(
            WikipediaParse.summaryURL(title: "AC/DC")?.absoluteString,
            "https://en.wikipedia.org/api/rest_v1/page/summary/AC%2FDC"
        )
        XCTAssertEqual(
            WikipediaParse.pageTitle(from: "https://en.wikipedia.org/wiki/Come_Together_%28Beatles_song%29"),
            "Come Together (Beatles song)"
        )
        XCTAssertNil(WikipediaParse.pageTitle(from: "https://example.com/wiki/Come_Together"))
        XCTAssertNil(WikipediaParse.pageTitle(from: "https://en.wikipedia.org/not-a-page"))
        XCTAssertNil(WikipediaParse.pageTitle(from: ""))
        XCTAssertEqual(
            WikipediaParse.extract(from: Data(#"{"type":"standard","extract":"A Beatles song."}"#.utf8)),
            "A Beatles song."
        )
        XCTAssertEqual(WikipediaParse.extract(from: Data(#"{"type":"disambiguation","extract":"May refer to:"}"#.utf8)), "")
        XCTAssertEqual(WikipediaParse.extract(from: Data("nope".utf8)), "")
        XCTAssertEqual(WikipediaParse.summaryTitle(from: Data(#"{"title":"Abbey Road"}"#.utf8)), "Abbey Road")
        XCTAssertTrue(MusicInsightQuery.same("Abbey Road", "Abbey Road (2019 Mix)"))
        XCTAssertFalse(MusicInsightQuery.same("1962–1966", "Abbey Road"))
        XCTAssertEqual(
            WikipediaParse.searchTitle(from: Data(#"["q",["Come Together"],[""],["https://en.wikipedia.org/wiki/Come_Together"]]"#.utf8)),
            "Come Together"
        )
        XCTAssertEqual(WikipediaParse.searchTitle(from: Data("[]".utf8)), "")
        XCTAssertEqual(WikipediaParse.searchTitle(from: Data()), "")
        XCTAssertNil(WikipediaParse.summaryURL(title: " "))
        XCTAssertEqual(WikipediaParse.summaryURL(title: "Come Together")?.path, "/api/rest_v1/page/summary/Come_Together")
        XCTAssertNil(MusicInsightEndpoint.musicBrainzLookup(id: "not-an-id", userAgent: "Q"))
        let recordingLookup = MusicInsightEndpoint.musicBrainzLookup(id: "cc197bad-dc9c-440d-a5b5-d52ba2e14234", userAgent: "Q")
        XCTAssertNotNil(recordingLookup)
        XCTAssertTrue(recordingLookup?.url?.absoluteString.contains("inc=artist-rels+work-rels+url-rels") == true)
        // Combined include must keep Wikipedia url-rels; bare "inc=url-rels" is not a substring.
        XCTAssertTrue(recordingLookup?.url?.absoluteString.contains("url-rels") == true)
        XCTAssertTrue(recordingLookup?.url?.absoluteString.contains("artist-rels") == true)
        XCTAssertTrue(recordingLookup?.url?.absoluteString.contains("work-rels") == true)
        XCTAssertFalse(
            recordingLookup?.url?.absoluteString.contains("inc=url-rels") == true,
            "artist-rels prefix means substring inc=url-rels no longer matches"
        )
        XCTAssertNil(MusicInsightEndpoint.musicBrainzWork(id: "nope", userAgent: "Q"))
        XCTAssertTrue(
            MusicInsightEndpoint.musicBrainzWork(
                id: "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee",
                userAgent: "Q"
            )?.url?.absoluteString.contains("/work/aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee") == true
        )
        let lookup = Data(#"""
        {"relations":[{"type":"other","url":{"resource":"https://example.com"}},{"type":"wikipedia","url":{"resource":"https://en.wikipedia.org/wiki/Come_Together"}}]}
        """#.utf8)
        XCTAssertEqual(MusicBrainzParse.wikipediaTitle(from: lookup), "Come Together")
        XCTAssertEqual(MusicBrainzParse.wikipediaTitle(from: Data()), "")

        let recording = MusicBrainzHit.make(id: "cc197bad-dc9c-440d-a5b5-d52ba2e14234", title: query.title, artist: query.artist, album: "Abbey Road", date: "1969", disambiguation: "2019 mix")
        guard case .ready(let insight) = MusicInsightMerge.make(query: query, track: AudioDBTrack(albumID: "", album: "", description: "Short note.", thumb: ""), recording: recording, background: "Written by Lennon.") else {
            return XCTFail("background is a body")
        }
        XCTAssertEqual(insight.background, "Written by Lennon.")
        XCTAssertEqual(insight.backgroundSource, .wikipedia)
        XCTAssertEqual(insight.disambiguation, "2019 mix")
        XCTAssertEqual(insight.albumNotes, "")
        XCTAssertEqual(insight.sources, [.audioDB, .musicBrainz, .wikipedia])

        guard case .ready(let grok) = MusicInsightMerge.make(query: query, track: AudioDBTrack(albumID: "", album: "", description: "Short note.", thumb: ""), recording: recording, background: "Written by Lennon.", grokipedia: "A piano ballad.") else {
            return XCTFail("grokipedia lead is a body")
        }
        XCTAssertEqual(grok.background, "A piano ballad.")
        XCTAssertEqual(grok.backgroundSource, .grokipedia)
        XCTAssertEqual(grok.sources, [.audioDB, .musicBrainz, .grokipedia, .wikipedia])

        guard case .ready(let blankGrok) = MusicInsightMerge.make(query: query, track: AudioDBTrack(albumID: "", album: "", description: "Short note.", thumb: ""), recording: recording, background: "Written by Lennon.", grokipedia: "  ") else {
            return XCTFail("blank grokipedia falls through")
        }
        XCTAssertEqual(blankGrok.background, "Written by Lennon.")
        XCTAssertEqual(blankGrok.backgroundSource, .wikipedia)
        XCTAssertEqual(blankGrok.sources, [.audioDB, .musicBrainz, .wikipedia])

        guard case .ready(let note) = MusicInsightMerge.make(query: query, track: AudioDBTrack(albumID: "", album: "", description: "Short note.", thumb: ""), background: "  ") else {
            return XCTFail("track note fills in")
        }
        XCTAssertEqual(note.background, "Short note.")
        XCTAssertEqual(note.backgroundSource, .audioDB)
        XCTAssertEqual(note.sources, [.audioDB])

        guard case .ready(let empty) = try MusicInsightMerge.insight(
            query: query, itunes: nil,
            track: AudioDBTrack(albumID: "", album: "", description: "  ", thumb: ""),
            artist: nil, album: nil, recording: nil,
            archiveCover: XCTUnwrap(URL(string: "https://coverartarchive.org/front.jpg")),
            background: ""
        ) else {
            return XCTFail("archive cover keeps insight ready without background prose")
        }
        XCTAssertEqual(empty.background, "")
        XCTAssertNil(empty.backgroundSource)
    }

    func testClientUsesTheWikipediaPageLinkedFromTheRecording() async {
        let stub = FetchStub()
        let id = "cc197bad-dc9c-440d-a5b5-d52ba2e14234"
        await stub.set("itunes", http(#"{"results":[]}"#))
        await stub.set("mb", http(#"""
        {"recordings":[{"id":"\#(id)","title":"Echoes of Silence","disambiguation":"2011 mixtape","artist-credit":[{"name":"The Weeknd"}]}]}
        """#))
        await stub.set("lookup", http(#"""
        {"relations":[{"type":"wikipedia","url":{"resource":"https://en.wikipedia.org/wiki/Echoes_of_Silence"}}]}
        """#))
        await stub.set("wiki", http(#"{"type":"standard","extract":"The debut mixtape by the Weeknd."}"#))
        let load = await MusicInsightClient.load(query, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await stub.fetch($0) })
        guard case .ready(let insight) = load else { return XCTFail("\(load)") }
        XCTAssertEqual(insight.background, "The debut mixtape by the Weeknd.")
        XCTAssertEqual(insight.disambiguation, "2011 mixtape")
        XCTAssertTrue(insight.sources.contains(.wikipedia))
        let urls = await stub.urls
        // Recording deepen keeps Wikipedia url-rels inside the combined include
        // (substring "inc=url-rels" alone no longer matches artist-rels+work-rels+url-rels).
        XCTAssertTrue(urls.contains {
            $0.contains("/recording/") && $0.contains("inc=artist-rels+work-rels+url-rels")
        })
        XCTAssertTrue(urls.contains { $0.contains("/recording/") && $0.contains("url-rels") })
        XCTAssertFalse(urls.contains { $0.contains("opensearch") })
    }

    @MainActor
    func testTrackInsightModelPreservesPriorReleaseArtAndClientRespectsCancellation() async throws {
        MusicInsightMemory.reset()
        defer { MusicInsightMemory.reset() }
        let cover = try XCTUnwrap(URL(string: "https://example.com/trilogy-cover.jpg"))
        let frame = MusicInsightImage(url: cover, role: .cover, source: .itunes)
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "High For This", album: "Trilogy")
        let second = MusicInsightQuery.Request(artist: "The Weeknd", title: "The Morning", album: "Trilogy")
        let seeded = MusicInsight(
            artist: first.artist, title: first.title, album: first.album, year: "2012", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: cover, fanartURL: nil, images: [frame], sources: [.itunes]
        )
        MusicInsightMemory.insert(.ready(seeded), key: MusicInsightQuery.cacheKey(first))

        let emptyTrackStub = FetchStub()
        await emptyTrackStub.set(
            "track",
            http(#"{"track":[{"strTrack":"The Morning","strAlbum":"Trilogy","strDescriptionEN":"Second song."}]}"#)
        )
        let model = TrackInsightModel()
        model.httpFetch = { await emptyTrackStub.fetch($0) }
        model.noteAvailabilityOverride = false
        model.follow(artist: first.artist, title: first.title, cardLine: "", album: first.album)
        guard case .ready(let initial) = model.phase else { return XCTFail("expected seeded ready") }
        XCTAssertEqual(initial.coverURL, cover)

        // Second track starts with empty album tag (entering .loading), then AudioDB resolves album="Trilogy" without art.
        model.follow(artist: second.artist, title: second.title, cardLine: "", album: "")
        let deadline = Date().addingTimeInterval(2)
        while Date() < deadline {
            if case .ready(let candidate) = model.phase, candidate.title == second.title { break }
            try await Task.sleep(nanoseconds: 5_000_000)
        }
        guard case .ready(let carried) = model.phase else { return XCTFail("expected ready after second track") }
        XCTAssertEqual(carried.title, second.title)
        XCTAssertEqual(carried.coverURL, cover, "priorPhase preserved across .loading carries release artwork")

        // Third track on the same explicit album warms next.0 to .ready immediately and keeps cover after load.
        let third = MusicInsightQuery.Request(artist: "The Weeknd", title: "Wicked Games", album: "Trilogy")
        await emptyTrackStub.set(
            "track",
            http(#"{"track":[{"strTrack":"Wicked Games","strAlbum":"Trilogy","strDescriptionEN":"Third song."}]}"#)
        )
        model.follow(artist: third.artist, title: third.title, cardLine: "", album: third.album)
        let thirdDeadline = Date().addingTimeInterval(2)
        while Date() < thirdDeadline {
            if case .ready(let candidate) = model.phase, candidate.background == "Third song." { break }
            try await Task.sleep(nanoseconds: 5_000_000)
        }
        guard case .ready(let thirdReady) = model.phase else { return XCTFail("expected ready after third track") }
        XCTAssertEqual(thirdReady.coverURL, cover)

        // Pre-cancelled Task must exit MusicInsightClient.load without issuing HTTP requests.
        let cancelledStub = FetchStub()
        let cancelledTask = Task { () -> MusicInsightLoad in
            withUnsafeCurrentTask { $0?.cancel() }
            return await MusicInsightClient.load(
                MusicInsightQuery.Request(artist: "A", title: "B", album: "C"),
                country: "US",
                userAgent: "Quantap/1",
                fetch: { await cancelledStub.fetch($0) }
            )
        }
        let cancelledLoad = await cancelledTask.value
        let cancelledURLs = await cancelledStub.urls
        XCTAssertEqual(cancelledLoad, .transport(artist: "A", title: "B"))
        XCTAssertTrue(cancelledURLs.isEmpty)
    }
}
