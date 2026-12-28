@testable import Quantap
import Testing

extension MusicInsightTests {
    @Test func artworkDedupeKeepsBestQualityAndCollapsesURLIdentity() throws {
        #expect(MusicInsightArtworkSourceRank.allCases.map(\.rawValue) == [0, 2, 4, 5, 7, 8, -1])
        #expect(MusicInsightArtworkSourceRank.allCases.count == MusicInsightSource.allCases.count)
        for source in MusicInsightSource.allCases {
            _ = MusicInsightArtworkSourceRank(source)
        }
        #expect(MusicInsightArtworkSourceRank(.itunes).rawValue == 8)
        #expect(MusicInsightArtworkSourceRank(.onDevice).rawValue == 0)
        #expect(MusicInsightArtworkSourceRank(.grokipedia).rawValue == -1)
        #expect(MusicInsightArtworkSourceRank(.grokipedia).rawValue < MusicInsightArtworkSourceRank(.onDevice).rawValue)
        #expect(MusicInsightArtworkRoleRank.allCases.map(\.rawValue) == [0, 1, 2, 3, 4, 5, 6])
        #expect(MusicInsightArtworkRoleRank.allCases.count == MusicInsightImageRole.allCases.count)
        for role in MusicInsightImageRole.allCases {
            _ = MusicInsightArtworkRoleRank(role)
        }
        #expect(MusicInsightArtworkRoleRank(.cover).rawValue == 6)
        #expect(MusicInsightArtworkRoleRank(.fanart).rawValue == 0)

        let smallApple = try #require(URL(string: "https://is1-ssl.mzstatic.com/image/thumb/Music/100x100bb.jpg"))
        let largeApple = try #require(URL(string: "https://is1-ssl.mzstatic.com/image/thumb/Music/1000x1000bb.jpg"))
        #expect(MusicInsightArtwork.identityKey(for: smallApple) == MusicInsightArtwork.identityKey(for: largeApple))
        #expect(MusicInsightArtwork.urlImpliedSide(smallApple) == 100)
        #expect(MusicInsightArtwork.urlImpliedSide(largeApple) == 1_000)

        let caaFront = try #require(URL(string: "https://coverartarchive.org/release/1/front.jpg"))
        let caa1200 = try #require(URL(string: "https://coverartarchive.org/release/1/front-1200.jpg"))
        let caa500 = try #require(URL(string: "https://coverartarchive.org/release/1/front-500.jpg"))
        let caaProbe = try #require(URL(string: "https://coverartarchive.org/release-group/cc197bad-dc9c-440d-a5b5-d52ba2e14234/front-1200"))
        let caaProbeJpg = try #require(URL(string: "https://coverartarchive.org/release-group/cc197bad-dc9c-440d-a5b5-d52ba2e14234/front-1200.jpg"))
        #expect(MusicInsightArtwork.identityKey(for: caaFront) == MusicInsightArtwork.identityKey(for: caa1200))
        #expect(MusicInsightArtwork.identityKey(for: caa500) == MusicInsightArtwork.identityKey(for: caa1200))
        #expect(MusicInsightArtwork.identityKey(for: caaProbe) == MusicInsightArtwork.identityKey(for: caaProbeJpg))
        #expect(MusicInsightArtwork.urlImpliedSide(caa1200) == 1_200)
        #expect(MusicInsightArtwork.urlImpliedSide(caa500) == 500)
        #expect(MusicInsightArtwork.urlImpliedSide(caaProbe) == 1_200)

        let thumb = try #require(URL(string: "https://www.theaudiodb.com/images/media/album/thumb/abc.jpg"))
        let thumbHQ = try #require(URL(string: "https://theaudiodb.com/images/media/album/thumbhq/abc.jpg"))
        #expect(MusicInsightArtwork.identityKey(for: thumb) == MusicInsightArtwork.identityKey(for: thumbHQ))
        #expect(MusicInsightArtwork.urlImpliedSide(thumbHQ) == 1_000)

        let deezerCover = try #require(URL(string: "https://cdn-images.dzcdn.net/images/cover/primary.jpg"))
        #expect(MusicInsightArtwork.identityKey(for: largeApple) != MusicInsightArtwork.identityKey(for: deezerCover))

        let kept = MusicInsightArtwork.dedupeKeepingBest([
            MusicInsightImage(url: smallApple, role: .cover, source: .itunes),
            MusicInsightImage(url: largeApple, role: .cover, source: .itunes),
            MusicInsightImage(url: caaFront, role: .cover, source: .musicBrainz),
            MusicInsightImage(url: caa1200, role: .cover, source: .musicBrainz),
            MusicInsightImage(url: thumb, role: .cover, source: .audioDB),
            MusicInsightImage(url: thumbHQ, role: .cover, source: .audioDB),
            MusicInsightImage(url: deezerCover, role: .cover, source: .deezer),
        ])
        #expect(kept.map(\.url.absoluteString) == [
            largeApple.absoluteString,
            caa1200.absoluteString,
            thumbHQ.absoluteString,
            deezerCover.absoluteString,
        ])

        let samePathApple = try MusicInsightImage(
            url: #require(URL(string: "https://cdn.example.com/art/SIZEbb.jpg")),
            role: .cover,
            source: .itunes
        )
        let samePathDeezer = try MusicInsightImage(
            url: #require(URL(string: "https://cdn.example.com/art/SIZEbb.jpg")),
            role: .photo,
            source: .deezer
        )
        let sourceWin = MusicInsightArtwork.dedupeKeepingBest([samePathDeezer, samePathApple])
        #expect(sourceWin.count == 1)
        #expect(sourceWin[0].source == .itunes)
        #expect(sourceWin[0].role == .cover)

        let coverRole = try MusicInsightImage(
            url: #require(URL(string: "https://cdn.example.com/same.jpg")),
            role: .cover,
            source: .deezer
        )
        let photoRole = try MusicInsightImage(
            url: #require(URL(string: "https://cdn.example.com/same.jpg")),
            role: .photo,
            source: .deezer
        )
        let roleWin = MusicInsightArtwork.dedupeKeepingBest([photoRole, coverRole])
        #expect(roleWin.count == 1)
        #expect(roleWin[0].role == .cover)

        let tinyToken = try MusicInsightImage(
            url: #require(URL(string: "https://cdn.example.com/100x100bb.jpg")),
            role: .cover,
            source: .itunes
        )
        let bigPixels = try MusicInsightImage(
            url: #require(URL(string: "https://cdn.example.com/100x100bb.jpg")),
            role: .cover,
            source: .deezer,
            pixelWidth: 1_400,
            pixelHeight: 1_400
        )
        let pixelWin = MusicInsightArtwork.dedupeKeepingBest([tinyToken, bigPixels])
        #expect(pixelWin.count == 1)
        #expect(pixelWin[0].source == .deezer)
        #expect(pixelWin[0].pixelWidth == 1_400)

        let jpeg = try MusicInsightImage(
            url: #require(URL(string: "https://cdn.example.com/pack.jpg")),
            role: .cover,
            source: .musicBrainz
        )
        let png = try MusicInsightImage(
            url: #require(URL(string: "https://cdn.example.com/pack.png")),
            role: .cover,
            source: .musicBrainz
        )
        let formats = MusicInsightArtwork.dedupeKeepingBest([jpeg, png])
        #expect(formats.count == 2)
        #expect(MusicInsightArtwork.prefers(png, to: jpeg))
        #expect(!(MusicInsightArtwork.prefers(jpeg, to: png)))
        #expect(MusicInsightArtwork.formatBonus(png.url) == 2)
        #expect(MusicInsightArtwork.formatBonus(jpeg.url) == 0)
        #expect(try MusicInsightArtwork.formatBonus(#require(URL(string: "https://cdn.example.com/a.webp"))) == 1)

        #expect(MusicInsightArtwork.dedupeKeepingBest([]) == [])
        #expect(MusicInsightArtwork.gallery(
            itunes: nil, archive: [], audioDB: [], wikipedia: []
        ) == [])

        let base = try #require(URL(string: "https://cdn.example.com/art.jpg"))
        let withQuery = try #require(URL(string: "https://cdn.example.com/art.jpg?x=1"))
        let withWww = try #require(URL(string: "https://www.cdn.example.com/art.jpg"))
        let withSlash = try #require(URL(string: "https://cdn.example.com/art.jpg/"))
        #expect(MusicInsightArtwork.identityKey(for: base) == MusicInsightArtwork.identityKey(for: withQuery))
        #expect(MusicInsightArtwork.identityKey(for: base) == MusicInsightArtwork.identityKey(for: withWww))
        #expect(MusicInsightArtwork.identityKey(for: base) == MusicInsightArtwork.identityKey(for: withSlash))

        let hover = MusicInsightImage(url: deezerCover, role: .cover, source: .deezer)
        #expect(TrackInsightAlbumChrome.sourceHover(for: hover) == "Cover · Deezer")
        #expect(TrackInsightAlbumChrome.sourceHover(for: hover) == TrackInsightAlbumChrome.caption(for: hover))
    }

    @Test func coverArtArchiveParsePrefers1200AndMapsRoles() {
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
        #expect(images.count == 6)
        #expect(images[0].role == .cover)
        #expect(images[0].url.absoluteString == "https://coverartarchive.org/release/1/front-1200.jpg")
        #expect(images[1].role == .back)
        #expect(images[2].role == .booklet)
        #expect(images[3].role == .spine)
        #expect(images[4].role == .medium)
        #expect(images[5].role == .photo)
        #expect(CoverArtArchiveParse.images(from: Data()) == [])
        #expect(CoverArtArchiveParse.images(from: Data(#"{"images":null}"#.utf8)) == [])
        #expect(CoverArtArchiveParse.maxImages == 12)
        var many = "{\"images\":["
        many += (0..<CoverArtArchiveParse.maxImages + 3).map { i in
            "{\"front\":false,\"types\":[\"Other\"],\"image\":\"https://example.com/\(i).jpg\",\"thumbnails\":{}}"
        }.joined(separator: ",")
        many += "]}"
        #expect(CoverArtArchiveParse.images(from: Data(many.utf8)).count == CoverArtArchiveParse.maxImages)
    }
}

extension MusicInsightTests {
    @Test func artworkHonestyOmitsWrongAlbumPackagingForWallVsPulse() {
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
        #expect(!(frames.contains { $0.role == .cover || $0.role == .medium || $0.role == .spine }), "Pulse packaging must not appear while The Wall is playing")
        #expect(frames.filter { $0.role == .fanart }.count == 1)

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
        #expect(matching.contains { $0.role == .cover && $0.url.absoluteString.contains("wall.jpg") })
        #expect(matching.contains { $0.role == .medium })
        #expect(MusicInsightArtGate.generation == "notes3-fanart-deezer")
    }

    @Test func trackNotePromptUsesTheReportedAlbumAndRefusesAGuess() {
        let named = TrackNote.prompt(artist: "The Beatles", title: "Come Together", album: " Abbey Road ")
        #expect(named.contains("the song 'Come Together' by 'The Beatles'"))
        #expect(named.contains("album 'Abbey Road'"))
        #expect(named.contains("Do not substitute a different release."))
        #expect(named.contains("Leave a fact out rather than guess."))
        #expect(named.contains("set isWellKnown to false"))
        #expect(named.contains("could not create details"))
        #expect(named.contains("not that the track lacks published history"))
        #expect(!(named.contains("Not enough published history")))
        #expect(!(named.contains("Abbey Road ")))
        for album in ["", "  ", "—"] {
            let open = TrackNote.prompt(artist: "A \"Live\"", title: "B", album: album)
            #expect(open.contains("The album name was not reported."), "\(album)")
            #expect(open.contains("Do not guess which album"), "\(album)")
            #expect(open.contains("A \"Live\""), "\(album)")
            #expect(!(open.contains("Abbey Road")), "\(album)")
        }
    }

    @Test func trackNoteParseRequiresTheFieldsAndClipsLongText() {
        let story = String(repeating: "a", count: 601)
        let note = TrackNote.parse(fields: [
            "trackStory": " \(story) ",
            "albumContext": " Side two. ",
            "funFact": "",
            "genre": "Rock",
            "isWellKnown": true,
        ])
        #expect(note?.storyText == String(repeating: "a", count: 600) + "…")
        #expect(note?.albumText == "Side two.")
        #expect(note?.factText == "")
        #expect(note?.genreText == "Rock")
        #expect(note?.wellKnown == true)
        #expect(TrackNote.clip(String(repeating: "b", count: 600)) == String(repeating: "b", count: 600))
        #expect(TrackNote.clip("abc  def", limit: 5) == "abc…")
        #expect(TrackNote.parse(fields: ["trackStory": "A", "albumContext": "B", "funFact": "C", "genre": "D", "isWellKnown": 1]) == nil)
        #expect(TrackNote.parse(fields: ["trackStory": "A", "albumContext": "B", "funFact": "C", "genre": "D", "isWellKnown": "true"]) == nil)
        #expect(TrackNote.parse(fields: ["albumContext": "B", "funFact": "C", "genre": "D", "isWellKnown": true]) == nil)
        #expect(TrackNote.parse(fields: ["trackStory": 1, "albumContext": "B", "funFact": "C", "genre": "D", "isWellKnown": true]) == nil)
        #expect(TrackNote.string(1) == nil)
        #expect(TrackNote.jsonBool(1) == nil)
        #expect(TrackNote.jsonBool("true") == nil)
        #expect(TrackNote.jsonBool(true) == true)
        #expect(TrackNote.jsonBool(false) == false)
    }

    @Test func trackNoteHidesAnUnsureNoteAndCreditsAppleIntelligence() {
        let invented = TrackNote.make(
            trackStory: "Recorded at a secret session.",
            albumContext: "Their fourth album.",
            funFact: "Charted at number one.",
            genre: " Jazz ",
            isWellKnown: false
        )
        let hidden = TrackNoteCopy.text(invented)
        #expect(hidden == "\(TrackNoteCopy.uncertain)\n\nJazz")
        #expect(!(hidden.contains("secret session")))
        #expect(!(hidden.contains("number one")))
        let noGenre = TrackNote.make(trackStory: "Invented.", albumContext: "", funFact: "", genre: "  ", isWellKnown: false)
        #expect(TrackNoteCopy.text(noGenre) == TrackNoteCopy.uncertain)
        let known = TrackNote.make(trackStory: "Written by Lennon.", albumContext: "Side two.", funFact: "", genre: "Rock", isWellKnown: true)
        #expect(TrackNoteCopy.text(known) == "Written by Lennon.\n\nSide two.\n\nRock")
        let empty = TrackNote.make(trackStory: " ", albumContext: "", funFact: "", genre: "", isWellKnown: true)
        #expect(TrackNoteCopy.text(empty) == "")
        #expect(TrackNoteCopy.credit([], noteShown: false) == "")
        #expect(TrackNoteCopy.credit([.itunes], noteShown: false) == MusicInsightSource.itunes.rawValue)
        #expect(TrackNoteCopy.credit([.itunes], noteShown: true) == "\(MusicInsightSource.itunes.rawValue) · Apple Intelligence")
        #expect(TrackNoteCopy.credit([], noteShown: true) == "Apple Intelligence")
        #expect(MusicInsightSource.onDevice.rawValue == TrackNoteCopy.sectionTitle)
        #expect(!(TrackNoteCopy.loading.isEmpty))
        #expect(!(TrackNoteCopy.unavailable.isEmpty))
        #expect(!(TrackNoteCopy.missed.isEmpty))
        #expect(MusicInsightURLFetch.timeoutInterval(60) == 12)
        #expect(MusicInsightURLFetch.timeoutInterval(61) == 12)
        #expect(MusicInsightURLFetch.timeoutInterval(59) == 59)
        #expect(MusicInsightURLFetch.timeoutInterval(12) == 12)
        #expect(MusicInsightURLFetch.timeoutInterval(0) == 0)
    }

    @Test func trackNoteCopyLocksHonestHistoryFailWordingOnEveryBranch() {
        #expect(TrackNoteCopy.uncertain == "Could not create details for this track.")
        #expect(TrackNoteCopy.missed == "Could not write a note for this track.")
        #expect(!(TrackNoteCopy.uncertain.localizedCaseInsensitiveContains("published history")))
        #expect(!(TrackNoteCopy.missed.localizedCaseInsensitiveContains("published history")))
        #expect(!(TrackNoteCopy.uncertain.localizedCaseInsensitiveContains("not enough")))
        #expect(!(TrackNoteCopy.loading.localizedCaseInsensitiveContains("published history")))
        #expect(!(TrackNoteCopy.unavailable.localizedCaseInsensitiveContains("published history")))

        let knownFull = TrackNote.make(
            trackStory: "Written in 1967.",
            albumContext: "Side two.",
            funFact: "Live staple.",
            genre: "Rock",
            isWellKnown: true
        )
        #expect(TrackNoteCopy.text(knownFull) == "Written in 1967.\n\nSide two.\n\nLive staple.\n\nRock")
        let knownStoryOnly = TrackNote.make(trackStory: "A ballad.", albumContext: " ", funFact: "", genre: "", isWellKnown: true)
        #expect(TrackNoteCopy.text(knownStoryOnly) == "A ballad.")
        let knownBlank = TrackNote.make(trackStory: "", albumContext: "  ", funFact: "\n", genre: "", isWellKnown: true)
        #expect(TrackNoteCopy.text(knownBlank) == "")

        let unsureWithGenre = TrackNote.make(
            trackStory: "Invented studio lore.",
            albumContext: "Wrong album.",
            funFact: "Fake chart.",
            genre: " Pop ",
            isWellKnown: false
        )
        let unsureText = TrackNoteCopy.text(unsureWithGenre)
        #expect(unsureText == "\(TrackNoteCopy.uncertain)\n\nPop")
        #expect(!(unsureText.contains("Invented")))
        #expect(!(unsureText.contains("Wrong album")))
        #expect(!(unsureText.contains("Fake chart")))
        #expect(!(unsureText.localizedCaseInsensitiveContains("published history")))

        let unsureNoGenre = TrackNote.make(
            trackStory: "Invented.",
            albumContext: "Also invented.",
            funFact: "Nope.",
            genre: "   ",
            isWellKnown: false
        )
        #expect(TrackNoteCopy.text(unsureNoGenre) == TrackNoteCopy.uncertain)

        let unsureEmptyBodies = TrackNote.make(trackStory: "", albumContext: "", funFact: "", genre: "", isWellKnown: false)
        #expect(TrackNoteCopy.text(unsureEmptyBodies) == TrackNoteCopy.uncertain)

        let popularUnsure = TrackNote.make(trackStory: "", albumContext: "", funFact: "", genre: "Pop", isWellKnown: false)
        let popularLine = TrackNoteCopy.text(popularUnsure)
        #expect(popularLine == "\(TrackNoteCopy.uncertain)\n\nPop")
        #expect(popularLine.hasPrefix("Could not create details"))
        #expect(!(popularLine.localizedCaseInsensitiveContains("not enough published")))

        for chrome in TrackNoteChrome.allCases {
            let line = TrackNoteCopy.line(for: chrome)
            switch chrome {
            case .idle, .note:
                #expect(line == nil, "\(chrome.rawValue)")
            case .loading:
                #expect(line == TrackNoteCopy.loading)
            case .unavailable:
                #expect(line == TrackNoteCopy.unavailable)
                #expect(!((line ?? "").localizedCaseInsensitiveContains("published history")))
            case .missed:
                #expect(line == TrackNoteCopy.missed)
                #expect(!((line ?? "").localizedCaseInsensitiveContains("published history")))
            case .saveFailed:
                #expect(line == TrackNoteCopy.saveFailed)
                #expect(!((line ?? "").localizedCaseInsensitiveContains("published history")))
            }
        }

        let prompt = TrackNote.prompt(artist: "Adele", title: "Hello", album: "25")
        #expect(prompt.contains("could not create details"))
        #expect(prompt.contains("not that the track lacks published history"))
        #expect(OnDeviceNoteCopy.instructions.contains("could not create details"))
        #expect(OnDeviceNoteCopy.instructions.contains("not that the track lacks published history"))
        #expect(!(prompt.localizedCaseInsensitiveContains("Not enough published history")))
        #expect(!(OnDeviceNoteCopy.instructions.localizedCaseInsensitiveContains("Not enough published history")))
    }

    @Test func trackNoteChromeEnumeratesEveryOutcomeAndLocksCopy() {
        #expect(TrackNoteChrome.allCases.map(\.rawValue) == ["idle", "loading", "unavailable", "missed", "saveFailed", "note"])
        for chrome in TrackNoteChrome.allCases {
            switch chrome {
            case .idle:
                #expect(TrackNoteCopy.line(for: chrome) == nil)
                #expect(TrackNotePhase.idle.chrome == chrome)
            case .loading:
                #expect(TrackNoteCopy.line(for: chrome) == TrackNoteCopy.loading)
                #expect(TrackNotePhase.loading.chrome == chrome)
            case .unavailable:
                #expect(TrackNoteCopy.line(for: chrome) == TrackNoteCopy.unavailable)
                #expect(TrackNotePhase.unavailable.chrome == chrome)
            case .missed:
                #expect(TrackNoteCopy.line(for: chrome) == TrackNoteCopy.missed)
                #expect(TrackNotePhase.missed.chrome == chrome)
            case .saveFailed:
                #expect(TrackNoteCopy.line(for: chrome) == TrackNoteCopy.saveFailed)
                #expect(TrackNotePhase.saveFailed(TrackNoteCopy.saveFailed).chrome == chrome)
            case .note:
                #expect(TrackNoteCopy.line(for: chrome) == nil)
                #expect(TrackNotePhase.note("body").chrome == chrome)
            }
        }
        #expect(!(TrackNoteState().missed))
        #expect(TrackNoteState(query: nil, phase: .missed).missed)
        #expect(!(TrackNoteState(query: nil, phase: .unavailable).missed))
        #expect(!(TrackNoteState(query: nil, phase: .note("x")).missed))
        #expect(!(TrackNoteState(query: nil, phase: .loading).missed))
    }

    @Test func musicInsightFeedbackCacheCoherenceDirectDefaultsSyncAndMaxEventsCap() {
        MusicInsightFeedback.reset()
        defer { MusicInsightFeedback.reset() }

        let req = MusicInsightQuery.Request(artist: "Radiohead", title: "Everything In Its Right Place", album: "Kid A")
        #expect(MusicInsightFeedback.visibilityFilter(query: req).hiddenItems == [])
        #expect(MusicInsightFeedback.visibilityFilter(query: req).suppressedSources == [])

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
        #expect(loaded.events.count == MusicInsightFeedback.maxEvents)
        #expect(loaded.events.first?.id == "ev-44")
        #expect(loaded.events.last?.id == "ev-\(MusicInsightFeedback.maxEvents + 43)")
        // Repeated load hits in-memory rawData match.
        #expect(MusicInsightFeedback.load() == loaded)

        // Direct UserDefaults mutation invalidates cached rawData cleanly.
        AppSettingsStore.defaults.removeObject(forKey: MusicInsightFeedback.defaultsKey)
        #expect(MusicInsightFeedback.load() == MusicInsightFeedback.Store())
    }

    @MainActor
    @Test func transportMissIsNotCachedAndACompletedMissIs() async {
        MusicInsightMemory.reset()
        defer { MusicInsightMemory.reset() }
        #expect(!(MusicInsightLoadBridge.cachesCompletedMiss([])))
        #expect(!(MusicInsightLoadBridge.cachesCompletedMiss([.failed])))
        #expect(!(MusicInsightLoadBridge.persists(.transport(artist: "Adele", title: "Hello"))))
        #expect(MusicInsightLoadBridge.persists(.unavailable(artist: "Adele", title: "Hello")))
        let failed = await MusicInsightClient.load(query, country: "US", userAgent: "Quantap") { _ in .failed }
        #expect(!(MusicInsightLoadBridge.persists(failed)))
        MusicInsightMemory.insert(failed, query: query)
        #expect(MusicInsightMemory.load(for: query) == nil)
        let again = MusicInsightFollow.begin(phase: .idle, query: query, cached: nil)
        #expect(again.fetch)
        let painted = MusicInsightFollow.begin(
            phase: .idle,
            query: query,
            cached: .transport(artist: query.artist, title: query.title)
        )
        #expect(painted.0 == .unavailable(artist: query.artist, title: query.title))
        #expect(painted.fetch)
        let empty = Data("{}".utf8)
        let miss = await MusicInsightClient.load(query, country: "US", userAgent: "Quantap") { _ in
            MusicInsightHTTP(status: 200, body: empty)
        }
        guard case .unavailable = miss else {
            Issue.record("a non-empty 200 body is a completed miss")
            return
        }
        #expect(MusicInsightLoadBridge.persists(miss))
        #expect(MusicInsightLoadBridge.cachesCompletedMiss([MusicInsightHTTP(status: 200, body: empty)]))
    }

    @Test func noteWriteFailureIsNotAStoredNote() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        var cache = TrackNoteCache()
        cache.insert(
            TrackNote(trackStory: "A ballad.", albumContext: "", funFact: "", genre: "", isWellKnown: true),
            key: "k"
        )
        #expect(!(TrackNoteFile.write(cache, to: dir)))
        let file = dir.appendingPathComponent("notes.json")
        #expect(TrackNoteFile.write(cache, to: file))
        #expect(TrackNoteFile.read(file).get("k")?.trackStory == "A ballad.")
        let applied = TrackNoteState(query: nil, phase: .note("kept"))
        let failed = trackNotePhaseAfterSave(applied, stored: true, wrote: false)
        #expect(failed.phase == .saveFailed(TrackNoteCopy.saveFailed))
        #expect(trackNotePhaseAfterSave(applied, stored: true, wrote: true).phase == applied.phase)
        #expect(trackNotePhaseAfterSave(applied, stored: false, wrote: false).phase == applied.phase)
    }

    @Test func noteReadLeavesTheCaller() async {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        let file = dir.appendingPathComponent("notes.json")
        defer { try? FileManager.default.removeItem(at: dir) }
        var cache = TrackNoteCache()
        cache.insert(
            TrackNote(trackStory: "A ballad.", albumContext: "", funFact: "", genre: "", isWellKnown: true),
            key: "k"
        )
        #expect(TrackNoteFile.write(cache, to: file))
        let loaded = await TrackNoteFile.readOffCaller(file)
        #expect(loaded.get("k")?.trackStory == "A ballad.")
    }

    @Test func localRendererPublishesStoppedWhenHALIsDown() {
        #expect(LocalRendererPlay.publishesStopped(halLive: false))
        #expect(!(LocalRendererPlay.publishesStopped(halLive: true)))
    }
}
