@testable import Quantap
import Testing

extension MusicInsightTests {
    @Test func notesHonestChromeOmitsWrongVersionPressingAndCredits() {
        let wallQuery = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall")
        let wallStudio = MusicBrainzHit.make(id: "aaaaaaaa-1111-2222-3333-444444444444", title: "Comfortably Numb", artist: "Pink Floyd", album: "The Wall", date: "1979", label: "Harvest", rg: "rg-wall")
        let pulseLive = MusicBrainzHit.make(id: "bbbbbbbb-1111-2222-3333-444444444444", title: "Comfortably Numb", artist: "Pink Floyd", album: "Pulse", date: "1995", label: "EMI", rg: "rg-pulse", disambiguation: "live, 1994-10-20: Earls Court, London, UK")
        let pulseMix = MusicBrainzHit.make(id: "cccccccc-1111-2222-3333-444444444444", title: "Comfortably Numb", artist: "Pink Floyd", album: "Pulse", date: "1995", label: "EMI", rg: "rg-pulse", disambiguation: "2018 remix")

        let wallOutside = MusicBrainzRecordingPick.pick([pulseLive, pulseMix], query: wallQuery)
        #expect(wallOutside?.id == pulseMix.id)
        #expect(wallOutside?.disambiguation == "")
        #expect(wallOutside?.notesIdentitySolid == false)
        #expect(!(TrackInsightHeaderChrome.lines(for: MusicInsight(
            artist: wallQuery.artist, title: wallQuery.title, album: wallQuery.album,
            year: "", label: "", genre: "", style: "", mood: "", position: "",
            biography: "", albumNotes: "",
            disambiguation: wallOutside?.disambiguation ?? "leak",
            sources: [.musicBrainz]
        )).contains { $0.role == .version }))

        let wallSolid = MusicBrainzRecordingPick.pick([pulseLive, wallStudio], query: wallQuery)
        #expect(wallSolid?.id == wallStudio.id)
        #expect(wallSolid?.disambiguation == "")
        #expect(wallSolid?.notesIdentitySolid == true)

        let pulseQuery = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Comfortably Numb (Live)", album: "Pulse")
        #expect(MusicBrainzRecordingPick.queryLooksLive(pulseQuery))
        let pulsePick = MusicBrainzRecordingPick.pick([wallStudio, pulseLive], query: pulseQuery)
        #expect(pulsePick?.id == pulseLive.id)
        #expect(pulsePick?.disambiguation == pulseLive.disambiguation)
        #expect(pulsePick?.notesIdentitySolid == true)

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
            Issue.record("weak identity still yields a body when credits forced in merge")
            return
        }
        // Merge still accepts explicit creditLines — Client gates before merge.
        #expect(weakCredits.creditLines.count == 1)
        #expect(wallOutside?.notesIdentitySolid == false)
    }

    @Test func clientOmitsCreditsWhenAlbumLooseOrMBIdentityWeak() async {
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
        guard case .ready(let insight) = load else { Issue.record("\(load)"); return }
        #expect(insight.creditLines == [])
        #expect(insight.disambiguation == "")
        let urls = await stub.urls
        #expect(!(urls.contains { $0.contains("/song/") }), "album-loose iTunes must not fetch song Credits")
    }

    @Test func cancelledInsightFetchDoesNotStart() async throws {
        let request = try URLRequest(url: #require(URL(string: "https://example.invalid/notes")))
        let task = Task { () -> MusicInsightHTTP in
            while !Task.isCancelled {
                await Task.yield()
            }
            return await MusicInsightURLFetch.data(for: request)
        }
        task.cancel()
        let http = await task.value
        #expect(http == .failed)
    }

    @Test func deezerMatchingAlbumGatesWrongRelease() {
        let wall = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Hey You", album: "The Wall")
        let payload = Data("""
        {"data":[
          {"id":1,"title":"Pulse","artist":{"name":"Pink Floyd"},"cover_xl":"https://cdn-images.dzcdn.net/pulse.jpg"},
          {"id":2,"title":"The Wall","artist":{"name":"Pink Floyd"},"cover_xl":"https://cdn-images.dzcdn.net/wall.jpg"}
        ]}
        """.utf8)
        let hit = DeezerParse.matchingAlbum(from: payload, query: wall)
        #expect(hit?.id == 2)
        #expect(hit?.title == "The Wall")
        let images = DeezerParse.coverImage(url: hit?.coverURL, releaseAlbum: hit?.title ?? "")
        #expect(images.first?.source == .deezer)
        #expect(images.first?.role == .cover)
        #expect(images.first?.releaseAlbum == "The Wall")
        let gated = MusicInsightArtGate.filterIdentity(images, queryAlbum: "The Wall")
        #expect(gated.count == 1)
        let wrong = MusicInsightArtGate.filterIdentity(
            DeezerParse.coverImage(
                url: URL(string: "https://cdn-images.dzcdn.net/pulse.jpg"),
                releaseAlbum: "Pulse"
            ),
            queryAlbum: "The Wall"
        )
        #expect(wrong.isEmpty, "Pulse Deezer cover must not pass Wall identity gate")
        // Empty album → omit Deezer packaging.
        let noAlbum = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Hey You", album: "")
        #expect(DeezerParse.matchingAlbum(from: payload, query: noAlbum) == nil)
    }

    @Test func artGateRejectsMixedPackagingBeforeDedupe() throws {
        let wall = "The Wall"
        let pulse = "Pulse"
        let wallCover = try MusicInsightImage(
            url: #require(URL(string: "https://example.com/wall-cover.jpg")),
            role: .cover,
            source: .itunes,
            releaseAlbum: wall
        )
        let pulseCD = try MusicInsightImage(
            url: #require(URL(string: "https://example.com/pulse-cd.png")),
            role: .medium,
            source: .audioDB,
            releaseAlbum: pulse
        )
        let fanart = try MusicInsightImage(
            url: #require(URL(string: "https://example.com/pf-fanart.jpg")),
            role: .fanart,
            source: .audioDB,
            releaseAlbum: ""
        )
        let gated = MusicInsightArtGate.filterIdentity([wallCover, pulseCD, fanart], queryAlbum: wall)
        #expect(gated.map(\.url) == [wallCover.url, fanart.url])
        #expect(!(gated.contains(where: { $0.releaseAlbum == pulse })))

        let gallery = MusicInsightArtwork.gallery(
            itunes: wallCover.url,
            archive: [],
            audioDB: [pulseCD, fanart],
            wikipedia: [],
            queryAlbum: wall
        )
        #expect(gallery.contains(where: { $0.role == .cover }))
        #expect(!(gallery.contains(where: { $0.role == .medium })), "Pulse CD must not survive gallery identity filter while The Wall plays")
        #expect(gallery.contains(where: { $0.role == .fanart }))
    }

    @Test func wikipediaTrackImagesRequireTwoIdentitySignals() {
        let query = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall")
        // Title+extract name only the track — omit images (empty over wrong).
        #expect(!(GrokipediaParse.acceptsResponse("Comfortably Numb is a song.", query: query)))
        #expect(GrokipediaParse.acceptsResponse("Comfortably Numb is a Pink Floyd song from The Wall.", query: query))
        let disambig = Data(#"{"type":"disambiguation","title":"Comfortably Numb","extract":"…"}"#.utf8)
        #expect(WikipediaParse.images(from: disambig) == [])
    }
}

extension MusicInsightTests {
    @Test func feedbackWrongHidesCandidateAndSoftSuppressesSource() throws {
        MusicInsightFeedback.reset()
        defer { MusicInsightFeedback.reset() }
        let query = MusicInsightQuery.Request(artist: "Pink Floyd", title: "Hey You", album: "The Wall")
        let frame = try MusicInsightImage(
            url: #require(URL(string: "https://cdn-images.dzcdn.net/wrong.jpg")),
            role: .cover,
            source: .deezer,
            releaseAlbum: "The Wall"
        )
        let other = try MusicInsightImage(
            url: #require(URL(string: "https://cdn-images.dzcdn.net/other.jpg")),
            role: .medium,
            source: .deezer,
            releaseAlbum: "The Wall"
        )
        let apple = try MusicInsightImage(
            url: #require(URL(string: "https://is1-ssl.mzstatic.com/wall.jpg")),
            role: .cover,
            source: .itunes,
            releaseAlbum: "The Wall"
        )
        MusicInsightFeedback.markWrong(query: query, source: frame.source.rawValue, itemID: frame.id, kind: .image)
        #expect(MusicInsightFeedback.isHidden(query: query, itemID: frame.id))
        #expect(MusicInsightFeedback.isSourceSuppressed(query: query, source: frame.source.rawValue))
        let visible = MusicInsightArtGate.visibleImages([frame, other, apple], query: query)
        #expect(visible.map(\.source) == [.itunes], "Deezer soft-suppressed; do not refill from Deezer")
        MusicInsightFeedback.markWrong(
            query: query,
            source: MusicInsightSource.deezer.rawValue,
            itemID: MusicInsightFeedback.SectionID.pressing,
            kind: .pressing
        )
        #expect(MusicInsightFeedback.isSectionHidden(query: query, section: MusicInsightFeedback.SectionID.pressing))
    }

    @Test func feedbackClearWrongIsPerReleaseOnly() {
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
        #expect(MusicInsightFeedback.hasWrongFeedback(query: wall))
        #expect(MusicInsightFeedback.hasWrongFeedback(query: pulse))
        MusicInsightFeedback.clearWrong(for: wall)
        #expect(!(MusicInsightFeedback.hasWrongFeedback(query: wall)))
        #expect(!(MusicInsightFeedback.isHidden(query: wall, itemID: "wall-cover")))
        #expect(!(MusicInsightFeedback.isSourceSuppressed(query: wall, source: MusicInsightSource.deezer.rawValue)))
        // Pulse Wrong state untouched — not a global reset().
        #expect(MusicInsightFeedback.hasWrongFeedback(query: pulse))
        #expect(MusicInsightFeedback.isSectionHidden(query: pulse, section: MusicInsightFeedback.SectionID.pressing))
    }
}

extension MusicInsightTests {
    @Test func songPageAndMusicBrainzCreditsCoverEveryBranch() async {
        #expect(MusicInsightCreditKind.allCases.map(\.persistName) == ["songwriter", "composer", "lyricist", "producer", "engineer", "mixing", "vocals"])
        for kind in MusicInsightCreditKind.allCases {
            #expect(!(kind.label.isEmpty), "\(kind.persistName)")
            #expect(!(kind.label.localizedCaseInsensitiveContains("Story")), "\(kind.persistName)")
        }
        #expect(MusicInsightCreditKind.parse("") == nil)
        #expect(MusicInsightCreditKind.parse("  ") == nil)
        #expect(MusicInsightCreditKind.parse("remixer") == nil)
        #expect(MusicInsightCreditKind.parse("mastering engineer") == nil)
        #expect(MusicInsightCreditKind.parse("performance") == nil)
        #expect(MusicInsightCreditKind.parse("Songwriter") == .songwriter)
        #expect(MusicInsightCreditKind.parse("writer") == .songwriter)
        #expect(MusicInsightCreditKind.parse("written by") == .songwriter)
        #expect(MusicInsightCreditKind.parse("Composer") == .composer)
        #expect(MusicInsightCreditKind.parse("lyricist") == .lyricist)
        #expect(MusicInsightCreditKind.parse("librettist") == .lyricist)
        #expect(MusicInsightCreditKind.parse("Producer") == .producer)
        #expect(MusicInsightCreditKind.parse("executive producer") == .producer)
        #expect(MusicInsightCreditKind.parse("mixing engineer") == .mixing)
        #expect(MusicInsightCreditKind.parse("mix") == .mixing)
        #expect(MusicInsightCreditKind.parse("engineer") == .engineer)
        #expect(MusicInsightCreditKind.parse("recording") == .engineer)
        #expect(MusicInsightCreditKind.parse("Vocals") == .vocals)
        #expect(MusicInsightCreditMerge.lines(pairs: [(.producer, "  "), (.producer, "")]) == [])
        let merged = MusicInsightCreditMerge.lines(
            apple: [(.songwriter, "Abel Tesfaye"), (.producer, "Max Martin")],
            brainz: [(.songwriter, "abel tesfaye"), (.songwriter, "Ahmad Balshe"), (.composer, "Adele")]
        )
        #expect(merged.map(\.kind) == [.songwriter, .composer, .producer])
        #expect(merged[0].names == ["Abel Tesfaye", "Ahmad Balshe"])
        #expect(merged[0].line == "Songwriter — Abel Tesfaye, Ahmad Balshe")
        #expect(MusicInsightCreditMerge.hasWriting(merged))
        #expect(!(MusicInsightCreditMerge.hasWriting([
            MusicInsightCreditLine(kind: .producer, names: ["Max Martin"]),
        ])))

        #expect(AppleMusicCreditsParse.fromPage(Data()) == [])
        #expect(AppleMusicCreditsParse.fromPage(Data("not-json".utf8)) == [])
        #expect(AppleMusicCreditsParse.fromPage(Data("<html></html>".utf8)) == [])
        let emptyCredits = Data(#"""
        <html><script type="application/json" id="serialized-server-data">[{"pageFeatureName":"credits_detail","items":[]}]</script></html>
        """#.utf8)
        #expect(AppleMusicCreditsParse.fromPage(emptyCredits) == [])
        let songPage = Data(#"""
        <html><script type="application/json" id="serialized-server-data">[{"pageFeatureName":"credits_detail","items":[{"name":"Abel Tesfaye","roleNames":["Songwriter","Vocals"]},{"name":"Max Martin","roleNames":["Producer"]},{"name":"Serban Ghenea","roleName":"Mixing Engineer"},{"name":"Skip Me","roleNames":["Remixer"]}]}]</script></html>
        """#.utf8)
        let appleLines = AppleMusicCreditsParse.fromPage(songPage)
        #expect(appleLines.map(\.kind) == [.songwriter, .producer, .mixing, .vocals])
        #expect(appleLines.first(where: { $0.kind == .songwriter })?.names == ["Abel Tesfaye"])
        let jsonCredits = Data(#"""
        {"items":[{"artistName":"Adele","roleNames":["Composer"]}]}
        """#.utf8)
        #expect(AppleMusicCreditsParse.fromPage(jsonCredits).map(\.kind) == [.composer])

        // Tuples are not Equatable for #expect — assert kinds and names component-wise.
        #expect(MusicBrainzParse.creditPairs(from: Data()).isEmpty)
        #expect(MusicBrainzParse.creditPairs(from: Data(#"{"relations":[]}"#.utf8)).isEmpty)
        #expect(MusicBrainzParse.creditPairs(relations: [
            ["type": "producer"],
            ["type": "engineer", "artist": ["name": "  "]],
            ["type": "remixer", "artist": ["name": "Skip"]],
        ]).map(\.0) == [])
        #expect(MusicBrainzParse.workIDs(from: Data()) == [])
        let recordingRels = Data(#"""
        {"relations":[
          {"type":"producer","artist":{"name":"Greg Wells"}},
          {"type":"engineer","artist":{"name":"Tom Elmhirst"}},
          {"type":"performance","work":{"id":"bbbbbbbb-cccc-dddd-eeee-ffffffffffff","title":"Hello"}},
          {"type":"wikipedia","url":{"resource":"https://en.wikipedia.org/wiki/Hello"}}
        ]}
        """#.utf8)
        let recordingPairs = MusicBrainzParse.creditPairs(from: recordingRels)
        #expect(recordingPairs.map(\.0) == [.producer, .engineer])
        #expect(recordingPairs.map(\.1) == ["Greg Wells", "Tom Elmhirst"])
        #expect(MusicBrainzParse.workIDs(from: recordingRels) == ["bbbbbbbb-cccc-dddd-eeee-ffffffffffff"])
        let workJSON = Data(#"""
        {"relations":[{"type":"composer","artist":{"name":"Adele"}},{"type":"lyricist","artist":{"name":"Adele Adkins"}}]}
        """#.utf8)
        let workPairs = MusicBrainzParse.creditPairs(from: workJSON)
        #expect(workPairs.map(\.0) == [.composer, .lyricist])
        #expect(workPairs.map(\.1) == ["Adele", "Adele Adkins"])

        guard case .ready(let withCredits) = MusicInsightMerge.insight(
            query: query, itunes: nil, track: nil, artist: nil, album: nil, recording: nil, archiveCover: nil,
            creditLines: [MusicInsightCreditLine(kind: .songwriter, names: ["Abel Tesfaye"])]
        ) else {
            Issue.record("credits are a body")
            return
        }
        #expect(withCredits.creditsText == "Songwriter — Abel Tesfaye")
        #expect(!(withCredits.creditsText.localizedCaseInsensitiveContains("published history")))
        #expect(!(withCredits.creditsText.localizedCaseInsensitiveContains("not enough")))

        let stub = FetchStub()
        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","collectionId":1394076344,"trackId":1549915519,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("song", http(#"""
        <html><script type="application/json" id="serialized-server-data">[{"items":[{"name":"Abel Tesfaye","roleNames":["Songwriter"]},{"name":"Doc McKinney","roleNames":["Producer"]}]}]</script></html>
        """#))
        let withSong = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let songInsight) = withSong else { Issue.record("\(withSong)"); return }
        #expect(songInsight.creditLines.map(\.kind) == [.songwriter, .producer])
        #expect(songInsight.creditLines.first?.names == ["Abel Tesfaye"])
        let songURLs = await stub.urls
        #expect(songURLs.contains { $0.contains("music.apple.com/us/song/1549915519") })

        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","collectionId":1394076344,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        let missingTrack = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let noTrack) = missingTrack else { Issue.record("\(missingTrack)"); return }
        #expect(noTrack.creditLines == [])
        let afterMissing = await stub.urls
        #expect(afterMissing.filter { $0.contains("/song/") }.count == 1, "missing trackId must not fetch the song page again")

        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","trackId":1549915519,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("song", MusicInsightHTTP(status: 404, body: Data("missing".utf8)))
        let notFound = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let empty404) = notFound else { Issue.record("\(notFound)"); return }
        #expect(empty404.creditLines == [])
        #expect(!(empty404.creditsText.localizedCaseInsensitiveContains("published history")))

        await stub.set("song", http(#"""
        <html><script type="application/json" id="serialized-server-data">[{"pageFeatureName":"credits_detail"}]</script></html>
        """#))
        let emptyPage = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let noCredits) = emptyPage else { Issue.record("\(emptyPage)"); return }
        #expect(noCredits.creditLines == [])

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
        guard case .ready(let mbInsight) = fromMB else { Issue.record("\(fromMB)"); return }
        #expect(mbInsight.creditLines.map(\.kind) == [.composer, .lyricist, .producer])
        #expect(mbInsight.creditLines.first(where: { $0.kind == .composer })?.names == ["Abel Tesfaye"])
        let mbURLs = await stub.urls
        #expect(mbURLs.contains { $0.contains("/work/\(workID)") })

        await stub.set("lookup", http(#"""
        {"relations":[{"type":"composer","artist":{"name":"Abel Tesfaye"}},{"type":"performance","work":{"id":"\#(workID)"}}]}
        """#))
        let writingPresent = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let noWorkHop) = writingPresent else { Issue.record("\(writingPresent)"); return }
        #expect(noWorkHop.creditLines.map(\.kind) == [.composer])
        let afterWriting = await stub.urls
        #expect(afterWriting.filter { $0.contains("/work/") }.count == 1, "writing credits on the recording skip a second work hop")

        await stub.set("lookup", http(#"""
        {"relations":[{"type":"wikipedia","url":{"resource":"https://en.wikipedia.org/wiki/Echoes_of_Silence"}}]}
        """#))
        await stub.set("wiki", http(#"{"type":"standard","extract":"The debut mixtape by the Weeknd."}"#))
        let mbMiss = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let noMBCredits) = mbMiss else { Issue.record("\(mbMiss)"); return }
        #expect(noMBCredits.creditLines == [])
        #expect(noMBCredits.background == "The debut mixtape by the Weeknd.")
        #expect(!(noMBCredits.creditsText.localizedCaseInsensitiveContains("not enough published")))

        let studioQuery = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        let liveGig = MusicBrainzHit.make(id: "bbbbbbbb-cccc-dddd-eeee-ffffffffffff", title: "Hello", artist: "Adele", album: "2016-07-30: SAP Center", date: "2016-07-30", disambiguation: "live, 2016-07-30: SAP Center, San Jose, CA, USA")
        let studioHit = MusicBrainzHit.make(id: mbID, title: "Hello", artist: "Adele", album: "25", date: "2015-10-23", label: "XL", rg: "11111111-2222-3333-4444-555555555555")
        #expect(MusicBrainzRecordingPick.pick([liveGig, studioHit], query: studioQuery)?.id == studioHit.id)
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
        guard case .ready(let studioInsight) = studioLoad else { Issue.record("\(studioLoad)"); return }
        #expect(studioInsight.disambiguation == "")
        #expect(studioInsight.creditLines.map(\.kind) == [.songwriter, .producer])
        #expect(studioInsight.creditLines.first(where: { $0.kind == .producer })?.names == ["Greg Kurstin"])
        let studioLookup = await stub.urls
        #expect(studioLookup.contains { $0.contains("/recording/\(mbID)") })
        #expect(!(studioLookup.contains { $0.contains("/recording/\(liveGig.id)") }))

        let liveQuery = MusicInsightQuery.Request(artist: "Adele", title: "Hello (Live)", album: "25")
        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"Adele","trackName":"Hello","collectionName":"25","artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("lookup", http(#"""
        {"relations":[{"type":"producer","artist":{"name":"Live Board"}}]}
        """#))
        let liveLoad = await MusicInsightClient.load(liveQuery, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready(let liveInsight) = liveLoad else { Issue.record("\(liveLoad)"); return }
        #expect(liveInsight.disambiguation == liveGig.disambiguation)
        #expect(liveInsight.creditLines.first(where: { $0.kind == .producer })?.names == ["Live Board"])
        let liveLookup = await stub.urls
        #expect(liveLookup.contains { $0.contains("/recording/\(liveGig.id)") })
    }

    @Test func audioDBParseTreatsNullAndEmptyObjectsAsMissing() {
        #expect(AudioDBParse.track(from: Data(#"{"track":null}"#.utf8)) == nil)
        #expect(AudioDBParse.track(from: Data(#"{"track":[{}]}"#.utf8)) == nil)
        #expect(AudioDBParse.track(from: Data("nope".utf8)) == nil)
        let track = AudioDBParse.track(from: Data(#"""
        {"track":[{"idAlbum":"2115888","strAlbum":"Echoes of Silence","strDescriptionEN":"null","strTrackThumb":"https://example.com/t.jpg"}]}
        """#.utf8))
        #expect(track?.albumID == "2115888")
        #expect(track?.album == "Echoes of Silence")
        #expect(track?.description == "")
        #expect(AudioDBParse.artist(from: Data(#"{"artists":null}"#.utf8)) == nil)
        let artist = AudioDBParse.artist(from: Data(#"""
        {"artists":[{"strBiographyEN":"A singer.","strArtistFanart":"https://example.com/f.jpg","strGenre":"R&B","strStyle":"","strMood":"Dark"}]}
        """#.utf8))
        #expect(artist?.biography == "A singer.")
        #expect(artist?.mood == "Dark")
        #expect(AudioDBParse.album(from: Data(#"{"album":[{"strLabel":"null"}]}"#.utf8)) == nil)
        let album = AudioDBParse.album(from: Data(#"""
        {"album":[{"strDescriptionEN":"Mixtape.","strAlbumThumb":"https://example.com/a.jpg","strLabel":"Republic","intYearReleased":"2011","strGenre":"R&B","strStyle":"Alt","strMood":"Night"}]}
        """#.utf8))
        #expect(album?.year == "2011")
        #expect(album?.label == "Republic")
    }

    @Test func musicBrainzParseTakesTheFirstFoldedRecording() {
        let data = Data(#"""
        {"recordings":[
          {"title":"Other","artist-credit":[{"name":"The Weeknd"}]},
          {"title":"Echoes of Silence","artist-credit":[]},
          {"title":"Echoes of Silence","artist-credit":[{"name":"The Weeknd"}],"releases":[{"title":"Echoes of Silence","date":"2011-12-21","label-info":[{"label":{"name":"XO"}}],"release-group":{"id":"cc197bad-dc9c-440d-a5b5-d52ba2e14234"}}]}
        ]}
        """#.utf8)
        let hit = MusicBrainzParse.hit(from: data, query: query)
        #expect(hit?.label == "XO")
        #expect(hit?.album == "Echoes of Silence")
        #expect(MusicBrainzParse.hit(from: Data(#"{"recordings":[]}"#.utf8), query: query) == nil)
        #expect(MusicBrainzParse.hit(from: Data(), query: query) == nil)
        #expect(MusicBrainzParse.recording(["title": "Only"]) == nil)
        #expect(MusicInsightEndpoint.musicBrainz(query)?.absoluteString.contains("limit=10") == true)
        // No album → no release: constraint (artist + title only).
        #expect(!(MusicInsightEndpoint.musicBrainz(query)?.absoluteString.contains("release:") == true))
        // Decorated Music album → lookupAlbum in release: (anniversary noise stripped).
        let dsotmAlbum = MusicInsightQuery.Request(
            artist: "Pink Floyd",
            title: "Time",
            album: "The Dark Side of the Moon (50th anniversary) [Remastered]"
        )
        let mbURL = MusicInsightEndpoint.musicBrainz(dsotmAlbum)
        let mbDecoded = mbURL?.absoluteString.removingPercentEncoding ?? ""
        #expect(mbDecoded.contains("release:\"The Dark Side of the Moon\""), "\(mbDecoded)")
        #expect(!(mbDecoded.contains("50th")), "\(mbDecoded)")
        #expect(!(mbDecoded.contains("Remastered")), "\(mbDecoded)")
    }
}
