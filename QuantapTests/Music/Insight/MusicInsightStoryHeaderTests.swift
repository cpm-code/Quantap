@testable import Quantap
import XCTest

extension MusicInsightTests {
    func testStoryHeaderChromeLabelsEveryUnderArtistRole() {
        XCTAssertEqual(
            TrackInsightHeaderChrome.Role.allCases.map(\.rawValue),
            ["version", "album", "release", "position", "styleMood"]
        )
        XCTAssertEqual(TrackInsightHeaderChrome.labelWidth, 56)
        for role in TrackInsightHeaderChrome.Role.allCases {
            XCTAssertFalse(role.label.isEmpty, "\(role)")
            XCTAssertFalse(role.help.isEmpty, "\(role)")
            XCTAssertEqual(TrackInsightHeaderChrome.Role(rawValue: role.rawValue), role)
        }
        XCTAssertEqual(TrackInsightHeaderChrome.Role.version.label, "Version")
        XCTAssertEqual(TrackInsightHeaderChrome.Role.album.label, "Album")
        XCTAssertEqual(TrackInsightHeaderChrome.Role.release.label, "Release")
        XCTAssertEqual(TrackInsightHeaderChrome.Role.position.label, "Track")
        XCTAssertEqual(TrackInsightHeaderChrome.Role.styleMood.label, "Style")
        XCTAssertTrue(TrackInsightHeaderChrome.Role.version.help.contains("MusicBrainz"))
        XCTAssertTrue(TrackInsightHeaderChrome.Role.release.help.contains("year"))
        XCTAssertTrue(TrackInsightHeaderChrome.Role.release.help.contains("not sample rate"))
        XCTAssertTrue(TrackInsightHeaderChrome.Role.release.help.contains("playlist"))

        let blank = MusicInsight(
            artist: "A", title: "B", album: "  ", year: "", label: "", genre: "",
            style: " ", mood: "", position: "", biography: "", albumNotes: "",
            disambiguation: "\t", sources: []
        )
        XCTAssertTrue(TrackInsightHeaderChrome.lines(for: blank).isEmpty)
        for role in TrackInsightHeaderChrome.Role.allCases {
            XCTAssertEqual(TrackInsightHeaderChrome.text(for: role, insight: blank), "", "\(role)")
        }

        let full = MusicInsight(
            artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy",
            year: "2012", label: "XO", genre: "R&B/Soul",
            style: "Urban", mood: "Night", position: "7 of 30",
            biography: "", albumNotes: "",
            disambiguation: "2011 mixtape", sources: [.musicBrainz]
        )
        XCTAssertEqual(TrackInsightHeaderChrome.text(for: .version, insight: full), "2011 mixtape")
        XCTAssertEqual(TrackInsightHeaderChrome.text(for: .album, insight: full), "Trilogy")
        XCTAssertEqual(TrackInsightHeaderChrome.text(for: .release, insight: full), "2012 · XO · R&B/Soul")
        XCTAssertEqual(TrackInsightHeaderChrome.text(for: .position, insight: full), "7 of 30")
        XCTAssertEqual(TrackInsightHeaderChrome.text(for: .styleMood, insight: full), "Urban · Night")
        XCTAssertEqual(
            TrackInsightHeaderChrome.lines(for: full).map { ($0.role, $0.text) }.map { "\($0.0.rawValue)=\($0.1)" },
            [
                "version=2011 mixtape",
                "album=Trilogy",
                "release=2012 · XO · R&B/Soul",
                "position=7 of 30",
                "styleMood=Urban · Night",
            ]
        )

        let styleOnly = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "Jazz", mood: "  ", position: "", biography: "", albumNotes: "",
            sources: []
        )
        XCTAssertEqual(TrackInsightHeaderChrome.lines(for: styleOnly), [TrackInsightHeaderChrome.Line(role: .styleMood, text: "Jazz")])
        let moodOnly = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "", mood: "Dark", position: "", biography: "", albumNotes: "",
            sources: []
        )
        XCTAssertEqual(TrackInsightHeaderChrome.lines(for: moodOnly), [TrackInsightHeaderChrome.Line(role: .styleMood, text: "Dark")])
        let yearOnly = MusicInsight(
            artist: "A", title: "B", album: "", year: "1969", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            sources: []
        )
        XCTAssertEqual(TrackInsightHeaderChrome.lines(for: yearOnly), [TrackInsightHeaderChrome.Line(role: .release, text: "1969")])
        let albumOnly = MusicInsight(
            artist: "A", title: "B", album: "Abbey Road", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            sources: []
        )
        XCTAssertEqual(TrackInsightHeaderChrome.lines(for: albumOnly).map(\.role), [.album])
    }

    func testStoryAlbumHeroFitFillLocksLayoutHelpers() {
        XCTAssertEqual(TrackInsightAlbumChrome.HeroContentMode.allCases.map(\.rawValue), ["fit", "fill"])
        XCTAssertEqual(TrackInsightAlbumChrome.HeroBandFill.allCases.map(\.rawValue), ["blurredCover", "flatVoid"])
        XCTAssertEqual(TrackInsightAlbumChrome.heroContentMode, .fit)
        XCTAssertEqual(TrackInsightAlbumChrome.heroBandFill, .blurredCover)
        XCTAssertTrue(TrackInsightAlbumChrome.heroUsesAspectFit)
        XCTAssertTrue(TrackInsightAlbumChrome.heroUsesBlurredBandFill)
        XCTAssertTrue(TrackInsightAlbumChrome.heroForbidsHardCrop)
        XCTAssertTrue(TrackInsightAlbumChrome.heroForbidsFlatVoid)
        XCTAssertGreaterThan(TrackInsightAlbumChrome.heroFillBlur, 0)
        XCTAssertEqual(TrackInsightAlbumChrome.heroFillBlur, 36)
        XCTAssertGreaterThan(TrackInsightAlbumChrome.heroFillScale, 1)
        XCTAssertEqual(TrackInsightAlbumChrome.heroFillScale, 1.55)
        XCTAssertGreaterThan(TrackInsightAlbumChrome.heroFillOpacity, 0)
        XCTAssertLessThanOrEqual(TrackInsightAlbumChrome.heroFillOpacity, 1)
        XCTAssertEqual(TrackInsightAlbumChrome.heroFillOpacity, 0.72)
        XCTAssertGreaterThan(TrackInsightAlbumChrome.heroFillSaturation, 0)
        XCTAssertLessThanOrEqual(TrackInsightAlbumChrome.heroFillSaturation, 1)
        XCTAssertEqual(TrackInsightAlbumChrome.heroFillSaturation, 0.78)
        XCTAssertGreaterThanOrEqual(TrackInsightAlbumChrome.heroFillDimOpacity, 0)
        XCTAssertLessThan(TrackInsightAlbumChrome.heroFillDimOpacity, 0.5)
        XCTAssertEqual(TrackInsightAlbumChrome.heroFillDimOpacity, 0.12)
        XCTAssertEqual(TrackInsightAlbumChrome.heroZoomMin, 1)
        XCTAssertEqual(TrackInsightAlbumChrome.heroZoomMax, 4)
        XCTAssertFalse(TrackInsightAlbumChrome.heroZoomHint.isEmpty)
        XCTAssertTrue(TrackInsightAlbumChrome.heroZoomHint.localizedCaseInsensitiveContains("drag"))
        XCTAssertEqual(TrackInsightAlbumChrome.clampedHeroZoom(0.5), 1)
        XCTAssertEqual(TrackInsightAlbumChrome.clampedHeroZoom(8), 4)
        XCTAssertEqual(TrackInsightAlbumChrome.clampedHeroZoom(2), 2)
        let zeroPan = TrackInsightAlbumChrome.clampedHeroPan(CGSize(width: 100, height: 100), zoom: 1)
        XCTAssertEqual(zeroPan.width, 0)
        XCTAssertEqual(zeroPan.height, 0)
        let pan = TrackInsightAlbumChrome.clampedHeroPan(CGSize(width: 10_000, height: -10_000), zoom: 2)
        let maxTravel = TrackInsightAlbumChrome.heroSide * (2 - 1) / 2
        XCTAssertEqual(pan.width, maxTravel)
        XCTAssertEqual(pan.height, -maxTravel)
        for mode in TrackInsightAlbumChrome.HeroContentMode.allCases {
            switch mode {
            case .fit:
                XCTAssertEqual(mode.rawValue, "fit")
            case .fill:
                XCTAssertEqual(mode.rawValue, "fill")
            }
        }
        for fill in TrackInsightAlbumChrome.HeroBandFill.allCases {
            switch fill {
            case .blurredCover:
                XCTAssertEqual(fill.rawValue, "blurredCover")
            case .flatVoid:
                XCTAssertEqual(fill.rawValue, "flatVoid")
            }
        }
    }

    func testStoryAlbumHeroFittedRectNeverCropsAnyAspect() {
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
            XCTAssertTrue(TrackInsightAlbumChrome.heroFitsWithoutCrop(imageSize: imageSize, canvas: canvas), "crop for \(imageSize)")
            let fitted = TrackInsightAlbumChrome.heroFittedRect(imageSize: imageSize, canvas: canvas)
            XCTAssertLessThanOrEqual(fitted.width, canvas.width + 0.001)
            XCTAssertLessThanOrEqual(fitted.height, canvas.height + 0.001)
            // At least one axis must touch the canvas (true aspect-fit).
            let touchesWidth = abs(fitted.width - canvas.width) < 0.001
            let touchesHeight = abs(fitted.height - canvas.height) < 0.001
            XCTAssertTrue(touchesWidth || touchesHeight, "fit must touch an edge for \(imageSize)")
            // Aspect preserved.
            XCTAssertEqual(fitted.width / imageSize.width, fitted.height / imageSize.height, accuracy: 0.0001)
        }
        XCTAssertEqual(TrackInsightAlbumChrome.heroFittedRect(imageSize: .zero, canvas: canvas), .zero)
        XCTAssertFalse(TrackInsightAlbumChrome.heroFitsWithoutCrop(imageSize: .zero, canvas: canvas))
        XCTAssertFalse(TrackInsightAlbumChrome.heroFitsWithoutCrop(imageSize: CGSize(width: 100, height: 100), canvas: .zero))
        // Square in 720×380 → 380×380 centered (pillarbox).
        let square = TrackInsightAlbumChrome.heroFittedRect(imageSize: CGSize(width: 1_000, height: 1_000), canvas: canvas)
        XCTAssertEqual(square.width, 380, accuracy: 0.001)
        XCTAssertEqual(square.height, 380, accuracy: 0.001)
        XCTAssertEqual(square.origin.x, (720 - 380) / 2, accuracy: 0.001)
        XCTAssertEqual(square.origin.y, 0, accuracy: 0.001)
        // 16:9 in 720×380 (canvas wider than 16:9) → height-limited, side bands.
        let wide = TrackInsightAlbumChrome.heroFittedRect(imageSize: CGSize(width: 1_920, height: 1_080), canvas: canvas)
        let wideScale = min(720.0 / 1_920.0, 380.0 / 1_080.0)
        XCTAssertEqual(wide.width, 1_920 * wideScale, accuracy: 0.001)
        XCTAssertEqual(wide.height, 380, accuracy: 0.001)
        XCTAssertEqual(wide.origin.y, 0, accuracy: 0.001)
        XCTAssertGreaterThan(wide.origin.x, 0)
        // Ultra-wide (10:1) in 720×380 → width-limited, letterbox top/bottom.
        let ultra = TrackInsightAlbumChrome.heroFittedRect(imageSize: CGSize(width: 3_000, height: 300), canvas: canvas)
        XCTAssertEqual(ultra.width, 720, accuracy: 0.001)
        XCTAssertEqual(ultra.height, 720 * 300 / 3_000, accuracy: 0.001)
        XCTAssertEqual(ultra.origin.x, 0, accuracy: 0.001)
        XCTAssertGreaterThan(ultra.origin.y, 0)
    }

    func testOnDeviceNoteClipsFieldsAndSkipsASecondRequest() async {
        let clipped = OnDeviceNoteMap.note(
            trackStory: "  \(String(repeating: "a", count: 601))  ",
            albumContext: " Side two. ",
            funFact: "",
            genre: "  ",
            isWellKnown: false
        )
        XCTAssertEqual(clipped.storyText, String(repeating: "a", count: 600) + "…")
        XCTAssertEqual(clipped.albumText, "Side two.")
        XCTAssertEqual(clipped.factText, "")
        XCTAssertEqual(clipped.genreText, "")
        XCTAssertFalse(clipped.wellKnown)
        XCTAssertEqual(
            OnDeviceNoteMap.note(trackStory: String(repeating: "b", count: 600), albumContext: "", funFact: "", genre: "Rock", isWellKnown: true).genreText,
            "Rock"
        )
        XCTAssertTrue(OnDeviceNoteCopy.instructions.contains("isWellKnown"))
        XCTAssertTrue(OnDeviceNoteCopy.instructions.contains("Do not invent"))
        XCTAssertTrue(OnDeviceNoteCopy.instructions.contains("could not create details"))
        XCTAssertTrue(OnDeviceNoteCopy.instructions.contains("not that the track lacks published history"))
        XCTAssertFalse(OnDeviceNoteCopy.instructions.contains("Not enough published history"))
        let track = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        let prompts = OnDevicePromptBox()
        let blankArtist = await OnDeviceNoteClient.load(
            query: MusicInsightQuery.Request(artist: " ", title: "Hello"),
            cache: TrackNoteCache()
        ) { prompt in
            await prompts.add(prompt)
            return nil
        }
        XCTAssertNil(blankArtist.note)
        let blankTitle = await OnDeviceNoteClient.load(
            query: MusicInsightQuery.Request(artist: "Adele", title: " "),
            cache: TrackNoteCache()
        ) { prompt in
            await prompts.add(prompt)
            return nil
        }
        XCTAssertNil(blankTitle.note)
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
        XCTAssertEqual(remasterLoad.note?.storyText, "A synth-pop hit.")
        let remasterSeen = await remasterPrompts.prompts
        XCTAssertEqual(remasterSeen, [
            TrackNote.prompt(artist: "a-ha", title: "Take On Me", album: "Hunting High and Low"),
        ])
        XCTAssertFalse(remasterSeen[0].contains("Remastered"))
        XCTAssertFalse(remasterSeen[0].contains("2015 Remaster"))
        XCTAssertEqual(remaster.title, "Take On Me (2015 Remastered Version)")
        XCTAssertEqual(remaster.album, "Hunting High and Low (2015 Remaster)")
        XCTAssertEqual(remaster.lookupAlbum, "Hunting High and Low")
        let missed = await OnDeviceNoteClient.load(query: track, cache: TrackNoteCache()) { prompt in
            await prompts.add(prompt)
            return nil
        }
        XCTAssertNil(missed.note)
        XCTAssertFalse(missed.stored)
        let loaded = await OnDeviceNoteClient.load(query: track, cache: TrackNoteCache()) { prompt in
            await prompts.add(prompt)
            return TrackNote.make(trackStory: "A ballad.", albumContext: "", funFact: "", genre: "Pop", isWellKnown: true)
        }
        XCTAssertEqual(loaded.note?.storyText, "A ballad.")
        XCTAssertTrue(loaded.stored)
        XCTAssertEqual(loaded.cache.get(MusicInsightQuery.cacheKey(track))?.genreText, "Pop")
        let again = await OnDeviceNoteClient.load(query: track, cache: loaded.cache) { prompt in
            await prompts.add(prompt)
            return nil
        }
        XCTAssertEqual(again.note?.storyText, "A ballad.")
        XCTAssertFalse(again.stored)
        let seen = await prompts.prompts
        let prompt = TrackNote.prompt(artist: "Adele", title: "Hello", album: "25")
        XCTAssertEqual(seen, [prompt, prompt])
        let live = OnDeviceNoteModel.availability()
        XCTAssertTrue(live == .available || live == .unavailable)
    }

    func http(_ text: String) -> MusicInsightHTTP {
        MusicInsightHTTP(status: 200, body: Data(text.utf8))
    }
}

extension MusicInsightTests {
    func testTrackNoteFollowSkipsARepeatAndAMiss() {
        let track = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        let other = MusicInsightQuery.Request(artist: "Adele", title: "Skyfall", album: "")
        let known = TrackNote.make(trackStory: "A ballad.", albumContext: "", funFact: "", genre: "", isWellKnown: true)
        let blank = TrackNote.make(trackStory: "", albumContext: "", funFact: "", genre: "", isWellKnown: true)
        let unsure = TrackNote.make(trackStory: "Invented.", albumContext: "", funFact: "", genre: "Pop", isWellKnown: false)

        let cleared = trackNoteFollowStep(state: TrackNoteState(query: track, phase: .loading), query: nil, available: true, cached: known)
        XCTAssertEqual(cleared.0, TrackNoteState())
        XCTAssertFalse(cleared.fetch)

        let start = trackNoteFollowStep(state: TrackNoteState(), query: track, available: true, cached: nil)
        XCTAssertEqual(start.0.phase, .loading)
        XCTAssertTrue(start.fetch)
        let again = trackNoteFollowStep(state: start.0, query: track, available: true, cached: nil)
        XCTAssertEqual(again.0, start.0)
        XCTAssertFalse(again.fetch)

        let cached = trackNoteFollowStep(state: TrackNoteState(), query: track, available: false, cached: known)
        XCTAssertEqual(cached.0.phase, .note("A ballad."))
        XCTAssertFalse(cached.fetch)
        let stay = trackNoteFollowStep(state: cached.0, query: track, available: true, cached: unsure)
        XCTAssertEqual(stay.0, cached.0)
        XCTAssertFalse(stay.fetch)

        let skipped = trackNoteFollowStep(state: TrackNoteState(), query: track, available: false, cached: nil)
        XCTAssertEqual(skipped.0.phase, .unavailable)
        XCTAssertFalse(skipped.0.missed)
        XCTAssertFalse(skipped.fetch)
        let skippedAgain = trackNoteFollowStep(state: skipped.0, query: track, available: false, cached: nil)
        XCTAssertEqual(skippedAgain.0, skipped.0)
        XCTAssertFalse(skippedAgain.fetch)
        // AI can become available mid-track — leave unavailable and start a load.
        let restart = trackNoteFollowStep(state: skipped.0, query: track, available: true, cached: nil)
        XCTAssertEqual(restart.0.phase, .loading)
        XCTAssertTrue(restart.fetch)

        let emptyHit = trackNoteFollowStep(state: TrackNoteState(), query: track, available: true, cached: blank)
        XCTAssertTrue(emptyHit.0.missed)
        XCTAssertEqual(emptyHit.0.phase, .missed)
        XCTAssertFalse(emptyHit.fetch)
        let emptyAgain = trackNoteFollowStep(state: emptyHit.0, query: track, available: true, cached: nil)
        XCTAssertEqual(emptyAgain.0, emptyHit.0)
        XCTAssertFalse(emptyAgain.fetch)

        let failed = trackNoteFollowApply(state: start.0, query: track, note: nil)
        XCTAssertTrue(failed.missed)
        XCTAssertEqual(failed.phase, .missed)
        let holdMiss = trackNoteFollowStep(state: failed, query: track, available: true, cached: nil)
        XCTAssertEqual(holdMiss.0, failed)
        XCTAssertFalse(holdMiss.fetch)

        let shown = trackNoteFollowApply(state: start.0, query: track, note: unsure)
        XCTAssertEqual(shown.phase, .note("\(TrackNoteCopy.uncertain)\n\nPop"))
        XCTAssertFalse(shown.missed)
        XCTAssertEqual(trackNoteFollowApply(state: shown, query: track, note: known), shown)
        XCTAssertEqual(trackNoteFollowApply(state: start.0, query: other, note: known), start.0)
        XCTAssertEqual(trackNoteFollowApply(state: TrackNoteState(query: track), query: track, note: known).phase, .idle)

        let quiet = trackNoteFollowApply(state: start.0, query: track, note: blank)
        XCTAssertTrue(quiet.missed)
        XCTAssertEqual(quiet.phase, .missed)

        let moved = trackNoteFollowStep(state: start.0, query: other, available: true, cached: known)
        XCTAssertEqual(moved.0.phase, .note("A ballad."))
        XCTAssertEqual(moved.0.query, other)
        XCTAssertFalse(moved.fetch)
    }

    func testTrackNoteCacheRoundTripsAndDropsTheOldest() throws {
        var cache = TrackNoteCache()
        XCTAssertNil(cache.get("missing"))
        let first = TrackNote.make(trackStory: "One", albumContext: "", funFact: "", genre: "", isWellKnown: true)
        let second = TrackNote.make(trackStory: "Invented", albumContext: "", funFact: "", genre: "Pop", isWellKnown: false)
        cache.insert(first, key: "a")
        cache.insert(second, key: "b")
        cache.insert(TrackNote.make(trackStory: "One more", albumContext: "", funFact: "", genre: "", isWellKnown: true), key: "a")
        XCTAssertEqual(cache.order, ["b", "a"])
        XCTAssertEqual(cache.get("a")?.storyText, "One more")
        for index in 0..<TrackNoteCache.cap {
            cache.insert(first, key: "k\(index)")
        }
        XCTAssertEqual(cache.order.count, TrackNoteCache.cap)
        XCTAssertNil(cache.get("b"))
        XCTAssertNil(cache.get("a"))
        XCTAssertEqual(cache.order.first, "k0")
        XCTAssertEqual(cache.order.last, "k\(TrackNoteCache.cap - 1)")

        let root = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("quantap-notes-\(UUID().uuidString)", isDirectory: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let url = root.appendingPathComponent("nested").appendingPathComponent(OnDeviceNoteClient.notesFileName)
        XCTAssertEqual(OnDeviceNoteClient.notesFileName, "track-notes.json")
        XCTAssertEqual(OnDeviceNoteClient.readNotes(url), TrackNoteCache())
        var stored = TrackNoteCache()
        stored.insert(second, key: "the weeknd|echoes|")
        stored.insert(first, key: "adele|hello|25")
        OnDeviceNoteClient.writeNotes(stored, to: url)
        XCTAssertEqual(OnDeviceNoteClient.readNotes(url), stored)
        XCTAssertEqual(OnDeviceNoteClient.readNotes(url), stored, "stat-keyed in-memory cache returns identical notes")
        try FileManager.default.removeItem(at: url)
        XCTAssertEqual(OnDeviceNoteClient.readNotes(url), TrackNoteCache(), "missing file invalidates cached entry")
        OnDeviceNoteClient.writeNotes(stored, to: url)
        XCTAssertEqual(OnDeviceNoteClient.readNotes(url), stored)
        try Data("not json".utf8).write(to: url)
        XCTAssertEqual(OnDeviceNoteClient.readNotes(url), TrackNoteCache())
        try Data("[]".utf8).write(to: url)
        XCTAssertEqual(OnDeviceNoteClient.readNotes(url), TrackNoteCache())
        let mixed = """
        {"order":[1,"adele|hello|25"],"notes":{"adele|hello|25":{"trackStory":1,"albumContext":"","funFact":"","genre":"","isWellKnown":true},"extra":{"trackStory":"Kept","albumContext":"","funFact":"","genre":"","isWellKnown":false},"zzz":{"trackStory":"","albumContext":"","funFact":"","genre":"","isWellKnown":1}}}
        """
        try Data(mixed.utf8).write(to: url)
        let read = OnDeviceNoteClient.readNotes(url)
        XCTAssertEqual(read.order, ["extra"])
        XCTAssertEqual(read.get("extra")?.wellKnown, false)
        XCTAssertEqual(read.get("extra")?.storyText, "Kept")
        XCTAssertNil(read.get("adele|hello|25"))
        XCTAssertNil(read.get("zzz"))
    }

    func testWindowIdentityLeavesTheTrackWindowOutOfTheQuitCount() {
        XCTAssertFalse(MusicInsightWindow.isDashboard(title: "Quantap", identifier: MusicInsightWindow.id))
        XCTAssertTrue(MusicInsightWindow.isDashboard(title: MusicInsightWindow.title, identifier: "dashboard"))
        XCTAssertTrue(MusicInsightWindow.isDashboard(title: "Quantap", identifier: nil))
        XCTAssertFalse(MusicInsightWindow.isDashboard(title: MusicInsightWindow.title, identifier: nil))
        XCTAssertFalse(MusicInsightWindow.isDashboard(title: "Story", identifier: nil))
        XCTAssertFalse(MusicInsightWindow.isDashboard(title: "", identifier: nil))
        XCTAssertFalse(
            MusicInsightWindow.isDashboard(title: QuantapSetupWindow.title, identifier: QuantapSetupWindow.id),
            "Setup window must not keep the app alive after the dashboard closes"
        )
        XCTAssertFalse(MusicInsightWindow.isDashboard(title: QuantapSetupWindow.title, identifier: nil))
        XCTAssertEqual(MusicInsightWindow.title, "Notes")
        XCTAssertNotEqual(MusicInsightWindow.title, "Story")
        XCTAssertEqual(MusicInsightWindow.id, "track-insight")
        XCTAssertEqual(QuantapSetupWindow.id, "quantap-setup")
        XCTAssertEqual(MusicInsightWindow.openHint, "Open track notes")
        XCTAssertEqual(MusicInsightWindow.artHoverTitle, MusicInsightWindow.title)
        XCTAssertFalse(MusicInsightWindow.openHint.localizedCaseInsensitiveContains("Story"))
        XCTAssertFalse(MusicInsightWindow.artHoverTitle.localizedCaseInsensitiveContains("Story"))
    }

    func testStoryAlbumChromeLocksHeroStripAndFallbackImages() throws {
        XCTAssertEqual(TrackInsightAlbumChrome.sectionTitle, "Artwork")
        XCTAssertEqual(TrackInsightAlbumChrome.heroSide, 380)
        XCTAssertEqual(TrackInsightAlbumChrome.thumbSide, 76)
        XCTAssertEqual(TrackInsightAlbumChrome.thumbSideMax, 240)
        XCTAssertEqual(TrackInsightAlbumChrome.stripSpacing, 10)
        XCTAssertGreaterThan(TrackInsightAlbumChrome.thumbSideMax, TrackInsightAlbumChrome.thumbSide)
        XCTAssertEqual(TrackInsightAlbumChrome.heroCornerRadius, 12)
        XCTAssertEqual(TrackInsightAlbumChrome.thumbCornerRadius, 6)
        XCTAssertFalse(TrackInsightAlbumChrome.idleCopy.isEmpty)
        XCTAssertFalse(TrackInsightAlbumChrome.unavailableCopy.isEmpty)
        XCTAssertFalse(TrackInsightAlbumChrome.loadingCopy.isEmpty)
        XCTAssertFalse(TrackInsightAlbumChrome.emptyArtworkCopy.isEmpty)
        XCTAssertFalse(TrackInsightAlbumChrome.imageLoadFailedCopy.isEmpty)
        XCTAssertEqual(TrackInsightAlbumChrome.imageLoadFailedCopy, "Could not load this image.")
        XCTAssertEqual(TrackInsightAlbumChrome.stripAccessibility, "Album artwork")
        let cover = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://example.com/c.jpg")),
            role: .cover,
            source: .itunes
        )
        let fanart = try MusicInsightImage(
            url: XCTUnwrap(URL(string: "https://example.com/f.jpg")),
            role: .fanart,
            source: .audioDB
        )
        XCTAssertEqual(TrackInsightAlbumChrome.caption(for: cover), "Cover · Apple Music catalog")
        XCTAssertEqual(TrackInsightAlbumChrome.caption(for: fanart), "Fanart · TheAudioDB")
        XCTAssertEqual(TrackInsightAlbumChrome.sourceHover(for: cover), TrackInsightAlbumChrome.caption(for: cover))
        XCTAssertEqual(TrackInsightAlbumChrome.sourceHover(for: fanart), TrackInsightAlbumChrome.caption(for: fanart))
        let insight = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: cover.url, fanartURL: fanart.url, images: [cover, fanart], sources: [.itunes]
        )
        XCTAssertEqual(TrackInsightAlbumChrome.images(for: insight).count, 2)
        XCTAssertEqual(TrackInsightAlbumChrome.initialSelection(in: [fanart, cover]), cover.url)
        XCTAssertEqual(TrackInsightAlbumChrome.initialSelection(in: [fanart]), fanart.url)
        let coverOnly = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: cover.url, fanartURL: nil, images: [], sources: [.itunes]
        )
        XCTAssertEqual(TrackInsightAlbumChrome.images(for: coverOnly).map(\MusicInsightImage.url), [cover.url])
        let empty = MusicInsight(
            artist: "A", title: "B", album: "", year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: nil, fanartURL: nil, images: [], sources: []
        )
        XCTAssertTrue(TrackInsightAlbumChrome.images(for: empty).isEmpty)
        XCTAssertNil(TrackInsightAlbumChrome.initialSelection(in: []))
    }

    func testStoryAlbumStripLayoutSpansCardForOneTwoThreeAndMany() {
        let card: CGFloat = 720
        let minSide = TrackInsightAlbumChrome.thumbSide
        let maxSide = TrackInsightAlbumChrome.thumbSideMax
        let gapMin = TrackInsightAlbumChrome.stripSpacing

        let empty = TrackInsightAlbumChrome.stripLayout(count: 0, cardWidth: card)
        XCTAssertEqual(empty.thumbSide, minSide)
        XCTAssertEqual(empty.spacing, gapMin)
        XCTAssertFalse(empty.scrolls)
        XCTAssertEqual(TrackInsightAlbumChrome.stripContentWidth(count: 0, layout: empty), 0)
        XCTAssertFalse(TrackInsightAlbumChrome.stripSpansCard(count: 0, cardWidth: card))
        let zeroWidth = TrackInsightAlbumChrome.stripLayout(count: 2, cardWidth: 0)
        XCTAssertFalse(zeroWidth.scrolls)
        XCTAssertEqual(zeroWidth.thumbSide, minSide)

        let one = TrackInsightAlbumChrome.stripLayout(count: 1, cardWidth: card)
        XCTAssertFalse(one.scrolls)
        XCTAssertEqual(one.thumbSide, maxSide)
        XCTAssertEqual(one.leadingInset, one.trailingInset)
        XCTAssertGreaterThan(one.leadingInset, 0)
        XCTAssertEqual(TrackInsightAlbumChrome.stripContentWidth(count: 1, layout: one), card, accuracy: 0.001)
        XCTAssertTrue(TrackInsightAlbumChrome.stripSpansCard(count: 1, cardWidth: card))

        let two = TrackInsightAlbumChrome.stripLayout(count: 2, cardWidth: card)
        XCTAssertFalse(two.scrolls)
        XCTAssertGreaterThanOrEqual(two.thumbSide, minSide)
        XCTAssertLessThanOrEqual(two.thumbSide, maxSide)
        XCTAssertEqual(two.leadingInset, 0)
        XCTAssertEqual(two.trailingInset, 0)
        XCTAssertEqual(TrackInsightAlbumChrome.stripContentWidth(count: 2, layout: two), card, accuracy: 0.001)
        XCTAssertTrue(TrackInsightAlbumChrome.stripSpansCard(count: 2, cardWidth: card))
        XCTAssertEqual(two.thumbSide, maxSide)
        XCTAssertEqual(two.spacing, card - 2 * maxSide, accuracy: 0.001)
        XCTAssertGreaterThan(two.spacing, gapMin)

        let three = TrackInsightAlbumChrome.stripLayout(count: 3, cardWidth: card)
        XCTAssertFalse(three.scrolls)
        XCTAssertEqual(TrackInsightAlbumChrome.stripContentWidth(count: 3, layout: three), card, accuracy: 0.001)
        XCTAssertTrue(TrackInsightAlbumChrome.stripSpansCard(count: 3, cardWidth: card))
        XCTAssertEqual(three.thumbSide, (card - 2 * gapMin) / 3, accuracy: 0.001)
        XCTAssertEqual(three.spacing, gapMin, accuracy: 0.001)
        XCTAssertLessThan(three.thumbSide, maxSide)

        let midCard: CGFloat = 200
        let mid = TrackInsightAlbumChrome.stripLayout(count: 2, cardWidth: midCard)
        XCTAssertFalse(mid.scrolls)
        XCTAssertEqual(mid.spacing, gapMin, accuracy: 0.001)
        XCTAssertEqual(mid.thumbSide, (midCard - gapMin) / 2, accuracy: 0.001)
        XCTAssertGreaterThan(mid.thumbSide, minSide)
        XCTAssertLessThan(mid.thumbSide, maxSide)
        XCTAssertTrue(TrackInsightAlbumChrome.stripSpansCard(count: 2, cardWidth: midCard))

        let overflowCount = 20
        let many = TrackInsightAlbumChrome.stripLayout(count: overflowCount, cardWidth: card)
        XCTAssertTrue(many.scrolls)
        XCTAssertEqual(many.thumbSide, minSide)
        XCTAssertEqual(many.spacing, gapMin)
        XCTAssertEqual(many.leadingInset, 0)
        XCTAssertEqual(many.trailingInset, 0)
        XCTAssertFalse(TrackInsightAlbumChrome.stripSpansCard(count: overflowCount, cardWidth: card))
        let minRow = CGFloat(overflowCount) * minSide + CGFloat(overflowCount - 1) * gapMin
        XCTAssertGreaterThan(minRow, card)
        XCTAssertEqual(TrackInsightAlbumChrome.stripContentWidth(count: overflowCount, layout: many), minRow, accuracy: 0.001)

        let exactCount = 3
        let exactWidth = CGFloat(exactCount) * minSide + CGFloat(exactCount - 1) * gapMin
        let exact = TrackInsightAlbumChrome.stripLayout(count: exactCount, cardWidth: exactWidth)
        XCTAssertFalse(exact.scrolls)
        XCTAssertEqual(exact.thumbSide, minSide, accuracy: 0.001)
        XCTAssertEqual(exact.spacing, gapMin, accuracy: 0.001)
        XCTAssertTrue(TrackInsightAlbumChrome.stripSpansCard(count: exactCount, cardWidth: exactWidth))
        let justUnder = TrackInsightAlbumChrome.stripLayout(count: exactCount, cardWidth: exactWidth - 0.5)
        XCTAssertTrue(justUnder.scrolls)
    }

    func testStoryAlbumStripLayoutUsesPostDedupeCount() throws {
        let small = try XCTUnwrap(URL(string: "https://is1-ssl.mzstatic.com/image/thumb/Music/100x100bb.jpg"))
        let large = try XCTUnwrap(URL(string: "https://is1-ssl.mzstatic.com/image/thumb/Music/1000x1000bb.jpg"))
        let back = try XCTUnwrap(URL(string: "https://coverartarchive.org/release/1/back-500.jpg"))
        let fan = try XCTUnwrap(URL(string: "https://example.com/fanart.jpg"))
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
        XCTAssertEqual(raw.count, 4)
        XCTAssertEqual(frames.count, 3, "Apple 100/1000 collapse; back + fanart stay")
        XCTAssertEqual(MusicInsightArtwork.dedupeKeepingBest(raw).count, frames.count)
        let card: CGFloat = 720
        let layout = TrackInsightAlbumChrome.stripLayout(count: frames.count, cardWidth: card)
        XCTAssertFalse(layout.scrolls)
        XCTAssertTrue(TrackInsightAlbumChrome.stripSpansCard(count: frames.count, cardWidth: card))
        let rawLayout = TrackInsightAlbumChrome.stripLayout(count: raw.count, cardWidth: card)
        XCTAssertNotEqual(layout.thumbSide, rawLayout.thumbSide)
        XCTAssertGreaterThan(layout.thumbSide, rawLayout.thumbSide)
        XCTAssertEqual(TrackInsightAlbumChrome.stripContentWidth(count: frames.count, layout: layout), card, accuracy: 0.001)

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
        XCTAssertEqual(one.count, 1)
        let oneLayout = TrackInsightAlbumChrome.stripLayout(count: one.count, cardWidth: card)
        XCTAssertEqual(oneLayout.thumbSide, TrackInsightAlbumChrome.thumbSideMax)
        XCTAssertGreaterThan(oneLayout.leadingInset, 0)
        XCTAssertTrue(TrackInsightAlbumChrome.stripSpansCard(count: 1, cardWidth: card))
    }
}
