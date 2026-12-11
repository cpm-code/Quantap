import CoreGraphics
@testable import Quantap
import Testing

extension MusicInsightTests {
    @Test func storyHeaderChromeLabelsEveryUnderArtistRole() {
        #expect(TrackInsightHeaderChrome.Role.allCases.map(\.rawValue) == ["version", "album", "release", "position", "styleMood"])
        #expect(TrackInsightHeaderChrome.labelWidth == 56)
        for role in TrackInsightHeaderChrome.Role.allCases {
            #expect(!(role.label.isEmpty), "\(role)")
            #expect(!(role.help.isEmpty), "\(role)")
            #expect(TrackInsightHeaderChrome.Role(rawValue: role.rawValue) == role)
        }
        #expect(TrackInsightHeaderChrome.Role.version.label == "Version")
        #expect(TrackInsightHeaderChrome.Role.album.label == "Album")
        #expect(TrackInsightHeaderChrome.Role.release.label == "Release")
        #expect(TrackInsightHeaderChrome.Role.position.label == "Track")
        #expect(TrackInsightHeaderChrome.Role.styleMood.label == "Style")
        #expect(TrackInsightHeaderChrome.Role.version.help.contains("MusicBrainz"))
        #expect(TrackInsightHeaderChrome.Role.release.help.contains("year"))
        #expect(TrackInsightHeaderChrome.Role.release.help.contains("not sample rate"))
        #expect(TrackInsightHeaderChrome.Role.release.help.contains("playlist"))

        let blank = MusicInsight(
            artist: "A", title: "B", album: "  ", year: "", label: "", genre: "",
            style: " ", mood: "", position: "", biography: "", albumNotes: "",
            disambiguation: "\t", sources: []
        )
        #expect(TrackInsightHeaderChrome.lines(for: blank).isEmpty)
        for role in TrackInsightHeaderChrome.Role.allCases {
            #expect(TrackInsightHeaderChrome.text(for: role, insight: blank) == "", "\(role)")
        }

        let full = MusicInsight(
            artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy",
            year: "2012", label: "XO", genre: "R&B/Soul",
            style: "Urban", mood: "Night", position: "7 of 30",
            biography: "", albumNotes: "",
            disambiguation: "2011 mixtape", sources: [.musicBrainz]
        )
        #expect(TrackInsightHeaderChrome.text(for: .version, insight: full) == "2011 mixtape")
        #expect(TrackInsightHeaderChrome.text(for: .album, insight: full) == "Trilogy")
        #expect(TrackInsightHeaderChrome.text(for: .release, insight: full) == "2012 · XO · R&B/Soul")
        #expect(TrackInsightHeaderChrome.text(for: .position, insight: full) == "7 of 30")
        #expect(TrackInsightHeaderChrome.text(for: .styleMood, insight: full) == "Urban · Night")
        #expect(TrackInsightHeaderChrome.lines(for: full).map { ($0.role, $0.text) }.map { "\($0.0.rawValue)=\($0.1)" } == [
            "version=2011 mixtape",
            "album=Trilogy",
            "release=2012 · XO · R&B/Soul",
            "position=7 of 30",
            "styleMood=Urban · Night",
        ])

        let styleOnly = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "Jazz", mood: "  ", position: "", biography: "", albumNotes: "",
            sources: []
        )
        #expect(TrackInsightHeaderChrome.lines(for: styleOnly) == [TrackInsightHeaderChrome.Line(role: .styleMood, text: "Jazz")])
        let moodOnly = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "", mood: "Dark", position: "", biography: "", albumNotes: "",
            sources: []
        )
        #expect(TrackInsightHeaderChrome.lines(for: moodOnly) == [TrackInsightHeaderChrome.Line(role: .styleMood, text: "Dark")])
        let yearOnly = MusicInsight(
            artist: "A", title: "B", album: "", year: "1969", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            sources: []
        )
        #expect(TrackInsightHeaderChrome.lines(for: yearOnly) == [TrackInsightHeaderChrome.Line(role: .release, text: "1969")])
        let albumOnly = MusicInsight(
            artist: "A", title: "B", album: "Abbey Road", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            sources: []
        )
        #expect(TrackInsightHeaderChrome.lines(for: albumOnly).map(\.role) == [.album])
    }

    @Test func storyAlbumHeroFitFillLocksLayoutHelpers() {
        #expect(TrackInsightAlbumChrome.HeroContentMode.allCases.map(\.rawValue) == ["fit", "fill"])
        #expect(TrackInsightAlbumChrome.HeroBandFill.allCases.map(\.rawValue) == ["blurredCover", "flatVoid"])
        #expect(TrackInsightAlbumChrome.heroContentMode == .fit)
        #expect(TrackInsightAlbumChrome.heroBandFill == .blurredCover)
        #expect(TrackInsightAlbumChrome.heroUsesAspectFit)
        #expect(TrackInsightAlbumChrome.heroUsesBlurredBandFill)
        #expect(TrackInsightAlbumChrome.heroForbidsHardCrop)
        #expect(TrackInsightAlbumChrome.heroForbidsFlatVoid)
        #expect(TrackInsightAlbumChrome.heroFillBlur > 0)
        #expect(TrackInsightAlbumChrome.heroFillBlur == 36)
        #expect(TrackInsightAlbumChrome.heroFillScale > 1)
        #expect(TrackInsightAlbumChrome.heroFillScale == 1.55)
        #expect(TrackInsightAlbumChrome.heroFillOpacity > 0)
        #expect(TrackInsightAlbumChrome.heroFillOpacity <= 1)
        #expect(TrackInsightAlbumChrome.heroFillOpacity == 0.72)
        #expect(TrackInsightAlbumChrome.heroFillSaturation > 0)
        #expect(TrackInsightAlbumChrome.heroFillSaturation <= 1)
        #expect(TrackInsightAlbumChrome.heroFillSaturation == 0.78)
        #expect(TrackInsightAlbumChrome.heroFillDimOpacity >= 0)
        #expect(TrackInsightAlbumChrome.heroFillDimOpacity < 0.5)
        #expect(TrackInsightAlbumChrome.heroFillDimOpacity == 0.12)
        #expect(TrackInsightAlbumChrome.heroZoomMin == 1)
        #expect(TrackInsightAlbumChrome.heroZoomMax == 4)
        #expect(!(TrackInsightAlbumChrome.heroZoomHint.isEmpty))
        #expect(TrackInsightAlbumChrome.heroZoomHint.localizedCaseInsensitiveContains("drag"))
        #expect(TrackInsightAlbumChrome.clampedHeroZoom(0.5) == 1)
        #expect(TrackInsightAlbumChrome.clampedHeroZoom(8) == 4)
        #expect(TrackInsightAlbumChrome.clampedHeroZoom(2) == 2)
        let zeroPan = TrackInsightAlbumChrome.clampedHeroPan(CGSize(width: 100, height: 100), zoom: 1)
        #expect(zeroPan.width == 0)
        #expect(zeroPan.height == 0)
        let pan = TrackInsightAlbumChrome.clampedHeroPan(CGSize(width: 10_000, height: -10_000), zoom: 2)
        let maxTravel = TrackInsightAlbumChrome.heroSide * (2 - 1) / 2
        #expect(pan.width == maxTravel)
        #expect(pan.height == -maxTravel)
        for mode in TrackInsightAlbumChrome.HeroContentMode.allCases {
            switch mode {
            case .fit:
                #expect(mode.rawValue == "fit")
            case .fill:
                #expect(mode.rawValue == "fill")
            }
        }
        for fill in TrackInsightAlbumChrome.HeroBandFill.allCases {
            switch fill {
            case .blurredCover:
                #expect(fill.rawValue == "blurredCover")
            case .flatVoid:
                #expect(fill.rawValue == "flatVoid")
            }
        }
    }

    @Test func storyAlbumHeroFittedRectNeverCropsAnyAspect() {
        let canvas = CGSize(width: 720, height: TrackInsightAlbumChrome.heroSide)
        let samples: [CGSize] = [
            CGSize(width: 1_000, height: 1_000), // square cover
            CGSize(width: 1_920, height: 1_080), // landscape fanart
            CGSize(width: 800, height: 1_200), // portrait
            CGSize(width: 3_000, height: 300), // ultra-wide
            CGSize(width: 200, height: 2_000), // ultra-tall
            CGSize(width: 1, height: 1),
        ]
        for imageSize in samples {
            #expect(TrackInsightAlbumChrome.heroFitsWithoutCrop(imageSize: imageSize, canvas: canvas), "crop for \(imageSize)")
            let fitted = TrackInsightAlbumChrome.heroFittedRect(imageSize: imageSize, canvas: canvas)
            #expect(fitted.width <= canvas.width + 0.001)
            #expect(fitted.height <= canvas.height + 0.001)
            // At least one axis must touch the canvas (true aspect-fit).
            let touchesWidth = abs(fitted.width - canvas.width) < 0.001
            let touchesHeight = abs(fitted.height - canvas.height) < 0.001
            #expect(touchesWidth || touchesHeight, "fit must touch an edge for \(imageSize)")
            // Aspect preserved.
            #expect(abs((fitted.width / imageSize.width) - (fitted.height / imageSize.height)) <= 0.0001)
        }
        #expect(TrackInsightAlbumChrome.heroFittedRect(imageSize: .zero, canvas: canvas) == .zero)
        #expect(!(TrackInsightAlbumChrome.heroFitsWithoutCrop(imageSize: .zero, canvas: canvas)))
        #expect(!(TrackInsightAlbumChrome.heroFitsWithoutCrop(imageSize: CGSize(width: 100, height: 100), canvas: .zero)))
        // Square in 720×380 → 380×380 centered (pillarbox).
        let square = TrackInsightAlbumChrome.heroFittedRect(imageSize: CGSize(width: 1_000, height: 1_000), canvas: canvas)
        #expect(abs((square.width) - 380) <= 0.001)
        #expect(abs((square.height) - 380) <= 0.001)
        #expect(abs((square.origin.x) - ((720 - 380) / 2)) <= 0.001)
        #expect(abs((square.origin.y) - 0) <= 0.001)
        // 16:9 in 720×380 (canvas wider than 16:9) → height-limited, side bands.
        let wide = TrackInsightAlbumChrome.heroFittedRect(imageSize: CGSize(width: 1_920, height: 1_080), canvas: canvas)
        let wideScale = min(720.0 / 1_920.0, 380.0 / 1_080.0)
        #expect(abs((wide.width) - (1_920 * wideScale)) <= 0.001)
        #expect(abs((wide.height) - 380) <= 0.001)
        #expect(abs((wide.origin.y) - 0) <= 0.001)
        #expect(wide.origin.x > 0)
        // Ultra-wide (10:1) in 720×380 → width-limited, letterbox top/bottom.
        let ultra = TrackInsightAlbumChrome.heroFittedRect(imageSize: CGSize(width: 3_000, height: 300), canvas: canvas)
        #expect(abs((ultra.width) - 720) <= 0.001)
        #expect(abs((ultra.height) - (720 * 300 / 3_000)) <= 0.001)
        #expect(abs((ultra.origin.x) - 0) <= 0.001)
        #expect(ultra.origin.y > 0)
    }

    @Test func onDeviceNoteClipsFieldsAndSkipsASecondRequest() async {
        let clipped = OnDeviceNoteMap.note(
            trackStory: "  \(String(repeating: "a", count: 601))  ",
            albumContext: " Side two. ",
            funFact: "",
            genre: "  ",
            isWellKnown: false
        )
        #expect(clipped.storyText == String(repeating: "a", count: 600) + "…")
        #expect(clipped.albumText == "Side two.")
        #expect(clipped.factText == "")
        #expect(clipped.genreText == "")
        #expect(!(clipped.wellKnown))
        #expect(OnDeviceNoteMap.note(trackStory: String(repeating: "b", count: 600), albumContext: "", funFact: "", genre: "Rock", isWellKnown: true).genreText == "Rock")
        #expect(OnDeviceNoteCopy.instructions.contains("isWellKnown"))
        #expect(OnDeviceNoteCopy.instructions.contains("Do not invent"))
        #expect(OnDeviceNoteCopy.instructions.contains("could not create details"))
        #expect(OnDeviceNoteCopy.instructions.contains("not that the track lacks published history"))
        #expect(!(OnDeviceNoteCopy.instructions.contains("Not enough published history")))
        let track = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        let prompts = OnDevicePromptBox()
        let blankArtist = await OnDeviceNoteClient.load(
            query: MusicInsightQuery.Request(artist: " ", title: "Hello"),
            cache: TrackNoteCache()
        ) { prompt in
            await prompts.add(prompt)
            return nil
        }
        #expect(blankArtist.note == nil)
        let blankTitle = await OnDeviceNoteClient.load(
            query: MusicInsightQuery.Request(artist: "Adele", title: " "),
            cache: TrackNoteCache()
        ) { prompt in
            await prompts.add(prompt)
            return nil
        }
        #expect(blankTitle.note == nil)
        let remaster = MusicInsightQuery.Request(
            artist: "a-ha",
            title: "Take On Me (2015 Remastered Version)",
            album: "Hunting High and Low (2015 Remaster)"
        )
        let remasterPrompts = OnDevicePromptBox()
        let remasterLoad = await OnDeviceNoteClient.load(query: remaster, cache: TrackNoteCache()) { prompt in
            await remasterPrompts.add(prompt)
            return TrackNote.make(trackStory: "A synth-pop hit.", albumContext: "", funFact: "", genre: "Pop", isWellKnown: true)
        }
        #expect(remasterLoad.note?.storyText == "A synth-pop hit.")
        let remasterSeen = await remasterPrompts.prompts
        #expect(remasterSeen == [
            TrackNote.prompt(artist: "a-ha", title: "Take On Me", album: "Hunting High and Low"),
        ])
        #expect(!(remasterSeen[0].contains("Remastered")))
        #expect(!(remasterSeen[0].contains("2015 Remaster")))
        #expect(remaster.title == "Take On Me (2015 Remastered Version)")
        #expect(remaster.album == "Hunting High and Low (2015 Remaster)")
        #expect(remaster.lookupAlbum == "Hunting High and Low")
        let missed = await OnDeviceNoteClient.load(query: track, cache: TrackNoteCache()) { prompt in
            await prompts.add(prompt)
            return nil
        }
        #expect(missed.note == nil)
        #expect(!(missed.stored))
        let loaded = await OnDeviceNoteClient.load(query: track, cache: TrackNoteCache()) { prompt in
            await prompts.add(prompt)
            return TrackNote.make(trackStory: "A ballad.", albumContext: "", funFact: "", genre: "Pop", isWellKnown: true)
        }
        #expect(loaded.note?.storyText == "A ballad.")
        #expect(loaded.stored)
        #expect(loaded.cache.get(MusicInsightQuery.cacheKey(track))?.genreText == "Pop")
        let again = await OnDeviceNoteClient.load(query: track, cache: loaded.cache) { prompt in
            await prompts.add(prompt)
            return nil
        }
        #expect(again.note?.storyText == "A ballad.")
        #expect(!(again.stored))
        let seen = await prompts.prompts
        let prompt = TrackNote.prompt(artist: "Adele", title: "Hello", album: "25")
        #expect(seen == [prompt, prompt])
        let live = OnDeviceNoteModel.availability()
        #expect(live == .available || live == .unavailable)
    }

    func http(_ text: String) -> MusicInsightHTTP {
        MusicInsightHTTP(status: 200, body: Data(text.utf8))
    }
}

extension MusicInsightTests {
    @Test func trackNoteFollowSkipsARepeatAndAMiss() {
        let track = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        let other = MusicInsightQuery.Request(artist: "Adele", title: "Skyfall", album: "")
        let known = TrackNote.make(trackStory: "A ballad.", albumContext: "", funFact: "", genre: "", isWellKnown: true)
        let blank = TrackNote.make(trackStory: "", albumContext: "", funFact: "", genre: "", isWellKnown: true)
        let unsure = TrackNote.make(trackStory: "Invented.", albumContext: "", funFact: "", genre: "Pop", isWellKnown: false)

        let cleared = trackNoteFollowStep(state: TrackNoteState(query: track, phase: .loading), query: nil, available: true, cached: known)
        #expect(cleared.0 == TrackNoteState())
        #expect(!(cleared.fetch))

        let start = trackNoteFollowStep(state: TrackNoteState(), query: track, available: true, cached: nil)
        #expect(start.0.phase == .loading)
        #expect(start.fetch)
        let again = trackNoteFollowStep(state: start.0, query: track, available: true, cached: nil)
        #expect(again.0 == start.0)
        #expect(!(again.fetch))

        let cached = trackNoteFollowStep(state: TrackNoteState(), query: track, available: false, cached: known)
        #expect(cached.0.phase == .note("A ballad."))
        #expect(!(cached.fetch))
        let stay = trackNoteFollowStep(state: cached.0, query: track, available: true, cached: unsure)
        #expect(stay.0 == cached.0)
        #expect(!(stay.fetch))

        let skipped = trackNoteFollowStep(state: TrackNoteState(), query: track, available: false, cached: nil)
        #expect(skipped.0.phase == .unavailable)
        #expect(!(skipped.0.missed))
        #expect(!(skipped.fetch))
        let skippedAgain = trackNoteFollowStep(state: skipped.0, query: track, available: false, cached: nil)
        #expect(skippedAgain.0 == skipped.0)
        #expect(!(skippedAgain.fetch))
        // AI can become available mid-track — leave unavailable and start a load.
        let restart = trackNoteFollowStep(state: skipped.0, query: track, available: true, cached: nil)
        #expect(restart.0.phase == .loading)
        #expect(restart.fetch)

        let emptyHit = trackNoteFollowStep(state: TrackNoteState(), query: track, available: true, cached: blank)
        #expect(emptyHit.0.missed)
        #expect(emptyHit.0.phase == .missed)
        #expect(!(emptyHit.fetch))
        let emptyAgain = trackNoteFollowStep(state: emptyHit.0, query: track, available: true, cached: nil)
        #expect(emptyAgain.0 == emptyHit.0)
        #expect(!(emptyAgain.fetch))

        let failed = trackNoteFollowApply(state: start.0, query: track, note: nil)
        #expect(failed.missed)
        #expect(failed.phase == .missed)
        let holdMiss = trackNoteFollowStep(state: failed, query: track, available: true, cached: nil)
        #expect(holdMiss.0 == failed)
        #expect(!(holdMiss.fetch))

        let shown = trackNoteFollowApply(state: start.0, query: track, note: unsure)
        #expect(shown.phase == .note("\(TrackNoteCopy.uncertain)\n\nPop"))
        #expect(!(shown.missed))
        #expect(trackNoteFollowApply(state: shown, query: track, note: known) == shown)
        #expect(trackNoteFollowApply(state: start.0, query: other, note: known) == start.0)
        #expect(trackNoteFollowApply(state: TrackNoteState(query: track), query: track, note: known).phase == .idle)

        let quiet = trackNoteFollowApply(state: start.0, query: track, note: blank)
        #expect(quiet.missed)
        #expect(quiet.phase == .missed)

        let moved = trackNoteFollowStep(state: start.0, query: other, available: true, cached: known)
        #expect(moved.0.phase == .note("A ballad."))
        #expect(moved.0.query == other)
        #expect(!(moved.fetch))
    }

    @Test func trackNoteCacheRoundTripsAndDropsTheOldest() throws {
        var cache = TrackNoteCache()
        #expect(cache.get("missing") == nil)
        let first = TrackNote.make(trackStory: "One", albumContext: "", funFact: "", genre: "", isWellKnown: true)
        let second = TrackNote.make(trackStory: "Invented", albumContext: "", funFact: "", genre: "Pop", isWellKnown: false)
        cache.insert(first, key: "a")
        cache.insert(second, key: "b")
        cache.insert(TrackNote.make(trackStory: "One more", albumContext: "", funFact: "", genre: "", isWellKnown: true), key: "a")
        #expect(cache.order == ["b", "a"])
        #expect(cache.get("a")?.storyText == "One more")
        for index in 0..<TrackNoteCache.cap {
            cache.insert(first, key: "k\(index)")
        }
        #expect(cache.order.count == TrackNoteCache.cap)
        #expect(cache.get("b") == nil)
        #expect(cache.get("a") == nil)
        #expect(cache.order.first == "k0")
        #expect(cache.order.last == "k\(TrackNoteCache.cap - 1)")

        let root = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("quantap-notes-\(UUID().uuidString)", isDirectory: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let url = root.appendingPathComponent("nested").appendingPathComponent(OnDeviceNoteClient.notesFileName)
        #expect(OnDeviceNoteClient.notesFileName == "track-notes.json")
        #expect(OnDeviceNoteClient.readNotes(url) == TrackNoteCache())
        var stored = TrackNoteCache()
        stored.insert(second, key: "the weeknd|echoes|")
        stored.insert(first, key: "adele|hello|25")
        OnDeviceNoteClient.writeNotes(stored, to: url)
        #expect(OnDeviceNoteClient.readNotes(url) == stored)
        #expect(OnDeviceNoteClient.readNotes(url) == stored, "stat-keyed in-memory cache returns identical notes")
        try FileManager.default.removeItem(at: url)
        #expect(OnDeviceNoteClient.readNotes(url) == TrackNoteCache(), "missing file invalidates cached entry")
        OnDeviceNoteClient.writeNotes(stored, to: url)
        #expect(OnDeviceNoteClient.readNotes(url) == stored)
        try Data("not json".utf8).write(to: url)
        #expect(OnDeviceNoteClient.readNotes(url) == TrackNoteCache())
        try Data("[]".utf8).write(to: url)
        #expect(OnDeviceNoteClient.readNotes(url) == TrackNoteCache())
        let mixed = """
        {"order":[1,"adele|hello|25"],"notes":{"adele|hello|25":{"trackStory":1,"albumContext":"","funFact":"","genre":"","isWellKnown":true},"extra":{"trackStory":"Kept","albumContext":"","funFact":"","genre":"","isWellKnown":false},"zzz":{"trackStory":"","albumContext":"","funFact":"","genre":"","isWellKnown":1}}}
        """
        try Data(mixed.utf8).write(to: url)
        let read = OnDeviceNoteClient.readNotes(url)
        #expect(read.order == ["extra"])
        #expect(read.get("extra")?.wellKnown == false)
        #expect(read.get("extra")?.storyText == "Kept")
        #expect(read.get("adele|hello|25") == nil)
        #expect(read.get("zzz") == nil)
    }

    @Test func windowIdentityLeavesTheTrackWindowOutOfTheQuitCount() {
        #expect(!(MusicInsightWindow.isDashboard(title: "Quantap", identifier: MusicInsightWindow.id)))
        #expect(MusicInsightWindow.isDashboard(title: MusicInsightWindow.title, identifier: "dashboard"))
        #expect(MusicInsightWindow.isDashboard(title: "Quantap", identifier: nil))
        #expect(!(MusicInsightWindow.isDashboard(title: MusicInsightWindow.title, identifier: nil)))
        #expect(!(MusicInsightWindow.isDashboard(title: "Story", identifier: nil)))
        #expect(!(MusicInsightWindow.isDashboard(title: "", identifier: nil)))
        #expect(!(MusicInsightWindow.isDashboard(title: QuantapSetupWindow.title, identifier: QuantapSetupWindow.id)), "Setup window must not keep the app alive after the dashboard closes")
        #expect(!(MusicInsightWindow.isDashboard(title: QuantapSetupWindow.title, identifier: nil)))
        #expect(MusicInsightWindow.title == "Notes")
        #expect(MusicInsightWindow.title != "Story")
        #expect(MusicInsightWindow.id == "track-insight")
        #expect(QuantapSetupWindow.id == "quantap-setup")
        #expect(MusicInsightWindow.openHint == "Open track notes")
        #expect(MusicInsightWindow.artHoverTitle == MusicInsightWindow.title)
        #expect(!(MusicInsightWindow.openHint.localizedCaseInsensitiveContains("Story")))
        #expect(!(MusicInsightWindow.artHoverTitle.localizedCaseInsensitiveContains("Story")))
    }

    @Test func storyAlbumChromeLocksHeroStripAndFallbackImages() throws {
        #expect(TrackInsightAlbumChrome.sectionTitle == "Artwork")
        #expect(TrackInsightAlbumChrome.heroSide == 380)
        #expect(TrackInsightAlbumChrome.thumbSide == 76)
        #expect(TrackInsightAlbumChrome.thumbSideMax == 240)
        #expect(TrackInsightAlbumChrome.stripSpacing == 10)
        #expect(TrackInsightAlbumChrome.thumbSideMax > TrackInsightAlbumChrome.thumbSide)
        #expect(TrackInsightAlbumChrome.heroCornerRadius == 12)
        #expect(TrackInsightAlbumChrome.thumbCornerRadius == 6)
        #expect(!(TrackInsightAlbumChrome.idleCopy.isEmpty))
        #expect(!(TrackInsightAlbumChrome.unavailableCopy.isEmpty))
        #expect(!(TrackInsightAlbumChrome.loadingCopy.isEmpty))
        #expect(!(TrackInsightAlbumChrome.emptyArtworkCopy.isEmpty))
        #expect(!(TrackInsightAlbumChrome.imageLoadFailedCopy.isEmpty))
        #expect(TrackInsightAlbumChrome.imageLoadFailedCopy == "Could not load this image.")
        #expect(TrackInsightAlbumChrome.stripAccessibility == "Album artwork")
        let cover = try MusicInsightImage(
            url: #require(URL(string: "https://example.com/c.jpg")),
            role: .cover,
            source: .itunes
        )
        let fanart = try MusicInsightImage(
            url: #require(URL(string: "https://example.com/f.jpg")),
            role: .fanart,
            source: .audioDB
        )
        #expect(TrackInsightAlbumChrome.caption(for: cover) == "Cover · Apple Music catalog")
        #expect(TrackInsightAlbumChrome.caption(for: fanart) == "Fanart · TheAudioDB")
        #expect(TrackInsightAlbumChrome.sourceHover(for: cover) == TrackInsightAlbumChrome.caption(for: cover))
        #expect(TrackInsightAlbumChrome.sourceHover(for: fanart) == TrackInsightAlbumChrome.caption(for: fanart))
        let insight = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: cover.url, fanartURL: fanart.url, images: [cover, fanart], sources: [.itunes]
        )
        #expect(TrackInsightAlbumChrome.images(for: insight).count == 2)
        #expect(TrackInsightAlbumChrome.initialSelection(in: [fanart, cover]) == cover.url)
        #expect(TrackInsightAlbumChrome.initialSelection(in: [fanart]) == fanart.url)
        let coverOnly = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: cover.url, fanartURL: nil, images: [], sources: [.itunes]
        )
        #expect(TrackInsightAlbumChrome.images(for: coverOnly).map(\MusicInsightImage.url) == [cover.url])
        let empty = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: nil, fanartURL: nil, images: [], sources: []
        )
        #expect(TrackInsightAlbumChrome.images(for: empty).isEmpty)
        #expect(TrackInsightAlbumChrome.initialSelection(in: []) == nil)
    }

    @Test func storyAlbumStripLayoutSpansCardForOneTwoThreeAndMany() {
        let card: CGFloat = 720
        let minSide = TrackInsightAlbumChrome.thumbSide
        let maxSide = TrackInsightAlbumChrome.thumbSideMax
        let gapMin = TrackInsightAlbumChrome.stripSpacing

        let empty = TrackInsightAlbumChrome.stripLayout(count: 0, cardWidth: card)
        #expect(empty.thumbSide == minSide)
        #expect(empty.spacing == gapMin)
        #expect(!(empty.scrolls))
        #expect(TrackInsightAlbumChrome.stripContentWidth(count: 0, layout: empty) == 0)
        #expect(!(TrackInsightAlbumChrome.stripSpansCard(count: 0, cardWidth: card)))
        let zeroWidth = TrackInsightAlbumChrome.stripLayout(count: 2, cardWidth: 0)
        #expect(!(zeroWidth.scrolls))
        #expect(zeroWidth.thumbSide == minSide)

        let one = TrackInsightAlbumChrome.stripLayout(count: 1, cardWidth: card)
        #expect(!(one.scrolls))
        #expect(one.thumbSide == maxSide)
        #expect(one.leadingInset == one.trailingInset)
        #expect(one.leadingInset > 0)
        #expect(abs((TrackInsightAlbumChrome.stripContentWidth(count: 1, layout: one)) - card) <= 0.001)
        #expect(TrackInsightAlbumChrome.stripSpansCard(count: 1, cardWidth: card))

        let two = TrackInsightAlbumChrome.stripLayout(count: 2, cardWidth: card)
        #expect(!(two.scrolls))
        #expect(two.thumbSide >= minSide)
        #expect(two.thumbSide <= maxSide)
        #expect(two.leadingInset == 0)
        #expect(two.trailingInset == 0)
        #expect(abs((TrackInsightAlbumChrome.stripContentWidth(count: 2, layout: two)) - card) <= 0.001)
        #expect(TrackInsightAlbumChrome.stripSpansCard(count: 2, cardWidth: card))
        #expect(two.thumbSide == maxSide)
        #expect(abs((two.spacing) - (card - 2 * maxSide)) <= 0.001)
        #expect(two.spacing > gapMin)

        let three = TrackInsightAlbumChrome.stripLayout(count: 3, cardWidth: card)
        #expect(!(three.scrolls))
        #expect(abs((TrackInsightAlbumChrome.stripContentWidth(count: 3, layout: three)) - card) <= 0.001)
        #expect(TrackInsightAlbumChrome.stripSpansCard(count: 3, cardWidth: card))
        #expect(abs((three.thumbSide) - ((card - 2 * gapMin) / 3)) <= 0.001)
        #expect(abs((three.spacing) - gapMin) <= 0.001)
        #expect(three.thumbSide < maxSide)

        let midCard: CGFloat = 200
        let mid = TrackInsightAlbumChrome.stripLayout(count: 2, cardWidth: midCard)
        #expect(!(mid.scrolls))
        #expect(abs((mid.spacing) - gapMin) <= 0.001)
        #expect(abs((mid.thumbSide) - ((midCard - gapMin) / 2)) <= 0.001)
        #expect(mid.thumbSide > minSide)
        #expect(mid.thumbSide < maxSide)
        #expect(TrackInsightAlbumChrome.stripSpansCard(count: 2, cardWidth: midCard))

        let overflowCount = 20
        let many = TrackInsightAlbumChrome.stripLayout(count: overflowCount, cardWidth: card)
        #expect(many.scrolls)
        #expect(many.thumbSide == minSide)
        #expect(many.spacing == gapMin)
        #expect(many.leadingInset == 0)
        #expect(many.trailingInset == 0)
        #expect(!(TrackInsightAlbumChrome.stripSpansCard(count: overflowCount, cardWidth: card)))
        let minRow = CGFloat(overflowCount) * minSide + CGFloat(overflowCount - 1) * gapMin
        #expect(minRow > card)
        #expect(abs((TrackInsightAlbumChrome.stripContentWidth(count: overflowCount, layout: many)) - minRow) <= 0.001)

        let exactCount = 3
        let exactWidth = CGFloat(exactCount) * minSide + CGFloat(exactCount - 1) * gapMin
        let exact = TrackInsightAlbumChrome.stripLayout(count: exactCount, cardWidth: exactWidth)
        #expect(!(exact.scrolls))
        #expect(abs((exact.thumbSide) - minSide) <= 0.001)
        #expect(abs((exact.spacing) - gapMin) <= 0.001)
        #expect(TrackInsightAlbumChrome.stripSpansCard(count: exactCount, cardWidth: exactWidth))
        let justUnder = TrackInsightAlbumChrome.stripLayout(count: exactCount, cardWidth: exactWidth - 0.5)
        #expect(justUnder.scrolls)
    }

    @Test func storyAlbumStripLayoutUsesPostDedupeCount() throws {
        let small = try #require(URL(string: "https://is1-ssl.mzstatic.com/image/thumb/Music/100x100bb.jpg"))
        let large = try #require(URL(string: "https://is1-ssl.mzstatic.com/image/thumb/Music/1000x1000bb.jpg"))
        let back = try #require(URL(string: "https://coverartarchive.org/release/1/back-500.jpg"))
        let fan = try #require(URL(string: "https://example.com/fanart.jpg"))
        let raw: [MusicInsightImage] = [
            MusicInsightImage(url: small, role: .cover, source: .itunes),
            MusicInsightImage(url: large, role: .cover, source: .itunes),
            MusicInsightImage(url: back, role: .back, source: .musicBrainz),
            MusicInsightImage(url: fan, role: .fanart, source: .audioDB),
        ]
        let insight = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: large, fanartURL: fan, images: raw, sources: [.itunes]
        )
        let frames = TrackInsightAlbumChrome.images(for: insight)
        #expect(raw.count == 4)
        #expect(frames.count == 3, "Apple 100/1000 collapse; back + fanart stay")
        #expect(MusicInsightArtwork.dedupeKeepingBest(raw).count == frames.count)
        let card: CGFloat = 720
        let layout = TrackInsightAlbumChrome.stripLayout(count: frames.count, cardWidth: card)
        #expect(!(layout.scrolls))
        #expect(TrackInsightAlbumChrome.stripSpansCard(count: frames.count, cardWidth: card))
        let rawLayout = TrackInsightAlbumChrome.stripLayout(count: raw.count, cardWidth: card)
        #expect(layout.thumbSide != rawLayout.thumbSide)
        #expect(layout.thumbSide > rawLayout.thumbSide)
        #expect(abs((TrackInsightAlbumChrome.stripContentWidth(count: frames.count, layout: layout)) - card) <= 0.001)

        let dupesOnly = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: large, fanartURL: nil,
            images: [
                MusicInsightImage(url: small, role: .cover, source: .itunes),
                MusicInsightImage(url: large, role: .cover, source: .itunes),
            ],
            sources: [.itunes]
        )
        let one = TrackInsightAlbumChrome.images(for: dupesOnly)
        #expect(one.count == 1)
        let oneLayout = TrackInsightAlbumChrome.stripLayout(count: one.count, cardWidth: card)
        #expect(oneLayout.thumbSide == TrackInsightAlbumChrome.thumbSideMax)
        #expect(oneLayout.leadingInset > 0)
        #expect(TrackInsightAlbumChrome.stripSpansCard(count: 1, cardWidth: card))
    }
}
