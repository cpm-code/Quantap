@testable import Quantap
import XCTest

final class MusicInsightTests: XCTestCase {
    let query = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence")

    func testRequestPrefersArtistAndTitleAndRejectsThePreviewLine() {
        let made = MusicInsightQuery.request(artist: "  Adele ", title: " Hello ", cardLine: "Other — Song")
        XCTAssertEqual(made, MusicInsightQuery.Request(artist: "Adele", title: "Hello"))
        XCTAssertNil(MusicInsightQuery.request(
            artist: "Apple Music",
            title: "Hi-Res Lossless preview",
            cardLine: "Apple Music — Hi-Res Lossless preview"
        ))
        XCTAssertNil(MusicInsightQuery.request(artist: " ", title: " ", cardLine: " — "))
        XCTAssertNil(MusicInsightQuery.request(artist: "", title: "Only", cardLine: ""))
        XCTAssertNil(MusicInsightQuery.request(artist: "", title: "", cardLine: "—"))
        XCTAssertNil(MusicInsightQuery.request(artist: "", title: "", cardLine: "No separator"))
        XCTAssertNil(MusicInsightQuery.request(artist: "", title: "", cardLine: " — Title"))
        XCTAssertNil(MusicInsightQuery.request(artist: "", title: "", cardLine: "Artist — "))
        let split = MusicInsightQuery.request(artist: "", title: "", cardLine: "Adele — Hello — Live")
        XCTAssertEqual(split, MusicInsightQuery.Request(artist: "Adele", title: "Hello — Live"))
        XCTAssertNil(MusicInsightQuery.parseCardLine("Apple Music — Hi-Res Lossless preview"))
    }

    func testNormalizedMatchFoldsCasePunctuationAndParentheticals() {
        XCTAssertTrue(MusicInsightQuery.same("Café (Remastered)", "cafe"))
        XCTAssertTrue(MusicInsightQuery.same("Hello!", "hello"))
        XCTAssertFalse(MusicInsightQuery.same("Hello", "Goodbye"))
        XCTAssertFalse(MusicInsightQuery.same("   ", "   "))
        XCTAssertFalse(MusicInsightQuery.same("", "Hello"))
        XCTAssertEqual(MusicInsightQuery.cacheKey(query), "the weeknd|echoes of silence|")
        XCTAssertTrue(MusicInsightQuery.same("Come Together (Remastered)", "Come Together"))
        let remaster = MusicInsightQuery.Request(artist: "The Beatles", title: "Come Together (Remastered)")
        XCTAssertEqual(remaster.lookupTitle, "Come Together")
        XCTAssertEqual(remaster.title, "Come Together (Remastered)")
        XCTAssertFalse(MusicInsightEndpoint.itunesSearch(remaster, country: "US")?.absoluteString.contains("Remastered") == true)
        let albumRemaster = MusicInsightQuery.Request(
            artist: "The Beatles",
            title: "Come Together",
            album: "Abbey Road (2019 Remaster)"
        )
        XCTAssertEqual(albumRemaster.album, "Abbey Road (2019 Remaster)")
        XCTAssertEqual(albumRemaster.lookupAlbum, "Abbey Road")
        let made = MusicInsightQuery.request(
            artist: "The Beatles",
            title: "Come Together",
            cardLine: "",
            album: "  Abbey Road (Deluxe Edition)  "
        )
        XCTAssertEqual(made?.album, "Abbey Road (Deluxe Edition)")
        XCTAssertEqual(made?.lookupAlbum, "Abbey Road")
        XCTAssertEqual(MusicInsightQuery.Request(artist: "A", title: "B", album: "").lookupAlbum, "")
        XCTAssertEqual(
            MusicInsightQuery.Request(artist: "A", title: "B", album: "Untitled (How Does It Feel)").lookupAlbum,
            "Untitled (How Does It Feel)"
        )
    }

    func testSearchTitleStripsVersionTagsAndKeepsRealParentheticals() throws {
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
            XCTAssertEqual(MusicInsightQuery.searchTitle(entry.raw), entry.want, "searchTitle(\(entry.raw))")
        }

        XCTAssertTrue(MusicInsightQuery.isVersionTag("2015 Remastered Version"))
        XCTAssertTrue(MusicInsightQuery.isVersionTag("Remastered"))
        XCTAssertTrue(MusicInsightQuery.isVersionTag("Remastered 2015"))
        XCTAssertTrue(MusicInsightQuery.isVersionTag("Deluxe Edition"))
        XCTAssertTrue(MusicInsightQuery.isVersionTag("Live"))
        XCTAssertTrue(MusicInsightQuery.isVersionTag("2015"))
        XCTAssertTrue(MusicInsightQuery.isVersionTag("50th anniversary"))
        XCTAssertTrue(MusicInsightQuery.isVersionTag("50th Anniversary"))
        XCTAssertTrue(MusicInsightQuery.isVersionTag("Dolby Atmos"))
        XCTAssertTrue(MusicInsightQuery.isVersionTag("Dolby Atmos mix"))
        XCTAssertTrue(MusicInsightQuery.isVersionTag("Spatial Audio"))
        XCTAssertTrue(MusicInsightQuery.isVersionSuffix("Live"))
        XCTAssertTrue(MusicInsightQuery.isVersionSuffix("2015 Remaster"))
        XCTAssertTrue(MusicInsightQuery.isVersionSuffix("50th Anniversary"))
        XCTAssertFalse(MusicInsightQuery.isVersionTag("How Does It Feel"))
        XCTAssertFalse(MusicInsightQuery.isVersionTag("Don't Fear"))
        XCTAssertFalse(MusicInsightQuery.isVersionTag("What a Beautiful World"))
        XCTAssertFalse(MusicInsightQuery.isVersionTag("Alive"))
        XCTAssertFalse(MusicInsightQuery.isVersionTag("Atmosphere"))
        XCTAssertFalse(MusicInsightQuery.isVersionTag(" "))
        XCTAssertFalse(MusicInsightQuery.isVersionTag(""))
        XCTAssertEqual(MusicInsightQuery.searchTitle("Breathe (In the Air) (Dolby Atmos)"), "Breathe (In the Air)")
        XCTAssertEqual(MusicInsightQuery.searchTitle("The Dark Side of the Moon 50th Anniversary"), "The Dark Side of the Moon")
        XCTAssertEqual(MusicInsightQuery.searchTitle("Anniversary Song"), "Anniversary Song")
        let dsotm = MusicInsightQuery.Request(
            artist: "Pink Floyd",
            title: "Breathe (In the Air)",
            album: "The Dark Side of the Moon (50th anniversary) [Remastered]"
        )
        XCTAssertEqual(dsotm.album, "The Dark Side of the Moon (50th anniversary) [Remastered]")
        XCTAssertEqual(dsotm.lookupAlbum, "The Dark Side of the Moon")
        XCTAssertTrue(MusicInsightQuery.same(
            "The Dark Side of the Moon",
            "The Dark Side of the Moon (50th anniversary) [Remastered]"
        ))
        XCTAssertTrue(MusicInsightQuery.isFeaturingTag("feat. Beyoncé"))
        XCTAssertTrue(MusicInsightQuery.isFeaturingTag("ft. Drake"))
        XCTAssertTrue(MusicInsightQuery.isFeaturingTag("featuring Adele"))
        XCTAssertTrue(MusicInsightQuery.isFeaturingTag("Feat. Someone"))
        XCTAssertFalse(MusicInsightQuery.isFeaturingTag("How Does It Feel"))
        XCTAssertFalse(MusicInsightQuery.isFeaturingTag("feature film"))
        XCTAssertEqual(MusicInsightQuery.searchTitle("Hello feat. Beyoncé"), "Hello")
        XCTAssertEqual(MusicInsightQuery.searchTitle("Hello"), "Hello")
        XCTAssertEqual(MusicInsightQuery.searchTitle("Untitled (How Does It Feel)"), "Untitled (How Does It Feel)")
        XCTAssertEqual(MusicInsightQuery.searchTitle("Take On Me (2015 Remastered Version)"), "Take On Me")

        let aha = MusicInsightQuery.Request(artist: "a-ha", title: "Take On Me (2015 Remastered Version)")
        XCTAssertEqual(aha.title, "Take On Me (2015 Remastered Version)")
        XCTAssertEqual(aha.lookupTitle, "Take On Me")
        let dangelo = MusicInsightQuery.Request(artist: "D'Angelo", title: "Untitled (How Does It Feel)")
        XCTAssertEqual(dangelo.lookupTitle, "Untitled (How Does It Feel)")
        let ahaURL = MusicInsightEndpoint.itunesSearch(aha, country: "US")
        let ahaTerm = try URLComponents(url: XCTUnwrap(ahaURL), resolvingAgainstBaseURL: false)?
            .queryItems?.first(where: { $0.name == "term" })?.value
        XCTAssertEqual(ahaTerm, "a-ha Take On Me")
        let keepURL = MusicInsightEndpoint.itunesSearch(dangelo, country: "US")
        let keepTerm = try URLComponents(url: XCTUnwrap(keepURL), resolvingAgainstBaseURL: false)?
            .queryItems?.first(where: { $0.name == "term" })?.value
        XCTAssertEqual(keepTerm, "D'Angelo Untitled (How Does It Feel)")
        let wiki = MusicInsightEndpoint.wikipediaSearch(aha, userAgent: "Quantap/test")
        XCTAssertEqual(
            try URLComponents(url: XCTUnwrap(wiki?.url), resolvingAgainstBaseURL: false)?
                .queryItems?.first(where: { $0.name == "search" })?.value,
            "a-ha Take On Me"
        )
        let audio = MusicInsightEndpoint.audioDBTrack(aha)
        XCTAssertEqual(
            try URLComponents(url: XCTUnwrap(audio), resolvingAgainstBaseURL: false)?
                .queryItems?.first(where: { $0.name == "t" })?.value,
            "Take On Me"
        )
    }

    func testCardCoverUsesTheAppleCatalogImage() async {
        let cover = await MusicInsightClient.cover(query, country: "US") { _ in
            MusicInsightHTTP(status: 200, body: Data(#"""
            {"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","artworkUrl100":"https://example.com/100x100bb.jpg"}]}
            """#.utf8))
        }
        XCTAssertEqual(cover?.absoluteString, "https://example.com/1000x1000bb.jpg")
        let missed = await MusicInsightClient.cover(query, country: "US") { _ in .failed }
        XCTAssertNil(missed)
    }

    func testArtworkURLsPreferTheAppleCatalogThenTheArchive() {
        let small = "https://is1-ssl.mzstatic.com/image/thumb/100x100bb.jpg"
        let large = MusicInsightArtwork.itunesDisplayURL(small)
        XCTAssertEqual(large?.absoluteString, "https://is1-ssl.mzstatic.com/image/thumb/1000x1000bb.jpg")
        XCTAssertEqual(MusicInsightArtwork.itunesDisplaySide, "1000x1000bb")
        XCTAssertNil(MusicInsightArtwork.itunesDisplayURL("  "))
        XCTAssertNil(MusicInsightArtwork.itunesDisplayURL("javascript:alert(1)"))
        XCTAssertNil(MusicInsightArtwork.httpURL("https://"))
        XCTAssertEqual(
            MusicInsightArtwork.itunesDisplayURL("https://example.com/already.jpg")?.absoluteString,
            "https://example.com/already.jpg"
        )
        XCTAssertEqual(
            MusicInsightArtwork.httpURL("http://coverartarchive.org/front.jpg")?.absoluteString,
            "https://coverartarchive.org/front.jpg"
        )
        XCTAssertEqual(
            MusicInsightArtwork.httpURL("//upload.wikimedia.org/photo.jpg")?.absoluteString,
            "https://upload.wikimedia.org/photo.jpg"
        )
        let group = "cc197bad-dc9c-440d-a5b5-d52ba2e14234"
        XCTAssertEqual(
            MusicInsightArtwork.archiveFront(releaseGroupID: group.uppercased())?.absoluteString,
            "https://coverartarchive.org/release-group/\(group)/front-1200"
        )
        XCTAssertEqual(
            MusicInsightArtwork.archiveList(releaseGroupID: group.uppercased())?.absoluteString,
            "https://coverartarchive.org/release-group/\(group)"
        )
        XCTAssertNil(MusicInsightArtwork.archiveFront(releaseGroupID: "not-an-id"))
        XCTAssertNil(MusicInsightArtwork.archiveFront(releaseGroupID: " "))
        XCTAssertNil(MusicInsightArtwork.archiveList(releaseGroupID: "not-an-id"))
        let itunes = URL(string: "https://example.com/itunes.jpg")
        let archive = URL(string: "https://example.com/archive.jpg")
        let audio = URL(string: "https://example.com/audio.jpg")
        XCTAssertEqual(MusicInsightArtwork.cover(itunes: itunes, archive: archive, audioDB: audio), itunes)
        XCTAssertEqual(MusicInsightArtwork.cover(itunes: nil, archive: archive, audioDB: audio), archive)
        XCTAssertEqual(MusicInsightArtwork.cover(itunes: nil, archive: nil, audioDB: audio), audio)
        XCTAssertNil(MusicInsightArtwork.cover(itunes: nil, archive: nil, audioDB: nil))
    }

    func testGalleryDedupesAndOrdersCoverBeforeFanart() throws {
        let itunes = try XCTUnwrap(URL(string: "https://example.com/itunes.jpg"))
        let front = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://example.com/front.jpg")),
            role: .cover,
            source: .musicBrainz
        )
        let back = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://example.com/back.jpg")),
            role: .back,
            source: .musicBrainz
        )
        let fanart = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://example.com/fan.jpg")),
            role: .fanart,
            source: .audioDB
        )
        let wiki = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://example.com/wiki.jpg")),
            role: .photo,
            source: .wikipedia
        )
        let dup = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://example.com/itunes.jpg")),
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
        XCTAssertEqual(gallery.map(\.url.absoluteString), [
            "https://example.com/itunes.jpg",
            "https://example.com/front.jpg",
            "https://example.com/back.jpg",
            "https://example.com/fan.jpg",
            "https://example.com/wiki.jpg",
        ])
        XCTAssertEqual(gallery.first?.source, .itunes, "exact URL dup keeps higher-ranked Apple source")
        XCTAssertEqual(MusicInsightArtwork.preferredCover(from: gallery), itunes)
        XCTAssertEqual(MusicInsightArtwork.preferredFanart(from: gallery)?.absoluteString, "https://example.com/fan.jpg")
        XCTAssertNil(MusicInsightArtwork.preferredFanart(from: [front, back]))
        XCTAssertEqual(MusicInsightArtwork.preferredCover(from: [back, fanart]), back.url)
        for role in MusicInsightImageRole.allCases {
            XCTAssertFalse(role.label.isEmpty, role.persistName)
        }
    }

    // Public song-page Credits + MusicBrainz recording rels — every miss / studio / live branch.

    // Studio Adele (and peers) must not paint a MusicBrainz live bootleg as Version.

    // Notes Version / Pressing / Credits — Wall vs Pulse title collide; empty beats wrong.

    func testArtGateKeepsPackagingOnlyForTheQueryAlbum() throws {
        XCTAssertTrue(MusicInsightArtGate.isPackaging(.cover))
        XCTAssertTrue(MusicInsightArtGate.isPackaging(.medium))
        XCTAssertFalse(MusicInsightArtGate.isPackaging(.fanart))
        XCTAssertFalse(MusicInsightArtGate.isPackaging(.photo))
        let url = try XCTUnwrap(URL(string: "https://example.com/a.jpg"))
        let fanart = MusicInsightImage(url: url, role: .fanart, source: .audioDB)
        XCTAssertTrue(MusicInsightArtGate.accepts(fanart, queryAlbum: "The Wall"))
        let unbound = MusicInsightImage(url: url, role: .cover, source: .itunes)
        XCTAssertTrue(MusicInsightArtGate.accepts(unbound, queryAlbum: ""))
        XCTAssertFalse(MusicInsightArtGate.accepts(unbound, queryAlbum: "The Wall"))
        let wall = MusicInsightImage(url: url, role: .cover, source: .itunes, releaseAlbum: "The Wall")
        XCTAssertTrue(MusicInsightArtGate.accepts(wall, queryAlbum: "the wall (2011 remaster)"))
        XCTAssertFalse(MusicInsightArtGate.accepts(wall, queryAlbum: "Pulse"))
        XCTAssertEqual(MusicInsightImageRole.medium.label, "Disc")
    }

    func testCleanedAlbumAndFeaturingTags() {
        XCTAssertEqual(MusicInsightQuery.cleanedAlbum(""), "")
        XCTAssertEqual(MusicInsightQuery.cleanedAlbum(" \u{2014} "), "")
        XCTAssertEqual(MusicInsightQuery.cleanedAlbum(" Wall "), "Wall")
        XCTAssertTrue(MusicInsightQuery.isFeaturingTag("feat. Someone"))
        XCTAssertTrue(MusicInsightQuery.isFeaturingTag("ft Someone"))
        XCTAssertTrue(MusicInsightQuery.isFeaturingTag("Featuring Someone"))
        XCTAssertFalse(MusicInsightQuery.isFeaturingTag("featured artist"))
        XCTAssertFalse(MusicInsightQuery.isFeaturingTag("album title"))
        XCTAssertTrue(MusicInsightQuery.isVersionSuffix("Live"))
        XCTAssertTrue(MusicInsightQuery.isVersionSuffix("feat. X"))
        XCTAssertFalse(MusicInsightQuery.isVersionTag("20155 songs"))
        XCTAssertEqual(MusicInsightQuery.searchTitle("Hey Jude - 2015 Remaster"), "Hey Jude")
        XCTAssertEqual(MusicInsightQuery.searchTitle("Thriller 25th Anniversary Edition"), "Thriller")
        XCTAssertEqual(MusicInsightQuery.searchTitle("Song (feat. Guest) [Live]"), "Song")
        XCTAssertEqual(MusicInsightQuery.searchTitle("Café \u{2013} Mono"), "Café")
    }

    func testLoadDoorGates() {
        XCTAssertTrue(MusicInsightLoadDoor.primaryURLsReady(hasItunes: true, hasTrack: true, hasArtist: true))
        XCTAssertFalse(MusicInsightLoadDoor.primaryURLsReady(hasItunes: true, hasTrack: true, hasArtist: false))
        XCTAssertTrue(MusicInsightLoadDoor.useAppleCredits(hasItunesSong: true))
        XCTAssertFalse(MusicInsightLoadDoor.useAppleCredits(hasItunesSong: false))
        XCTAssertTrue(MusicInsightLoadDoor.useBrainzCredits(notesIdentitySolid: true))
        XCTAssertTrue(MusicInsightLoadDoor.wikipediaAlbumMayFetchMB(albumNameEmpty: true, hasReleaseGroupURL: true))
        XCTAssertFalse(MusicInsightLoadDoor.wikipediaAlbumMayFetchMB(albumNameEmpty: true, hasReleaseGroupURL: false))
        XCTAssertTrue(MusicInsightLoadDoor.wikipediaAlbumAcceptsSummary(albumsSame: true))
        XCTAssertTrue(MusicInsightLoadDoor.archiveMayProbeFront(needFrontProbe: true, listingEmpty: true))
        XCTAssertFalse(MusicInsightLoadDoor.archiveMayProbeFront(needFrontProbe: true, listingEmpty: false))
        XCTAssertTrue(MusicInsightLoadDoor.fetchCarriesSecret(hasAuthHeader: true, hasApiKeyQuery: false))
        XCTAssertTrue(MusicInsightLoadDoor.fetchCarriesSecret(hasAuthHeader: false, hasApiKeyQuery: true))
        XCTAssertFalse(MusicInsightLoadDoor.fetchCarriesSecret(hasAuthHeader: false, hasApiKeyQuery: false))
    }

    func testCreditMergeDedupesFoldedNamesAndKeepsCommas() {
        let lines = MusicInsightCreditMerge.lines(
            apple: [(.producer, "Crosby, Stills & Nash"), (.songwriter, "Roger Waters")],
            brainz: [(.songwriter, " roger waters "), (.songwriter, "David Gilmour"), (.vocals, " ")]
        )
        XCTAssertEqual(lines.map(\.kind), [.songwriter, .producer])
        XCTAssertEqual(lines.first?.names, ["Roger Waters", "David Gilmour"])
        XCTAssertEqual(lines.last?.names, ["Crosby, Stills & Nash"])
        XCTAssertEqual(lines.first?.line, "Songwriter \u{2014} Roger Waters, David Gilmour")
        XCTAssertTrue(MusicInsightCreditMerge.hasWriting(lines))
        XCTAssertFalse(MusicInsightCreditMerge.hasWriting(Array(lines.dropFirst())))
    }
}
