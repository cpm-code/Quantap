@testable import Quantap
import Testing

struct MusicInsightTests {
    let query = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence")

    @Test func requestPrefersArtistAndTitleAndRejectsThePreviewLine() {
        let made = MusicInsightQuery.request(artist: "  Adele ", title: " Hello ", cardLine: "Other — Song")
        #expect(made == MusicInsightQuery.Request(artist: "Adele", title: "Hello"))
        #expect(MusicInsightQuery.request(
            artist: "Apple Music",
            title: "Hi-Res Lossless preview",
            cardLine: "Apple Music — Hi-Res Lossless preview"
        ) == nil)
        #expect(MusicInsightQuery.request(artist: " ", title: " ", cardLine: " — ") == nil)
        #expect(MusicInsightQuery.request(artist: "", title: "Only", cardLine: "") == nil)
        #expect(MusicInsightQuery.request(artist: "", title: "", cardLine: "—") == nil)
        #expect(MusicInsightQuery.request(artist: "", title: "", cardLine: "No separator") == nil)
        #expect(MusicInsightQuery.request(artist: "", title: "", cardLine: " — Title") == nil)
        #expect(MusicInsightQuery.request(artist: "", title: "", cardLine: "Artist — ") == nil)
        let split = MusicInsightQuery.request(artist: "", title: "", cardLine: "Adele — Hello — Live")
        #expect(split == MusicInsightQuery.Request(artist: "Adele", title: "Hello — Live"))
        #expect(MusicInsightQuery.parseCardLine("Apple Music — Hi-Res Lossless preview") == nil)
    }

    @Test func normalizedMatchFoldsCasePunctuationAndParentheticals() {
        #expect(MusicInsightQuery.same("Café (Remastered)", "cafe"))
        #expect(MusicInsightQuery.same("Hello!", "hello"))
        #expect(!(MusicInsightQuery.same("Hello", "Goodbye")))
        #expect(!(MusicInsightQuery.same("   ", "   ")))
        #expect(!(MusicInsightQuery.same("", "Hello")))
        #expect(MusicInsightQuery.cacheKey(query) == "the weeknd|echoes of silence|")
        #expect(MusicInsightQuery.same("Come Together (Remastered)", "Come Together"))
        let remaster = MusicInsightQuery.Request(artist: "The Beatles", title: "Come Together (Remastered)")
        #expect(remaster.lookupTitle == "Come Together")
        #expect(remaster.title == "Come Together (Remastered)")
        #expect(!(MusicInsightEndpoint.itunesSearch(remaster, country: "US")?.absoluteString.contains("Remastered") == true))
        let albumRemaster = MusicInsightQuery.Request(
            artist: "The Beatles",
            title: "Come Together",
            album: "Abbey Road (2019 Remaster)"
        )
        #expect(albumRemaster.album == "Abbey Road (2019 Remaster)")
        #expect(albumRemaster.lookupAlbum == "Abbey Road")
        let made = MusicInsightQuery.request(
            artist: "The Beatles",
            title: "Come Together",
            cardLine: "",
            album: "  Abbey Road (Deluxe Edition)  "
        )
        #expect(made?.album == "Abbey Road (Deluxe Edition)")
        #expect(made?.lookupAlbum == "Abbey Road")
        #expect(MusicInsightQuery.Request(artist: "A", title: "B", album: "").lookupAlbum == "")
        #expect(MusicInsightQuery.Request(artist: "A", title: "B", album: "Untitled (How Does It Feel)").lookupAlbum == "Untitled (How Does It Feel)")
    }

    @Test func searchTitleStripsVersionTagsAndKeepsRealParentheticals() throws {
        let cases: [(raw: String, want: String)] = [
            ("Take On Me (2015 Remastered Version)", "Take On Me"),
            ("Come Together (Remastered)", "Come Together"),
            ("Come Together (Remastered 2015)", "Come Together"),
            ("Come Together [Remastered]", "Come Together"),
            ("Come Together [Deluxe Edition]", "Come Together"),
            ("Come Together - 2015 Remaster", "Come Together"),
            ("Come Together – 2015 Remaster", "Come Together"),
            ("Come Together - Live", "Come Together"),
            ("Come Together (Live)", "Come Together"),
            ("Come Together (Live at Wembley)", "Come Together"),
            ("Hello (feat. Beyoncé)", "Hello"),
            ("Hello (ft. Beyoncé)", "Hello"),
            ("Hello (featuring Beyoncé)", "Hello"),
            ("Hello feat. Beyoncé", "Hello"),
            ("Hello ft. Drake", "Hello"),
            ("Hello Featuring Drake", "Hello"),
            ("Song (Deluxe)", "Song"),
            ("Song (Expanded Edition)", "Song"),
            ("Song (Anniversary Edition)", "Song"),
            ("Song (Reissue)", "Song"),
            ("Song (Mono)", "Song"),
            ("Song (Stereo)", "Song"),
            ("Song (Radio Mix)", "Song"),
            ("Song (2015)", "Song"),
            ("Song - Deluxe Edition", "Song"),
            ("Song - Remastered", "Song"),
            ("  Take On Me (2015 Remastered Version)  ", "Take On Me"),
            // DSOTM 50th — Music playerInfo album decoration vs catalog title.
            ("The Dark Side of the Moon (50th anniversary) [Remastered]", "The Dark Side of the Moon"),
            ("The Dark Side of the Moon (50th Anniversary) [Remastered]", "The Dark Side of the Moon"),
            ("The Dark Side of the Moon (50th Anniversary Edition)", "The Dark Side of the Moon"),
            ("The Dark Side of the Moon - 50th Anniversary", "The Dark Side of the Moon"),
            ("The Dark Side of the Moon – 50th Anniversary [Remastered]", "The Dark Side of the Moon"),
            ("The Dark Side of the Moon 50th Anniversary", "The Dark Side of the Moon"),
            ("The Dark Side of the Moon 50th Anniversary Remastered", "The Dark Side of the Moon"),
            ("Untitled (How Does It Feel)", "Untitled (How Does It Feel)"),
            ("(Don't Fear) The Reaper", "(Don't Fear) The Reaper"),
            ("I.G.Y. (What a Beautiful World)", "I.G.Y. (What a Beautiful World)"),
            ("Alive", "Alive"),
            ("Song (Alive)", "Song (Alive)"),
            ("Song - Acoustic Night", "Song - Acoustic Night"),
            // Real title that merely contains "anniversary" mid-phrase stays put.
            ("Anniversary Song", "Anniversary Song"),
            ("", ""),
            ("   ", ""),
        ]
        for entry in cases {
            #expect(MusicInsightQuery.searchTitle(entry.raw) == entry.want, "searchTitle(\(entry.raw))")
        }

        #expect(MusicInsightQuery.isVersionTag("2015 Remastered Version"))
        #expect(MusicInsightQuery.isVersionTag("Remastered"))
        #expect(MusicInsightQuery.isVersionTag("Remastered 2015"))
        #expect(MusicInsightQuery.isVersionTag("Deluxe Edition"))
        #expect(MusicInsightQuery.isVersionTag("Live"))
        #expect(MusicInsightQuery.isVersionTag("2015"))
        #expect(MusicInsightQuery.isVersionTag("50th anniversary"))
        #expect(MusicInsightQuery.isVersionTag("50th Anniversary"))
        #expect(MusicInsightQuery.isVersionTag("Dolby Atmos"))
        #expect(MusicInsightQuery.isVersionTag("Dolby Atmos mix"))
        #expect(MusicInsightQuery.isVersionTag("Spatial Audio"))
        #expect(MusicInsightQuery.isVersionSuffix("Live"))
        #expect(MusicInsightQuery.isVersionSuffix("2015 Remaster"))
        #expect(MusicInsightQuery.isVersionSuffix("50th Anniversary"))
        #expect(!(MusicInsightQuery.isVersionTag("How Does It Feel")))
        #expect(!(MusicInsightQuery.isVersionTag("Don't Fear")))
        #expect(!(MusicInsightQuery.isVersionTag("What a Beautiful World")))
        #expect(!(MusicInsightQuery.isVersionTag("Alive")))
        #expect(!(MusicInsightQuery.isVersionTag("Atmosphere")))
        #expect(!(MusicInsightQuery.isVersionTag(" ")))
        #expect(!(MusicInsightQuery.isVersionTag("")))
        #expect(MusicInsightQuery.searchTitle("Breathe (In the Air) (Dolby Atmos)") == "Breathe (In the Air)")
        #expect(MusicInsightQuery.searchTitle("The Dark Side of the Moon 50th Anniversary") == "The Dark Side of the Moon")
        #expect(MusicInsightQuery.searchTitle("Anniversary Song") == "Anniversary Song")
        let dsotm = MusicInsightQuery.Request(
            artist: "Pink Floyd",
            title: "Breathe (In the Air)",
            album: "The Dark Side of the Moon (50th anniversary) [Remastered]"
        )
        #expect(dsotm.album == "The Dark Side of the Moon (50th anniversary) [Remastered]")
        #expect(dsotm.lookupAlbum == "The Dark Side of the Moon")
        #expect(MusicInsightQuery.same(
            "The Dark Side of the Moon",
            "The Dark Side of the Moon (50th anniversary) [Remastered]"
        ))
        #expect(MusicInsightQuery.isFeaturingTag("feat. Beyoncé"))
        #expect(MusicInsightQuery.isFeaturingTag("ft. Drake"))
        #expect(MusicInsightQuery.isFeaturingTag("featuring Adele"))
        #expect(MusicInsightQuery.isFeaturingTag("Feat. Someone"))
        #expect(!(MusicInsightQuery.isFeaturingTag("How Does It Feel")))
        #expect(!(MusicInsightQuery.isFeaturingTag("feature film")))
        #expect(MusicInsightQuery.searchTitle("Hello feat. Beyoncé") == "Hello")
        #expect(MusicInsightQuery.searchTitle("Hello") == "Hello")
        #expect(MusicInsightQuery.searchTitle("Untitled (How Does It Feel)") == "Untitled (How Does It Feel)")
        #expect(MusicInsightQuery.searchTitle("Take On Me (2015 Remastered Version)") == "Take On Me")

        let aha = MusicInsightQuery.Request(artist: "a-ha", title: "Take On Me (2015 Remastered Version)")
        #expect(aha.title == "Take On Me (2015 Remastered Version)")
        #expect(aha.lookupTitle == "Take On Me")
        let dangelo = MusicInsightQuery.Request(artist: "D'Angelo", title: "Untitled (How Does It Feel)")
        #expect(dangelo.lookupTitle == "Untitled (How Does It Feel)")
        let ahaURL = MusicInsightEndpoint.itunesSearch(aha, country: "US")
        let ahaTerm = try URLComponents(url: #require(ahaURL), resolvingAgainstBaseURL: false)?
            .queryItems?.first(where: { $0.name == "term" })?.value
        #expect(ahaTerm == "a-ha Take On Me")
        let keepURL = MusicInsightEndpoint.itunesSearch(dangelo, country: "US")
        let keepTerm = try URLComponents(url: #require(keepURL), resolvingAgainstBaseURL: false)?
            .queryItems?.first(where: { $0.name == "term" })?.value
        #expect(keepTerm == "D'Angelo Untitled (How Does It Feel)")
        let wiki = MusicInsightEndpoint.wikipediaSearch(aha, userAgent: "Quantap/test")
        #expect(try URLComponents(url: #require(wiki?.url), resolvingAgainstBaseURL: false)?
            .queryItems?.first(where: { $0.name == "search" })?.value == "a-ha Take On Me")
        let audio = MusicInsightEndpoint.audioDBTrack(aha)
        #expect(try URLComponents(url: #require(audio), resolvingAgainstBaseURL: false)?
            .queryItems?.first(where: { $0.name == "t" })?.value == "Take On Me")
    }

    @Test func cardCoverUsesTheAppleCatalogImage() async throws {
        let cover = await MusicInsightClient.cover(query, country: "US") { _ in
            MusicInsightHTTP(status: 200, body: Data(#"""
            {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","artworkUrl100":"https://example.com/100x100bb.jpg"}]}
            """#.utf8))
        }
        #expect(try cover == .found(#require(URL(string: "https://example.com/1000x1000bb.jpg"))))
        let missed = await MusicInsightClient.cover(query, country: "US") { _ in .failed }
        #expect(missed == .failed)

        let albumQuery = MusicInsightQuery.Request(
            artist: "Eurythmics",
            title: "Sweet Dreams (Are Made of This)",
            album: "Greatest Hits"
        )
        let fallbackCover = await MusicInsightClient.cover(albumQuery, country: "US") { request in
            let urlString = request.url?.absoluteString ?? ""
            if urlString.contains("Greatest") {
                return MusicInsightHTTP(status: 200, body: Data(#"""
                {"results":[{"artistName":"Eurythmics","trackName":"Sweet Dreams (Are Made of This)","collectionName":"Greatest Hits","artworkUrl100":"https://example.com/greatest/100x100bb.jpg"}]}
                """#.utf8))
            }
            return MusicInsightHTTP(status: 200, body: Data(#"""
            {"results":[{"artistName":"Eurythmics","trackName":"Sweet Dreams (Are Made of This)","collectionName":"Deluxe Edition","artworkUrl100":"https://example.com/deluxe/100x100bb.jpg"}]}
            """#.utf8))
        }
        #expect(try fallbackCover == .found(#require(URL(string: "https://example.com/greatest/1000x1000bb.jpg"))))
    }

    @Test func artworkURLsPreferTheAppleCatalogThenTheArchive() {
        let small = "https://is1-ssl.mzstatic.com/image/thumb/100x100bb.jpg"
        let large = MusicInsightArtwork.itunesDisplayURL(small)
        #expect(large?.absoluteString == "https://is1-ssl.mzstatic.com/image/thumb/1000x1000bb.jpg")
        #expect(MusicInsightArtwork.itunesDisplaySide == "1000x1000bb")
        #expect(MusicInsightArtwork.itunesDisplayURL("  ") == nil)
        #expect(MusicInsightArtwork.itunesDisplayURL("javascript:alert(1)") == nil)
        #expect(MusicInsightArtwork.httpURL("https://") == nil)
        #expect(MusicInsightArtwork.itunesDisplayURL("https://example.com/already.jpg")?.absoluteString == "https://example.com/already.jpg")
        #expect(MusicInsightArtwork.httpURL("http://coverartarchive.org/front.jpg")?.absoluteString == "https://coverartarchive.org/front.jpg")
        #expect(MusicInsightArtwork.httpURL("//upload.wikimedia.org/photo.jpg")?.absoluteString == "https://upload.wikimedia.org/photo.jpg")
        let group = "cc197bad-dc9c-440d-a5b5-d52ba2e14234"
        #expect(MusicInsightArtwork.archiveFront(releaseGroupID: group.uppercased())?.absoluteString == "https://coverartarchive.org/release-group/\(group)/front-1200")
        #expect(MusicInsightArtwork.archiveList(releaseGroupID: group.uppercased())?.absoluteString == "https://coverartarchive.org/release-group/\(group)")
        #expect(MusicInsightArtwork.archiveFront(releaseGroupID: "not-an-id") == nil)
        #expect(MusicInsightArtwork.archiveFront(releaseGroupID: " ") == nil)
        #expect(MusicInsightArtwork.archiveList(releaseGroupID: "not-an-id") == nil)
        let itunes = URL(string: "https://example.com/itunes.jpg")
        let archive = URL(string: "https://example.com/archive.jpg")
        let audio = URL(string: "https://example.com/audio.jpg")
        #expect(MusicInsightArtwork.cover(itunes: itunes, archive: archive, audioDB: audio) == itunes)
        #expect(MusicInsightArtwork.cover(itunes: nil, archive: archive, audioDB: audio) == archive)
        #expect(MusicInsightArtwork.cover(itunes: nil, archive: nil, audioDB: audio) == audio)
        #expect(MusicInsightArtwork.cover(itunes: nil, archive: nil, audioDB: nil) == nil)
    }

    @Test func galleryDedupesAndOrdersCoverBeforeFanart() throws {
        let itunes = try #require(URL(string: "https://example.com/itunes.jpg"))
        let front = try MusicInsightImage(
            url: #require(URL(string: "https://example.com/front.jpg")),
            role: .cover,
            source: .musicBrainz
        )
        let back = try MusicInsightImage(
            url: #require(URL(string: "https://example.com/back.jpg")),
            role: .back,
            source: .musicBrainz
        )
        let fanart = try MusicInsightImage(
            url: #require(URL(string: "https://example.com/fan.jpg")),
            role: .fanart,
            source: .audioDB
        )
        let wiki = try MusicInsightImage(
            url: #require(URL(string: "https://example.com/wiki.jpg")),
            role: .photo,
            source: .wikipedia
        )
        let dup = try MusicInsightImage(
            url: #require(URL(string: "https://example.com/itunes.jpg")),
            role: .cover,
            source: .deezer
        )
        let gallery = MusicInsightArtwork.gallery(
            itunes: itunes,
            archive: [front, back],
            audioDB: [fanart],
            wikipedia: [wiki],
            deezer: [dup]
        )
        #expect(gallery.map(\.url.absoluteString) == [
            "https://example.com/itunes.jpg",
            "https://example.com/front.jpg",
            "https://example.com/back.jpg",
            "https://example.com/fan.jpg",
            "https://example.com/wiki.jpg",
        ])
        #expect(gallery.first?.source == .itunes, "exact URL dup keeps higher-ranked Apple source")
        #expect(MusicInsightArtwork.preferredCover(from: gallery) == itunes)
        #expect(MusicInsightArtwork.preferredFanart(from: gallery)?.absoluteString == "https://example.com/fan.jpg")
        #expect(MusicInsightArtwork.preferredFanart(from: [front, back]) == nil)
        #expect(MusicInsightArtwork.preferredCover(from: [back, fanart]) == back.url)
        for role in MusicInsightImageRole.allCases {
            #expect(!(role.label.isEmpty), "\(role.persistName)")
        }
    }

    // Public song-page Credits + MusicBrainz recording rels — every miss / studio / live branch.

    // Studio Adele (and peers) must not paint a MusicBrainz live bootleg as Version.

    // Notes Version / Pressing / Credits — Wall vs Pulse title collide; empty beats wrong.

    @Test func artGateKeepsPackagingOnlyForTheQueryAlbum() throws {
        #expect(MusicInsightArtGate.isPackaging(.cover))
        #expect(MusicInsightArtGate.isPackaging(.medium))
        #expect(!(MusicInsightArtGate.isPackaging(.fanart)))
        #expect(!(MusicInsightArtGate.isPackaging(.photo)))
        let url = try #require(URL(string: "https://example.com/a.jpg"))
        let fanart = MusicInsightImage(url: url, role: .fanart, source: .audioDB)
        #expect(MusicInsightArtGate.accepts(fanart, queryAlbum: "The Wall"))
        let unbound = MusicInsightImage(url: url, role: .cover, source: .itunes)
        #expect(MusicInsightArtGate.accepts(unbound, queryAlbum: ""))
        #expect(!(MusicInsightArtGate.accepts(unbound, queryAlbum: "The Wall")))
        let wall = MusicInsightImage(url: url, role: .cover, source: .itunes, releaseAlbum: "The Wall")
        #expect(MusicInsightArtGate.accepts(wall, queryAlbum: "the wall (2011 remaster)"))
        #expect(!(MusicInsightArtGate.accepts(wall, queryAlbum: "Pulse")))
        #expect(MusicInsightImageRole.medium.label == "Disc")
    }

    @Test func cleanedAlbumAndFeaturingTags() {
        #expect(MusicInsightQuery.cleanedAlbum("") == "")
        #expect(MusicInsightQuery.cleanedAlbum(" \u{2014} ") == "")
        #expect(MusicInsightQuery.cleanedAlbum(" Wall ") == "Wall")
        #expect(MusicInsightQuery.isFeaturingTag("feat. Someone"))
        #expect(MusicInsightQuery.isFeaturingTag("ft Someone"))
        #expect(MusicInsightQuery.isFeaturingTag("Featuring Someone"))
        #expect(!(MusicInsightQuery.isFeaturingTag("featured artist")))
        #expect(!(MusicInsightQuery.isFeaturingTag("album title")))
        #expect(MusicInsightQuery.isVersionSuffix("Live"))
        #expect(MusicInsightQuery.isVersionSuffix("feat. X"))
        #expect(!(MusicInsightQuery.isVersionTag("20155 songs")))
        #expect(MusicInsightQuery.searchTitle("Hey Jude - 2015 Remaster") == "Hey Jude")
        #expect(MusicInsightQuery.searchTitle("Thriller 25th Anniversary Edition") == "Thriller")
        #expect(MusicInsightQuery.searchTitle("Song (feat. Guest) [Live]") == "Song")
        #expect(MusicInsightQuery.searchTitle("Café \u{2013} Mono") == "Café")
    }

    @Test func loadBridgeGates() {
        #expect(MusicInsightLoadBridge.primaryURLsReady(hasItunes: true, hasTrack: true, hasArtist: true))
        #expect(!(MusicInsightLoadBridge.primaryURLsReady(hasItunes: true, hasTrack: true, hasArtist: false)))
        #expect(MusicInsightLoadBridge.useAppleCredits(hasItunesSong: true))
        #expect(!(MusicInsightLoadBridge.useAppleCredits(hasItunesSong: false)))
        #expect(MusicInsightLoadBridge.useBrainzCredits(notesIdentitySolid: true))
        #expect(MusicInsightLoadBridge.wikipediaAlbumMayFetchMB(albumNameEmpty: true, hasReleaseGroupURL: true))
        #expect(!(MusicInsightLoadBridge.wikipediaAlbumMayFetchMB(albumNameEmpty: true, hasReleaseGroupURL: false)))
        #expect(MusicInsightLoadBridge.wikipediaAlbumAcceptsSummary(albumsSame: true))
        #expect(MusicInsightLoadBridge.archiveMayProbeFront(needFrontProbe: true, listingEmpty: true))
        #expect(!(MusicInsightLoadBridge.archiveMayProbeFront(needFrontProbe: true, listingEmpty: false)))
        #expect(MusicInsightLoadBridge.fetchCarriesSecret(hasAuthHeader: true, hasApiKeyQuery: false))
        #expect(MusicInsightLoadBridge.fetchCarriesSecret(hasAuthHeader: false, hasApiKeyQuery: true))
        #expect(!(MusicInsightLoadBridge.fetchCarriesSecret(hasAuthHeader: false, hasApiKeyQuery: false)))
    }

    @Test func creditMergeDedupesFoldedNamesAndKeepsCommas() {
        let lines = MusicInsightCreditMerge.lines(
            apple: [(.producer, "Crosby, Stills & Nash"), (.songwriter, "Roger Waters")],
            brainz: [(.songwriter, " roger waters "), (.songwriter, "David Gilmour"), (.vocals, " ")]
        )
        #expect(lines.map(\.kind) == [.songwriter, .producer])
        #expect(lines.first?.names == ["Roger Waters", "David Gilmour"])
        #expect(lines.last?.names == ["Crosby, Stills & Nash"])
        #expect(lines.first?.line == "Songwriter \u{2014} Roger Waters, David Gilmour")
        #expect(MusicInsightCreditMerge.hasWriting(lines))
        #expect(!(MusicInsightCreditMerge.hasWriting(Array(lines.dropFirst()))))
    }

    @Test func jsonWholeClampsExtremeIntegersWithoutTrapping() {
        #expect(MusicInsightJSON.whole(String(Int.min)) == 0)
        #expect(MusicInsightJSON.whole(String(Int.max)) == 0)
        #expect(MusicInsightJSON.whole("-2000000001") == 0)
        #expect(MusicInsightJSON.whole("2000000001") == 0)
        #expect(MusicInsightJSON.whole("-2000000000") == -2_000_000_000)
        #expect(MusicInsightJSON.whole("2000000000") == 2_000_000_000)
        #expect(MusicInsightJSON.whole(" 42 ") == 42)
    }
}
