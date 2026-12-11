@testable import Quantap
import Testing

extension MusicInsightTests {
    @Test func mergeKeepsTheCatalogAlbumAndFillsTheGaps() throws {
        let song = ITunesSong(
            artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy", genre: "R&B/Soul",
            releaseDate: "2012-11-13T08:00:00Z", trackNumber: 7, trackCount: 30,
            artwork: "https://example.com/100x100bb.jpg"
        )
        let track = AudioDBTrack(albumID: "1", album: "Echoes of Silence", description: "Track note.", thumb: "")
        let artist = AudioDBArtist(biography: "A singer.", fanart: "https://example.com/f.jpg", genre: "Pop", style: "Alt", mood: "Dark")
        let album = AudioDBAlbum(description: "Mixtape.", thumb: "http://example.com/a.jpg", label: "Republic", year: "2011", genre: "R&B", style: "Urban", mood: "Night")
        let recording = MusicBrainzHit(title: query.title, artist: query.artist, album: "Echoes of Silence", date: "2011", label: "XO", releaseGroupID: "cc197bad-dc9c-440d-a5b5-d52ba2e14234")
        let archive = try #require(URL(string: "https://coverartarchive.org/front.jpg"))
        guard case .ready(let insight) = MusicInsightMerge.make(query: query, itunes: song, track: track, artist: artist, album: album, recording: recording, archiveCover: archive) else {
            Issue.record("expected a ready insight")
            return
        }
        #expect(insight.album == "Trilogy")
        #expect(insight.year == "2012")
        #expect(insight.label == "XO")
        #expect(insight.genre == "R&B/Soul")
        #expect(insight.style == "Urban")
        #expect(insight.mood == "Night")
        #expect(insight.position == "7 of 30")
        #expect(insight.biography == "A singer.")
        #expect(insight.albumNotes == "Mixtape.")
        #expect(insight.coverURL?.absoluteString == "https://example.com/1000x1000bb.jpg")
        #expect(insight.fanartURL == URL(string: "https://example.com/f.jpg"))
        #expect(insight.images.first?.source == .itunes)
        #expect(insight.images.contains { $0.role == .fanart })
        #expect(insight.metaLine == "2012 · XO · R&B/Soul")
        #expect(insight.sources == [.itunes, .audioDB, .musicBrainz])
        #expect(insight.hasBody)

        guard case .ready(let archiveOnly) = MusicInsightMerge.make(query: query, recording: recording, archiveCover: archive) else {
            Issue.record("archive cover is enough")
            return
        }
        #expect(archiveOnly.coverURL == archive)
        #expect(archiveOnly.album == "Echoes of Silence")
        #expect(archiveOnly.sources == [.musicBrainz])

        #expect(MusicInsightMerge.insight(query: query, itunes: nil, track: nil, artist: nil, album: nil, recording: nil, archiveCover: nil) == .unavailable(artist: query.artist, title: query.title))
    }

    @Test func positionYearAndSourceListsCoverTheEdges() {
        #expect(MusicInsightMerge.position(number: 0, count: 10) == "")
        #expect(MusicInsightMerge.position(number: -1, count: 4) == "")
        #expect(MusicInsightMerge.position(number: 3, count: 0) == "3")
        #expect(MusicInsightMerge.position(number: 3, count: -2) == "3")
        #expect(MusicInsightMerge.year(from: nil) == "")
        #expect(MusicInsightMerge.year(from: "201") == "")
        #expect(MusicInsightMerge.year(from: "nope") == "")
        #expect(MusicInsightMerge.year(from: "0999-01-01") == "")
        #expect(MusicInsightMerge.year(from: "2011") == "2011")
        #expect(MusicInsightMerge.firstText(nil, "  ", "Label") == "Label")
        #expect(MusicInsightMerge.firstText(nil, nil) == "")
        #expect(MusicInsightMerge.firstYear(nil, "bad", "1999-01") == "1999")
        #expect(MusicInsightMerge.sources(itunes: nil, track: nil, artist: nil, album: nil, recording: nil) == [])
        let song = ITunesSong(artist: "A", title: "B", album: "", genre: "", releaseDate: "", trackNumber: 0, trackCount: 0, artwork: "")
        #expect(MusicInsightMerge.sources(itunes: song, track: AudioDBTrack(albumID: "", album: "", description: "", thumb: ""), artist: nil, album: nil, recording: nil) == [.itunes, .audioDB])
        for source in MusicInsightSource.allCases {
            #expect(!(source.rawValue.isEmpty))
        }
    }

    @Test func endpointsEscapeTheQueryAndRejectABadAlbumID() {
        let url = MusicInsightEndpoint.itunesSearch(query, country: "gb")
        #expect(url?.host == "itunes.apple.com")
        #expect(url?.query?.contains("country=GB") == true)
        #expect(MusicInsightEndpoint.itunesSearch(query, country: "USA")?.query?.contains("country=US") == true)
        #expect(MusicInsightEndpoint.itunesSearch(query, country: "1")?.query?.contains("country=US") == true)
        let track = MusicInsightEndpoint.audioDBTrack(MusicInsightQuery.Request(artist: "A B", title: "C&D"))
        #expect(track?.absoluteString.contains("/json/123/searchtrack.php") == true)
        #expect(MusicInsightEndpoint.audioDBArtist(query) != nil)
        #expect(MusicInsightEndpoint.audioDBAlbum(id: "2115888")?.query == "m=2115888")
        #expect(MusicInsightEndpoint.audioDBAlbum(id: " ") == nil)
        #expect(MusicInsightEndpoint.audioDBAlbum(id: "12a") == nil)
        let brain = MusicInsightEndpoint.musicBrainzRequest(
            MusicInsightQuery.Request(artist: "A \"B\"", title: "C\\D"),
            userAgent: "Quantap/0 (com.quantap.app)"
        )
        #expect(brain?.value(forHTTPHeaderField: "User-Agent") == "Quantap/0 (com.quantap.app)")
        #expect(brain?.value(forHTTPHeaderField: "Accept") == "application/json")
        let queryText = URLComponents(url: brain?.url ?? URL(fileURLWithPath: "/"), resolvingAgainstBaseURL: false)?
            .queryItems?.first { $0.name == "query" }?.value ?? ""
        #expect(queryText.contains("recording:\"C\\\\D\""), "\(queryText)")
        #expect(queryText.contains("artist:\"A \\\"B\\\"\""), "\(queryText)")
        #expect(MusicInsightEndpoint.luceneQuoted("a\"b\\c") == "\"a\\\"b\\\\c\"")
        #expect(MusicInsightEndpoint.audioDBKey == "123")
    }

    @Test func clientMergesAHitAndSkipsTheArchiveWhenAppleArtExists() async {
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
        guard case .ready(let insight) = load else { Issue.record("\(load)"); return }
        #expect(insight.album == "Trilogy")
        #expect(insight.albumNotes == "Notes")
        #expect(insight.biography == "Bio")
        #expect(insight.coverURL?.absoluteString == "https://example.com/1000x1000bb.jpg")
        #expect(insight.images.contains { $0.role == .back })
        let urls = await stub.urls
        #expect(urls.contains { $0.contains("coverartarchive.org/release-group/") && !$0.contains("front-1200") })
        #expect(!(urls.contains { $0.contains("front-1200") }))
        #expect(urls.contains { $0.contains("album.php") })
        let agent = await stub.sawMusicBrainzAgent
        #expect(agent)
    }

    @Test func clientUsesTheArchiveWhenAppleArtIsMissingAndIgnoresA404() async {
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
        guard case .ready(let insight) = load else { Issue.record("\(load)"); return }
        #expect(insight.label == "XO")
        #expect(insight.year == "2011")
        #expect(insight.coverURL?.absoluteString.contains("coverartarchive.org") == true)
        #expect(!(insight.images.isEmpty))
        let archiveURLs = await stub.urls
        #expect(!(archiveURLs.contains { $0.contains("album.php") }))
        #expect(archiveURLs.contains { $0.contains("front-1200") })

        await stub.set("cover", MusicInsightHTTP(status: 404, body: Data("missing".utf8)))
        await stub.set("archive", MusicInsightHTTP(status: 404, body: Data("missing".utf8)))
        await stub.set("mb", http(#"""
        {"recordings":[{"title":"Echoes of Silence","artist-credit":[{"name":"The Weeknd"}],"releases":[{"release-group":{"id":"not-a-uuid"}}]}]}
        """#))
        let missed = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        #expect(missed == .transport(artist: query.artist, title: query.title))
    }

    @Test func clientReportsUnavailableWhenEverySourceFails() async {
        let stub = FetchStub()
        let load = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        #expect(load == .transport(artist: query.artist, title: query.title))
        #expect(MusicInsightFollow.apply(load: load, query: query, shown: query) == .unavailable(artist: query.artist, title: query.title))
        #expect(MusicInsightHTTP.failed.ok == nil)
        #expect(MusicInsightHTTP(status: 200, body: Data()).ok == nil)
        #expect(MusicInsightHTTP(status: 200, body: Data("{}".utf8)).ok != nil)
        #expect(MusicInsightHTTP(status: 404, body: Data("x".utf8)).ok == nil)
    }

    @Test func cacheDropsTheOldestAndRefreshesInPlace() {
        var cache = MusicInsightCache()
        #expect(cache.get("missing") == nil)
        for index in 0..<(MusicInsightCache.cap + 2) {
            cache.insert(.unavailable(artist: "A", title: "\(index)"), key: "k\(index)")
        }
        #expect(cache.get("k0") == nil)
        #expect(cache.get("k1") == nil)
        #expect(cache.get("k2") == .unavailable(artist: "A", title: "2"))
        cache.insert(.unavailable(artist: "A", title: "again"), key: "k2")
        #expect(cache.get("k2") == .unavailable(artist: "A", title: "again"))
        cache.insert(.unavailable(artist: "A", title: "extra"), key: "fresh")
        #expect(cache.get("k3") == nil)
        #expect(cache.get("fresh") == .unavailable(artist: "A", title: "extra"))
    }
}

extension MusicInsightTests {
    @Test func musicBrainzRecordingPickPrefersStudioAndOmitsWrongLiveVersion() {
        // Live-concert comment detection — every accepted / rejected shape.
        #expect(MusicBrainzRecordingPick.isLiveConcertDisambiguation(
            "live, 2016-07-30: SAP Center, San Jose, CA, USA"
        ))
        #expect(MusicBrainzRecordingPick.isLiveConcertDisambiguation("live"))
        #expect(MusicBrainzRecordingPick.isLiveConcertDisambiguation("LIVE, 2002"))
        #expect(MusicBrainzRecordingPick.isLiveConcertDisambiguation("live: Los Angeles, CA, USA"))
        #expect(MusicBrainzRecordingPick.isLiveConcertDisambiguation("live 2011"))
        #expect(MusicBrainzRecordingPick.isLiveConcertDisambiguation("broadcast, 2016-07-30: BBC"))
        #expect(MusicBrainzRecordingPick.isLiveConcertDisambiguation("broadcast"))
        #expect(!(MusicBrainzRecordingPick.isLiveConcertDisambiguation("")))
        #expect(!(MusicBrainzRecordingPick.isLiveConcertDisambiguation("  ")))
        #expect(!(MusicBrainzRecordingPick.isLiveConcertDisambiguation("2019 mix")))
        #expect(!(MusicBrainzRecordingPick.isLiveConcertDisambiguation("acoustic")))
        #expect(!(MusicBrainzRecordingPick.isLiveConcertDisambiguation("single edit")))
        #expect(!(MusicBrainzRecordingPick.isLiveConcertDisambiguation("olive oil take")))
        #expect(!(MusicBrainzRecordingPick.isLiveConcertDisambiguation("Dolby Atmos mix")))

        // Immersive / multichannel comments — not the stereo master.
        #expect(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("Dolby Atmos mix"))
        #expect(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("dolby atmos"))
        #expect(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("Atmos"))
        #expect(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("5.1 surround mix"))
        #expect(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("surround"))
        #expect(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("quadraphonic"))
        #expect(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("quadrophonic"))
        #expect(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("spatial audio"))
        #expect(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("binaural"))
        #expect(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("7.1"))
        #expect(!(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("")))
        #expect(!(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("2015 mix")))
        #expect(!(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("2019 mix")))
        #expect(!(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("original studio stereo mix, SACD edit")))
        #expect(!(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("edit")))
        #expect(!(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("acoustic")))
        #expect(!(MusicBrainzRecordingPick.isSpatialOrSurroundDisambiguation("live, 2016-07-30: SAP Center")))

        // Query live gate — album / version tag only (not "Live Forever").
        #expect(!(MusicBrainzRecordingPick.queryLooksLive(
            MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        )))
        #expect(!(MusicBrainzRecordingPick.queryLooksLive(
            MusicInsightQuery.Request(artist: "Oasis", title: "Live Forever", album: "Definitely Maybe")
        )))
        #expect(!(MusicBrainzRecordingPick.titleHasLiveVersionTag("Live Forever")))
        #expect(MusicBrainzRecordingPick.titleHasLiveVersionTag("Hello (Live)"))
        #expect(MusicBrainzRecordingPick.titleHasLiveVersionTag("Hello — Live"))
        #expect(MusicBrainzRecordingPick.titleHasLiveVersionTag("Hello - live"))
        #expect(!(MusicBrainzRecordingPick.titleHasLiveVersionTag("")))
        #expect(!(MusicBrainzRecordingPick.titleHasLiveVersionTag("Hello")))
        #expect(MusicBrainzRecordingPick.albumLooksLive("Live at the Royal Albert Hall"))
        #expect(MusicBrainzRecordingPick.albumLooksLive("Live from the Artists Den"))
        #expect(MusicBrainzRecordingPick.albumLooksLive("Adele Live"))
        #expect(MusicBrainzRecordingPick.albumLooksLive("Live"))
        #expect(MusicBrainzRecordingPick.albumLooksLive("25 (Live)"))
        #expect(MusicBrainzRecordingPick.albumLooksLive("25 - Live"))
        #expect(!(MusicBrainzRecordingPick.albumLooksLive("")))
        #expect(!(MusicBrainzRecordingPick.albumLooksLive("25")))
        #expect(!(MusicBrainzRecordingPick.albumLooksLive("Alive")))
        #expect(MusicBrainzRecordingPick.queryLooksLive(
            MusicInsightQuery.Request(artist: "Adele", title: "Hello (Live)", album: "25")
        ))
        #expect(MusicBrainzRecordingPick.queryLooksLive(
            MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "Live at the Royal Albert Hall")
        ))

        let studio = MusicBrainzHit.make(id: "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", title: "Hello", artist: "Adele", album: "25", date: "2015-10-23", label: "XL", rg: "11111111-2222-3333-4444-555555555555")
        let liveGig = MusicBrainzHit.make(id: "bbbbbbbb-cccc-dddd-eeee-ffffffffffff", title: "Hello", artist: "Adele", album: "2016-07-30: SAP Center, San Jose, CA, USA", date: "2016-07-30", rg: "66666666-7777-8888-9999-000000000000", disambiguation: "live, 2016-07-30: SAP Center, San Jose, CA, USA")
        let mix = MusicBrainzHit.make(id: "cccccccc-dddd-eeee-ffff-000000000000", title: "Hello", artist: "Adele", album: "25", date: "2015", label: "XL", rg: studio.releaseGroupID, disambiguation: "2015 mix")
        let studioQuery = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")

        #expect(MusicBrainzRecordingPick.pick([], query: studioQuery) == nil)

        let preferStudio = MusicBrainzRecordingPick.pick([liveGig, studio], query: studioQuery)
        #expect(preferStudio?.id == studio.id)
        #expect(preferStudio?.disambiguation == "")
        #expect(preferStudio?.album == "25")
        #expect(preferStudio?.notesIdentitySolid == true)

        let preferMix = MusicBrainzRecordingPick.pick([liveGig, mix], query: studioQuery)
        #expect(preferMix?.id == mix.id)
        #expect(preferMix?.disambiguation == "2015 mix")

        let onlyLive = MusicBrainzRecordingPick.pick([liveGig], query: studioQuery)
        #expect(onlyLive?.id == liveGig.id)
        #expect(onlyLive?.disambiguation == "")
        #expect(onlyLive?.notesIdentitySolid == false)
        #expect(!(TrackInsightHeaderChrome.lines(for: MusicInsight(
            artist: "Adele", title: "Hello", album: "25", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            disambiguation: onlyLive?.disambiguation ?? "leak",
            sources: [.musicBrainz]
        )).contains { $0.role == .version }))

        let noAlbum = MusicInsightQuery.Request(artist: "Adele", title: "Hello")
        #expect(MusicBrainzRecordingPick.pick([liveGig, studio], query: noAlbum)?.id == studio.id)

        let liveTitleQuery = MusicInsightQuery.Request(artist: "Adele", title: "Hello (Live)", album: "25")
        #expect(MusicBrainzRecordingPick.pick([studio, liveGig], query: liveTitleQuery)?.disambiguation == liveGig.disambiguation)
        #expect(MusicBrainzRecordingPick.pick([studio, liveGig], query: liveTitleQuery)?.id == liveGig.id)
        #expect(MusicBrainzRecordingPick.pick([studio, mix], query: liveTitleQuery)?.id == studio.id)
        #expect(MusicBrainzRecordingPick.pick([studio, mix], query: liveTitleQuery)?.disambiguation == "")
        let liveAlbumQuery = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "Live at the Royal Albert Hall")
        let liveOnLiveAlbum = MusicBrainzHit.make(id: liveGig.id, title: "Hello", artist: "Adele", album: "Live at the Royal Albert Hall", date: "2011", rg: liveGig.releaseGroupID, disambiguation: liveGig.disambiguation)
        #expect(MusicBrainzRecordingPick.pick([studio, liveOnLiveAlbum], query: liveAlbumQuery)?.id == liveOnLiveAlbum.id)
        #expect(MusicBrainzRecordingPick.pick([studio, liveOnLiveAlbum], query: liveAlbumQuery)?.disambiguation == liveGig.disambiguation)

        let adeleJSON = Data(#"""
        {"recordings":[
          {"id":"bbbbbbbb-cccc-dddd-eeee-ffffffffffff","title":"Hello","disambiguation":"live, 2016-07-30: SAP Center, San Jose, CA, USA","artist-credit":[{"name":"Adele"}],"releases":[{"title":"2016-07-30: SAP Center, San Jose, CA, USA","date":"2016-07-30"}]},
          {"id":"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee","title":"Hello","artist-credit":[{"name":"Adele"}],"releases":[{"title":"25","date":"2015-10-23","label-info":[{"label":{"name":"XL"}}],"release-group":{"id":"11111111-2222-3333-4444-555555555555"}}]}
        ]}
        """#.utf8)
        let adeleHit = MusicBrainzParse.hit(from: adeleJSON, query: studioQuery)
        #expect(adeleHit?.id == "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee")
        #expect(adeleHit?.album == "25")
        #expect(adeleHit?.disambiguation == "")
        #expect(adeleHit?.label == "XL")

        guard case .ready(let insight) = MusicInsightMerge.make(query: studioQuery, recording: adeleHit) else {
            Issue.record("studio Adele recording is a body")
            return
        }
        #expect(insight.disambiguation == "")
        #expect(!(TrackInsightHeaderChrome.lines(for: insight).contains { $0.role == .version }))
        #expect(insight.album == "25")

        guard case .ready(let liveInsight) = MusicInsightMerge.insight(
            query: liveTitleQuery,
            itunes: nil,
            track: nil,
            artist: nil,
            album: nil,
            recording: liveGig,
            archiveCover: URL(string: "https://example.com/c.jpg")
        ) else {
            Issue.record("live Adele cut keeps Version")
            return
        }
        #expect(liveInsight.disambiguation == liveGig.disambiguation)
        #expect(TrackInsightHeaderChrome.lines(for: liveInsight).first(where: { $0.role == .version })?.text == liveGig.disambiguation)

        let atmos = MusicBrainzHit.make(id: "dddddddd-eeee-ffff-0000-111111111111", title: "Breathe (In the Air)", artist: "Pink Floyd", album: "The Dark Side of the Moon", date: "2023-03-21", rg: "22222222-3333-4444-5555-666666666666", disambiguation: "Dolby Atmos mix")
        let surround = MusicBrainzHit.make(id: "eeeeeeee-ffff-0000-1111-222222222222", title: "Breathe (In the Air)", artist: "Pink Floyd", album: "The Dark Side of the Moon", date: "2023-03-21", rg: atmos.releaseGroupID, disambiguation: "5.1 surround mix")
        let stereoDSOTM = MusicBrainzHit.make(id: "ffffffff-0000-1111-2222-333333333333", title: "Breathe (In the Air)", artist: "Pink Floyd", album: "The Dark Side of the Moon", date: "1973-03-01", label: "Harvest", rg: atmos.releaseGroupID)
        let dsotmQuery = MusicInsightQuery.Request(
            artist: "Pink Floyd",
            title: "Breathe (In the Air)",
            album: "The Dark Side of the Moon (50th anniversary) [Remastered]"
        )
        #expect(dsotmQuery.lookupAlbum == "The Dark Side of the Moon")
        #expect(!(MusicBrainzRecordingPick.queryLooksSpatial(dsotmQuery)))
        #expect(!(MusicBrainzRecordingPick.hasSpatialVersionTag(dsotmQuery.album)))
        #expect(!(MusicBrainzRecordingPick.hasSpatialVersionTag("The Dark Side of the Moon")))
        #expect(MusicBrainzRecordingPick.hasSpatialVersionTag("Breathe (Dolby Atmos)"))
        #expect(MusicBrainzRecordingPick.queryLooksSpatial(
            MusicInsightQuery.Request(
                artist: "Pink Floyd",
                title: "Breathe (In the Air)",
                album: "The Dark Side of the Moon (Dolby Atmos)"
            )
        ))

        let preferStereo = MusicBrainzRecordingPick.pick([atmos, surround, stereoDSOTM], query: dsotmQuery)
        #expect(preferStereo?.id == stereoDSOTM.id)
        #expect(preferStereo?.disambiguation == "")
        #expect(!(TrackInsightHeaderChrome.lines(for: MusicInsight(
            artist: dsotmQuery.artist, title: dsotmQuery.title, album: dsotmQuery.album,
            year: "", label: "", genre: "", style: "", mood: "", position: "",
            biography: "", albumNotes: "",
            disambiguation: preferStereo?.disambiguation ?? "leak",
            sources: [.musicBrainz]
        )).contains { $0.role == .version }))

        let compilationStereo = MusicBrainzHit.make(id: "00000000-1111-2222-3333-444444444444", title: "Breathe (In the Air)", artist: "Pink Floyd", album: "Echoes: The Best of Pink Floyd", date: "2001", rg: "77777777-8888-9999-aaaa-bbbbbbbbbbbb")
        let immersiveOnly = MusicBrainzRecordingPick.pick([atmos, surround, compilationStereo], query: dsotmQuery)
        #expect(immersiveOnly?.id == atmos.id)
        #expect(immersiveOnly?.disambiguation == "")
        #expect(immersiveOnly?.notesIdentitySolid == false)

        let onlyAtmos = MusicBrainzRecordingPick.pick([atmos, surround], query: dsotmQuery)
        #expect(onlyAtmos?.id == atmos.id)
        #expect(onlyAtmos?.disambiguation == "")
        #expect(onlyAtmos?.notesIdentitySolid == false)
        guard case .ready(let atmosCleared) = MusicInsightMerge.make(query: dsotmQuery, recording: onlyAtmos) else {
            Issue.record("Atmos-only studio pick still yields a body")
            return
        }
        #expect(atmosCleared.disambiguation == "")
        #expect(!(TrackInsightHeaderChrome.lines(for: atmosCleared).contains { $0.role == .version }))

        let atmosQuery = MusicInsightQuery.Request(
            artist: "Pink Floyd",
            title: "Breathe (In the Air) (Dolby Atmos)",
            album: "The Dark Side of the Moon"
        )
        #expect(MusicBrainzRecordingPick.queryLooksSpatial(atmosQuery))
        #expect(MusicBrainzRecordingPick.pick([stereoDSOTM, atmos], query: atmosQuery)?.disambiguation == atmos.disambiguation)
        #expect(MusicBrainzRecordingPick.pick([stereoDSOTM, atmos], query: atmosQuery)?.id == atmos.id)

        let mixFirst = MusicBrainzRecordingPick.pick([mix, studio], query: studioQuery)
        #expect(mixFirst?.id == studio.id)
        #expect(mixFirst?.disambiguation == "")

        let breatheJSON = Data(#"""
        {"recordings":[
          {"id":"\#(atmos.id)","title":"Breathe (In the Air)","disambiguation":"Dolby Atmos mix","artist-credit":[{"name":"Pink Floyd"}],"releases":[{"title":"The Dark Side of the Moon","date":"2023-03-21","release-group":{"id":"\#(atmos.releaseGroupID)"}}]},
          {"id":"\#(surround.id)","title":"Breathe (In the Air)","disambiguation":"5.1 surround mix","artist-credit":[{"name":"Pink Floyd"}],"releases":[{"title":"The Dark Side of the Moon","date":"2023-03-21","release-group":{"id":"\#(atmos.releaseGroupID)"}}]},
          {"id":"\#(stereoDSOTM.id)","title":"Breathe (In the Air)","artist-credit":[{"name":"Pink Floyd"}],"releases":[{"title":"The Dark Side of the Moon","date":"1973-03-01","label-info":[{"label":{"name":"Harvest"}}],"release-group":{"id":"\#(atmos.releaseGroupID)"}}]}
        ]}
        """#.utf8)
        let breatheHit = MusicBrainzParse.hit(from: breatheJSON, query: dsotmQuery)
        #expect(breatheHit?.id == stereoDSOTM.id)
        #expect(breatheHit?.disambiguation == "")
        #expect(breatheHit?.label == "Harvest")
    }
}
