@testable import Quantap
import Testing

extension MusicInsightTests {
    @Test func wikipediaAndAudioDBSupplyGalleryFrames() {
        let wiki = Data(#"""
        {"type":"standard","title":"Come Together","extract":"A song.",
         "originalimage":{"source":"http://upload.wikimedia.org/wikipedia/en/a.jpg"},
         "thumbnail":{"source":"https://upload.wikimedia.org/wikipedia/en/thumb.jpg"}}
        """#.utf8)
        #expect(WikipediaParse.imageURL(from: wiki)?.absoluteString == "https://upload.wikimedia.org/wikipedia/en/a.jpg")
        #expect(WikipediaParse.images(from: wiki).first?.role == .photo)
        #expect(WikipediaParse.imageURL(from: Data(#"{"type":"disambiguation","originalimage":{"source":"https://x"}}"#.utf8)) == nil)
        #expect(WikipediaParse.images(from: Data()) == [])

        let artist = AudioDBParse.artist(from: Data(#"""
        {"artists":[{"strBiographyEN":"Bio","strArtistFanart":"https://example.com/f1.jpg",
          "strArtistFanart2":"https://example.com/f2.jpg","strArtistThumb":"https://example.com/t.jpg",
          "strGenre":"","strStyle":"","strMood":""}]}
        """#.utf8))
        #expect(artist?.gallery == ["https://example.com/f2.jpg", "https://example.com/t.jpg"])
        let album = AudioDBParse.album(from: Data(#"""
        {"album":[{"strAlbum":"Trilogy","strDescriptionEN":"Notes","strAlbumThumb":"https://example.com/a.jpg",
          "strAlbumThumbHQ":"https://example.com/hq.jpg","strAlbumCDart":"https://example.com/cd.png",
          "strAlbumSpine":"https://example.com/spine.jpg","strLabel":"","intYearReleased":"",
          "strGenre":"","strStyle":"","strMood":""}]}
        """#.utf8))
        #expect(album?.title == "Trilogy")
        #expect(album?.gallery.count == 3)
        let frames = AudioDBParse.images(
            track: AudioDBTrack(albumID: "1", album: "Trilogy", description: "", thumb: "https://example.com/track.jpg"),
            artist: artist,
            album: album,
            queryAlbum: "Trilogy"
        )
        #expect(frames.contains { $0.role == .cover && $0.url.absoluteString.contains("a.jpg") })
        #expect(frames.contains { $0.role == .medium })
        #expect(frames.contains { $0.role == .spine })
        #expect(frames.filter { $0.role == .fanart }.count == 3)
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
        #expect(!(wrong.contains { $0.role == .cover || $0.role == .medium || $0.role == .spine }))
        #expect(wrong.filter { $0.role == .fanart }.count == 3)
    }

    @Test func itunesParseSkipsIncompleteRowsAndMatchesTheFoldedTitle() {
        let data = Data(#"""
        {"results":[
          {"artistName":"Someone","collectionName":"Other"},
          {"artistName":"The Weeknd","trackName":"Echoes of Silence (Remastered)","collectionName":"Trilogy","primaryGenreName":"R&B","releaseDate":"2012-11-13T08:00:00Z","trackNumber":7,"trackCount":30,"collectionId":4242,"trackId":8881,"artworkUrl100":"https://example.com/100x100bb.jpg"},
          "nope"
        ]}
        """#.utf8)
        let songs = ITunesSearchParse.songs(from: data)
        #expect(songs.count == 1)
        let hit = ITunesSearchParse.match(songs, query: query)
        #expect(hit?.album == "Trilogy")
        #expect(hit?.trackNumber == 7)
        #expect(hit?.collectionID == 4_242)
        #expect(hit?.trackID == 8_881)
        #expect(ITunesSearchParse.match(songs, query: MusicInsightQuery.Request(artist: "Adele", title: "Hello")) == nil)
        let playingAlbum = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        #expect(ITunesSearchParse.match(songs, query: playingAlbum)?.album == "Trilogy")
        let other = ITunesSong(artist: "The Weeknd", title: "Echoes of Silence", album: "Hits", genre: "", releaseDate: "", trackNumber: 1, trackCount: 1, artwork: "")
        #expect(ITunesSearchParse.match([other] + songs, query: playingAlbum)?.album == "Trilogy")
        // Album known + only album-loose hits → nil (Credits / cover: empty beats wrong).
        #expect(ITunesSearchParse.match([other], query: playingAlbum) == nil)
        // (with ...) duet tags match (feat. ...), multi-artist credits match, and artist-suffixed compilations match.
        let psbQuery = MusicInsightQuery.Request(
            artist: "Pet Shop Boys",
            title: "What Have I Done to Deserve This? (feat. Dusty Springfield)",
            album: "Actually"
        )
        let psbPrimary = ITunesSong(
            artist: "Dusty Springfield & Pet Shop Boys",
            title: "What Have I Done to Deserve This? (2001 Remaster)",
            album: "Actually (2018 Remaster)",
            genre: "", releaseDate: "", trackNumber: 1, trackCount: 1, artwork: ""
        )
        let psbWith = ITunesSong(
            artist: "Pet Shop Boys",
            title: "What Have I Done to Deserve This? (with Dusty Springfield)",
            album: "Actually (2018 Remaster)",
            genre: "", releaseDate: "", trackNumber: 1, trackCount: 1, artwork: ""
        )
        #expect(ITunesSearchParse.match([psbPrimary], query: psbQuery)?.artist == "Dusty Springfield & Pet Shop Boys")
        #expect(ITunesSearchParse.match([psbPrimary, psbWith], query: psbQuery)?.artist == "Pet Shop Boys")
        let eurythmicsQuery = MusicInsightQuery.Request(
            artist: "Eurythmics",
            title: "Sweet Dreams (Are Made of This)",
            album: "Greatest Hits"
        )
        let eurythmicsHit = ITunesSong(
            artist: "Eurythmics, Annie Lennox & Dave Stewart",
            title: "Sweet Dreams (Are Made of This)",
            album: "Greatest Hits - Eurythmics",
            genre: "", releaseDate: "", trackNumber: 1, trackCount: 1, artwork: ""
        )
        #expect(ITunesSearchParse.match([eurythmicsHit], query: eurythmicsQuery)?.album == "Greatest Hits - Eurythmics")
        guard case .ready(let named) = MusicInsightMerge.make(query: MusicInsightQuery.Request(artist: query.artist, title: query.title, album: "Echoes of Silence (2011 Remaster)"), itunes: songs[0]) else {
            Issue.record("playing album wins")
            return
        }
        #expect(named.album == "Echoes of Silence (2011 Remaster)")
        #expect(ITunesSearchParse.songs(from: Data("[]".utf8)) == [])
        #expect(ITunesSearchParse.songs(from: Data()) == [])
    }

    @Test func appleMusicEditorialParsesPresentAbsentEmptyAndNonFinite() {
        #expect(!(AppleMusicEditorialParse.acceptsCollectionID(0)))
        #expect(!(AppleMusicEditorialParse.acceptsCollectionID(-1)))
        #expect(!(AppleMusicEditorialParse.acceptsCollectionID(Int.min)))
        #expect(!(AppleMusicEditorialParse.acceptsCollectionID(Int.max)))
        #expect(AppleMusicEditorialParse.acceptsCollectionID(1_394_076_344))
        #expect(AppleMusicEditorialParse.collectionID(nil) == 0)
        #expect(AppleMusicEditorialParse.collectionID("") == 0)
        #expect(AppleMusicEditorialParse.collectionID("  ") == 0)
        #expect(AppleMusicEditorialParse.collectionID("null") == 0)
        #expect(AppleMusicEditorialParse.collectionID("nope") == 0)
        #expect(AppleMusicEditorialParse.collectionID(-3) == 0)
        #expect(AppleMusicEditorialParse.collectionID(0) == 0)
        #expect(AppleMusicEditorialParse.collectionID(NSNumber(value: Double.nan)) == 0)
        #expect(AppleMusicEditorialParse.collectionID(NSNumber(value: Double.infinity)) == 0)
        #expect(AppleMusicEditorialParse.collectionID(NSNumber(value: -Double.infinity)) == 0)
        #expect(AppleMusicEditorialParse.collectionID(1_394_076_344) == 1_394_076_344)
        #expect(AppleMusicEditorialParse.collectionID("1394076344") == 1_394_076_344)
        #expect(MusicInsightEndpoint.appleMusicAlbum(collectionID: 0, country: "US") == nil)
        #expect(MusicInsightEndpoint.appleMusicAlbum(collectionID: -9, country: "US") == nil)
        #expect(MusicInsightEndpoint.appleMusicAlbumRequest(collectionID: 0, country: "US", userAgent: "Q") == nil)
        #expect(MusicInsightEndpoint.appleMusicAlbum(collectionID: 1_394_076_344, country: "us")?.absoluteString == "https://music.apple.com/us/album/1394076344")
        #expect(AppleMusicEditorialParse.text(nil) == "")
        #expect(AppleMusicEditorialParse.text("") == "")
        #expect(AppleMusicEditorialParse.text("   ") == "")
        #expect(AppleMusicEditorialParse.text("null") == "")
        #expect(AppleMusicEditorialParse.text("Short.") == "")
        #expect(AppleMusicEditorialParse.text("℗ 2018 Alexis Ffrench") == "")
        #expect(AppleMusicEditorialParse.text("August 31, 2018\n12 songs, 41 minutes\n℗ 2018 Alexis Ffrench") == "")
        let prose = "After quietly making waves for more than a decade with his solo albums, UK pianist Alexis Ffrench performs with two symphony orchestras."
        #expect(AppleMusicEditorialParse.text(prose) == prose)
        #expect(AppleMusicEditorialParse.text("<p>After quietly making waves for more than a decade with his solo albums, UK pianist Alexis Ffrench performs.</p>") == "After quietly making waves for more than a decade with his solo albums, UK pianist Alexis Ffrench performs.")
        #expect(AppleMusicEditorialChrome.albumSectionTitle == "Album")
        #expect(AppleMusicEditorialChrome.trackSectionTitle == "Track")
        #expect(AppleMusicEditorialChrome.albumHeading("") == "Album")
        #expect(AppleMusicEditorialChrome.albumHeading("—") == "Album")
        #expect(AppleMusicEditorialChrome.albumHeading(" Evolution ") == "Evolution")
        #expect(!(AppleMusicEditorialChrome.albumSectionTitle.localizedCaseInsensitiveContains("Story")))
        #expect(!(AppleMusicEditorialChrome.trackSectionTitle.localizedCaseInsensitiveContains("Story")))
        #expect(AppleMusicEditorialChrome.creditsSectionTitle == "Credits")
        #expect(MusicInsightCreditsChrome.sectionTitle == "Credits")
        #expect(!(AppleMusicEditorialChrome.creditsSectionTitle.localizedCaseInsensitiveContains("Story")))
        #expect(MusicInsightBackgroundChrome.sectionTitle == "Background")
        #expect(!(MusicInsightBackgroundChrome.sectionTitle.localizedCaseInsensitiveContains("Story")))
        #expect(MusicInsightBackgroundChrome.sourceCaption(.grokipedia) == MusicInsightSource.grokipedia.rawValue)
        #expect(MusicInsightSource.grokipedia.rawValue == "Grokipedia")
        #expect(MusicInsightBackgroundChrome.sourceCaption(.wikipedia) == MusicInsightSource.wikipedia.rawValue)
        #expect(MusicInsightBackgroundChrome.sourceCaption(.audioDB) == MusicInsightSource.audioDB.rawValue)
        for branch in MusicInsightBackgroundChrome.Branch.allCases {
            switch branch {
            case .grokipedia:
                #expect(MusicInsightBackgroundChrome.branch(
                    grokipedia: "Grok page.",
                    wikiExtract: "Wiki page.",
                    audioDBDescription: "AudioDB."
                ) == branch)
                #expect(MusicInsightBackgroundChrome.source(for: branch) == .grokipedia)
            case .wikipedia:
                #expect(MusicInsightBackgroundChrome.branch(wikiExtract: "Wiki page.", audioDBDescription: "AudioDB.") == branch)
                #expect(MusicInsightBackgroundChrome.branch(
                    grokipedia: "  ",
                    wikiExtract: "Wiki page.",
                    audioDBDescription: "AudioDB."
                ) == branch)
                #expect(MusicInsightBackgroundChrome.source(for: branch) == .wikipedia)
            case .audioDB:
                #expect(MusicInsightBackgroundChrome.branch(wikiExtract: "  ", audioDBDescription: "AudioDB track note.") == branch)
                #expect(MusicInsightBackgroundChrome.source(for: branch) == .audioDB)
            case .empty:
                #expect(MusicInsightBackgroundChrome.branch(wikiExtract: "", audioDBDescription: "  ") == branch)
                #expect(MusicInsightBackgroundChrome.branch(grokipedia: " ", wikiExtract: "", audioDBDescription: "") == branch)
                #expect(MusicInsightBackgroundChrome.source(for: branch) == nil)
            }
        }
        #expect(!(AppleMusicEditorialParse.acceptsTrackID(0)))
        #expect(!(AppleMusicEditorialParse.acceptsTrackID(-1)))
        #expect(!(AppleMusicEditorialParse.acceptsTrackID(Int.max)))
        #expect(AppleMusicEditorialParse.acceptsTrackID(1_549_915_519))
        #expect(AppleMusicEditorialParse.trackID(nil) == 0)
        #expect(AppleMusicEditorialParse.trackID(NSNumber(value: Double.nan)) == 0)
        #expect(AppleMusicEditorialParse.trackID("1549915519") == 1_549_915_519)
        #expect(MusicInsightEndpoint.appleMusicSong(trackID: 0, country: "US") == nil)
        #expect(MusicInsightEndpoint.appleMusicSongRequest(trackID: 0, country: "US", userAgent: "Q") == nil)
        #expect(MusicInsightEndpoint.appleMusicSong(trackID: 1_549_915_519, country: "gb")?.absoluteString == "https://music.apple.com/gb/song/1549915519")

        let page = Data(#"""
        <html><script type="application/json" id="serialized-server-data">[{"data":{"sections":[{"items":[{"modalPresentationDescriptor":{"paragraphText":"After quietly making waves for more than a decade with his solo albums, UK pianist, composer, and arranger Alexis Ffrench performs with two symphony orchestras to breathtaking effect."}}]}]}}]</script></html>
        """#.utf8)
        let parsed = AppleMusicEditorialParse.fromPage(page)
        #expect(parsed.album.contains("After quietly making waves"))
        #expect(parsed.track == "")
        #expect(parsed.hasBody)
        #expect(AppleMusicEditorialParse.fromPage(Data()) == .empty)
        #expect(AppleMusicEditorialParse.fromPage(Data("not-json".utf8)) == .empty)
        let copyrightJSON = Data(#"""
        {"modalPresentationDescriptor":{"paragraphText":"August 31, 2018\n12 songs, 41 minutes\n℗ 2018 Label"}}
        """#.utf8)
        #expect(AppleMusicEditorialParse.fromPage(copyrightJSON) == .empty)
        let editorialJSON = Data(#"""
        {"editorialNotes":{"standard":"After quietly making waves for more than a decade with his solo albums, UK pianist Alexis Ffrench performs with orchestras.","short":"A short blurb that is still long enough to clear the prose floor here."},"songEditorialNotes":"After quietly making waves for more than a decade with his solo albums, UK pianist Alexis Ffrench performs with orchestras."}
        """#.utf8)
        let notes = AppleMusicEditorialParse.fromPage(editorialJSON)
        #expect(notes.album.contains("After quietly making waves"))
        #expect(!(notes.album.contains("short blurb")), "standard must win over short when both clear the prose floor")
        #expect(notes.track == "", "track prose that repeats the album editorial is dropped")
        // short-only page still fills album when standard/paragraph are absent.
        let shortOnly = Data(#"""
        {"editorialNotes":{"short":"A short blurb that is still long enough to clear the prose floor here."}}
        """#.utf8)
        let shortNotes = AppleMusicEditorialParse.fromPage(shortOnly)
        #expect(shortNotes.album.contains("short blurb"))
        #expect(shortNotes.track == "")

        guard case .ready(let withEditorial) = MusicInsightMerge.insight(
            query: query, itunes: nil, track: nil, artist: nil, album: nil, recording: nil, archiveCover: nil,
            albumBackground: "Wikipedia album page.",
            editorial: AppleMusicEditorial(album: prose, track: "")
        ) else {
            Issue.record("editorial is a body")
            return
        }
        #expect(withEditorial.editorialNotes == prose)
        #expect(withEditorial.albumNotes == prose)
        #expect(withEditorial.sources.contains(.itunes))
        guard case .ready(let absent) = MusicInsightMerge.insight(
            query: query, itunes: nil, track: nil, artist: nil, album: nil, recording: nil, archiveCover: nil,
            albumBackground: "Wikipedia album page that is long enough.",
            editorial: .empty
        ) else {
            Issue.record("wikipedia album still fills")
            return
        }
        #expect(absent.editorialNotes == "")
        #expect(absent.albumNotes == "Wikipedia album page that is long enough.")
    }

    @Test func clientLoadsAppleMusicEditorialWhenCollectionIDIsPresent() async {
        let stub = FetchStub()
        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","collectionId":1394076344,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        await stub.set("editorial", http(#"""
        <html><script type="application/json" id="serialized-server-data">[{"data":{"sections":[{"items":[{"modalPresentationDescriptor":{"paragraphText":"After quietly making waves for more than a decade with his solo albums, UK pianist, composer, and arranger Alexis Ffrench performs with two symphony orchestras to breathtaking effect."}}]}]}}]</script></html>
        """#))
        let load = await MusicInsightClient.load(query, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await stub.fetch($0) })
        guard case .ready(let insight) = load else { Issue.record("\(load)"); return }
        #expect(insight.editorialNotes.contains("After quietly making waves"))
        #expect(insight.albumNotes == insight.editorialNotes)
        let urls = await stub.urls
        #expect(urls.contains { $0.contains("music.apple.com/us/album/1394076344") })

        await stub.set("itunes", http(#"""
        {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","collectionId":0,"artworkUrl100":"https://example.com/100x100bb.jpg"}]}
        """#))
        let skipped = await MusicInsightClient.load(query, country: "US", userAgent: "Q", fetch: { await stub.fetch($0) })
        guard case .ready = skipped else { Issue.record("\(skipped)"); return }
        let after = await stub.urls
        let editorialFetches = after.filter { $0.contains("music.apple.com") }
        #expect(editorialFetches.count == 1, "non-finite collectionId must not fetch the album page again")
        #expect(!(after.contains { $0.contains("/song/") }), "missing trackId must not fetch the song page")
    }
}

extension MusicInsightTests {
    @Test func grokipediaLeadWinsWhenTheSongPageMatches() async {
        let adele = MusicInsightQuery.Request(artist: "Adele", title: "Someone Like You", album: "21")
        #expect(MusicInsightEndpoint.grokipediaSearch(
            MusicInsightQuery.Request(artist: " ", title: " "),
            userAgent: "Q"
        ) == nil)
        #expect(MusicInsightEndpoint.grokipediaPage(slug: "  ", userAgent: "Q") == nil)
        let search = MusicInsightEndpoint.grokipediaSearch(adele, userAgent: "Q")
        #expect(search?.url?.host == "grokipedia.com")
        #expect(search?.url?.absoluteString.contains("/api/full-text-search") == true)
        #expect(search?.url?.query?.contains("limit=5") == true)
        #expect(search?.url?.query?.contains("offset=0") == true)
        #expect(search?.value(forHTTPHeaderField: "Accept") == "application/json")
        let page = MusicInsightEndpoint.grokipediaPage(slug: "Someone_like_You_(Adele_song)", userAgent: "Q")
        #expect(page?.url?.host == "grokipedia.com")
        #expect(page?.url?.absoluteString.contains("page-preview") == true)
        #expect(page?.url?.absoluteString.contains("slug=Someone_like_You_%28Adele_song%29") == true)
        #expect(!(page?.url?.absoluteString.contains("slug=Someone_like_You_(Adele_song)") == true))

        let hits = GrokipediaParse.searchHits(from: Data(#"""
        {"results":[
          {"slug":"","title":"Dropped"},
          {"slug":"someone_like_you_(book)","title":"Someone Like You (book)"},
          {"slug":"Someone_like_You_(Adele_song)","title":"Someone like You (Adele song)"},
          {"slug":"no-title"}
        ]}
        """#.utf8))
        #expect(GrokipediaParse.matchingSlug(hits: hits, query: adele) == "Someone_like_You_(Adele_song)")
        #expect(GrokipediaParse.matchingSlug(hits: [], query: adele) == "")
        #expect(GrokipediaParse.searchHits(from: Data("[]".utf8)).count == 0)
        #expect(GrokipediaParse.searchHits(from: Data()).count == 0)
        #expect(GrokipediaParse.matchingSlug(hits: [("someone_like_you_(book)", "Someone Like You (book)")], query: adele) == "")
        #expect(GrokipediaParse.matchingSlug(
            hits: [
                ("time_(song)", "Time (song)"),
                ("time_(pink_floyd_song)", "Time (Pink Floyd song)"),
            ],
            query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time")
        ) == "time_(pink_floyd_song)")
        #expect(GrokipediaParse.matchingSlug(
            hits: [("time_(song)", "Time (song)")],
            query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time")
        ) == "time_(song)")
        #expect(GrokipediaParse.matchingSlug(
            hits: [("time_(2011_song)", "Time (2011 song)")],
            query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time")
        ) == "time_(2011_song)")
        #expect(GrokipediaParse.matchingSlug(
            hits: [("hello", "Hello")],
            query: MusicInsightQuery.Request(artist: "Adele", title: "Hello")
        ) == "hello")
        #expect(!(GrokipediaParse.songWithArtist("Time (Drake song)", query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time"))))
        #expect(!(GrokipediaParse.songWithArtist("Time (Pink Floyd album)", query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time"))))
        #expect(!(GrokipediaParse.songWithArtist("Other (Pink Floyd song)", query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time"))))
        #expect(!(GrokipediaParse.bareSong("Time (film)", query: MusicInsightQuery.Request(artist: "Pink Floyd", title: "Time"))))
        #expect(GrokipediaParse.trailingParenthetical("No paren") == nil)
        #expect(GrokipediaParse.trailingParenthetical("(only)") == nil)
        #expect(GrokipediaParse.isRejectedKind("novel"))
        #expect(!(GrokipediaParse.isRejectedKind("song")))

        #expect(GrokipediaParse.pageContent(from: Data(#"{"found":false,"page":{"content":"Secret"}}"#.utf8)) == "")
        #expect(GrokipediaParse.pageContent(from: Data(#"{"found":true}"#.utf8)) == "")
        #expect(GrokipediaParse.pageContent(from: Data("nope".utf8)) == "")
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
        #expect(GrokipediaParse.lead(from: markdown) == #"""
        "Someone Like You" is a piano ballad.

        Second lead paragraph with weight.

        ## Background

        Written after a breakup.

        • Piano ballad

        • Released 2011

        ## Composition

        In A major.
        """#.trimmingCharacters(in: .whitespacesAndNewlines))
        #expect(GrokipediaParse.maxSections == 4)
        #expect(GrokipediaParse.listItem("- Piano") == "Piano")
        #expect(GrokipediaParse.listItem("* Star") == "Star")
        #expect(GrokipediaParse.listItem("1. First") == "First")
        #expect(GrokipediaParse.listItem("not a list") == nil)
        #expect(MusicInsightProseChrome.blocks(from: GrokipediaParse.lead(from: markdown)) == [
            .paragraph("\"Someone Like You\" is a piano ballad."),
            .paragraph("Second lead paragraph with weight."),
            .heading("Background"),
            .paragraph("Written after a breakup."),
            .bullet("Piano ballad"),
            .bullet("Released 2011"),
            .heading("Composition"),
            .paragraph("In A major."),
        ])
        #expect(GrokipediaParse.lead(from: "# Title only\n") == "")
        #expect(GrokipediaParse.lead(from: "Plain lead with **bold** and *italics*.") == "Plain lead with bold and italics.")
        #expect(GrokipediaParse.pageContent(from: Data(#"{"page":{"content":"Bare lead."}}"#.utf8)) == "Bare lead.")
        let long = String(repeating: "a", count: GrokipediaParse.leadLimit + 1)
        #expect(GrokipediaParse.lead(from: long).count == GrokipediaParse.leadLimit)
        #expect(!(GrokipediaParse.lead(from: long).hasSuffix("…")))
        #expect(GrokipediaParse.leadLimit == 6_000)

        // ≥2 of artist / album / track must appear in the actual page response.
        let adelePage = #"""
        # Someone Like You (Adele song)

        "Someone Like You" is a ballad by Adele from the album 21.
        """#
        #expect(GrokipediaParse.matchCount(in: adelePage, query: adele) == 3)
        #expect(GrokipediaParse.acceptsResponse(adelePage, query: adele))
        #expect(GrokipediaParse.acceptsResponse("Adele recorded Someone Like You for 21.", query: adele))
        // Title alone is not enough — irrelevant search hits must stay out.
        #expect(!(GrokipediaParse.acceptsResponse("Someone Like You is a romantic comedy film.", query: adele)))
        #expect(GrokipediaParse.matchCount(in: "Someone Like You is a romantic comedy film.", query: adele) == 1)
        // Artist + track without album still clears the floor.
        #expect(GrokipediaParse.acceptsResponse("Someone Like You is a piano ballad by Adele.", query: adele))
        // Short album token must not match inside a year.
        #expect(!(GrokipediaParse.responseContains("released in 2011", "21")))
        #expect(GrokipediaParse.responseContains("from the album 21", "21"))
        #expect(!(GrokipediaParse.acceptsResponse("", query: adele)))
        #expect(!(GrokipediaParse.acceptsResponse("Unrelated prose with no names.", query: adele)))
        #expect(MusicInsightBackgroundChrome.proseScrollMaxHeight == 280)
        #expect(MusicInsightBackgroundChrome.proseScrollCharacterThreshold == 420)
        #expect(!(MusicInsightBackgroundChrome.needsProseScroll("short")))
        #expect(MusicInsightBackgroundChrome.needsProseScroll(
            String(repeating: "x", count: MusicInsightBackgroundChrome.proseScrollCharacterThreshold)
        ))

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
        guard case .ready(let insight) = load else { Issue.record("\(load)"); return }
        #expect(insight.background == #"""
        "Someone Like You" is a piano ballad by Adele from the album 21.

        ## Background

        Later.
        """#.trimmingCharacters(in: .whitespacesAndNewlines))
        #expect(insight.backgroundSource == .grokipedia)
        #expect(insight.sources.contains(.grokipedia))
        #expect(insight.albumNotes == "")
        let urls = await stub.urls
        #expect(urls.contains { $0.contains("grokipedia.com/api/full-text-search") })
        #expect(urls.contains { $0.contains("page-preview") && $0.contains("%28Adele_song%29") })
        #expect(!(urls.contains { $0.contains("someone_like_you_(book)") }))

        let bookOnly = FetchStub()
        await bookOnly.set("itunes", http(#"{"results":[]}"#))
        await bookOnly.set("grok-search", http(#"""
        {"results":[{"slug":"someone_like_you_(book)","title":"Someone Like You (book)"}]}
        """#))
        await bookOnly.set("grok-page", http(#"{"found":true,"page":{"content":"A novel."}}"#))
        await bookOnly.set("wiki", http(#"{"type":"standard","extract":"Wikipedia lead."}"#))
        await bookOnly.set("wikisearch", http(#"["q",["Someone Like You"],[""],[""]]"#))
        let fallback = await MusicInsightClient.load(adele, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await bookOnly.fetch($0) })
        guard case .ready(let wiki) = fallback else { Issue.record("\(fallback)"); return }
        #expect(wiki.background == "Wikipedia lead.")
        #expect(wiki.backgroundSource == .wikipedia)
        #expect(!(wiki.sources.contains(.grokipedia)))
        let bookURLs = await bookOnly.urls
        #expect(!(bookURLs.contains { $0.contains("page-preview") }))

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
        guard case .ready(let weakInsight) = weak else { Issue.record("\(weak)"); return }
        #expect(weakInsight.background == "Wikipedia lead.")
        #expect(weakInsight.backgroundSource == .wikipedia)
        #expect(!(weakInsight.sources.contains(.grokipedia)))

        let missing = FetchStub()
        await missing.set("itunes", http(#"{"results":[]}"#))
        await missing.set("grok-search", http(#"""
        {"results":[{"slug":"Someone_like_You_(Adele_song)","title":"Someone like You (Adele song)"}]}
        """#))
        await missing.set("grok-page", http(#"{"found":false}"#))
        await missing.set("wiki", http(#"{"type":"standard","extract":"Wikipedia lead."}"#))
        await missing.set("wikisearch", http(#"["q",["Someone Like You"],[""],[""]]"#))
        let missed = await MusicInsightClient.load(adele, country: "US", userAgent: "Quantap/1 (com.quantap.app)", fetch: { await missing.fetch($0) })
        guard case .ready(let stillWiki) = missed else { Issue.record("\(missed)"); return }
        #expect(stillWiki.background == "Wikipedia lead.")
        #expect(stillWiki.backgroundSource == .wikipedia)
    }

    @Test func grokipediaStripsMalformedImagesFloatTagsAndParenURLs() {
        let markdown = #"""
        # "Heroes" (David Bowie song)

        !"Heroes" by David Bowie UK vinyl single.jpg)[float-right]

        "Heroes" is a song by [David Bowie](/page/David_Bowie_(musician)).![cover](https://example.com/c.jpg)[float-right]

        ![Bohemian Rhapsody track sheet replica](./_assets_/Bohemian_Rhapsody_Track_Sheet_\(replica\))

        Heroes! Recorded in Berlin.
        """#
        #expect(GrokipediaParse.lead(from: markdown) == #"""
        "Heroes" is a song by David Bowie.

        Heroes! Recorded in Berlin.
        """#.trimmingCharacters(in: .whitespacesAndNewlines))
    }

    @Test func albumWriteUpStaysWhenItIsNotTheTrackPage() {
        #expect(MusicInsightMerge.distinct("Same page.", from: "Same page.") == "")
        #expect(MusicInsightMerge.distinct("  ", from: "Track") == "")
        #expect(MusicInsightMerge.distinct("The eleventh studio album.", from: "A Beatles song.") == "The eleventh studio album.")
        #expect(MusicInsightEndpoint.musicBrainzReleaseGroup(id: "nope", userAgent: "Q") == nil)
        let releaseGroup = MusicInsightEndpoint.musicBrainzReleaseGroup(id: "cc197bad-dc9c-440d-a5b5-d52ba2e14234", userAgent: "Q")
        #expect(releaseGroup?.url?.absoluteString.contains("/release-group/") == true)
        #expect(releaseGroup?.url?.absoluteString.contains("inc=url-rels") == true, "album Wikipedia still uses release-group url-rels alone")
        guard case .ready(let insight) = MusicInsightMerge.make(query: query, background: "A Beatles song.", albumBackground: "The eleventh studio album.") else {
            Issue.record("album page is a body")
            return
        }
        #expect(insight.background == "A Beatles song.")
        #expect(insight.albumNotes == "The eleventh studio album.")
        #expect(insight.sources == [.wikipedia])
        guard case .ready(let same) = MusicInsightMerge.insight(
            query: query, itunes: nil, track: nil, artist: nil, album: nil, recording: nil,
            archiveCover: URL(string: "https://example.com/c.jpg"),
            background: "Same page.",
            albumBackground: "Same page."
        ) else {
            Issue.record("cover keeps the insight")
            return
        }
        #expect(same.albumNotes == "")
    }

    @Test func clientLoadsTheAlbumPageBesideTheTrack() async {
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
        guard case .ready(let insight) = load else { Issue.record("\(load)"); return }
        #expect(insight.album == "Echoes of Silence")
        #expect(insight.background == "A song from the mixtape.")
        #expect(insight.albumNotes == "The debut mixtape, released in 2011.")
        #expect(insight.images.contains { $0.source == .wikipedia })
        #expect(insight.images.contains { $0.source == .musicBrainz && $0.role == .cover })
        let urls = await stub.urls
        #expect(!(urls.contains { $0.contains("musicbrainz.org") && $0.contains("/release-group/\(group)") }), "the playing album is not the first MusicBrainz release")
        #expect(urls.contains { $0.contains("coverartarchive.org/release-group/\(group)") })
        #expect(urls.contains { $0.contains("Echoes%20of%20Silence%20album") || $0.contains("Echoes+of+Silence+album") })
    }
}
