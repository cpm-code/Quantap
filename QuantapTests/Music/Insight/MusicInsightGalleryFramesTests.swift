@testable import Quantap
import XCTest

extension MusicInsightTests {
    func testWikipediaAndAudioDBSupplyGalleryFrames() {
        let wiki = Data(#"""
        {"type":"standard","title":"Come Together","extract":"A song.",
         "originalimage":{"source":"http://upload.wikimedia.org/wikipedia/en/a.jpg"},
         "thumbnail":{"source":"https://upload.wikimedia.org/wikipedia/en/thumb.jpg"}}
        """#.utf8)
        XCTAssertEqual(
            WikipediaParse.imageURL(from: wiki)?.absoluteString,
            "https://upload.wikimedia.org/wikipedia/en/a.jpg"
        )
        XCTAssertEqual(WikipediaParse.images(from: wiki).first?.role, .photo)
        XCTAssertNil(WikipediaParse.imageURL(from: Data(#"{"type":"disambiguation","originalimage":{"source":"https://x"}}"#.utf8)))
        XCTAssertEqual(WikipediaParse.images(from: Data()), [])

        let artist = AudioDBParse.artist(from: Data(#"""
        {"artists":[{"strBiographyEN":"Bio","strArtistFanart":"https://example.com/f1.jpg",
          "strArtistFanart2":"https://example.com/f2.jpg","strArtistThumb":"https://example.com/t.jpg",
          "strGenre":"","strStyle":"","strMood":""}]}
        """#.utf8))
        XCTAssertEqual(artist?.gallery, ["https://example.com/f2.jpg", "https://example.com/t.jpg"])
        let album = AudioDBParse.album(from: Data(#"""
        {"album":[{"strAlbum":"Trilogy","strDescriptionEN":"Notes","strAlbumThumb":"https://example.com/a.jpg",
          "strAlbumThumbHQ":"https://example.com/hq.jpg","strAlbumCDart":"https://example.com/cd.png",
          "strAlbumSpine":"https://example.com/spine.jpg","strLabel":"","intYearReleased":"",
          "strGenre":"","strStyle":"","strMood":""}]}
        """#.utf8))
        XCTAssertEqual(album?.title, "Trilogy")
        XCTAssertEqual(album?.gallery.count, 3)
        let frames = AudioDBParse.images(
            track: AudioDBTrack(albumID: "1", album: "Trilogy", description: "", thumb: "https://example.com/track.jpg"),
            artist: artist,
            album: album,
            queryAlbum: "Trilogy"
        )
        XCTAssertTrue(frames.contains { $0.role == .cover && $0.url.absoluteString.contains("a.jpg") })
        XCTAssertTrue(frames.contains { $0.role == .medium })
        XCTAssertTrue(frames.contains { $0.role == .spine })
        XCTAssertEqual(frames.filter { $0.role == .fanart }.count, 3)
        // Wrong album packaging omitted; fanart still allowed.
        let wrong = AudioDBParse.images(
            track: AudioDBTrack(albumID: "2", album: "Pulse", description: "", thumb: "https://example.com/pulse-track.jpg"),
            artist: artist,
            album: AudioDBAlbum(
                title: "Pulse",
                description: "",
                thumb: "https://example.com/pulse.jpg",
                gallery: ["https://example.com/pulse-cd.png", "https://example.com/pulse-spine.jpg"],
                label: "", year: "", genre: "", style: "", mood: ""
            ),
            queryAlbum: "The Wall"
        )
        XCTAssertFalse(wrong.contains { $0.role == .cover || $0.role == .medium || $0.role == .spine })
        XCTAssertEqual(wrong.filter { $0.role == .fanart }.count, 3)
    }

    func testItunesParseSkipsIncompleteRowsAndMatchesTheFoldedTitle() {
        let data = Data(#"""
        {"results":[
          {"artistName":"Someone","collectionName":"Other"},
          {"artistName":"The Weeknd","trackName":"Echoes of Silence (Remastered)","collectionName":"Trilogy","primaryGenreName":"R&B","releaseDate":"2012-11-13T08:00:00Z","trackNumber":7,"trackCount":30,"collectionId":4242,"trackId":8881,"artworkUrl100":"https://example.com/100x100bb.jpg"},
          "nope"
        ]}
        """#.utf8)
        let songs = ITunesSearchParse.songs(from: data)
        XCTAssertEqual(songs.count, 1)
        let hit = ITunesSearchParse.match(songs, query: query)
        XCTAssertEqual(hit?.album, "Trilogy")
        XCTAssertEqual(hit?.trackNumber, 7)
        XCTAssertEqual(hit?.collectionID, 4_242)
        XCTAssertEqual(hit?.trackID, 8_881)
        XCTAssertNil(ITunesSearchParse.match(songs, query: MusicInsightQuery.Request(artist: "Adele", title: "Hello")))
        let playingAlbum = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        XCTAssertEqual(ITunesSearchParse.match(songs, query: playingAlbum)?.album, "Trilogy")
        let other = ITunesSong(artist: "The Weeknd", title: "Echoes of Silence", album: "Hits", genre: "", releaseDate: "", trackNumber: 1, trackCount: 1, artwork: "")
        XCTAssertEqual(ITunesSearchParse.match([other] + songs, query: playingAlbum)?.album, "Trilogy")
        // Album known + only album-loose hits → nil (Credits / cover: empty beats wrong).
        XCTAssertNil(ITunesSearchParse.match([other], query: playingAlbum))
        guard case .ready(let named) = MusicInsightMerge.make(query: MusicInsightQuery.Request(artist: query.artist, title: query.title, album: "Echoes of Silence (2011 Remaster)"), itunes: songs[0]) else {
            return XCTFail("playing album wins")
        }
        XCTAssertEqual(named.album, "Echoes of Silence (2011 Remaster)")
        XCTAssertEqual(ITunesSearchParse.songs(from: Data("[]".utf8)), [])
        XCTAssertEqual(ITunesSearchParse.songs(from: Data()), [])
    }

    func testAppleMusicEditorialParsesPresentAbsentEmptyAndNonFinite() {
        XCTAssertFalse(AppleMusicEditorialParse.acceptsCollectionID(0))
        XCTAssertFalse(AppleMusicEditorialParse.acceptsCollectionID(-1))
        XCTAssertFalse(AppleMusicEditorialParse.acceptsCollectionID(Int.min))
        XCTAssertFalse(AppleMusicEditorialParse.acceptsCollectionID(Int.max))
        XCTAssertTrue(AppleMusicEditorialParse.acceptsCollectionID(1_394_076_344))
        XCTAssertEqual(AppleMusicEditorialParse.collectionID(nil), 0)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID(""), 0)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID("  "), 0)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID("null"), 0)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID("nope"), 0)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID(-3), 0)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID(0), 0)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID(NSNumber(value: Double.nan)), 0)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID(NSNumber(value: Double.infinity)), 0)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID(NSNumber(value: -Double.infinity)), 0)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID(1_394_076_344), 1_394_076_344)
        XCTAssertEqual(AppleMusicEditorialParse.collectionID("1394076344"), 1_394_076_344)
        XCTAssertNil(MusicInsightEndpoint.appleMusicAlbum(collectionID: 0, country: "US"))
        XCTAssertNil(MusicInsightEndpoint.appleMusicAlbum(collectionID: -9, country: "US"))
        XCTAssertNil(MusicInsightEndpoint.appleMusicAlbumRequest(collectionID: 0, country: "US", userAgent: "Q"))
        XCTAssertEqual(
            MusicInsightEndpoint.appleMusicAlbum(collectionID: 1_394_076_344, country: "us")?.absoluteString,
            "https://music.apple.com/us/album/1394076344"
        )
        XCTAssertEqual(AppleMusicEditorialParse.text(nil), "")
        XCTAssertEqual(AppleMusicEditorialParse.text(""), "")
        XCTAssertEqual(AppleMusicEditorialParse.text("   "), "")
        XCTAssertEqual(AppleMusicEditorialParse.text("null"), "")
        XCTAssertEqual(AppleMusicEditorialParse.text("Short."), "")
        XCTAssertEqual(AppleMusicEditorialParse.text("℗ 2018 Alexis Ffrench"), "")
        XCTAssertEqual(AppleMusicEditorialParse.text("August 31, 2018\n12 songs, 41 minutes\n℗ 2018 Alexis Ffrench"), "")
        let prose = "After quietly making waves for more than a decade with his solo albums, UK pianist Alexis Ffrench performs with two symphony orchestras."
        XCTAssertEqual(AppleMusicEditorialParse.text(prose), prose)
        XCTAssertEqual(
            AppleMusicEditorialParse.text("<p>After quietly making waves for more than a decade with his solo albums, UK pianist Alexis Ffrench performs.</p>"),
            "After quietly making waves for more than a decade with his solo albums, UK pianist Alexis Ffrench performs."
        )
        XCTAssertEqual(AppleMusicEditorialChrome.albumSectionTitle, "Album")
        XCTAssertEqual(AppleMusicEditorialChrome.trackSectionTitle, "Track")
        XCTAssertEqual(AppleMusicEditorialChrome.albumHeading(""), "Album")
        XCTAssertEqual(AppleMusicEditorialChrome.albumHeading("—"), "Album")
        XCTAssertEqual(AppleMusicEditorialChrome.albumHeading(" Evolution "), "Evolution")
        XCTAssertFalse(AppleMusicEditorialChrome.albumSectionTitle.localizedCaseInsensitiveContains("Story"))
        XCTAssertFalse(AppleMusicEditorialChrome.trackSectionTitle.localizedCaseInsensitiveContains("Story"))
        XCTAssertEqual(AppleMusicEditorialChrome.creditsSectionTitle, "Credits")
        XCTAssertEqual(MusicInsightCreditsChrome.sectionTitle, "Credits")
        XCTAssertFalse(AppleMusicEditorialChrome.creditsSectionTitle.localizedCaseInsensitiveContains("Story"))
        XCTAssertEqual(MusicInsightBackgroundChrome.sectionTitle, "Background")
        XCTAssertFalse(MusicInsightBackgroundChrome.sectionTitle.localizedCaseInsensitiveContains("Story"))
        XCTAssertEqual(MusicInsightBackgroundChrome.sourceCaption(.grokipedia), MusicInsightSource.grokipedia.rawValue)
        XCTAssertEqual(MusicInsightSource.grokipedia.rawValue, "Grokipedia")
        XCTAssertEqual(MusicInsightBackgroundChrome.sourceCaption(.wikipedia), MusicInsightSource.wikipedia.rawValue)
        XCTAssertEqual(MusicInsightBackgroundChrome.sourceCaption(.audioDB), MusicInsightSource.audioDB.rawValue)
        for branch in MusicInsightBackgroundChrome.Branch.allCases {
            switch branch {
            case .grokipedia:
                XCTAssertEqual(
                    MusicInsightBackgroundChrome.branch(
                        grokipedia: "Grok page.",
                        wikiExtract: "Wiki page.",
                        audioDBDescription: "AudioDB."
                    ),
                    branch
                )
                XCTAssertEqual(MusicInsightBackgroundChrome.source(for: branch), .grokipedia)
            case .wikipedia:
                XCTAssertEqual(MusicInsightBackgroundChrome.branch(wikiExtract: "Wiki page.", audioDBDescription: "AudioDB."), branch)
                XCTAssertEqual(
                    MusicInsightBackgroundChrome.branch(
                        grokipedia: "  ",
                        wikiExtract: "Wiki page.",
                        audioDBDescription: "AudioDB."
                    ),
                    branch
                )
                XCTAssertEqual(MusicInsightBackgroundChrome.source(for: branch), .wikipedia)
            case .audioDB:
                XCTAssertEqual(
                    MusicInsightBackgroundChrome.branch(wikiExtract: "  ", audioDBDescription: "AudioDB track note."),
                    branch
                )
                XCTAssertEqual(MusicInsightBackgroundChrome.source(for: branch), .audioDB)
            case .empty:
                XCTAssertEqual(MusicInsightBackgroundChrome.branch(wikiExtract: "", audioDBDescription: "  "), branch)
                XCTAssertEqual(MusicInsightBackgroundChrome.branch(grokipedia: " ", wikiExtract: "", audioDBDescription: ""), branch)
                XCTAssertNil(MusicInsightBackgroundChrome.source(for: branch))
            }
        }
        XCTAssertFalse(AppleMusicEditorialParse.acceptsTrackID(0))
        XCTAssertFalse(AppleMusicEditorialParse.acceptsTrackID(-1))
        XCTAssertFalse(AppleMusicEditorialParse.acceptsTrackID(Int.max))
        XCTAssertTrue(AppleMusicEditorialParse.acceptsTrackID(1_549_915_519))
        XCTAssertEqual(AppleMusicEditorialParse.trackID(nil), 0)
        XCTAssertEqual(AppleMusicEditorialParse.trackID(NSNumber(value: Double.nan)), 0)
        XCTAssertEqual(AppleMusicEditorialParse.trackID("1549915519"), 1_549_915_519)
        XCTAssertNil(MusicInsightEndpoint.appleMusicSong(trackID: 0, country: "US"))
        XCTAssertNil(MusicInsightEndpoint.appleMusicSongRequest(trackID: 0, country: "US", userAgent: "Q"))
        XCTAssertEqual(
            MusicInsightEndpoint.appleMusicSong(trackID: 1_549_915_519, country: "gb")?.absoluteString,
            "https://music.apple.com/gb/song/1549915519"
        )

        let page = Data(#"""
        <html><script type="application/json" id="serialized-server-data">[{"data":{"sections":[{"items":[{"modalPresentationDescriptor":{"paragraphText":"After quietly making waves for more than a decade with his solo albums, UK pianist, composer, and arranger Alexis Ffrench performs with two symphony orchestras to breathtaking effect."}}]}]}}]</script></html>
        """#.utf8)
        let parsed = AppleMusicEditorialParse.fromPage(page)
        XCTAssertTrue(parsed.album.contains("After quietly making waves"))
        XCTAssertEqual(parsed.track, "")
        XCTAssertTrue(parsed.hasBody)
        XCTAssertEqual(AppleMusicEditorialParse.fromPage(Data()), .empty)
        XCTAssertEqual(AppleMusicEditorialParse.fromPage(Data("not-json".utf8)), .empty)
        let copyrightJSON = Data(#"""
        {"modalPresentationDescriptor":{"paragraphText":"August 31, 2018\n12 songs, 41 minutes\n℗ 2018 Label"}}
        """#.utf8)
        XCTAssertEqual(AppleMusicEditorialParse.fromPage(copyrightJSON), .empty)
        let editorialJSON = Data(#"""
        {"editorialNotes":{"standard":"After quietly making waves for more than a decade with his solo albums, UK pianist Alexis Ffrench performs with orchestras.","short":"A short blurb that is still long enough to clear the prose floor here."},"songEditorialNotes":"After quietly making waves for more than a decade with his solo albums, UK pianist Alexis Ffrench performs with orchestras."}
        """#.utf8)
        let notes = AppleMusicEditorialParse.fromPage(editorialJSON)
        XCTAssertTrue(notes.album.contains("After quietly making waves"))
        XCTAssertFalse(notes.album.contains("short blurb"), "standard must win over short when both clear the prose floor")
        XCTAssertEqual(notes.track, "", "track prose that repeats the album editorial is dropped")
        // short-only page still fills album when standard/paragraph are absent.
        let shortOnly = Data(#"""
        {"editorialNotes":{"short":"A short blurb that is still long enough to clear the prose floor here."}}
        """#.utf8)
        let shortNotes = AppleMusicEditorialParse.fromPage(shortOnly)
        XCTAssertTrue(shortNotes.album.contains("short blurb"))
        XCTAssertEqual(shortNotes.track, "")

        guard case .ready(let withEditorial) = MusicInsightMerge.insight(
            query: query, itunes: nil, track: nil, artist: nil, album: nil, recording: nil, archiveCover: nil,
            albumBackground: "Wikipedia album page.",
            editorial: AppleMusicEditorial(album: prose, track: "")
        ) else {
            return XCTFail("editorial is a body")
        }
        XCTAssertEqual(withEditorial.editorialNotes, prose)
        XCTAssertEqual(withEditorial.albumNotes, prose)
        XCTAssertTrue(withEditorial.sources.contains(.itunes))
        guard case .ready(let absent) = MusicInsightMerge.insight(
            query: query, itunes: nil, track: nil, artist: nil, album: nil, recording: nil, archiveCover: nil,
            albumBackground: "Wikipedia album page that is long enough.",
            editorial: .empty
        ) else {
            return XCTFail("wikipedia album still fills")
        }
        XCTAssertEqual(absent.editorialNotes, "")
        XCTAssertEqual(absent.albumNotes, "Wikipedia album page that is long enough.")
    }

    func testClientLoadsAppleMusicEditorialWhenCollectionIDIsPresent() async {
        let stub = FetchStub()
        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","collectionId":1394076344,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("editorial", http(#"""
        <html><script type="application/json" id="serialized-server-data">[{"data":{"sections":[{"items":[{"modalPresentationDescriptor":{"paragraphText":"After quietly making waves for more than a decade with his solo albums, UK pianist, composer, and arranger Alexis Ffrench performs with two symphony orchestras to breathtaking effect."}}]}]}}]</script></html>
        """#))
        let load = await MusicInsightClient.load(query, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await stub.fetch($0) })
        guard case .ready(let insight) = load else { return XCTFail("\(load)") }
        XCTAssertTrue(insight.editorialNotes.contains("After quietly making waves"))
        XCTAssertEqual(insight.albumNotes, insight.editorialNotes)
        let urls = await stub.urls
        XCTAssertTrue(urls.contains { $0.contains("music.apple.com/us/album/1394076344") })

        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","collectionId":0,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        let skipped = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready = skipped else { return XCTFail("\(skipped)") }
        let after = await stub.urls
        let editorialFetches = after.filter { $0.contains("music.apple.com") }
        XCTAssertEqual(editorialFetches.count, 1, "non-finite collectionId must not fetch the album page again")
        XCTAssertFalse(after.contains { $0.contains("/song/") }, "missing trackId must not fetch the song page")
    }
}

extension MusicInsightTests {
    func testGrokipediaLeadWinsWhenTheSongPageMatches() async {
        let adele = MusicInsightQuery.Request(artist: "Adele", title: "Someone Like You", album: "21")
        XCTAssertNil(MusicInsightEndpoint.grokipediaSearch(
            MusicInsightQuery.Request(artist: " ", title: " "),
            userAgent: "Q"
        ))
        XCTAssertNil(MusicInsightEndpoint.grokipediaPage(slug: "  ", userAgent: "Q"))
        let search = MusicInsightEndpoint.grokipediaSearch(adele, userAgent: "Q")
        XCTAssertEqual(search?.url?.host, "grokipedia.com")
        XCTAssertTrue(search?.url?.absoluteString.contains("/api/full-text-search") == true)
        XCTAssertTrue(search?.url?.query?.contains("limit=5") == true)
        XCTAssertTrue(search?.url?.query?.contains("offset=0") == true)
        XCTAssertEqual(search?.value(forHTTPHeaderField: "Accept"), "application/json")
        let page = MusicInsightEndpoint.grokipediaPage(slug: "Someone_like_You_(Adele_song)", userAgent: "Q")
        XCTAssertEqual(page?.url?.host, "grokipedia.com")
        XCTAssertTrue(page?.url?.absoluteString.contains("page-preview") == true)
        XCTAssertTrue(page?.url?.absoluteString.contains("slug=Someone_like_You_%28Adele_song%29") == true)
        XCTAssertFalse(page?.url?.absoluteString.contains("slug=Someone_like_You_(Adele_song)") == true)

        let hits = GrokipediaParse.searchHits(from: Data(#"""
        {"results":[
          {"slug":"","title":"Dropped"},
          {"slug":"someone_like_you_(book)","title":"Someone Like You (book)"},
          {"slug":"Someone_like_You_(Adele_song)","title":"Someone like You (Adele song)"},
          {"slug":"no-title"}
        ]}
        """#.utf8))
        XCTAssertEqual(GrokipediaParse.matchingSlug(hits: hits, query: adele), "Someone_like_You_(Adele_song)")
        XCTAssertEqual(GrokipediaParse.matchingSlug(hits: [], query: adele), "")
        XCTAssertEqual(GrokipediaParse.searchHits(from: Data("[]".utf8)).count, 0)
        XCTAssertEqual(GrokipediaParse.searchHits(from: Data()).count, 0)
        XCTAssertEqual(GrokipediaParse.matchingSlug(hits: [("someone_like_you_(book)", "Someone Like You (book)")], query: adele), "")
        XCTAssertEqual(
            GrokipediaParse.matchingSlug(
                hits: [
                    ("time_(song)", "Time (song)"),
                    ("time_(pink_floyd_song)", "Time (Pink Floyd song)"),
                ],
                query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time")
            ),
            "time_(pink_floyd_song)"
        )
        XCTAssertEqual(
            GrokipediaParse.matchingSlug(
                hits: [("time_(song)", "Time (song)")],
                query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time")
            ),
            "time_(song)"
        )
        XCTAssertEqual(
            GrokipediaParse.matchingSlug(
                hits: [("time_(2011_song)", "Time (2011 song)")],
                query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time")
            ),
            "time_(2011_song)"
        )
        XCTAssertEqual(
            GrokipediaParse.matchingSlug(
                hits: [("hello", "Hello")],
                query: MusicInsightQuery.Request(artist: "Adele", title: "Hello")
            ),
            "hello"
        )
        XCTAssertFalse(GrokipediaParse.songWithArtist("Time (Drake song)", query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time")))
        XCTAssertFalse(GrokipediaParse.songWithArtist("Time (Pink Floyd album)", query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time")))
        XCTAssertFalse(GrokipediaParse.songWithArtist("Other (Pink Floyd song)", query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time")))
        XCTAssertFalse(GrokipediaParse.bareSong("Time (film)", query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time")))
        XCTAssertNil(GrokipediaParse.trailingParenthetical("No paren"))
        XCTAssertNil(GrokipediaParse.trailingParenthetical("(only)"))
        XCTAssertTrue(GrokipediaParse.isRejectedKind("novel"))
        XCTAssertFalse(GrokipediaParse.isRejectedKind("song"))

        XCTAssertEqual(GrokipediaParse.pageContent(from: Data(#"{"found":false,"page":{"content":"Secret"}}"#.utf8)), "")
        XCTAssertEqual(GrokipediaParse.pageContent(from: Data(#"{"found":true}"#.utf8)), "")
        XCTAssertEqual(GrokipediaParse.pageContent(from: Data("nope".utf8)), "")
        let markdown = #"""
        # Someone Like You

        "Someone Like You" is a [piano](/page/Piano) ballad.[](https://example.com/a) ![cover](https://example.com/c.jpg)

        Second lead paragraph with **weight**.

        ## Background

        Written after a breakup.

        - Piano ballad
        - Released 2011

        ## Composition

        In A major.
        """#
        XCTAssertEqual(
            GrokipediaParse.lead(from: markdown),
            #"""
            "Someone Like You" is a piano ballad.

            Second lead paragraph with weight.

            ## Background

            Written after a breakup.

            • Piano ballad

            • Released 2011

            ## Composition

            In A major.
            """#.trimmingCharacters(in: .whitespacesAndNewlines)
        )
        XCTAssertEqual(GrokipediaParse.maxSections, 4)
        XCTAssertEqual(GrokipediaParse.listItem("- Piano"), "Piano")
        XCTAssertEqual(GrokipediaParse.listItem("* Star"), "Star")
        XCTAssertEqual(GrokipediaParse.listItem("1. First"), "First")
        XCTAssertNil(GrokipediaParse.listItem("not a list"))
        XCTAssertEqual(
            MusicInsightProseChrome.blocks(from: GrokipediaParse.lead(from: markdown)),
            [
                .paragraph("\"Someone Like You\" is a piano ballad."),
                .paragraph("Second lead paragraph with weight."),
                .heading("Background"),
                .paragraph("Written after a breakup."),
                .bullet("Piano ballad"),
                .bullet("Released 2011"),
                .heading("Composition"),
                .paragraph("In A major."),
            ]
        )
        XCTAssertEqual(GrokipediaParse.lead(from: "# Title only\n"), "")
        XCTAssertEqual(GrokipediaParse.lead(from: "Plain lead with **bold** and *italics*."), "Plain lead with bold and italics.")
        XCTAssertEqual(GrokipediaParse.pageContent(from: Data(#"{"page":{"content":"Bare lead."}}"#.utf8)), "Bare lead.")
        let long = String(repeating: "a", count: GrokipediaParse.leadLimit + 1)
        XCTAssertEqual(GrokipediaParse.lead(from: long).count, GrokipediaParse.leadLimit)
        XCTAssertFalse(GrokipediaParse.lead(from: long).hasSuffix("…"))
        XCTAssertEqual(GrokipediaParse.leadLimit, 6_000)

        // ≥2 of artist / album / track must appear in the actual page response.
        let adelePage = #"""
        # Someone Like You (Adele song)

        "Someone Like You" is a ballad by Adele from the album 21.
        """#
        XCTAssertEqual(GrokipediaParse.matchCount(in: adelePage, query: adele), 3)
        XCTAssertTrue(GrokipediaParse.acceptsResponse(adelePage, query: adele))
        XCTAssertTrue(GrokipediaParse.acceptsResponse("Adele recorded Someone Like You for 21.", query: adele))
        // Title alone is not enough — irrelevant search hits must stay out.
        XCTAssertFalse(GrokipediaParse.acceptsResponse("Someone Like You is a romantic comedy film.", query: adele))
        XCTAssertEqual(GrokipediaParse.matchCount(in: "Someone Like You is a romantic comedy film.", query: adele), 1)
        // Artist + track without album still clears the floor.
        XCTAssertTrue(GrokipediaParse.acceptsResponse("Someone Like You is a piano ballad by Adele.", query: adele))
        // Short album token must not match inside a year.
        XCTAssertFalse(GrokipediaParse.responseContains("released in 2011", "21"))
        XCTAssertTrue(GrokipediaParse.responseContains("from the album 21", "21"))
        XCTAssertFalse(GrokipediaParse.acceptsResponse("", query: adele))
        XCTAssertFalse(GrokipediaParse.acceptsResponse("Unrelated prose with no names.", query: adele))
        XCTAssertEqual(MusicInsightBackgroundChrome.proseScrollMaxHeight, 280)
        XCTAssertEqual(MusicInsightBackgroundChrome.proseScrollCharacterThreshold, 420)
        XCTAssertFalse(MusicInsightBackgroundChrome.needsProseScroll("short"))
        XCTAssertTrue(
            MusicInsightBackgroundChrome.needsProseScroll(
                String(repeating: "x", count: MusicInsightBackgroundChrome.proseScrollCharacterThreshold)
            )
        )

        let stub = FetchStub()
        await stub.set("itunes", http(#"{"results":[]}"#))
        await stub.set("grok-search", http(#"""
        {"results":[
          {"slug":"someone_like_you_(book)","title":"Someone Like You (book)"},
          {"slug":"Someone_like_You_(Adele_song)","title":"Someone like You (Adele song)"}
        ]}
        """#))
        await stub.set("grok-page", http(##"{"found":true,"page":{"content":"# Someone Like You (Adele song)\n\n\"Someone Like You\" is a [piano](/page/Piano) ballad by Adele from the album 21.[](https://example.com/a)\n\n## Background\n\nLater."}}"##))
        await stub.set("wiki", http(#"{"type":"standard","extract":"Wikipedia lead."}"#))
        await stub.set("wikisearch", http(#"["q",["Someone Like You"],[""],[""]]"#))
        let load = await MusicInsightClient.load(adele, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await stub.fetch($0) })
        guard case .ready(let insight) = load else { return XCTFail("\(load)") }
        XCTAssertEqual(
            insight.background,
            #"""
            "Someone Like You" is a piano ballad by Adele from the album 21.

            ## Background

            Later.
            """#.trimmingCharacters(in: .whitespacesAndNewlines)
        )
        XCTAssertEqual(insight.backgroundSource, .grokipedia)
        XCTAssertTrue(insight.sources.contains(.grokipedia))
        XCTAssertEqual(insight.albumNotes, "")
        let urls = await stub.urls
        XCTAssertTrue(urls.contains { $0.contains("grokipedia.com/api/full-text-search") })
        XCTAssertTrue(urls.contains { $0.contains("page-preview") && $0.contains("%28Adele_song%29") })
        XCTAssertFalse(urls.contains { $0.contains("someone_like_you_(book)") })

        let bookOnly = FetchStub()
        await bookOnly.set("itunes", http(#"{"results":[]}"#))
        await bookOnly.set("grok-search", http(#"""
        {"results":[{"slug":"someone_like_you_(book)","title":"Someone Like You (book)"}]}
        """#))
        await bookOnly.set("grok-page", http(#"{"found":true,"page":{"content":"A novel."}}"#))
        await bookOnly.set("wiki", http(#"{"type":"standard","extract":"Wikipedia lead."}"#))
        await bookOnly.set("wikisearch", http(#"["q",["Someone Like You"],[""],[""]]"#))
        let fallback = await MusicInsightClient.load(adele, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await bookOnly.fetch($0) })
        guard case .ready(let wiki) = fallback else { return XCTFail("\(fallback)") }
        XCTAssertEqual(wiki.background, "Wikipedia lead.")
        XCTAssertEqual(wiki.backgroundSource, .wikipedia)
        XCTAssertFalse(wiki.sources.contains(.grokipedia))
        let bookURLs = await bookOnly.urls
        XCTAssertFalse(bookURLs.contains { $0.contains("page-preview") })

        // Slug matched the song title, but the page body only names the track — reject.
        let weakBody = FetchStub()
        await weakBody.set("itunes", http(#"{"results":[]}"#))
        await weakBody.set("grok-search", http(#"""
        {"results":[{"slug":"Someone_like_You_(Adele_song)","title":"Someone like You (Adele song)"}]}
        """#))
        await weakBody.set("grok-page", http(##"{"found":true,"page":{"content":"# Someone Like You\n\n\"Someone Like You\" is a romantic novel adaptation."}}"##))
        await weakBody.set("wiki", http(#"{"type":"standard","extract":"Wikipedia lead."}"#))
        await weakBody.set("wikisearch", http(#"["q",["Someone Like You"],[""],[""]]"#))
        let weak = await MusicInsightClient.load(adele, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await weakBody.fetch($0) })
        guard case .ready(let weakInsight) = weak else { return XCTFail("\(weak)") }
        XCTAssertEqual(weakInsight.background, "Wikipedia lead.")
        XCTAssertEqual(weakInsight.backgroundSource, .wikipedia)
        XCTAssertFalse(weakInsight.sources.contains(.grokipedia))

        let missing = FetchStub()
        await missing.set("itunes", http(#"{"results":[]}"#))
        await missing.set("grok-search", http(#"""
        {"results":[{"slug":"Someone_like_You_(Adele_song)","title":"Someone like You (Adele song)"}]}
        """#))
        await missing.set("grok-page", http(#"{"found":false}"#))
        await missing.set("wiki", http(#"{"type":"standard","extract":"Wikipedia lead."}"#))
        await missing.set("wikisearch", http(#"["q",["Someone Like You"],[""],[""]]"#))
        let missed = await MusicInsightClient.load(adele, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await missing.fetch($0) })
        guard case .ready(let stillWiki) = missed else { return XCTFail("\(missed)") }
        XCTAssertEqual(stillWiki.background, "Wikipedia lead.")
        XCTAssertEqual(stillWiki.backgroundSource, .wikipedia)
    }

    func testAlbumWriteUpStaysWhenItIsNotTheTrackPage() {
        XCTAssertEqual(MusicInsightMerge.distinct("Same page.", from: "Same page."), "")
        XCTAssertEqual(MusicInsightMerge.distinct("  ", from: "Track"), "")
        XCTAssertEqual(MusicInsightMerge.distinct("The eleventh studio album.", from: "A Beatles song."), "The eleventh studio album.")
        XCTAssertNil(MusicInsightEndpoint.musicBrainzReleaseGroup(id: "nope", userAgent: "Q"))
        let releaseGroup = MusicInsightEndpoint.musicBrainzReleaseGroup(id: "cc197bad-dc9c-440d-a5b5-d52ba2e14234", userAgent: "Q")
        XCTAssertTrue(releaseGroup?.url?.absoluteString.contains("/release-group/") == true)
        XCTAssertTrue(
            releaseGroup?.url?.absoluteString.contains("inc=url-rels") == true,
            "album Wikipedia still uses release-group url-rels alone"
        )
        guard case .ready(let insight) = MusicInsightMerge.make(query: query, background: "A Beatles song.", albumBackground: "The eleventh studio album.") else {
            return XCTFail("album page is a body")
        }
        XCTAssertEqual(insight.background, "A Beatles song.")
        XCTAssertEqual(insight.albumNotes, "The eleventh studio album.")
        XCTAssertEqual(insight.sources, [.wikipedia])
        guard case .ready(let same) = MusicInsightMerge.insight(
            query: query, itunes: nil, track: nil, artist: nil, album: nil, recording: nil,
            archiveCover: URL(string: "https://example.com/c.jpg"),
            background: "Same page.",
            albumBackground: "Same page."
        ) else {
            return XCTFail("cover keeps the insight")
        }
        XCTAssertEqual(same.albumNotes, "")
    }

    func testClientLoadsTheAlbumPageBesideTheTrack() async {
        let stub = FetchStub()
        let group = "cc197bad-dc9c-440d-a5b5-d52ba2e14234"
        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Echoes of Silence","artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("mb", http(#"""
        {"recordings":[{"id":"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee","title":"Echoes of Silence","artist-credit":[{"name":"The Weeknd"}],"releases":[{"title":"Echoes of Silence","release-group":{"id":"\#(group)"}}]}]}
        """#))
        await stub.set("lookup", http(#"""
        {"relations":[{"type":"wikipedia","url":{"resource":"https://en.wikipedia.org/wiki/Echoes_of_Silence_(song)"}}]}
        """#))
        await stub.set("group", http(#"""
        {"relations":[{"type":"wikipedia","url":{"resource":"https://en.wikipedia.org/wiki/Echoes_of_Silence"}}]}
        """#))
        await stub.set("wikisearch", http(#"["q",["Echoes of Silence"],[""],[""]]"#))
        await stub.set("wiki", http(#"{"type":"standard","title":"Echoes of Silence (song)","extract":"A song from the mixtape.","originalimage":{"source":"https://upload.wikimedia.org/wikipedia/en/song.jpg"}}"#))
        await stub.set("albumwiki", http(#"{"type":"standard","title":"Echoes of Silence","extract":"The debut mixtape, released in 2011.","originalimage":{"source":"https://upload.wikimedia.org/wikipedia/en/album.jpg"}}"#))
        await stub.set("archive", http(#"""
        {"images":[{"front":true,"types":["Front"],"image":"https://coverartarchive.org/front.jpg","thumbnails":{"1200":"https://coverartarchive.org/front-1200.jpg"}}]}
        """#))
        let load = await MusicInsightClient.load(query, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await stub.fetch($0) })
        guard case .ready(let insight) = load else { return XCTFail("\(load)") }
        XCTAssertEqual(insight.album, "Echoes of Silence")
        XCTAssertEqual(insight.background, "A song from the mixtape.")
        XCTAssertEqual(insight.albumNotes, "The debut mixtape, released in 2011.")
        XCTAssertTrue(insight.images.contains { $0.source == .wikipedia })
        XCTAssertTrue(insight.images.contains { $0.source == .musicBrainz && $0.role == .cover })
        let urls = await stub.urls
        XCTAssertFalse(
            urls.contains { $0.contains("musicbrainz.org") && $0.contains("/release-group/\(group)") },
            "the playing album is not the first MusicBrainz release"
        )
        XCTAssertTrue(urls.contains { $0.contains("coverartarchive.org/release-group/\(group)") })
        XCTAssertTrue(urls.contains { $0.contains("Echoes%20of%20Silence%20album") || $0.contains("Echoes+of+Silence+album") })
    }
}
