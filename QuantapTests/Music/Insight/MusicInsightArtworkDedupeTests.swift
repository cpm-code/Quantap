@testable import Quantap
import XCTest

extension MusicInsightTests {
    func testArtworkDedupeKeepsBestQualityAndCollapsesURLIdentity() throws {
        XCTAssertEqual(MusicInsightArtworkSourceRank.allCases.map(\.rawValue), [0, 2, 4, 5, 7, 8, -1])
        XCTAssertEqual(MusicInsightArtworkSourceRank.allCases.count, MusicInsightSource.allCases.count)
        for source in MusicInsightSource.allCases {
            _ = MusicInsightArtworkSourceRank(source)
        }
        XCTAssertEqual(MusicInsightArtworkSourceRank(.itunes).rawValue, 8)
        XCTAssertEqual(MusicInsightArtworkSourceRank(.onDevice).rawValue, 0)
        XCTAssertEqual(MusicInsightArtworkSourceRank(.grokipedia).rawValue, -1)
        XCTAssertLessThan(MusicInsightArtworkSourceRank(.grokipedia).rawValue, MusicInsightArtworkSourceRank(.onDevice).rawValue)
        XCTAssertEqual(MusicInsightArtworkRoleRank.allCases.map(\.rawValue), [0, 1, 2, 3, 4, 5, 6])
        XCTAssertEqual(MusicInsightArtworkRoleRank.allCases.count, MusicInsightImageRole.allCases.count)
        for role in MusicInsightImageRole.allCases {
            _ = MusicInsightArtworkRoleRank(role)
        }
        XCTAssertEqual(MusicInsightArtworkRoleRank(.cover).rawValue, 6)
        XCTAssertEqual(MusicInsightArtworkRoleRank(.fanart).rawValue, 0)

        let smallApple = try XCTUnwrap(URL(string: "https://is1-ssl.mzstatic.com/image/thumb/Music/100x100bb.jpg"))
        let largeApple = try XCTUnwrap(URL(string: "https://is1-ssl.mzstatic.com/image/thumb/Music/1000x1000bb.jpg"))
        XCTAssertEqual(MusicInsightArtwork.identityKey(for: smallApple), MusicInsightArtwork.identityKey(for: largeApple))
        XCTAssertEqual(MusicInsightArtwork.urlImpliedSide(smallApple), 100)
        XCTAssertEqual(MusicInsightArtwork.urlImpliedSide(largeApple), 1_000)

        let caaFront = try XCTUnwrap(URL(string: "https://coverartarchive.org/release/1/front.jpg"))
        let caa1200 = try XCTUnwrap(URL(string: "https://coverartarchive.org/release/1/front-1200.jpg"))
        let caa500 = try XCTUnwrap(URL(string: "https://coverartarchive.org/release/1/front-500.jpg"))
        let caaProbe = try XCTUnwrap(URL(string: "https://coverartarchive.org/release-group/cc197bad-dc9c-440d-a5b5-d52ba2e14234/front-1200"))
        let caaProbeJpg = try XCTUnwrap(URL(string: "https://coverartarchive.org/release-group/cc197bad-dc9c-440d-a5b5-d52ba2e14234/front-1200.jpg"))
        XCTAssertEqual(MusicInsightArtwork.identityKey(for: caaFront), MusicInsightArtwork.identityKey(for: caa1200))
        XCTAssertEqual(MusicInsightArtwork.identityKey(for: caa500), MusicInsightArtwork.identityKey(for: caa1200))
        XCTAssertEqual(MusicInsightArtwork.identityKey(for: caaProbe), MusicInsightArtwork.identityKey(for: caaProbeJpg))
        XCTAssertEqual(MusicInsightArtwork.urlImpliedSide(caa1200), 1_200)
        XCTAssertEqual(MusicInsightArtwork.urlImpliedSide(caa500), 500)
        XCTAssertEqual(MusicInsightArtwork.urlImpliedSide(caaProbe), 1_200)

        let thumb = try XCTUnwrap(URL(string: "https://www.theaudiodb.com/images/media/album/thumb/abc.jpg"))
        let thumbHQ = try XCTUnwrap(URL(string: "https://theaudiodb.com/images/media/album/thumbhq/abc.jpg"))
        XCTAssertEqual(MusicInsightArtwork.identityKey(for: thumb), MusicInsightArtwork.identityKey(for: thumbHQ))
        XCTAssertEqual(MusicInsightArtwork.urlImpliedSide(thumbHQ), 1_000)

        let deezerCover = try XCTUnwrap(URL(string: "https://cdn-images.dzcdn.net/images/cover/primary.jpg"))
        XCTAssertNotEqual(MusicInsightArtwork.identityKey(for: largeApple), MusicInsightArtwork.identityKey(for: deezerCover))

        let kept = MusicInsightArtwork.dedupeKeepingBest([
            MusicInsightImage(url: smallApple, role: .cover, source: .itunes),
            MusicInsightImage(url: largeApple, role: .cover, source: .itunes),
            MusicInsightImage(url: caaFront, role: .cover, source: .musicBrainz),
            MusicInsightImage(url: caa1200, role: .cover, source: .musicBrainz),
            MusicInsightImage(url: thumb, role: .cover, source: .audioDB),
            MusicInsightImage(url: thumbHQ, role: .cover, source: .audioDB),
            MusicInsightImage(url: deezerCover, role: .cover, source: .deezer),
        ])
        XCTAssertEqual(kept.map(\.url.absoluteString), [
            largeApple.absoluteString,
            caa1200.absoluteString,
            thumbHQ.absoluteString,
            deezerCover.absoluteString,
        ])

        let samePathApple = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://cdn.example.com/art/SIZEbb.jpg")),
            role: .cover,
            source: .itunes
        )
        let samePathDeezer = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://cdn.example.com/art/SIZEbb.jpg")),
            role: .photo,
            source: .deezer
        )
        let sourceWin = MusicInsightArtwork.dedupeKeepingBest([samePathDeezer, samePathApple])
        XCTAssertEqual(sourceWin.count, 1)
        XCTAssertEqual(sourceWin[0].source, .itunes)
        XCTAssertEqual(sourceWin[0].role, .cover)

        let coverRole = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://cdn.example.com/same.jpg")),
            role: .cover,
            source: .deezer
        )
        let photoRole = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://cdn.example.com/same.jpg")),
            role: .photo,
            source: .deezer
        )
        let roleWin = MusicInsightArtwork.dedupeKeepingBest([photoRole, coverRole])
        XCTAssertEqual(roleWin.count, 1)
        XCTAssertEqual(roleWin[0].role, .cover)

        let tinyToken = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://cdn.example.com/100x100bb.jpg")),
            role: .cover,
            source: .itunes
        )
        let bigPixels = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://cdn.example.com/100x100bb.jpg")),
            role: .cover,
            source: .deezer,
            pixelWidth: 1_400,
            pixelHeight: 1_400
        )
        let pixelWin = MusicInsightArtwork.dedupeKeepingBest([tinyToken, bigPixels])
        XCTAssertEqual(pixelWin.count, 1)
        XCTAssertEqual(pixelWin[0].source, .deezer)
        XCTAssertEqual(pixelWin[0].pixelWidth, 1_400)

        let jpeg = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://cdn.example.com/pack.jpg")),
            role: .cover,
            source: .musicBrainz
        )
        let png = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://cdn.example.com/pack.png")),
            role: .cover,
            source: .musicBrainz
        )
        let formats = MusicInsightArtwork.dedupeKeepingBest([jpeg, png])
        XCTAssertEqual(formats.count, 2)
        XCTAssertTrue(MusicInsightArtwork.prefers(png, to: jpeg))
        XCTAssertFalse(MusicInsightArtwork.prefers(jpeg, to: png))
        XCTAssertEqual(MusicInsightArtwork.formatBonus(png.url), 2)
        XCTAssertEqual(MusicInsightArtwork.formatBonus(jpeg.url), 0)
        XCTAssertEqual(try MusicInsightArtwork.formatBonus(XCTUnwrap(URL(string: "https://cdn.example.com/a.webp"))), 1)

        XCTAssertEqual(MusicInsightArtwork.dedupeKeepingBest([]), [])
        XCTAssertEqual(MusicInsightArtwork.gallery(
            itunes: nil, archive: [], audioDB: [], wikipedia: []
        ), [])

        let base = try XCTUnwrap(URL(string: "https://cdn.example.com/art.jpg"))
        let withQuery = try XCTUnwrap(URL(string: "https://cdn.example.com/art.jpg?x=1"))
        let withWww = try XCTUnwrap(URL(string: "https://www.cdn.example.com/art.jpg"))
        let withSlash = try XCTUnwrap(URL(string: "https://cdn.example.com/art.jpg/"))
        XCTAssertEqual(MusicInsightArtwork.identityKey(for: base), MusicInsightArtwork.identityKey(for: withQuery))
        XCTAssertEqual(MusicInsightArtwork.identityKey(for: base), MusicInsightArtwork.identityKey(for: withWww))
        XCTAssertEqual(MusicInsightArtwork.identityKey(for: base), MusicInsightArtwork.identityKey(for: withSlash))

        let hover = MusicInsightImage(url: deezerCover, role: .cover, source: .deezer)
        XCTAssertEqual(TrackInsightAlbumChrome.sourceHover(for: hover), "Cover · Deezer")
        XCTAssertEqual(TrackInsightAlbumChrome.sourceHover(for: hover), TrackInsightAlbumChrome.caption(for: hover))
    }

    func testCoverArtArchiveParsePrefers1200AndMapsRoles() {
        let data = Data(#"""
        {"images":[
          {"front":true,"types":["Front"],"image":"http://coverartarchive.org/release/1/front.jpg",
           "thumbnails":{"1200":"http://coverartarchive.org/release/1/front-1200.jpg","500":"http://coverartarchive.org/release/1/front-500.jpg"}},
          {"back":true,"types":["Back"],"image":"http://coverartarchive.org/release/1/back.jpg","thumbnails":{}},
          {"types":["Booklet"],"image":"https://coverartarchive.org/release/1/booklet.jpg","thumbnails":{}},
          {"types":["Spine"],"image":"https://coverartarchive.org/release/1/spine.jpg","thumbnails":{}},
          {"types":["Medium"],"image":"https://coverartarchive.org/release/1/medium.jpg","thumbnails":{}},
          {"types":["Other"],"image":"https://coverartarchive.org/release/1/other.jpg","thumbnails":{}},
          {"types":["Front"],"image":"javascript:alert(1)","thumbnails":{}}
        ]}
        """#.utf8)
        let images = CoverArtArchiveParse.images(from: data)
        XCTAssertEqual(images.count, 6)
        XCTAssertEqual(images[0].role, .cover)
        XCTAssertEqual(images[0].url.absoluteString, "https://coverartarchive.org/release/1/front-1200.jpg")
        XCTAssertEqual(images[1].role, .back)
        XCTAssertEqual(images[2].role, .booklet)
        XCTAssertEqual(images[3].role, .spine)
        XCTAssertEqual(images[4].role, .medium)
        XCTAssertEqual(images[5].role, .photo)
        XCTAssertEqual(CoverArtArchiveParse.images(from: Data()), [])
        XCTAssertEqual(CoverArtArchiveParse.images(from: Data(#"{"images":null}"#.utf8)), [])
        XCTAssertEqual(CoverArtArchiveParse.maxImages, 12)
        var many = "{\"images\":["
        many += (0..<CoverArtArchiveParse.maxImages + 3).map { i in
            "{\"front\":false,\"types\":[\"Other\"],\"image\":\"https://example.com/\(i).jpg\",\"thumbnails\":{}}"
        }.joined(separator: ",")
        many += "]}"
        XCTAssertEqual(CoverArtArchiveParse.images(from: Data(many.utf8)).count, CoverArtArchiveParse.maxImages)
    }
}

extension MusicInsightTests {
    func testArtworkHonestyOmitsWrongAlbumPackagingForWallVsPulse() {
        let wallAlbum = "The Wall"
        let pulseAlbum = AudioDBAlbum(
            title: "Pulse",
            description: "Live.",
            thumb: "https://example.com/pulse-cover.jpg",
            gallery: [
                "https://example.com/pulse-cd.png",
                "https://example.com/pulse-spine.jpg",
            ],
            label: "EMI", year: "1995", genre: "Rock", style: "", mood: ""
        )
        let pulseTrack = AudioDBTrack(
            albumID: "999",
            album: "Pulse",
            description: "",
            thumb: "https://example.com/pulse-track.jpg"
        )
        let frames = AudioDBParse.images(
            track: pulseTrack,
            artist: AudioDBArtist(biography: "", fanart: "https://example.com/pf-fan.jpg", genre: "", style: "", mood: ""),
            album: pulseAlbum,
            queryAlbum: wallAlbum
        )
        XCTAssertFalse(
            frames.contains { $0.role == .cover || $0.role == .medium || $0.role == .spine },
            "Pulse packaging must not appear while The Wall is playing"
        )
        XCTAssertEqual(frames.filter { $0.role == .fanart }.count, 1)

        let matching = AudioDBParse.images(
            track: AudioDBTrack(albumID: "1", album: "The Wall", description: "", thumb: ""),
            artist: nil,
            album: AudioDBAlbum(
                title: "The Wall",
                description: "",
                thumb: "https://example.com/wall.jpg",
                gallery: ["https://example.com/wall-cd.png"],
                label: "", year: "1979", genre: "", style: "", mood: ""
            ),
            queryAlbum: wallAlbum
        )
        XCTAssertTrue(matching.contains { $0.role == .cover && $0.url.absoluteString.contains("wall.jpg") })
        XCTAssertTrue(matching.contains { $0.role == .medium })
        XCTAssertEqual(MusicInsightArtGate.generation, "notes3-fanart-deezer")
    }

    func testTrackNotePromptUsesTheReportedAlbumAndRefusesAGuess() {
        let named = TrackNote.prompt(artist: "The Beatles", title: "Come Together", album: " Abbey Road ")
        XCTAssertTrue(named.contains("the song 'Come Together' by 'The Beatles'"))
        XCTAssertTrue(named.contains("album 'Abbey Road'"))
        XCTAssertTrue(named.contains("Do not substitute a different release."))
        XCTAssertTrue(named.contains("Leave a fact out rather than guess."))
        XCTAssertTrue(named.contains("set isWellKnown to false"))
        XCTAssertTrue(named.contains("could not create details"))
        XCTAssertTrue(named.contains("not that the track lacks published history"))
        XCTAssertFalse(named.contains("Not enough published history"))
        XCTAssertFalse(named.contains("Abbey Road "))
        for album in ["", "  ", "—"] {
            let open = TrackNote.prompt(artist: "A \"Live\"", title: "B", album: album)
            XCTAssertTrue(open.contains("The album name was not reported."), album)
            XCTAssertTrue(open.contains("Do not guess which album"), album)
            XCTAssertTrue(open.contains("A \"Live\""), album)
            XCTAssertFalse(open.contains("Abbey Road"), album)
        }
    }

    func testTrackNoteParseRequiresTheFieldsAndClipsLongText() {
        let story = String(repeating: "a", count: 601)
        let note = TrackNote.parse(fields: [
            "trackStory": " \(story) ",
            "albumContext": " Side two. ",
            "funFact": "",
            "genre": "Rock",
            "isWellKnown": true,
        ])
        XCTAssertEqual(note?.storyText, String(repeating: "a", count: 600) + "…")
        XCTAssertEqual(note?.albumText, "Side two.")
        XCTAssertEqual(note?.factText, "")
        XCTAssertEqual(note?.genreText, "Rock")
        XCTAssertEqual(note?.wellKnown, true)
        XCTAssertEqual(TrackNote.clip(String(repeating: "b", count: 600)), String(repeating: "b", count: 600))
        XCTAssertEqual(TrackNote.clip("abc  def", limit: 5), "abc…")
        XCTAssertNil(TrackNote.parse(fields: ["trackStory": "A", "albumContext": "B", "funFact": "C", "genre": "D", "isWellKnown": 1]))
        XCTAssertNil(TrackNote.parse(fields: ["trackStory": "A", "albumContext": "B", "funFact": "C", "genre": "D", "isWellKnown": "true"]))
        XCTAssertNil(TrackNote.parse(fields: ["albumContext": "B", "funFact": "C", "genre": "D", "isWellKnown": true]))
        XCTAssertNil(TrackNote.parse(fields: ["trackStory": 1, "albumContext": "B", "funFact": "C", "genre": "D", "isWellKnown": true]))
        XCTAssertNil(TrackNote.string(1))
        XCTAssertNil(TrackNote.jsonBool(1))
        XCTAssertNil(TrackNote.jsonBool("true"))
        XCTAssertEqual(TrackNote.jsonBool(true), true)
        XCTAssertEqual(TrackNote.jsonBool(false), false)
    }

    func testTrackNoteHidesAnUnsureNoteAndCreditsAppleIntelligence() {
        let invented = TrackNote.make(
            trackStory: "Recorded at a secret session.",
            albumContext: "Their fourth album.",
            funFact: "Charted at number one.",
            genre: " Jazz ",
            isWellKnown: false
        )
        let hidden = TrackNoteCopy.text(invented)
        XCTAssertEqual(hidden, "\(TrackNoteCopy.uncertain)\n\nJazz")
        XCTAssertFalse(hidden.contains("secret session"))
        XCTAssertFalse(hidden.contains("number one"))
        let noGenre = TrackNote.make(trackStory: "Invented.", albumContext: "", funFact: "", genre: "  ", isWellKnown: false)
        XCTAssertEqual(TrackNoteCopy.text(noGenre), TrackNoteCopy.uncertain)
        let known = TrackNote.make(trackStory: "Written by Lennon.", albumContext: "Side two.", funFact: "", genre: "Rock", isWellKnown: true)
        XCTAssertEqual(TrackNoteCopy.text(known), "Written by Lennon.\n\nSide two.\n\nRock")
        let empty = TrackNote.make(trackStory: " ", albumContext: "", funFact: "", genre: "", isWellKnown: true)
        XCTAssertEqual(TrackNoteCopy.text(empty), "")
        XCTAssertEqual(TrackNoteCopy.credit([], noteShown: false), "")
        XCTAssertEqual(TrackNoteCopy.credit([.itunes], noteShown: false), MusicInsightSource.itunes.rawValue)
        XCTAssertEqual(TrackNoteCopy.credit([.itunes], noteShown: true), "\(MusicInsightSource.itunes.rawValue) · Apple Intelligence")
        XCTAssertEqual(TrackNoteCopy.credit([], noteShown: true), "Apple Intelligence")
        XCTAssertEqual(MusicInsightSource.onDevice.rawValue, TrackNoteCopy.sectionTitle)
        XCTAssertFalse(TrackNoteCopy.loading.isEmpty)
        XCTAssertFalse(TrackNoteCopy.unavailable.isEmpty)
        XCTAssertFalse(TrackNoteCopy.missed.isEmpty)
        XCTAssertEqual(MusicInsightURLFetch.timeoutInterval(60), 12)
        XCTAssertEqual(MusicInsightURLFetch.timeoutInterval(61), 12)
        XCTAssertEqual(MusicInsightURLFetch.timeoutInterval(59), 59)
        XCTAssertEqual(MusicInsightURLFetch.timeoutInterval(12), 12)
        XCTAssertEqual(MusicInsightURLFetch.timeoutInterval(0), 0)
    }

    func testTrackNoteCopyLocksHonestHistoryFailWordingOnEveryBranch() {
        XCTAssertEqual(TrackNoteCopy.uncertain, "Could not create details for this track.")
        XCTAssertEqual(TrackNoteCopy.missed, "Could not write a note for this track.")
        XCTAssertFalse(TrackNoteCopy.uncertain.localizedCaseInsensitiveContains("published history"))
        XCTAssertFalse(TrackNoteCopy.missed.localizedCaseInsensitiveContains("published history"))
        XCTAssertFalse(TrackNoteCopy.uncertain.localizedCaseInsensitiveContains("not enough"))
        XCTAssertFalse(TrackNoteCopy.loading.localizedCaseInsensitiveContains("published history"))
        XCTAssertFalse(TrackNoteCopy.unavailable.localizedCaseInsensitiveContains("published history"))

        let knownFull = TrackNote.make(
            trackStory: "Written in 1967.",
            albumContext: "Side two.",
            funFact: "Live staple.",
            genre: "Rock",
            isWellKnown: true
        )
        XCTAssertEqual(TrackNoteCopy.text(knownFull), "Written in 1967.\n\nSide two.\n\nLive staple.\n\nRock")
        let knownStoryOnly = TrackNote.make(trackStory: "A ballad.", albumContext: " ", funFact: "", genre: "", isWellKnown: true)
        XCTAssertEqual(TrackNoteCopy.text(knownStoryOnly), "A ballad.")
        let knownBlank = TrackNote.make(trackStory: "", albumContext: "  ", funFact: "\n", genre: "", isWellKnown: true)
        XCTAssertEqual(TrackNoteCopy.text(knownBlank), "")

        let unsureWithGenre = TrackNote.make(
            trackStory: "Invented studio lore.",
            albumContext: "Wrong album.",
            funFact: "Fake chart.",
            genre: " Pop ",
            isWellKnown: false
        )
        let unsureText = TrackNoteCopy.text(unsureWithGenre)
        XCTAssertEqual(unsureText, "\(TrackNoteCopy.uncertain)\n\nPop")
        XCTAssertFalse(unsureText.contains("Invented"))
        XCTAssertFalse(unsureText.contains("Wrong album"))
        XCTAssertFalse(unsureText.contains("Fake chart"))
        XCTAssertFalse(unsureText.localizedCaseInsensitiveContains("published history"))

        let unsureNoGenre = TrackNote.make(
            trackStory: "Invented.",
            albumContext: "Also invented.",
            funFact: "Nope.",
            genre: "   ",
            isWellKnown: false
        )
        XCTAssertEqual(TrackNoteCopy.text(unsureNoGenre), TrackNoteCopy.uncertain)

        let unsureEmptyBodies = TrackNote.make(trackStory: "", albumContext: "", funFact: "", genre: "", isWellKnown: false)
        XCTAssertEqual(TrackNoteCopy.text(unsureEmptyBodies), TrackNoteCopy.uncertain)

        let popularUnsure = TrackNote.make(trackStory: "", albumContext: "", funFact: "", genre: "Pop", isWellKnown: false)
        let popularLine = TrackNoteCopy.text(popularUnsure)
        XCTAssertEqual(popularLine, "\(TrackNoteCopy.uncertain)\n\nPop")
        XCTAssertTrue(popularLine.hasPrefix("Could not create details"))
        XCTAssertFalse(popularLine.localizedCaseInsensitiveContains("not enough published"))

        for chrome in TrackNoteChrome.allCases {
            let line = TrackNoteCopy.line(for: chrome)
            switch chrome {
            case .idle, .note:
                XCTAssertNil(line, chrome.rawValue)
            case .loading:
                XCTAssertEqual(line, TrackNoteCopy.loading)
            case .unavailable:
                XCTAssertEqual(line, TrackNoteCopy.unavailable)
                XCTAssertFalse((line ?? "").localizedCaseInsensitiveContains("published history"))
            case .missed:
                XCTAssertEqual(line, TrackNoteCopy.missed)
                XCTAssertFalse((line ?? "").localizedCaseInsensitiveContains("published history"))
            case .saveFailed:
                XCTAssertEqual(line, TrackNoteCopy.saveFailed)
                XCTAssertFalse((line ?? "").localizedCaseInsensitiveContains("published history"))
            }
        }

        let prompt = TrackNote.prompt(artist: "Adele", title: "Hello", album: "25")
        XCTAssertTrue(prompt.contains("could not create details"))
        XCTAssertTrue(prompt.contains("not that the track lacks published history"))
        XCTAssertTrue(OnDeviceNoteCopy.instructions.contains("could not create details"))
        XCTAssertTrue(OnDeviceNoteCopy.instructions.contains("not that the track lacks published history"))
        XCTAssertFalse(prompt.localizedCaseInsensitiveContains("Not enough published history"))
        XCTAssertFalse(OnDeviceNoteCopy.instructions.localizedCaseInsensitiveContains("Not enough published history"))
    }

    func testTrackNoteChromeEnumeratesEveryOutcomeAndLocksCopy() {
        XCTAssertEqual(
            TrackNoteChrome.allCases.map(\.rawValue),
            ["idle", "loading", "unavailable", "missed", "saveFailed", "note"]
        )
        for chrome in TrackNoteChrome.allCases {
            switch chrome {
            case .idle:
                XCTAssertNil(TrackNoteCopy.line(for: chrome))
                XCTAssertEqual(TrackNotePhase.idle.chrome, chrome)
            case .loading:
                XCTAssertEqual(TrackNoteCopy.line(for: chrome), TrackNoteCopy.loading)
                XCTAssertEqual(TrackNotePhase.loading.chrome, chrome)
            case .unavailable:
                XCTAssertEqual(TrackNoteCopy.line(for: chrome), TrackNoteCopy.unavailable)
                XCTAssertEqual(TrackNotePhase.unavailable.chrome, chrome)
            case .missed:
                XCTAssertEqual(TrackNoteCopy.line(for: chrome), TrackNoteCopy.missed)
                XCTAssertEqual(TrackNotePhase.missed.chrome, chrome)
            case .saveFailed:
                XCTAssertEqual(TrackNoteCopy.line(for: chrome), TrackNoteCopy.saveFailed)
                XCTAssertEqual(TrackNotePhase.saveFailed(TrackNoteCopy.saveFailed).chrome, chrome)
            case .note:
                XCTAssertNil(TrackNoteCopy.line(for: chrome))
                XCTAssertEqual(TrackNotePhase.note("body").chrome, chrome)
            }
        }
        XCTAssertFalse(TrackNoteState().missed)
        XCTAssertTrue(TrackNoteState(query: nil, phase: .missed).missed)
        XCTAssertFalse(TrackNoteState(query: nil, phase: .unavailable).missed)
        XCTAssertFalse(TrackNoteState(query: nil, phase: .note("x")).missed)
        XCTAssertFalse(TrackNoteState(query: nil, phase: .loading).missed)
    }

    func testMusicInsightFeedbackCacheCoherenceDirectDefaultsSyncAndMaxEventsCap() {
        MusicInsightFeedback.reset()
        defer { MusicInsightFeedback.reset() }

        let req = MusicInsightQuery.Request(artist: "Radiohead", title: "Everything In Its Right Place", album: "Kid A")
        XCTAssertEqual(MusicInsightFeedback.visibilityFilter(query: req).hiddenItems, [])
        XCTAssertEqual(MusicInsightFeedback.visibilityFilter(query: req).suppressedSources, [])

        var store = MusicInsightFeedback.Store()
        for idx in 0..<(MusicInsightFeedback.maxEvents + 44) {
            store.events.append(
                MusicInsightFeedback.Event(
                    id: "ev-\(idx)",
                    artist: req.artist,
                    album: req.album,
                    title: req.title,
                    source: MusicInsightSource.itunes.rawValue,
                    itemID: "item-\(idx)",
                    kind: .image,
                    verdict: .right,
                    at: Date(timeIntervalSince1970: Double(idx))
                )
            )
        }
        MusicInsightFeedback.save(store)
        let loaded = MusicInsightFeedback.load()
        XCTAssertEqual(loaded.events.count, MusicInsightFeedback.maxEvents)
        XCTAssertEqual(loaded.events.first?.id, "ev-44")
        XCTAssertEqual(loaded.events.last?.id, "ev-\(MusicInsightFeedback.maxEvents + 43)")
        // Repeated load hits in-memory rawData match.
        XCTAssertEqual(MusicInsightFeedback.load(), loaded)

        // Direct UserDefaults mutation invalidates cached rawData cleanly.
        UserDefaults.standard.removeObject(forKey: MusicInsightFeedback.defaultsKey)
        XCTAssertEqual(MusicInsightFeedback.load(), MusicInsightFeedback.Store())
    }

    @MainActor
    func testTransportMissIsNotCachedAndACompletedMissIs() async {
        MusicInsightMemory.reset()
        defer { MusicInsightMemory.reset() }
        XCTAssertFalse(MusicInsightLoadDoor.cachesCompletedMiss([]))
        XCTAssertFalse(MusicInsightLoadDoor.cachesCompletedMiss([.failed]))
        XCTAssertFalse(MusicInsightLoadDoor.persists(.transport(artist: "Adele", title: "Hello")))
        XCTAssertTrue(MusicInsightLoadDoor.persists(.unavailable(artist: "Adele", title: "Hello")))
        let failed = await MusicInsightClient.load(query, country: "US", userAgent: "Quantap") { _ in .failed }
        XCTAssertFalse(MusicInsightLoadDoor.persists(failed))
        MusicInsightMemory.insert(failed, query: query)
        XCTAssertNil(MusicInsightMemory.load(for: query))
        let again = MusicInsightFollow.begin(phase: .idle, query: query, cached: nil)
        XCTAssertTrue(again.fetch)
        let painted = MusicInsightFollow.begin(
            phase: .idle,
            query: query,
            cached: .transport(artist: query.artist, title: query.title)
        )
        XCTAssertEqual(painted.0, .unavailable(artist: query.artist, title: query.title))
        XCTAssertTrue(painted.fetch)
        let empty = Data("{}".utf8)
        let miss = await MusicInsightClient.load(query, country: "US", userAgent: "Quantap") { _ in
            MusicInsightHTTP(status: 200, body: empty)
        }
        guard case .unavailable = miss else {
            XCTFail("a non-empty 200 body is a completed miss")
            return
        }
        XCTAssertTrue(MusicInsightLoadDoor.persists(miss))
        XCTAssertTrue(MusicInsightLoadDoor.cachesCompletedMiss([MusicInsightHTTP(status: 200, body: empty)]))
    }

    func testNoteWriteFailureIsNotAStoredNote() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        var cache = TrackNoteCache()
        cache.insert(
            TrackNote(trackStory: "A ballad.", albumContext: "", funFact: "", genre: "", isWellKnown: true),
            key: "k"
        )
        XCTAssertFalse(TrackNoteFile.write(cache, to: dir))
        let file = dir.appendingPathComponent("notes.json")
        XCTAssertTrue(TrackNoteFile.write(cache, to: file))
        XCTAssertEqual(TrackNoteFile.read(file).get("k")?.trackStory, "A ballad.")
        let applied = TrackNoteState(query: nil, phase: .note("kept"))
        let failed = trackNotePhaseAfterSave(applied, stored: true, wrote: false)
        XCTAssertEqual(failed.phase, .saveFailed(TrackNoteCopy.saveFailed))
        XCTAssertEqual(trackNotePhaseAfterSave(applied, stored: true, wrote: true).phase, applied.phase)
        XCTAssertEqual(trackNotePhaseAfterSave(applied, stored: false, wrote: false).phase, applied.phase)
    }

    func testNoteReadLeavesTheCaller() async {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        let file = dir.appendingPathComponent("notes.json")
        defer { try? FileManager.default.removeItem(at: dir) }
        var cache = TrackNoteCache()
        cache.insert(
            TrackNote(trackStory: "A ballad.", albumContext: "", funFact: "", genre: "", isWellKnown: true),
            key: "k"
        )
        XCTAssertTrue(TrackNoteFile.write(cache, to: file))
        let loaded = await TrackNoteFile.readOffCaller(file)
        XCTAssertEqual(loaded.get("k")?.trackStory, "A ballad.")
    }

    func testLocalRendererPublishesStoppedWhenHALIsDown() {
        XCTAssertTrue(LocalRendererPlay.publishesStopped(halLive: false))
        XCTAssertFalse(LocalRendererPlay.publishesStopped(halLive: true))
    }
}
