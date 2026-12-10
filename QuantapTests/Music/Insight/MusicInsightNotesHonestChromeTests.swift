@testable import Quantap
import XCTest

extension MusicInsightTests {
    func testNotesHonestChromeOmitsWrongVersionPressingAndCredits() {
        let wallQuery = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall")
        let wallStudio = MusicBrainzHit.make(id: "aaaaaaaa-1111-2222-3333-444444444444", title: "Comfortably Numb", artist: "Pink Floyd", album: "The Wall", date: "1979", label: "Harvest", rg: "rg-wall")
        let pulseLive = MusicBrainzHit.make(id: "bbbbbbbb-1111-2222-3333-444444444444", title: "Comfortably Numb", artist: "Pink Floyd", album: "Pulse", date: "1995", label: "EMI", rg: "rg-pulse", disambiguation: "live, 1994-10-20: Earls Court, London, UK")
        let pulseMix = MusicBrainzHit.make(id: "cccccccc-1111-2222-3333-444444444444", title: "Comfortably Numb", artist: "Pink Floyd", album: "Pulse", date: "1995", label: "EMI", rg: "rg-pulse", disambiguation: "2018 remix")

        let wallOutside = MusicBrainzRecordingPick.pick([pulseLive, pulseMix], query: wallQuery)
        XCTAssertEqual(wallOutside?.id, pulseMix.id)
        XCTAssertEqual(wallOutside?.disambiguation, "")
        XCTAssertEqual(wallOutside?.notesIdentitySolid, false)
        XCTAssertFalse(TrackInsightHeaderChrome.lines(for: MusicInsight(
            artist: wallQuery.artist, title: wallQuery.title, album: wallQuery.album,
            year: "", label: "", genre: "", style: "", mood: "", position: "",
            biography: "", albumNotes: "",
            disambiguation: wallOutside?.disambiguation ?? "leak",
            sources: [.musicBrainz]
        )).contains { $0.role == .version })

        let wallSolid = MusicBrainzRecordingPick.pick([pulseLive, wallStudio], query: wallQuery)
        XCTAssertEqual(wallSolid?.id, wallStudio.id)
        XCTAssertEqual(wallSolid?.disambiguation, "")
        XCTAssertEqual(wallSolid?.notesIdentitySolid, true)

        let pulseQuery = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Comfortably Numb (Live)", album: "Pulse")
        XCTAssertTrue(MusicBrainzRecordingPick.queryLooksLive(pulseQuery))
        let pulsePick = MusicBrainzRecordingPick.pick([wallStudio, pulseLive], query: pulseQuery)
        XCTAssertEqual(pulsePick?.id, pulseLive.id)
        XCTAssertEqual(pulsePick?.disambiguation, pulseLive.disambiguation)
        XCTAssertEqual(pulsePick?.notesIdentitySolid, true)

        guard case .ready(let weakCredits) = MusicInsightMerge.insight(
            query: wallQuery,
            itunes: nil,
            track: nil,
            artist: nil,
            album: nil,
            recording: wallOutside,
            archiveCover: nil,
            creditLines: [
                MusicInsightCreditLine(kind: .producer, names: ["Wrong Cut Producer"]),
            ]
        ) else {
            return XCTFail("weak identity still yields a body when credits forced in merge")
        }
        // Merge still accepts explicit creditLines — Client gates before merge.
        XCTAssertEqual(weakCredits.creditLines.count, 1)
        XCTAssertEqual(wallOutside?.notesIdentitySolid, false)
    }

    func testClientOmitsCreditsWhenAlbumLooseOrMBIdentityWeak() async {
        let stub = FetchStub()
        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Hits","trackId":999,"collectionId":1,"artworkUrl100":"https://example.com/a.jpg"}]}
        """#))
        await stub.set("track", http(#"""
        {"track":[{"idAlbum":"1","strAlbum":"Trilogy","strDescriptionEN":"","strTrackThumb":""}]}
        """#))
        await stub.set("artist", http(#"""
        {"artists":[{"strBiographyEN":"Bio.","strArtistFanart":"","strGenre":"","strStyle":"","strMood":""}]}
        """#))
        await stub.set("album", http(#"""
        {"album":[{"strAlbum":"Trilogy","strDescriptionEN":"Notes","strAlbumThumb":"https://example.com/t.jpg","strLabel":"XO","intYearReleased":"2011","strGenre":"","strStyle":"","strMood":""}]}
        """#))
        await stub.set("mb", http(#"""
        {"recordings":[{"id":"bbbbbbbb-cccc-dddd-eeee-ffffffffffff","title":"Echoes of Silence","disambiguation":"live, 2012-01-01: Venue","artist-credit":[{"name":"The Weeknd"}],"releases":[{"title":"Some Bootleg","date":"2012"}]}]}
        """#))
        await stub.set("lookup", http(#"""
        {"relations":[{"type":"producer","artist":{"name":"Wrong Cut Producer"}}]}
        """#))
        await stub.set("song", http(#"""
        <html><script type="application/json" id="serialized-server-data">[{"items":[{"name":"Should Not Appear","roleNames":["Songwriter"]}]}]</script></html>
        """#))
        let albumQuery = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let load = await MusicInsightClient.load(
            albumQuery,
            country: "US",
            userAgent: "Quantap/1",
            fetch: { await stub.fetch($0) }
        )
        guard case .ready(let insight) = load else { return XCTFail("\(load)") }
        XCTAssertEqual(insight.creditLines, [])
        XCTAssertEqual(insight.disambiguation, "")
        let urls = await stub.urls
        XCTAssertFalse(urls.contains { $0.contains("/song/") }, "album-loose iTunes must not fetch song Credits")
    }

    func testCancelledInsightFetchDoesNotStart() async throws {
        let request = try URLRequest(url: XCTUnwrap(URL(string: "https://example.invalid/notes")))
        let task = Task { () -> MusicInsightHTTP in
            while !Task.isCancelled {
                await Task.yield()
            }
            return await MusicInsightURLFetch.data(for: request)
        }
        task.cancel()
        let http = await task.value
        XCTAssertEqual(http, .failed)
    }

    func testDeezerMatchingAlbumGatesWrongRelease() {
        let wall = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Hey You", album: "The Wall")
        let payload = Data("""
        {"data":[
          {"id":1,"title":"Pulse","artist":{"name":"Pink Floyd"},"cover_xl":"https://cdn-images.dzcdn.net/pulse.jpg"},
          {"id":2,"title":"The Wall","artist":{"name":"Pink Floyd"},"cover_xl":"https://cdn-images.dzcdn.net/wall.jpg"}
        ]}
        """.utf8)
        let hit = DeezerParse.matchingAlbum(from: payload, query: wall)
        XCTAssertEqual(hit?.id, 2)
        XCTAssertEqual(hit?.title, "The Wall")
        let images = DeezerParse.coverImage(url: hit?.coverURL, releaseAlbum: hit?.title ?? "")
        XCTAssertEqual(images.first?.source, .deezer)
        XCTAssertEqual(images.first?.role, .cover)
        XCTAssertEqual(images.first?.releaseAlbum, "The Wall")
        let gated = MusicInsightArtGate.filterIdentity(images, queryAlbum: "The Wall")
        XCTAssertEqual(gated.count, 1)
        let wrong = MusicInsightArtGate.filterIdentity(
            DeezerParse.coverImage(
                url: URL(string: "https://cdn-images.dzcdn.net/pulse.jpg"),
                releaseAlbum: "Pulse"
            ),
            queryAlbum: "The Wall"
        )
        XCTAssertTrue(wrong.isEmpty, "Pulse Deezer cover must not pass Wall identity gate")
        // Empty album → omit Deezer packaging.
        let noAlbum = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Hey You", album: "")
        XCTAssertNil(DeezerParse.matchingAlbum(from: payload, query: noAlbum))
    }

    func testArtGateRejectsMixedPackagingBeforeDedupe() throws {
        let wall = "The Wall"
        let pulse = "Pulse"
        let wallCover = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://example.com/wall-cover.jpg")),
            role: .cover,
            source: .itunes,
            releaseAlbum: wall
        )
        let pulseCD = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://example.com/pulse-cd.png")),
            role: .medium,
            source: .audioDB,
            releaseAlbum: pulse
        )
        let fanart = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://example.com/pf-fanart.jpg")),
            role: .fanart,
            source: .audioDB,
            releaseAlbum: ""
        )
        let gated = MusicInsightArtGate.filterIdentity([wallCover, pulseCD, fanart], queryAlbum: wall)
        XCTAssertEqual(gated.map(\.url), [wallCover.url, fanart.url])
        XCTAssertFalse(gated.contains(where: { $0.releaseAlbum == pulse }))

        let gallery = MusicInsightArtwork.gallery(
            itunes: wallCover.url,
            archive: [],
            audioDB: [pulseCD, fanart],
            wikipedia: [],
            queryAlbum: wall
        )
        XCTAssertTrue(gallery.contains(where: { $0.role == .cover }))
        XCTAssertFalse(
            gallery.contains(where: { $0.role == .medium }),
            "Pulse CD must not survive gallery identity filter while The Wall plays"
        )
        XCTAssertTrue(gallery.contains(where: { $0.role == .fanart }))
    }

    func testWikipediaTrackImagesRequireTwoIdentitySignals() {
        let query = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall")
        // Title+extract name only the track — omit images (empty over wrong).
        XCTAssertFalse(GrokipediaParse.acceptsResponse("Comfortably Numb is a song.", query: query))
        XCTAssertTrue(GrokipediaParse.acceptsResponse("Comfortably Numb is a Pink Floyd song from The Wall.", query: query))
        let disambig = Data(#"{"type":"disambiguation","title":"Comfortably Numb","extract":"…"}"#.utf8)
        XCTAssertEqual(WikipediaParse.images(from: disambig), [])
    }
}

extension MusicInsightTests {
    func testFeedbackWrongHidesCandidateAndSoftSuppressesSource() throws {
        MusicInsightFeedback.reset()
        defer { MusicInsightFeedback.reset() }
        let query = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Hey You", album: "The Wall")
        let frame = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://cdn-images.dzcdn.net/wrong.jpg")),
            role: .cover,
            source: .deezer,
            releaseAlbum: "The Wall"
        )
        let other = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://cdn-images.dzcdn.net/other.jpg")),
            role: .medium,
            source: .deezer,
            releaseAlbum: "The Wall"
        )
        let apple = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://is1-ssl.mzstatic.com/wall.jpg")),
            role: .cover,
            source: .itunes,
            releaseAlbum: "The Wall"
        )
        MusicInsightFeedback.markWrong(query: query, source: frame.source.rawValue, itemID: frame.id, kind: .image)
        XCTAssertTrue(MusicInsightFeedback.isHidden(query: query, itemID: frame.id))
        XCTAssertTrue(MusicInsightFeedback.isSourceSuppressed(query: query, source: frame.source.rawValue))
        let visible = MusicInsightArtGate.visibleImages([frame, other, apple], query: query)
        XCTAssertEqual(visible.map(\.source), [.itunes], "Deezer soft-suppressed; do not refill from Deezer")
        MusicInsightFeedback.markWrong(
            query: query,
            source: MusicInsightSource.deezer.rawValue,
            itemID: MusicInsightFeedback.SectionID.pressing,
            kind: .pressing
        )
        XCTAssertTrue(MusicInsightFeedback.isSectionHidden(query: query, section: MusicInsightFeedback.SectionID.pressing))
    }

    func testFeedbackClearWrongIsPerReleaseOnly() {
        MusicInsightFeedback.reset()
        defer { MusicInsightFeedback.reset() }
        let wall = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Hey You", album: "The Wall")
        let pulse = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Astronomy Domine", album: "Pulse")
        MusicInsightFeedback.markWrong(query: wall, source: MusicInsightSource.deezer.rawValue, itemID: "wall-cover", kind: .image)
        MusicInsightFeedback.markWrong(
            query: pulse,
            source: MusicInsightSource.deezer.rawValue,
            itemID: MusicInsightFeedback.SectionID.pressing,
            kind: .pressing
        )
        XCTAssertTrue(MusicInsightFeedback.hasWrongFeedback(query: wall))
        XCTAssertTrue(MusicInsightFeedback.hasWrongFeedback(query: pulse))
        MusicInsightFeedback.clearWrong(for: wall)
        XCTAssertFalse(MusicInsightFeedback.hasWrongFeedback(query: wall))
        XCTAssertFalse(MusicInsightFeedback.isHidden(query: wall, itemID: "wall-cover"))
        XCTAssertFalse(MusicInsightFeedback.isSourceSuppressed(query: wall, source: MusicInsightSource.deezer.rawValue))
        // Pulse Wrong state untouched — not a global reset().
        XCTAssertTrue(MusicInsightFeedback.hasWrongFeedback(query: pulse))
        XCTAssertTrue(MusicInsightFeedback.isSectionHidden(query: pulse, section: MusicInsightFeedback.SectionID.pressing))
    }
}

extension MusicInsightTests {
    func testSongPageAndMusicBrainzCreditsCoverEveryBranch() async {
        XCTAssertEqual(
            MusicInsightCreditKind.allCases.map(\.persistName),
            ["songwriter", "composer", "lyricist", "producer", "engineer", "mixing", "vocals"]
        )
        for kind in MusicInsightCreditKind.allCases {
            XCTAssertFalse(kind.label.isEmpty, kind.persistName)
            XCTAssertFalse(kind.label.localizedCaseInsensitiveContains("Story"), kind.persistName)
        }
        XCTAssertEqual(MusicInsightCreditKind.parse(""), nil)
        XCTAssertEqual(MusicInsightCreditKind.parse("  "), nil)
        XCTAssertEqual(MusicInsightCreditKind.parse("remixer"), nil)
        XCTAssertEqual(MusicInsightCreditKind.parse("mastering engineer"), nil)
        XCTAssertEqual(MusicInsightCreditKind.parse("performance"), nil)
        XCTAssertEqual(MusicInsightCreditKind.parse("Songwriter"), .songwriter)
        XCTAssertEqual(MusicInsightCreditKind.parse("writer"), .songwriter)
        XCTAssertEqual(MusicInsightCreditKind.parse("written by"), .songwriter)
        XCTAssertEqual(MusicInsightCreditKind.parse("Composer"), .composer)
        XCTAssertEqual(MusicInsightCreditKind.parse("lyricist"), .lyricist)
        XCTAssertEqual(MusicInsightCreditKind.parse("librettist"), .lyricist)
        XCTAssertEqual(MusicInsightCreditKind.parse("Producer"), .producer)
        XCTAssertEqual(MusicInsightCreditKind.parse("executive producer"), .producer)
        XCTAssertEqual(MusicInsightCreditKind.parse("mixing engineer"), .mixing)
        XCTAssertEqual(MusicInsightCreditKind.parse("mix"), .mixing)
        XCTAssertEqual(MusicInsightCreditKind.parse("engineer"), .engineer)
        XCTAssertEqual(MusicInsightCreditKind.parse("recording"), .engineer)
        XCTAssertEqual(MusicInsightCreditKind.parse("Vocals"), .vocals)
        XCTAssertEqual(MusicInsightCreditMerge.lines(pairs: [(.producer, "  "), (.producer, "")]), [])
        let merged = MusicInsightCreditMerge.lines(
            apple: [(.songwriter, "Abel Tesfaye"), (.producer, "Max Martin")],
            brainz: [(.songwriter, "abel tesfaye"), (.songwriter, "Ahmad Balshe"), (.composer, "Adele")]
        )
        XCTAssertEqual(merged.map(\.kind), [.songwriter, .composer, .producer])
        XCTAssertEqual(merged[0].names, ["Abel Tesfaye", "Ahmad Balshe"])
        XCTAssertEqual(merged[0].line, "Songwriter — Abel Tesfaye, Ahmad Balshe")
        XCTAssertTrue(MusicInsightCreditMerge.hasWriting(merged))
        XCTAssertFalse(MusicInsightCreditMerge.hasWriting([
            MusicInsightCreditLine(kind: .producer, names: ["Max Martin"]),
        ]))

        XCTAssertEqual(AppleMusicCreditsParse.fromPage(Data()), [])
        XCTAssertEqual(AppleMusicCreditsParse.fromPage(Data("not-json".utf8)), [])
        XCTAssertEqual(AppleMusicCreditsParse.fromPage(Data("<html></html>".utf8)), [])
        let emptyCredits = Data(#"""
        <html><script type="application/json" id="serialized-server-data">[{"pageFeatureName":"credits_detail","items":[]}]</script></html>
        """#.utf8)
        XCTAssertEqual(AppleMusicCreditsParse.fromPage(emptyCredits), [])
        let songPage = Data(#"""
        <html><script type="application/json" id="serialized-server-data">[{"pageFeatureName":"credits_detail","items":[{"name":"Abel Tesfaye","roleNames":["Songwriter","Vocals"]},{"name":"Max Martin","roleNames":["Producer"]},{"name":"Serban Ghenea","roleName":"Mixing Engineer"},{"name":"Skip Me","roleNames":["Remixer"]}]}]</script></html>
        """#.utf8)
        let appleLines = AppleMusicCreditsParse.fromPage(songPage)
        XCTAssertEqual(appleLines.map(\.kind), [.songwriter, .producer, .mixing, .vocals])
        XCTAssertEqual(appleLines.first(where: { $0.kind == .songwriter })?.names, ["Abel Tesfaye"])
        let jsonCredits = Data(#"""
        {"items":[{"artistName":"Adele","roleNames":["Composer"]}]}
        """#.utf8)
        XCTAssertEqual(AppleMusicCreditsParse.fromPage(jsonCredits).map(\.kind), [.composer])

        // Tuples are not Equatable for XCTAssertEqual — assert kinds and names component-wise.
        XCTAssertTrue(MusicBrainzParse.creditPairs(from: Data()).isEmpty)
        XCTAssertTrue(MusicBrainzParse.creditPairs(from: Data(#"{"relations":[]}"#.utf8)).isEmpty)
        XCTAssertEqual(
            MusicBrainzParse.creditPairs(relations: [
                ["type": "producer"],
                ["type": "engineer", "artist": ["name": "  "]],
                ["type": "remixer", "artist": ["name": "Skip"]],
            ]).map(\.0),
            []
        )
        XCTAssertEqual(MusicBrainzParse.workIDs(from: Data()), [])
        let recordingRels = Data(#"""
        {"relations":[
          {"type":"producer","artist":{"name":"Greg Wells"}},
          {"type":"engineer","artist":{"name":"Tom Elmhirst"}},
          {"type":"performance","work":{"id":"bbbbbbbb-cccc-dddd-eeee-ffffffffffff","title":"Hello"}},
          {"type":"wikipedia","url":{"resource":"https://en.wikipedia.org/wiki/Hello"}}
        ]}
        """#.utf8)
        let recordingPairs = MusicBrainzParse.creditPairs(from: recordingRels)
        XCTAssertEqual(recordingPairs.map(\.0), [.producer, .engineer])
        XCTAssertEqual(recordingPairs.map(\.1), ["Greg Wells", "Tom Elmhirst"])
        XCTAssertEqual(MusicBrainzParse.workIDs(from: recordingRels), ["bbbbbbbb-cccc-dddd-eeee-ffffffffffff"])
        let workJSON = Data(#"""
        {"relations":[{"type":"composer","artist":{"name":"Adele"}},{"type":"lyricist","artist":{"name":"Adele Adkins"}}]}
        """#.utf8)
        let workPairs = MusicBrainzParse.creditPairs(from: workJSON)
        XCTAssertEqual(workPairs.map(\.0), [.composer, .lyricist])
        XCTAssertEqual(workPairs.map(\.1), ["Adele", "Adele Adkins"])

        guard case .ready(let withCredits) = MusicInsightMerge.insight(
            query: query, itunes: nil, track: nil, artist: nil, album: nil, recording: nil, archiveCover: nil,
            creditLines: [MusicInsightCreditLine(kind: .songwriter, names: ["Abel Tesfaye"])]
        ) else {
            return XCTFail("credits are a body")
        }
        XCTAssertEqual(withCredits.creditsText, "Songwriter — Abel Tesfaye")
        XCTAssertFalse(withCredits.creditsText.localizedCaseInsensitiveContains("published history"))
        XCTAssertFalse(withCredits.creditsText.localizedCaseInsensitiveContains("not enough"))

        let stub = FetchStub()
        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","collectionId":1394076344,"trackId":1549915519,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("song", http(#"""
        <html><script type="application/json" id="serialized-server-data">[{"items":[{"name":"Abel Tesfaye","roleNames":["Songwriter"]},{"name":"Doc McKinney","roleNames":["Producer"]}]}]</script></html>
        """#))
        let withSong = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let songInsight) = withSong else { return XCTFail("\(withSong)") }
        XCTAssertEqual(songInsight.creditLines.map(\.kind), [.songwriter, .producer])
        XCTAssertEqual(songInsight.creditLines.first?.names, ["Abel Tesfaye"])
        let songURLs = await stub.urls
        XCTAssertTrue(songURLs.contains { $0.contains("music.apple.com/us/song/1549915519") })

        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","collectionId":1394076344,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        let missingTrack = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let noTrack) = missingTrack else { return XCTFail("\(missingTrack)") }
        XCTAssertEqual(noTrack.creditLines, [])
        let afterMissing = await stub.urls
        XCTAssertEqual(afterMissing.filter { $0.contains("/song/") }.count, 1, "missing trackId must not fetch the song page again")

        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","trackId":1549915519,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("song", MusicInsightHTTP(status: 404, body: Data("missing".utf8)))
        let notFound = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let empty404) = notFound else { return XCTFail("\(notFound)") }
        XCTAssertEqual(empty404.creditLines, [])
        XCTAssertFalse(empty404.creditsText.localizedCaseInsensitiveContains("published history"))

        await stub.set("song", http(#"""
        <html><script type="application/json" id="serialized-server-data">[{"pageFeatureName":"credits_detail"}]</script></html>
        """#))
        let emptyPage = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let noCredits) = emptyPage else { return XCTFail("\(emptyPage)") }
        XCTAssertEqual(noCredits.creditLines, [])

        let mbID = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee"
        let workID = "bbbbbbbb-cccc-dddd-eeee-ffffffffffff"
        await stub.set("itunes", http(#"{"results":[]}"#))
        await stub.set("mb", http(#"""
        {"recordings":[{"id":"\#(mbID)","title":"Echoes of Silence","artist-credit":[{"name":"The Weeknd"}],"releases":[{"title":"Echoes of Silence","date":"2011"}]}]}
        """#))
        await stub.set("lookup", http(#"""
        {"relations":[{"type":"producer","artist":{"name":"Doc McKinney"}},{"type":"performance","work":{"id":"\#(workID)"}}]}
        """#))
        await stub.set("work", http(#"""
        {"relations":[{"type":"composer","artist":{"name":"Abel Tesfaye"}},{"type":"lyricist","artist":{"name":"Ahmad Balshe"}}]}
        """#))
        let fromMB = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let mbInsight) = fromMB else { return XCTFail("\(fromMB)") }
        XCTAssertEqual(mbInsight.creditLines.map(\.kind), [.composer, .lyricist, .producer])
        XCTAssertEqual(mbInsight.creditLines.first(where: { $0.kind == .composer })?.names, ["Abel Tesfaye"])
        let mbURLs = await stub.urls
        XCTAssertTrue(mbURLs.contains { $0.contains("/work/\(workID)") })

        await stub.set("lookup", http(#"""
        {"relations":[{"type":"composer","artist":{"name":"Abel Tesfaye"}},{"type":"performance","work":{"id":"\#(workID)"}}]}
        """#))
        let writingPresent = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let noWorkHop) = writingPresent else { return XCTFail("\(writingPresent)") }
        XCTAssertEqual(noWorkHop.creditLines.map(\.kind), [.composer])
        let afterWriting = await stub.urls
        XCTAssertEqual(
            afterWriting.filter { $0.contains("/work/") }.count,
            1,
            "writing credits on the recording skip a second work hop"
        )

        await stub.set("lookup", http(#"""
        {"relations":[{"type":"wikipedia","url":{"resource":"https://en.wikipedia.org/wiki/Echoes_of_Silence"}}]}
        """#))
        await stub.set("wiki", http(#"{"type":"standard","extract":"The debut mixtape by the Weeknd."}"#))
        let mbMiss = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let noMBCredits) = mbMiss else { return XCTFail("\(mbMiss)") }
        XCTAssertEqual(noMBCredits.creditLines, [])
        XCTAssertEqual(noMBCredits.background, "The debut mixtape by the Weeknd.")
        XCTAssertFalse(noMBCredits.creditsText.localizedCaseInsensitiveContains("not enough published"))

        let studioQuery = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        let liveGig = MusicBrainzHit.make(id: "bbbbbbbb-cccc-dddd-eeee-ffffffffffff", title: "Hello", artist: "Adele", album: "2016-07-30: SAP Center", date: "2016-07-30", disambiguation: "live, 2016-07-30: SAP Center, San Jose, CA, USA")
        let studioHit = MusicBrainzHit.make(id: mbID, title: "Hello", artist: "Adele", album: "25", date: "2015-10-23", label: "XL", rg: "11111111-2222-3333-4444-555555555555")
        XCTAssertEqual(MusicBrainzRecordingPick.pick([liveGig, studioHit], query: studioQuery)?.id, studioHit.id)
        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"Adele","trackName":"Hello","collectionName":"25","trackId":1051394215,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("mb", http(#"""
        {"recordings":[
          {"id":"\#(liveGig.id)","title":"Hello","disambiguation":"live, 2016-07-30: SAP Center, San Jose, CA, USA","artist-credit":[{"name":"Adele"}],"releases":[{"title":"2016-07-30: SAP Center"}]},
          {"id":"\#(mbID)","title":"Hello","artist-credit":[{"name":"Adele"}],"releases":[{"title":"25","date":"2015-10-23"}]}
        ]}
        """#))
        await stub.set("lookup", http(#"""
        {"relations":[{"type":"producer","artist":{"name":"Greg Kurstin"}}]}
        """#))
        await stub.set("song", http(#"""
        <html><script type="application/json" id="serialized-server-data">[{"items":[{"name":"Adele Adkins","roleNames":["Songwriter"]}]}]</script></html>
        """#))
        let studioLoad = await MusicInsightClient.load(studioQuery, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let studioInsight) = studioLoad else { return XCTFail("\(studioLoad)") }
        XCTAssertEqual(studioInsight.disambiguation, "")
        XCTAssertEqual(studioInsight.creditLines.map(\.kind), [.songwriter, .producer])
        XCTAssertEqual(studioInsight.creditLines.first(where: { $0.kind == .producer })?.names, ["Greg Kurstin"])
        let studioLookup = await stub.urls
        XCTAssertTrue(studioLookup.contains { $0.contains("/recording/\(mbID)") })
        XCTAssertFalse(studioLookup.contains { $0.contains("/recording/\(liveGig.id)") })

        let liveQuery = MusicInsightQuery.Request(artist: "Adele", title: "Hello (Live)", album: "25")
        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"Adele","trackName":"Hello","collectionName":"25","artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("lookup", http(#"""
        {"relations":[{"type":"producer","artist":{"name":"Live Board"}}]}
        """#))
        let liveLoad = await MusicInsightClient.load(liveQuery, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let liveInsight) = liveLoad else { return XCTFail("\(liveLoad)") }
        XCTAssertEqual(liveInsight.disambiguation, liveGig.disambiguation)
        XCTAssertEqual(liveInsight.creditLines.first(where: { $0.kind == .producer })?.names, ["Live Board"])
        let liveLookup = await stub.urls
        XCTAssertTrue(liveLookup.contains { $0.contains("/recording/\(liveGig.id)") })
    }

    func testAudioDBParseTreatsNullAndEmptyObjectsAsMissing() {
        XCTAssertNil(AudioDBParse.track(from: Data(#"{"track":null}"#.utf8)))
        XCTAssertNil(AudioDBParse.track(from: Data(#"{"track":[{}]}"#.utf8)))
        XCTAssertNil(AudioDBParse.track(from: Data("nope".utf8)))
        let track = AudioDBParse.track(from: Data(#"""
        {"track":[{"idAlbum":"2115888","strAlbum":"Echoes of Silence","strDescriptionEN":"null","strTrackThumb":"https://example.com/t.jpg"}]}
        """#.utf8))
        XCTAssertEqual(track?.albumID, "2115888")
        XCTAssertEqual(track?.album, "Echoes of Silence")
        XCTAssertEqual(track?.description, "")
        XCTAssertNil(AudioDBParse.artist(from: Data(#"{"artists":null}"#.utf8)))
        let artist = AudioDBParse.artist(from: Data(#"""
        {"artists":[{"strBiographyEN":"A singer.","strArtistFanart":"https://example.com/f.jpg","strGenre":"R&B","strStyle":"","strMood":"Dark"}]}
        """#.utf8))
        XCTAssertEqual(artist?.biography, "A singer.")
        XCTAssertEqual(artist?.mood, "Dark")
        XCTAssertNil(AudioDBParse.album(from: Data(#"{"album":[{"strLabel":"null"}]}"#.utf8)))
        let album = AudioDBParse.album(from: Data(#"""
        {"album":[{"strDescriptionEN":"Mixtape.","strAlbumThumb":"https://example.com/a.jpg","strLabel":"Republic","intYearReleased":"2011","strGenre":"R&B","strStyle":"Alt","strMood":"Night"}]}
        """#.utf8))
        XCTAssertEqual(album?.year, "2011")
        XCTAssertEqual(album?.label, "Republic")
    }

    func testMusicBrainzParseTakesTheFirstFoldedRecording() {
        let data = Data(#"""
        {"recordings":[
          {"title":"Other","artist-credit":[{"name":"The Weeknd"}]},
          {"title":"Echoes of Silence","artist-credit":[]},
          {"title":"Echoes of Silence","artist-credit":[{"name":"The Weeknd"}],"releases":[{"title":"Echoes of Silence","date":"2011-12-21","label-info":[{"label":{"name":"XO"}}],"release-group":{"id":"cc197bad-dc9c-440d-a5b5-d52ba2e14234"}}]}
        ]}
        """#.utf8)
        let hit = MusicBrainzParse.hit(from: data, query: query)
        XCTAssertEqual(hit?.label, "XO")
        XCTAssertEqual(hit?.album, "Echoes of Silence")
        XCTAssertNil(MusicBrainzParse.hit(from: Data(#"{"recordings":[]}"#.utf8), query: query))
        XCTAssertNil(MusicBrainzParse.hit(from: Data(), query: query))
        XCTAssertNil(MusicBrainzParse.recording(["title": "Only"]))
        XCTAssertEqual(MusicInsightEndpoint.musicBrainz(query)?.absoluteString.contains("limit=10"), true)
        // No album → no release: constraint (artist + title only).
        XCTAssertFalse(MusicInsightEndpoint.musicBrainz(query)?.absoluteString.contains("release:") == true)
        // Decorated Music album → lookupAlbum in release: (anniversary noise stripped).
        let dsotmAlbum = MusicInsightQuery.Request(
            artist: "Pink Floyd",
            title: "Time",
            album: "The Dark Side of the Moon (50th anniversary) [Remastered]"
        )
        let mbURL = MusicInsightEndpoint.musicBrainz(dsotmAlbum)
        let mbDecoded = mbURL?.absoluteString.removingPercentEncoding ?? ""
        XCTAssertTrue(mbDecoded.contains("release:\"The Dark Side of the Moon\""), mbDecoded)
        XCTAssertFalse(mbDecoded.contains("50th"), mbDecoded)
        XCTAssertFalse(mbDecoded.contains("Remastered"), mbDecoded)
    }
}
