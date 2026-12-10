@testable import Quantap
import XCTest

extension MusicInsightTests {
    func testMergeKeepsTheCatalogAlbumAndFillsTheGaps() throws {
        let song = ITunesSong(
            artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy", genre: "R&B/Soul",
            releaseDate: "2012-11-13T08:00:00Z", trackNumber: 7, trackCount: 30,
            artwork: "https://example.com/100x100bb.jpg"
        )
        let track = AudioDBTrack(albumID: "1", album: "Echoes of Silence", description: "Track note.", thumb: "")
        let artist = AudioDBArtist(biography: "A singer.", fanart: "https://example.com/f.jpg", genre: "Pop", style: "Alt", mood: "Dark")
        let album = AudioDBAlbum(description: "Mixtape.", thumb: "http://example.com/a.jpg", label: "Republic", year: "2011", genre: "R&B", style: "Urban", mood: "Night")
        let recording = MusicBrainzHit(title: query.title, artist: query.artist, album: "Echoes of Silence", date: "2011", label: "XO", releaseGroupID: "cc197bad-dc9c-440d-a5b5-d52ba2e14234")
        let archive = try XCTUnwrap(URL(string: "https://coverartarchive.org/front.jpg"))
        guard case .ready(let insight) = MusicInsightMerge.make(query: query, itunes: song, track: track, artist: artist, album: album, recording: recording, archiveCover: archive) else {
            return XCTFail("expected a ready insight")
        }
        XCTAssertEqual(insight.album, "Trilogy")
        XCTAssertEqual(insight.year, "2012")
        XCTAssertEqual(insight.label, "XO")
        XCTAssertEqual(insight.genre, "R&B/Soul")
        XCTAssertEqual(insight.style, "Urban")
        XCTAssertEqual(insight.mood, "Night")
        XCTAssertEqual(insight.position, "7 of 30")
        XCTAssertEqual(insight.biography, "A singer.")
        XCTAssertEqual(insight.albumNotes, "Mixtape.")
        XCTAssertEqual(insight.coverURL?.absoluteString, "https://example.com/1000x1000bb.jpg")
        XCTAssertEqual(insight.fanartURL, URL(string: "https://example.com/f.jpg"))
        XCTAssertEqual(insight.images.first?.source, .itunes)
        XCTAssertTrue(insight.images.contains { $0.role == .fanart })
        XCTAssertEqual(insight.metaLine, "2012 · XO · R&B/Soul")
        XCTAssertEqual(insight.sources, [.itunes, .audioDB, .musicBrainz])
        XCTAssertTrue(insight.hasBody)

        guard case .ready(let archiveOnly) = MusicInsightMerge.make(query: query, recording: recording, archiveCover: archive) else {
            return XCTFail("archive cover is enough")
        }
        XCTAssertEqual(archiveOnly.coverURL, archive)
        XCTAssertEqual(archiveOnly.album, "Echoes of Silence")
        XCTAssertEqual(archiveOnly.sources, [.musicBrainz])

        XCTAssertEqual(
            MusicInsightMerge.insight(query: query, itunes: nil, track: nil, artist: nil, album: nil, recording: nil, archiveCover: nil),
            .unavailable(artist: query.artist, title: query.title)
        )
    }

    func testPositionYearAndSourceListsCoverTheEdges() {
        XCTAssertEqual(MusicInsightMerge.position(number: 0, count: 10), "")
        XCTAssertEqual(MusicInsightMerge.position(number: -1, count: 4), "")
        XCTAssertEqual(MusicInsightMerge.position(number: 3, count: 0), "3")
        XCTAssertEqual(MusicInsightMerge.position(number: 3, count: -2), "3")
        XCTAssertEqual(MusicInsightMerge.year(from: nil), "")
        XCTAssertEqual(MusicInsightMerge.year(from: "201"), "")
        XCTAssertEqual(MusicInsightMerge.year(from: "nope"), "")
        XCTAssertEqual(MusicInsightMerge.year(from: "0999-01-01"), "")
        XCTAssertEqual(MusicInsightMerge.year(from: "2011"), "2011")
        XCTAssertEqual(MusicInsightMerge.firstText(nil, "  ", "Label"), "Label")
        XCTAssertEqual(MusicInsightMerge.firstText(nil, nil), "")
        XCTAssertEqual(MusicInsightMerge.firstYear(nil, "bad", "1999-01"), "1999")
        XCTAssertEqual(MusicInsightMerge.sources(itunes: nil, track: nil, artist: nil, album: nil, recording: nil), [])
        let song = ITunesSong(artist: "A", title: "B", album: "", genre: "", releaseDate: "", trackNumber: 0, trackCount: 0, artwork: "")
        XCTAssertEqual(MusicInsightMerge.sources(itunes: song, track: AudioDBTrack(albumID: "", album: "", description: "", thumb: ""), artist: nil, album: nil, recording: nil), [.itunes, .audioDB])
        for source in MusicInsightSource.allCases {
            XCTAssertFalse(source.rawValue.isEmpty)
        }
    }

    func testEndpointsEscapeTheQueryAndRejectABadAlbumID() {
        let url = MusicInsightEndpoint.itunesSearch(query, country: "gb")
        XCTAssertEqual(url?.host, "itunes.apple.com")
        XCTAssertTrue(url?.query?.contains("country=GB") == true)
        XCTAssertTrue(MusicInsightEndpoint.itunesSearch(query, country: "USA")?.query?.contains("country=US") == true)
        XCTAssertTrue(MusicInsightEndpoint.itunesSearch(query, country: "1")?.query?.contains("country=US") == true)
        let track = MusicInsightEndpoint.audioDBTrack(MusicInsightQuery.Request(artist: "A B", title: "C&D"))
        XCTAssertTrue(track?.absoluteString.contains("/json/123/searchtrack.php") == true)
        XCTAssertNotNil(MusicInsightEndpoint.audioDBArtist(query))
        XCTAssertEqual(MusicInsightEndpoint.audioDBAlbum(id: "2115888")?.query, "m=2115888")
        XCTAssertNil(MusicInsightEndpoint.audioDBAlbum(id: " "))
        XCTAssertNil(MusicInsightEndpoint.audioDBAlbum(id: "12a"))
        let brain = MusicInsightEndpoint.musicBrainzRequest(
            MusicInsightQuery.Request(artist: "A \"B\"", title: "C\\D"),
            userAgent: "Quantap/0 (com.quantap.app)"
        )
        XCTAssertEqual(brain?.value(forHTTPHeaderField: "User-Agent"), "Quantap/0 (com.quantap.app)")
        XCTAssertEqual(brain?.value(forHTTPHeaderField: "Accept"), "application/json")
        let queryText = URLComponents(url: brain?.url ?? URL(fileURLWithPath: "/"), resolvingAgainstBaseURL: false)?
            .queryItems?.first { $0.name == "query" }?.value ?? ""
        XCTAssertTrue(queryText.contains("recording:\"C\\\\D\""), queryText)
        XCTAssertTrue(queryText.contains("artist:\"A \\\"B\\\"\""), queryText)
        XCTAssertEqual(MusicInsightEndpoint.luceneQuoted("a\"b\\c"), "\"a\\\"b\\\\c\"")
        XCTAssertEqual(MusicInsightEndpoint.audioDBKey, "123")
    }

    func testClientMergesAHitAndSkipsTheArchiveWhenAppleArtExists() async {
        let stub = FetchStub()
        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","primaryGenreName":"R&B","releaseDate":"2012-01-01","trackNumber":1,"trackCount":9,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("track", http(#"""
        {"track":[{"idAlbum":"9","strAlbum":"Echoes of Silence","strDescriptionEN":"","strTrackThumb":""}]}
        """#))
        await stub.set("artist", http(#"""
        {"artists":[{"strBiographyEN":"Bio","strArtistFanart":"https://example.com/fan.jpg","strGenre":"","strStyle":"","strMood":""}]}
        """#))
        await stub.set("album", http(#"""
        {"album":[{"strDescriptionEN":"Notes","strAlbumThumb":"","strLabel":"","intYearReleased":"","strGenre":"","strStyle":"","strMood":""}]}
        """#))
        await stub.set("mb", http(#"""
        {"recordings":[{"title":"Echoes of Silence","artist-credit":[{"name":"The Weeknd"}],"releases":[{"title":"Echoes","date":"2011","release-group":{"id":"cc197bad-dc9c-440d-a5b5-d52ba2e14234"}}]}]}
        """#))
        await stub.set("archive", http(#"""
        {"images":[{"front":true,"types":["Front"],"image":"https://coverartarchive.org/front.jpg",
          "thumbnails":{"1200":"https://coverartarchive.org/front-1200.jpg"}},
         {"back":true,"types":["Back"],"image":"https://coverartarchive.org/back.jpg","thumbnails":{}}]}
        """#))
        let load = await MusicInsightClient.load(query, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await stub.fetch($0) })
        guard case .ready(let insight) = load else { return XCTFail("\(load)") }
        XCTAssertEqual(insight.album, "Trilogy")
        XCTAssertEqual(insight.albumNotes, "Notes")
        XCTAssertEqual(insight.biography, "Bio")
        XCTAssertEqual(insight.coverURL?.absoluteString, "https://example.com/1000x1000bb.jpg")
        XCTAssertTrue(insight.images.contains { $0.role == .back })
        let urls = await stub.urls
        XCTAssertTrue(urls.contains { $0.contains("coverartarchive.org/release-group/") && !$0.contains("front-1200") })
        XCTAssertFalse(urls.contains { $0.contains("front-1200") })
        XCTAssertTrue(urls.contains { $0.contains("album.php") })
        let agent = await stub.sawMusicBrainzAgent
        XCTAssertTrue(agent)
    }

    func testClientUsesTheArchiveWhenAppleArtIsMissingAndIgnoresA404() async {
        let stub = FetchStub()
        await stub.set("itunes", http(#"{"results":[]}"#))
        await stub.set("track", MusicInsightHTTP(status: 500, body: Data("x".utf8)))
        await stub.set("artist", MusicInsightHTTP(status: 200, body: Data()))
        await stub.set("mb", http(#"""
        {"recordings":[{"title":"Echoes of Silence","artist-credit":[{"name":"The Weeknd"}],"releases":[{"title":"Echoes","date":"2011-12-01","label-info":[{"label":{"name":"XO"}}],"release-group":{"id":"cc197bad-dc9c-440d-a5b5-d52ba2e14234"}}]}]}
        """#))
        await stub.set("archive", MusicInsightHTTP(status: 404, body: Data("missing".utf8)))
        await stub.set("cover", http("cover-bytes"))
        let load = await MusicInsightClient.load(query, country: "", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await stub.fetch($0) })
        guard case .ready(let insight) = load else { return XCTFail("\(load)") }
        XCTAssertEqual(insight.label, "XO")
        XCTAssertEqual(insight.year, "2011")
        XCTAssertTrue(insight.coverURL?.absoluteString.contains("coverartarchive.org") == true)
        XCTAssertFalse(insight.images.isEmpty)
        let archiveURLs = await stub.urls
        XCTAssertFalse(archiveURLs.contains { $0.contains("album.php") })
        XCTAssertTrue(archiveURLs.contains { $0.contains("front-1200") })

        await stub.set("cover", MusicInsightHTTP(status: 404, body: Data("missing".utf8)))
        await stub.set("archive", MusicInsightHTTP(status: 404, body: Data("missing".utf8)))
        await stub.set("mb", http(#"""
        {"recordings":[{"title":"Echoes of Silence","artist-credit":[{"name":"The Weeknd"}],"releases":[{"release-group":{"id":"not-a-uuid"}}]}]}
        """#))
        let missed = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        XCTAssertEqual(missed, .transport(artist: query.artist, title: query.title))
    }

    func testClientReportsUnavailableWhenEverySourceFails() async {
        let stub = FetchStub()
        let load = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        XCTAssertEqual(load, .transport(artist: query.artist, title: query.title))
        XCTAssertEqual(
            MusicInsightFollow.apply(load: load, query: query, shown: query),
            .unavailable(artist: query.artist, title: query.title)
        )
        XCTAssertEqual(MusicInsightHTTP.failed.ok, nil)
        XCTAssertNil(MusicInsightHTTP(status: 200, body: Data()).ok)
        XCTAssertNotNil(MusicInsightHTTP(status: 200, body: Data("{}".utf8)).ok)
        XCTAssertNil(MusicInsightHTTP(status: 404, body: Data("x".utf8)).ok)
    }

    func testCacheDropsTheOldestAndRefreshesInPlace() {
        var cache = MusicInsightCache()
        XCTAssertNil(cache.get("missing"))
        for index in 0..<(MusicInsightCache.cap + 2) {
            cache.insert(.unavailable(artist: "A", title: "\(index)"), key: "k\(index)")
        }
        XCTAssertNil(cache.get("k0"))
        XCTAssertNil(cache.get("k1"))
        XCTAssertEqual(cache.get("k2"), .unavailable(artist: "A", title: "2"))
        cache.insert(.unavailable(artist: "A", title: "again"), key: "k2")
        XCTAssertEqual(cache.get("k2"), .unavailable(artist: "A", title: "again"))
        cache.insert(.unavailable(artist: "A", title: "extra"), key: "fresh")
        XCTAssertNil(cache.get("k3"))
        XCTAssertEqual(cache.get("fresh"), .unavailable(artist: "A", title: "extra"))
    }
}

extension MusicInsightTests {
    func testMusicBrainzRecordingPickPrefersStudioAndOmitsWrongLiveVersion() {
        // Live-concert comment detection — every accepted / rejected shape.
        XCTAssertTrue(MusicBrainzRecordingPick.isLiveConcertDisambiguation(
            "live, 2016-07-30: SAP Center, San Jose, CA, USA"
        ))
        XCTAssertTrue(MusicBrainzRecordingPick.isLiveConcertDisambiguation("live"))
        XCTAssertTrue(MusicBrainzRecordingPick.isLiveConcertDisambiguation("LIVE, 2002"))
        XCTAssertTrue(MusicBrainzRecordingPick.isLiveConcertDisambiguation("live: Los Angeles, CA, USA"))
        XCTAssertTrue(MusicBrainzRecordingPick.isLiveConcertDisambiguation("live 2011"))
        XCTAssertTrue(MusicBrainzRecordingPick.isLiveConcertDisambiguation("broadcast, 2016-07-30: BBC"))
        XCTAssertTrue(MusicBrainzRecordingPick.isLiveConcertDisambiguation("broadcast"))
        XCTAssertFalse(MusicBrainzRecordingPick.isLiveConcertDisambiguation(""))
        XCTAssertFalse(MusicBrainzRecordingPick.isLiveConcertDisambiguation("  "))
        XCTAssertFalse(MusicBrainzRecordingPick.isLiveConcertDisambiguation("2019 mix"))
        XCTAssertFalse(MusicBrainzRecordingPick.isLiveConcertDisambiguation("acoustic"))
        XCTAssertFalse(MusicBrainzRecordingPick.isLiveConcertDisambiguation("single edit"))
        XCTAssertFalse(MusicBrainzRecordingPick.isLiveConcertDisambiguation("olive oil take"))
        XCTAssertFalse(MusicBrainzRecordingPick.isLiveConcertDisambiguation("Dolby Atmos mix"))

        // Immersive / multichannel comments — not the stereo master.
        XCTAssertTrue(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("Dolby Atmos mix"))
        XCTAssertTrue(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("dolby atmos"))
        XCTAssertTrue(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("Atmos"))
        XCTAssertTrue(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("5.1 surround mix"))
        XCTAssertTrue(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("surround"))
        XCTAssertTrue(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("quadraphonic"))
        XCTAssertTrue(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("quadrophonic"))
        XCTAssertTrue(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("spatial audio"))
        XCTAssertTrue(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("binaural"))
        XCTAssertTrue(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("7.1"))
        XCTAssertFalse(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation(""))
        XCTAssertFalse(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("2015 mix"))
        XCTAssertFalse(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("2019 mix"))
        XCTAssertFalse(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("original studio stereo mix, SACD edit"))
        XCTAssertFalse(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("edit"))
        XCTAssertFalse(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("acoustic"))
        XCTAssertFalse(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("live, 2016-07-30: SAP Center"))

        // Query live gate — album / version tag only (not "Live Forever").
        XCTAssertFalse(MusicBrainzRecordingPick.queryLooksLive(
            MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        ))
        XCTAssertFalse(MusicBrainzRecordingPick.queryLooksLive(
            MusicInsightQuery.Request(artist: "Oasis", title: "Live Forever", album: "Definitely Maybe")
        ))
        XCTAssertFalse(MusicBrainzRecordingPick.titleHasLiveVersionTag("Live Forever"))
        XCTAssertTrue(MusicBrainzRecordingPick.titleHasLiveVersionTag("Hello (Live)"))
        XCTAssertTrue(MusicBrainzRecordingPick.titleHasLiveVersionTag("Hello — Live"))
        XCTAssertTrue(MusicBrainzRecordingPick.titleHasLiveVersionTag("Hello - live"))
        XCTAssertFalse(MusicBrainzRecordingPick.titleHasLiveVersionTag(""))
        XCTAssertFalse(MusicBrainzRecordingPick.titleHasLiveVersionTag("Hello"))
        XCTAssertTrue(MusicBrainzRecordingPick.albumLooksLive("Live at the Royal Albert Hall"))
        XCTAssertTrue(MusicBrainzRecordingPick.albumLooksLive("Live from the Artists Den"))
        XCTAssertTrue(MusicBrainzRecordingPick.albumLooksLive("Adele Live"))
        XCTAssertTrue(MusicBrainzRecordingPick.albumLooksLive("Live"))
        XCTAssertTrue(MusicBrainzRecordingPick.albumLooksLive("25 (Live)"))
        XCTAssertTrue(MusicBrainzRecordingPick.albumLooksLive("25 - Live"))
        XCTAssertFalse(MusicBrainzRecordingPick.albumLooksLive(""))
        XCTAssertFalse(MusicBrainzRecordingPick.albumLooksLive("25"))
        XCTAssertFalse(MusicBrainzRecordingPick.albumLooksLive("Alive"))
        XCTAssertTrue(MusicBrainzRecordingPick.queryLooksLive(
            MusicInsightQuery.Request(artist: "Adele", title: "Hello (Live)", album: "25")
        ))
        XCTAssertTrue(MusicBrainzRecordingPick.queryLooksLive(
            MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "Live at the Royal Albert Hall")
        ))

        let studio = MusicBrainzHit.make(id: "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", title: "Hello", artist: "Adele", album: "25", date: "2015-10-23", label: "XL", rg: "11111111-2222-3333-4444-555555555555")
        let liveGig = MusicBrainzHit.make(id: "bbbbbbbb-cccc-dddd-eeee-ffffffffffff", title: "Hello", artist: "Adele", album: "2016-07-30: SAP Center, San Jose, CA, USA", date: "2016-07-30", rg: "66666666-7777-8888-9999-000000000000", disambiguation: "live, 2016-07-30: SAP Center, San Jose, CA, USA")
        let mix = MusicBrainzHit.make(id: "cccccccc-dddd-eeee-ffff-000000000000", title: "Hello", artist: "Adele", album: "25", date: "2015", label: "XL", rg: studio.releaseGroupID, disambiguation: "2015 mix")
        let studioQuery = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")

        XCTAssertNil(MusicBrainzRecordingPick.pick([], query: studioQuery))

        let preferStudio = MusicBrainzRecordingPick.pick([liveGig, studio], query: studioQuery)
        XCTAssertEqual(preferStudio?.id, studio.id)
        XCTAssertEqual(preferStudio?.disambiguation, "")
        XCTAssertEqual(preferStudio?.album, "25")
        XCTAssertEqual(preferStudio?.notesIdentitySolid, true)

        let preferMix = MusicBrainzRecordingPick.pick([liveGig, mix], query: studioQuery)
        XCTAssertEqual(preferMix?.id, mix.id)
        XCTAssertEqual(preferMix?.disambiguation, "2015 mix")

        let onlyLive = MusicBrainzRecordingPick.pick([liveGig], query: studioQuery)
        XCTAssertEqual(onlyLive?.id, liveGig.id)
        XCTAssertEqual(onlyLive?.disambiguation, "")
        XCTAssertEqual(onlyLive?.notesIdentitySolid, false)
        XCTAssertFalse(TrackInsightHeaderChrome.lines(for: MusicInsight(
            artist: "Adele", title: "Hello", album: "25", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            disambiguation: onlyLive?.disambiguation ?? "leak",
            sources: [.musicBrainz]
        )).contains { $0.role == .version })

        let noAlbum = MusicInsightQuery.Request(artist: "Adele", title: "Hello")
        XCTAssertEqual(MusicBrainzRecordingPick.pick([liveGig, studio], query: noAlbum)?.id, studio.id)

        let liveTitleQuery = MusicInsightQuery.Request(artist: "Adele", title: "Hello (Live)", album: "25")
        XCTAssertEqual(MusicBrainzRecordingPick.pick([studio, liveGig], query: liveTitleQuery)?.disambiguation, liveGig.disambiguation)
        XCTAssertEqual(MusicBrainzRecordingPick.pick([studio, liveGig], query: liveTitleQuery)?.id, liveGig.id)
        XCTAssertEqual(MusicBrainzRecordingPick.pick([studio, mix], query: liveTitleQuery)?.id, studio.id)
        XCTAssertEqual(MusicBrainzRecordingPick.pick([studio, mix], query: liveTitleQuery)?.disambiguation, "")
        let liveAlbumQuery = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "Live at the Royal Albert Hall")
        let liveOnLiveAlbum = MusicBrainzHit.make(id: liveGig.id, title: "Hello", artist: "Adele", album: "Live at the Royal Albert Hall", date: "2011", rg: liveGig.releaseGroupID, disambiguation: liveGig.disambiguation)
        XCTAssertEqual(MusicBrainzRecordingPick.pick([studio, liveOnLiveAlbum], query: liveAlbumQuery)?.id, liveOnLiveAlbum.id)
        XCTAssertEqual(
            MusicBrainzRecordingPick.pick([studio, liveOnLiveAlbum], query: liveAlbumQuery)?.disambiguation,
            liveGig.disambiguation
        )

        let adeleJSON = Data(#"""
        {"recordings":[
          {"id":"bbbbbbbb-cccc-dddd-eeee-ffffffffffff","title":"Hello","disambiguation":"live, 2016-07-30: SAP Center, San Jose, CA, USA","artist-credit":[{"name":"Adele"}],"releases":[{"title":"2016-07-30: SAP Center, San Jose, CA, USA","date":"2016-07-30"}]},
          {"id":"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee","title":"Hello","artist-credit":[{"name":"Adele"}],"releases":[{"title":"25","date":"2015-10-23","label-info":[{"label":{"name":"XL"}}],"release-group":{"id":"11111111-2222-3333-4444-555555555555"}}]}
        ]}
        """#.utf8)
        let adeleHit = MusicBrainzParse.hit(from: adeleJSON, query: studioQuery)
        XCTAssertEqual(adeleHit?.id, "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee")
        XCTAssertEqual(adeleHit?.album, "25")
        XCTAssertEqual(adeleHit?.disambiguation, "")
        XCTAssertEqual(adeleHit?.label, "XL")

        guard case .ready(let insight) = MusicInsightMerge.make(query: studioQuery, recording: adeleHit) else {
            return XCTFail("studio Adele recording is a body")
        }
        XCTAssertEqual(insight.disambiguation, "")
        XCTAssertFalse(TrackInsightHeaderChrome.lines(for: insight).contains { $0.role == .version })
        XCTAssertEqual(insight.album, "25")

        guard case .ready(let liveInsight) = MusicInsightMerge.insight(
            query: liveTitleQuery,
            itunes: nil,
            track: nil,
            artist: nil,
            album: nil,
            recording: liveGig,
            archiveCover: URL(string: "https://example.com/c.jpg")
        ) else {
            return XCTFail("live Adele cut keeps Version")
        }
        XCTAssertEqual(liveInsight.disambiguation, liveGig.disambiguation)
        XCTAssertEqual(
            TrackInsightHeaderChrome.lines(for: liveInsight).first(where: { $0.role == .version })?.text,
            liveGig.disambiguation
        )

        let atmos = MusicBrainzHit.make(id: "dddddddd-eeee-ffff-0000-111111111111", title: "Breathe (In the Air)", artist: "Pink Floyd", album: "The Dark Side of the Moon", date: "2023-03-21", rg: "22222222-3333-4444-5555-666666666666", disambiguation: "Dolby Atmos mix")
        let surround = MusicBrainzHit.make(id: "eeeeeeee-ffff-0000-1111-222222222222", title: "Breathe (In the Air)", artist: "Pink Floyd", album: "The Dark Side of the Moon", date: "2023-03-21", rg: atmos.releaseGroupID, disambiguation: "5.1 surround mix")
        let stereoDSOTM = MusicBrainzHit.make(id: "ffffffff-0000-1111-2222-333333333333", title: "Breathe (In the Air)", artist: "Pink Floyd", album: "The Dark Side of the Moon", date: "1973-03-01", label: "Harvest", rg: atmos.releaseGroupID)
        let dsotmQuery = MusicInsightQuery.Request(
            artist: "Pink Floyd",
            title: "Breathe (In the Air)",
            album: "The Dark Side of the Moon (50th anniversary) [Remastered]"
        )
        XCTAssertEqual(dsotmQuery.lookupAlbum, "The Dark Side of the Moon")
        XCTAssertFalse(MusicBrainzRecordingPick.queryLooksSpatial(dsotmQuery))
        XCTAssertFalse(MusicBrainzRecordingPick.hasSpatialVersionTag(dsotmQuery.album))
        XCTAssertFalse(MusicBrainzRecordingPick.hasSpatialVersionTag("The Dark Side of the Moon"))
        XCTAssertTrue(MusicBrainzRecordingPick.hasSpatialVersionTag("Breathe (Dolby Atmos)"))
        XCTAssertTrue(MusicBrainzRecordingPick.queryLooksSpatial(
            MusicInsightQuery.Request(
                artist: "Pink Floyd",
                title: "Breathe (In the Air)",
                album: "The Dark Side of the Moon (Dolby Atmos)"
            )
        ))

        let preferStereo = MusicBrainzRecordingPick.pick([atmos, surround, stereoDSOTM], query: dsotmQuery)
        XCTAssertEqual(preferStereo?.id, stereoDSOTM.id)
        XCTAssertEqual(preferStereo?.disambiguation, "")
        XCTAssertFalse(TrackInsightHeaderChrome.lines(for: MusicInsight(
            artist: dsotmQuery.artist, title: dsotmQuery.title, album: dsotmQuery.album,
            year: "", label: "", genre: "", style: "", mood: "", position: "",
            biography: "", albumNotes: "",
            disambiguation: preferStereo?.disambiguation ?? "leak",
            sources: [.musicBrainz]
        )).contains { $0.role == .version })

        let compilationStereo = MusicBrainzHit.make(id: "00000000-1111-2222-3333-444444444444", title: "Breathe (In the Air)", artist: "Pink Floyd", album: "Echoes: The Best of Pink Floyd", date: "2001", rg: "77777777-8888-9999-aaaa-bbbbbbbbbbbb")
        let immersiveOnly = MusicBrainzRecordingPick.pick([atmos, surround, compilationStereo], query: dsotmQuery)
        XCTAssertEqual(immersiveOnly?.id, atmos.id)
        XCTAssertEqual(immersiveOnly?.disambiguation, "")
        XCTAssertEqual(immersiveOnly?.notesIdentitySolid, false)

        let onlyAtmos = MusicBrainzRecordingPick.pick([atmos, surround], query: dsotmQuery)
        XCTAssertEqual(onlyAtmos?.id, atmos.id)
        XCTAssertEqual(onlyAtmos?.disambiguation, "")
        XCTAssertEqual(onlyAtmos?.notesIdentitySolid, false)
        guard case .ready(let atmosCleared) = MusicInsightMerge.make(query: dsotmQuery, recording: onlyAtmos) else {
            return XCTFail("Atmos-only studio pick still yields a body")
        }
        XCTAssertEqual(atmosCleared.disambiguation, "")
        XCTAssertFalse(TrackInsightHeaderChrome.lines(for: atmosCleared).contains { $0.role == .version })

        let atmosQuery = MusicInsightQuery.Request(
            artist: "Pink Floyd",
            title: "Breathe (In the Air) (Dolby Atmos)",
            album: "The Dark Side of the Moon"
        )
        XCTAssertTrue(MusicBrainzRecordingPick.queryLooksSpatial(atmosQuery))
        XCTAssertEqual(MusicBrainzRecordingPick.pick([stereoDSOTM, atmos], query: atmosQuery)?.disambiguation, atmos.disambiguation)
        XCTAssertEqual(MusicBrainzRecordingPick.pick([stereoDSOTM, atmos], query: atmosQuery)?.id, atmos.id)

        let mixFirst = MusicBrainzRecordingPick.pick([mix, studio], query: studioQuery)
        XCTAssertEqual(mixFirst?.id, studio.id)
        XCTAssertEqual(mixFirst?.disambiguation, "")

        let breatheJSON = Data(#"""
        {"recordings":[
          {"id":"\#(atmos.id)","title":"Breathe (In the Air)","disambiguation":"Dolby Atmos mix","artist-credit":[{"name":"Pink Floyd"}],"releases":[{"title":"The Dark Side of the Moon","date":"2023-03-21","release-group":{"id":"\#(atmos.releaseGroupID)"}}]},
          {"id":"\#(surround.id)","title":"Breathe (In the Air)","disambiguation":"5.1 surround mix","artist-credit":[{"name":"Pink Floyd"}],"releases":[{"title":"The Dark Side of the Moon","date":"2023-03-21","release-group":{"id":"\#(atmos.releaseGroupID)"}}]},
          {"id":"\#(stereoDSOTM.id)","title":"Breathe (In the Air)","artist-credit":[{"name":"Pink Floyd"}],"releases":[{"title":"The Dark Side of the Moon","date":"1973-03-01","label-info":[{"label":{"name":"Harvest"}}],"release-group":{"id":"\#(atmos.releaseGroupID)"}}]}
        ]}
        """#.utf8)
        let breatheHit = MusicBrainzParse.hit(from: breatheJSON, query: dsotmQuery)
        XCTAssertEqual(breatheHit?.id, stereoDSOTM.id)
        XCTAssertEqual(breatheHit?.disambiguation, "")
        XCTAssertEqual(breatheHit?.label, "Harvest")
    }
}
