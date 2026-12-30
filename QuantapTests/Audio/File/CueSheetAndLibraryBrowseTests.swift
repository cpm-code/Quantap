import Foundation
@testable import Quantap
import SQLite3
import Synchronization
import Testing

@Suite("Cue Sheet, Library Browse & ABX Report")
struct CueSheetAndLibraryBrowseTests {
    @Test func cueSheetParsesMultiTrackWithBOMAndFrameMath() {
        let cueText = """
        \u{FEFF}REM GENRE Classical
        REM DATE 2024
        PERFORMER "Vienna Philharmonic"
        TITLE "Symphony No. 6"
        FILE "symphony.flac" WAVE
          TRACK 01 AUDIO
            TITLE "Movement I"
            PERFORMER "VPO"
            INDEX 01 00:00:00
          TRACK 02 AUDIO
            TITLE "Movement II"
            INDEX 01 03:30:37
          TRACK 03 AUDIO
            TITLE "Movement III"
            INDEX 01 10:05:15
        """
        let cueURL = URL(fileURLWithPath: "/music/album/symphony.cue")
        let sheet = CueSheetParser.parse(text: cueText, cueURL: cueURL)
        #expect(sheet != nil)
        #expect(sheet?.title == "Symphony No. 6")
        #expect(sheet?.performer == "Vienna Philharmonic")
        #expect(sheet?.year == "2024")
        #expect(sheet?.genre == "Classical")
        #expect(sheet?.tracks.count == 3)

        if let tracks = sheet?.tracks {
            #expect(tracks[0].audioFileURL.path == "/music/album/symphony.flac")
            #expect(tracks[0].trackNumber == 1)
            #expect(tracks[0].title == "Movement I")
            #expect(tracks[0].performer == "VPO")
            #expect(tracks[0].startSeconds == 0.0)
            let expectedT2 = 210.0 + 37.0 / 75.0
            #expect(abs((tracks[0].endSeconds ?? 0) - expectedT2) < 0.001)
            #expect(abs(tracks[1].startSeconds - expectedT2) < 0.001)
            #expect(tracks[1].performer == "Vienna Philharmonic")
            let expectedT3 = 605.0 + 15.0 / 75.0
            #expect(abs((tracks[1].endSeconds ?? 0) - expectedT3) < 0.001)
            #expect(abs(tracks[2].startSeconds - expectedT3) < 0.001)
            #expect(tracks[2].endSeconds == nil)
        }
    }

    @Test func cueSheetRejectsEmptyOrMalformedInput() {
        let cueURL = URL(fileURLWithPath: "/music/bad.cue")
        #expect(CueSheetParser.parse(text: "", cueURL: cueURL) == nil)
        #expect(CueSheetParser.parse(text: "TITLE \"No tracks\"", cueURL: cueURL) == nil)
    }

    @Test func libraryStoreSmartBrowseQueries() {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let rootID = UUID()

        func makeTrack(
            path: String,
            title: String,
            artist: String,
            album: String,
            trackNo: Int,
            sampleRate: Double,
            bits: Int,
            codec: String
        ) -> LocalIndexedTrack {
            LocalIndexedTrack(
                path: path,
                rootID: rootID,
                mtime: 1,
                size: 100,
                info: LocalAudioFileInfo(sampleRate: sampleRate, bitsPerSample: bits, channels: 2, totalFrames: 441_000, codec: codec),
                metadata: LocalAudioTrackMetadata(title: title, artist: artist, album: album, albumArtist: artist, year: "2024", genre: "Jazz", trackNumber: trackNo, trackTotal: 2, discNumber: 1, coverData: nil, coverMime: "")
            )
        }

        store.upsertTracks([
            makeTrack(path: "/music/a1.flac", title: "T1", artist: "Miles", album: "Kind of Blue", trackNo: 1, sampleRate: 96_000, bits: 24, codec: "FLAC"),
            makeTrack(path: "/music/a2.flac", title: "T2", artist: "Miles", album: "Kind of Blue", trackNo: 2, sampleRate: 96_000, bits: 24, codec: "FLAC"),
            makeTrack(path: "/music/b1.m4a", title: "T3", artist: "Coltrane", album: "Blue Train", trackNo: 1, sampleRate: 48_000, bits: 24, codec: "ALAC"),
            makeTrack(path: "/music/c1.wav", title: "T4", artist: "Coltrane", album: "Standard", trackNo: 1, sampleRate: 44_100, bits: 16, codec: "WAV"),
        ])

        let albums = store.albums()
        #expect(albums.count == 3)
        #expect(albums.first?.album == "Blue Train")

        let kindOfBlue = store.tracksForAlbum(album: "Kind of Blue", artist: "Miles")
        #expect(kindOfBlue.count == 2)
        #expect(kindOfBlue.map(\.displayTitle) == ["T1", "T2"])

        let artists = store.artists()
        #expect(artists.count == 2)
        let coltrane = artists.first { $0.artist == "Coltrane" }
        #expect(coltrane?.albumCount == 2)
        #expect(coltrane?.trackCount == 2)
        #expect(store.tracksForArtist("Coltrane").count == 2)

        // 16/44.1 WAV is excluded; 24/96 FLAC and 24/48 ALAC are included.
        #expect(store.hiResTracks().count == 3)
        #expect(store.hiResTracks(codecFilter: "FLAC").count == 2)
        #expect(store.hiResTracks(codecFilter: "ALAC").count == 1)
        #expect(store.hiResTracks(codecFilter: "WAV").isEmpty)
    }

    @Test func abxReportIncludesScorePValueAndTrials() {
        var session = DSPABXSession()
        let seq = [true, false, true, true]
        var idx = 0
        let next = { () -> Bool in
            defer { idx += 1 }
            return seq[min(idx, seq.count - 1)]
        }
        session.start(totalTrials: 4, nextRandom: next)
        session.vote(guessIsB: true, nextRandom: next)
        session.vote(guessIsB: false, nextRandom: next)
        session.vote(guessIsB: true, nextRandom: next)
        session.vote(guessIsB: false, nextRandom: next)
        #expect(session.isRevealed)

        let report = session.reportText(systemA: "Bit-Perfect", systemB: "MQT 16×", bTrimDb: -1.2)
        #expect(report.contains("Quantap Blind ABX Report"))
        #expect(report.contains("System A: Bit-Perfect"))
        #expect(report.contains("System B: MQT 16×"))
        #expect(report.contains("B Trim: -1.2 dB"))
        #expect(report.contains("Score: 3 / 4"))
        #expect(report.contains("Trial 1: X=B, Guess=B ✓"))
        #expect(report.contains("Trial 4: X=B, Guess=A ✗"))
    }

    @Test func cueSheetParsesEACMultiFileAndWindowsBackslash() {
        let cueText = """
        PERFORMER "Artist"
        TITLE "Album"
        TRACK 01 AUDIO
          TITLE "First"
          FILE "Disc 1\\01-first.flac" WAVE
          INDEX 01 00:00:00
        TRACK 02 AUDIO
          TITLE "Second"
          FILE "Disc 1\\02-second.flac" WAVE
          INDEX 01 00:00:00
        """
        let cueURL = URL(fileURLWithPath: "/music/album/album.cue")
        let sheet = CueSheetParser.parse(text: cueText, cueURL: cueURL)
        #expect(sheet?.tracks.count == 2)
        #expect(sheet?.tracks[0].audioFileURL.path == "/music/album/Disc 1/01-first.flac")
        #expect(sheet?.tracks[0].title == "First")
        #expect(sheet?.tracks[1].audioFileURL.path == "/music/album/Disc 1/02-second.flac")
        #expect(sheet?.tracks[1].title == "Second")
    }

    @Test func cueQueueItemTrackRelativeDurationAndSeekMath() {
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 600, codec: "FLAC")
        let item = LocalQueueItem(
            url: URL(fileURLWithPath: "/music/image.flac"),
            info: info,
            metadata: nil,
            cueStartSeconds: 120,
            cueEndSeconds: 300
        )
        #expect(item.cueOffsetSeconds == 120)
        #expect(item.effectiveDurationSeconds == 180)
        let entry = LocalLibraryEntry(
            id: "cue",
            url: item.url,
            isDirectory: false,
            fileName: "image.flac",
            info: info,
            metadata: nil,
            cueStartSeconds: 120,
            cueEndSeconds: 300
        )
        #expect(entry.sortDurationSeconds == 180)
        #expect(info.frame(atSeconds: item.cueOffsetSeconds + 30) == 44_100 * 150)
    }

    @Test func queuePersistenceRoundTripsCueItems() {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let meta = LocalAudioTrackMetadata(
            title: "Track 2",
            artist: "Soloist",
            album: "Live Set",
            albumArtist: "Soloist",
            year: "2024",
            genre: "Jazz",
            trackNumber: 2,
            trackTotal: 3,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        let item = LocalQueueItem(
            url: URL(fileURLWithPath: "/music/live.flac"),
            info: nil,
            metadata: meta,
            cueStartSeconds: 185.5,
            cueEndSeconds: 412.25
        )
        #expect(store.saveQueueState(items: [item], currentIndex: 0, resumeSeconds: 12.0, shuffleEnabled: false, repeatMode: .off))
        let snapshot = store.loadQueueState()
        #expect(snapshot.items.count == 1)
        #expect(snapshot.items[0].cueStartSeconds == 185.5)
        #expect(snapshot.items[0].cueEndSeconds == 412.25)
        #expect(snapshot.items[0].metadata?.title == "Track 2")
        #expect(snapshot.items[0].metadata?.artist == "Soloist")
        #expect(snapshot.items[0].metadata?.album == "Live Set")
        #expect(snapshot.items[0].metadata?.trackNumber == 2)
    }

    @Test func libraryStoreRoundTripsReplayGainTags() {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let rootID = UUID()
        let rg = ReplayGainTags(trackGainDb: -6.4, albumGainDb: -5.1, trackPeak: 0.98, albumPeak: 0.99)
        let track = LocalIndexedTrack(
            path: "/music/rg.flac",
            rootID: rootID,
            mtime: 10,
            size: 512,
            info: LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100, codec: "FLAC"),
            metadata: LocalAudioTrackMetadata(
                title: "RG Track",
                artist: "Artist",
                album: "Album",
                albumArtist: "Artist",
                year: "2024",
                genre: "Rock",
                trackNumber: 1,
                trackTotal: 1,
                discNumber: 1,
                coverData: nil,
                coverMime: "",
                replayGain: rg
            )
        )
        #expect(store.upsertTracks([track]))
        let byPath = store.tracksWithMtimeByPaths(["/music/rg.flac"])
        #expect(byPath["/music/rg.flac"]?.metadata.replayGain == rg)
        let searched = store.search(query: "RG")
        #expect(searched.first?.metadata?.replayGain == rg)
        let albumTracks = store.tracksForAlbum(album: "Album", artist: "Artist")
        #expect(albumTracks.first?.metadata?.replayGain == rg)
    }

    @MainActor
    @Test func sidebarNavigationClearsSearchAndDeleteResetsActiveSection() throws {
        let suite = "com.quantap.tests.cuebrowse.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let bookmarks = LocalLibraryBookmarks(defaults: defaults)
        let controller = LocalLibraryController(bookmarks: bookmarks, store: store)
        controller.updateSearch(query: "miles")
        #expect(controller.isSearching)
        controller.selectSection(.albums)
        #expect(!controller.isSearching)
        #expect(controller.searchQuery.isEmpty)

        controller.createPlaylist(name: "Test")
        guard let pid = controller.playlists.first?.id else {
            Issue.record("Expected created playlist")
            return
        }
        #expect(controller.activeSection == .playlist(pid))
        controller.deletePlaylist(id: pid)
        #expect(controller.selectedPlaylistID == nil)
        #expect(controller.activeSection == .folders)
    }

    @Test func abxReportFormatsTinyPValueAndNormalizesNegativeZeroTrim() {
        var session = DSPABXSession()
        let next = { true }
        session.start(totalTrials: 20, nextRandom: next)
        for _ in 0..<20 {
            session.vote(guessIsB: true, nextRandom: next)
        }
        #expect(session.isRevealed)
        let report = session.reportText(systemA: "A", systemB: "B", bTrimDb: -0.0)
        #expect(report.contains("p < 0.0001"))
        #expect(!report.contains("0.0000"))
        #expect(!report.contains("-0.0 dB"))
        #expect(report.contains("+0.0 dB"))
        #expect(session.formattedShortPValue == "p < 0.001")
    }

    @Test func libraryStoreBrowseQueriesAreCaseInsensitive() {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let rootID = UUID()

        func makeTrack(path: String, title: String, artist: String, album: String, trackNo: Int) -> LocalIndexedTrack {
            LocalIndexedTrack(
                path: path,
                rootID: rootID,
                mtime: 1,
                size: 100,
                info: LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100, codec: "FLAC"),
                metadata: LocalAudioTrackMetadata(
                    title: title,
                    artist: artist,
                    album: album,
                    albumArtist: artist,
                    year: "1979",
                    genre: "Rock",
                    trackNumber: trackNo,
                    trackTotal: 2,
                    discNumber: 1,
                    coverData: nil,
                    coverMime: ""
                )
            )
        }

        #expect(store.upsertTracks([
            makeTrack(path: "/music/pf1.flac", title: "Track 1", artist: "Pink Floyd", album: "The Wall", trackNo: 1),
            makeTrack(path: "/music/pf2.flac", title: "Track 2", artist: "pink floyd", album: "the wall", trackNo: 2),
        ]))

        let artists = store.artists()
        #expect(artists.count == 1)
        #expect(artists[0].albumCount == 1)
        #expect(artists[0].trackCount == 2)
        #expect(store.tracksForArtist("Pink Floyd").count == 2)
        #expect(store.tracksForArtist("pink floyd").count == 2)
        #expect(store.tracksForAlbum(album: "The Wall", artist: "Pink Floyd").count == 2)
        #expect(store.tracksForAlbum(album: "the wall", artist: "pink floyd").count == 2)
    }

    @MainActor
    @Test func dsd256DoPSeekUsesCarrierRate705600Hz() async throws {
        let suite = "com.quantap.tests.dopseek.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let bookmarks = LocalLibraryBookmarks(defaults: defaults)
        let controller = LocalLibraryController(bookmarks: bookmarks, store: store)
        let (stream, continuation) = AsyncStream.makeStream(of: UInt64.self)

        controller.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { frame in
                continuation.yield(frame)
                return true
            },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 705_600,
                    currentFrame: 0,
                    totalFrames: 705_600 * 60,
                    transitionGen: 0,
                    isDoP: true
                )
            }
        )

        let dsdInfo = LocalAudioFileInfo(
            sampleRate: 352_800,
            bitsPerSample: 32,
            channels: 2,
            totalFrames: 352_800 * 60,
            codec: "DSD256"
        )
        let item = LocalQueueItem(url: URL(fileURLWithPath: "/music/test.dsf"), info: dsdInfo)
        controller.queue = [item]
        controller.currentIndex = 0
        controller.durationSeconds = 60
        controller.setPlaybackActive(
            playing: true,
            paused: false,
            config: DownstreamPlaybackConfig(outputDevice: 1, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: true)
        )

        controller.seek(toSeconds: 10)
        var iterator = stream.makeAsyncIterator()
        let recorded = await iterator.next()
        #expect(recorded == 7_056_000)
    }

    @Test func cuePlaylistAddLoadRemoveRoundTripPreservesBoundariesAndMetadata() throws {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let playlist = try #require(store.createPlaylist(name: "Cue Set"))
        let imageURL = URL(fileURLWithPath: "/music/live.flac")
        let t1 = LocalLibraryEntry(
            id: "cue-1", url: imageURL, isDirectory: false, fileName: "01 - Intro",
            metadata: LocalAudioTrackMetadata(title: "Intro", artist: "Artist A", album: "Live", albumArtist: "Artist A", year: "2024", genre: "Jazz", trackNumber: 1, trackTotal: 3, discNumber: 1, coverData: nil, coverMime: ""),
            cueStartSeconds: 0.0, cueEndSeconds: 120.5
        )
        let t2 = LocalLibraryEntry(
            id: "cue-2", url: imageURL, isDirectory: false, fileName: "02 - Solo",
            metadata: LocalAudioTrackMetadata(title: "Solo", artist: "Artist B", album: "Live", albumArtist: "Artist A", year: "2024", genre: "Jazz", trackNumber: 2, trackTotal: 3, discNumber: 1, coverData: nil, coverMime: ""),
            cueStartSeconds: 120.5, cueEndSeconds: 310.25
        )
        let t3 = LocalLibraryEntry(
            id: "cue-3", url: imageURL, isDirectory: false, fileName: "03 - Finale",
            metadata: LocalAudioTrackMetadata(title: "Finale", artist: "Artist C", album: "Live", albumArtist: "Artist A", year: "2024", genre: "Jazz", trackNumber: 3, trackTotal: 3, discNumber: 1, coverData: nil, coverMime: ""),
            cueStartSeconds: 310.25, cueEndSeconds: nil
        )
        #expect(store.addTrack(t1, toPlaylist: playlist.id))
        #expect(store.addTrack(t2, toPlaylist: playlist.id))
        #expect(store.addTrack(t3, toPlaylist: playlist.id))
        #expect(store.removeTrack(at: 0, fromPlaylist: playlist.id))

        let loaded = store.playlistEntries(id: playlist.id)
        #expect(loaded.count == 2)
        #expect(loaded[0].cueStartSeconds == 120.5)
        #expect(loaded[0].cueEndSeconds == 310.25)
        #expect(loaded[0].metadata?.title == "Solo")
        #expect(loaded[0].metadata?.artist == "Artist B")
        #expect(loaded[0].metadata?.album == "Live")
        #expect(loaded[0].metadata?.trackNumber == 2)
        #expect(loaded[1].cueStartSeconds == 310.25)
        #expect(loaded[1].cueEndSeconds == nil)
        #expect(loaded[1].metadata?.title == "Finale")
        #expect(loaded[1].metadata?.trackNumber == 3)
        #expect(!store.removeTrack(at: 5, fromPlaylist: playlist.id))
    }

    @Test func preRGDatabaseMigrationResetsMtimeAndUpdateReplayGainPersists() throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-rg-mig-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let dbURL = dir.appendingPathComponent("legacy.sqlite")
        var rawDB: OpaquePointer?
        #expect(sqlite3_open(dbURL.path, &rawDB) == SQLITE_OK)
        let db = try #require(rawDB)
        let createSQL = """
        CREATE TABLE local_tracks (
            path TEXT PRIMARY KEY NOT NULL, root_id TEXT NOT NULL, mtime REAL NOT NULL, size INTEGER NOT NULL,
            title TEXT NOT NULL DEFAULT '', artist TEXT NOT NULL DEFAULT '', album TEXT NOT NULL DEFAULT '',
            album_artist TEXT NOT NULL DEFAULT '', year TEXT NOT NULL DEFAULT '', genre TEXT NOT NULL DEFAULT '',
            track_number INTEGER NOT NULL DEFAULT 0, track_total INTEGER NOT NULL DEFAULT 0, disc_number INTEGER NOT NULL DEFAULT 0,
            sample_rate REAL NOT NULL DEFAULT 0, bits_per_sample INTEGER NOT NULL DEFAULT 0, channels INTEGER NOT NULL DEFAULT 0,
            total_frames INTEGER NOT NULL DEFAULT 0, codec TEXT NOT NULL DEFAULT ''
        );
        INSERT INTO local_tracks (path, root_id, mtime, size, title, sample_rate, bits_per_sample, channels, total_frames, codec)
        VALUES ('/music/old.flac', 'r1', 1234.5, 999, 'Old', 44100, 16, 2, 44100, 'FLAC');
        """
        #expect(sqlite3_exec(db, createSQL, nil, nil, nil) == SQLITE_OK)
        sqlite3_close(db)

        let store = LocalLibraryStore(url: dbURL)
        #expect(store.tracksWithMtimeByPaths(["/music/old.flac"])["/music/old.flac"]?.mtime == -1)

        let rg = ReplayGainTags(trackGainDb: -4.2, albumGainDb: -3.0, trackPeak: 0.95, albumPeak: 0.97)
        #expect(store.updateReplayGain(path: "/music/old.flac", tags: rg))
        #expect(store.tracksWithMtimeByPaths(["/music/old.flac"])["/music/old.flac"]?.metadata.replayGain == rg)
        #expect(store.updateReplayGain(path: "/music/old.flac", tags: nil))
        #expect(store.tracksWithMtimeByPaths(["/music/old.flac"])["/music/old.flac"]?.metadata.replayGain == nil)
    }

    @MainActor
    @Test func removeRootClearsSmartViewsWhenNoRootsRemain() throws {
        let suite = "com.quantap.tests.rmroot-smart.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let controller = LocalLibraryController(bookmarks: LocalLibraryBookmarks(defaults: defaults), store: store)
        let root = LocalLibraryRoot(id: UUID(), url: URL(fileURLWithPath: "/tmp/only"), name: "only", isReachable: false)
        let info = LocalAudioFileInfo(sampleRate: 96_000, bitsPerSample: 24, channels: 2, totalFrames: 96_000, codec: "FLAC")
        let meta = LocalAudioTrackMetadata(title: "Solo", artist: "Artist", album: "Album", albumArtist: "Artist", year: "2024", genre: "Jazz", trackNumber: 1, trackTotal: 1, discNumber: 1, coverData: nil, coverMime: "")
        store.upsertTracks([LocalIndexedTrack(path: "/tmp/only/1.flac", rootID: root.id, mtime: 1, size: 10, info: info, metadata: meta)])

        controller.selectSection(.albums)
        #expect(controller.albums.count == 1)
        controller.removeRoot(root)
        #expect(controller.albums.isEmpty)

        let root2 = LocalLibraryRoot(id: UUID(), url: URL(fileURLWithPath: "/tmp/only2"), name: "only2", isReachable: false)
        store.upsertTracks([LocalIndexedTrack(path: "/tmp/only2/1.flac", rootID: root2.id, mtime: 1, size: 10, info: info, metadata: meta)])
        controller.selectSection(.hiRes)
        #expect(controller.sectionEntries.count == 1)
        controller.removeRoot(root2)
        #expect(controller.sectionEntries.isEmpty)
    }

    @MainActor
    @Test func caseMismatchedCueFileDeduplicatesAudioFileInDirectory() async throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-cue-case-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let audioURL = dir.appendingPathComponent("album.flac")
        let cueURL = dir.appendingPathComponent("album.cue")
        try Data("flac".utf8).write(to: audioURL)
        let cueText = """
        PERFORMER "Band"
        TITLE "Record"
        FILE "ALBUM.FLAC" WAVE
          TRACK 01 AUDIO
            TITLE "One"
            INDEX 01 00:00:00
          TRACK 02 AUDIO
            TITLE "Two"
            INDEX 01 02:00:00
        """
        try cueText.write(to: cueURL, atomically: true, encoding: .utf8)

        let suite = "com.quantap.tests.cuecase.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let controller = LocalLibraryController(bookmarks: LocalLibraryBookmarks(defaults: defaults), store: store)
        controller.currentDirectory = dir
        controller.reloadCurrentDirectory()
        await controller.directoryLoadTask?.value
        #expect(controller.entries.count == 2)
        #expect(controller.entries.allSatisfy { $0.cueStartSeconds != nil })
        #expect(controller.entries.allSatisfy { $0.url.lastPathComponent == "album.flac" })
    }

    @Test func cueSheetParsesUnquotedFileWithSpaces() {
        let cueText = """
        TITLE "Space Test"
        FILE My Live Album Side A.flac WAVE
          TRACK 01 AUDIO
            TITLE "Opening"
            INDEX 01 00:00:00
        """
        let cueURL = URL(fileURLWithPath: "/music/space/set.cue")
        let sheet = CueSheetParser.parse(text: cueText, cueURL: cueURL)
        #expect(sheet?.tracks.count == 1)
        #expect(sheet?.tracks[0].audioFileURL.path == "/music/space/My Live Album Side A.flac")
    }

    @MainActor
    @Test func startQueueItemFallsBackFromDoPToPCMOnOpenFailure() async {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        let dev = HALAudioDevice(id: 77, name: "Test DAC", uid: "usb-dac-dop", inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(77)
        session.devices.dacCaps = RendererCapabilities(
            rates: [44_100, 88_200, 176_400, 352_800, 705_600],
            bitDepths: [24, 32],
            channels: 2
        )
        session.devices.setDoPEnabledByDACUID(["usb-dac-dop": true])
        session.setUpsamplingEnabled(false, persist: false)
        session.setInputSource(.localFiles)

        struct StartCall: Equatable, Sendable {
            let dopEnabled: Bool
            let startFrame: UInt64
        }
        let calls = Mutex<[StartCall]>([])
        let lib = session.localLibrary
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, startFrame, _, dopEnabled, _, _, _ in
                calls.withLock { $0.append(StartCall(dopEnabled: dopEnabled, startFrame: startFrame)) }
                return !dopEnabled
            },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 352_800,
                    currentFrame: 3_528_000,
                    totalFrames: 352_800 * 60,
                    transitionGen: 1,
                    isDoP: false
                )
            }
        )

        let dsdInfo = LocalAudioFileInfo(
            sampleRate: 352_800,
            bitsPerSample: 32,
            channels: 2,
            totalFrames: 352_800 * 60,
            codec: "DSD256"
        )
        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/test.dsf"), info: dsdInfo)]
        lib.startQueueItem(at: 0, resumeSeconds: 10)
        await lib.startTask?.value

        let recorded = calls.withLock { $0 }
        #expect(recorded == [
            StartCall(dopEnabled: true, startFrame: 7_056_000),
            StartCall(dopEnabled: false, startFrame: 3_528_000),
        ])
        #expect(lib.isPlaying)
        #expect(!lib.isDoPActive)
        #expect(lib.activeConfig?.dopEnabled == false)
    }

    @MainActor
    @Test func makeCueQueueItemsResolvesCaseMismatchedAudioFile() throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-cue-drop-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let audioURL = dir.appendingPathComponent("album.flac")
        let cueURL = dir.appendingPathComponent("album.cue")
        try Data("flac".utf8).write(to: audioURL)
        let cueText = """
        PERFORMER "Band"
        TITLE "Record"
        FILE "ALBUM.FLAC" WAVE
          TRACK 01 AUDIO
            TITLE "One"
            INDEX 01 00:00:00
          TRACK 02 AUDIO
            TITLE "Two"
            INDEX 01 02:00:00
        """
        try cueText.write(to: cueURL, atomically: true, encoding: .utf8)

        let suite = "com.quantap.tests.cuedrop.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let controller = LocalLibraryController(bookmarks: LocalLibraryBookmarks(defaults: defaults), store: store)
        let items = controller.makeCueQueueItems(for: cueURL)
        #expect(items.count == 2)
        #expect(items.allSatisfy { $0.url.lastPathComponent == "album.flac" })
    }

    @MainActor
    @Test func reconfigureActivePlaybackUpdatesPreArmedNextOnDSPToggle() async {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        let dev = HALAudioDevice(id: 88, name: "Test DAC", uid: "usb-dac-prearm", inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(88)
        session.devices.dacCaps = RendererCapabilities(
            rates: [44_100, 88_200, 176_400, 352_800],
            bitDepths: [24, 32],
            channels: 2
        )
        session.devices.setDoPEnabledByDACUID(["usb-dac-prearm": true])
        session.setUpsamplingEnabled(false, persist: false)
        session.setInputSource(.localFiles)

        let setNextCalls = Mutex<[(path: String?, dopEnabled: Bool)]>([])
        let lib = session.localLibrary
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { path, dopEnabled, _, _ in
                setNextCalls.withLock { $0.append((path, dopEnabled)) }
                return true
            },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: 0,
                    totalFrames: 44_100 * 60,
                    transitionGen: 0,
                    isDoP: false
                )
            }
        )

        let pcmInfo = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 60, codec: "FLAC")
        let dsdInfo = LocalAudioFileInfo(sampleRate: 176_400, bitsPerSample: 24, channels: 2, totalFrames: 176_400 * 60, codec: "DSD64")
        let pcmItem = LocalQueueItem(url: URL(fileURLWithPath: "/music/first.flac"), info: pcmInfo)
        let dsdItem = LocalQueueItem(url: URL(fileURLWithPath: "/music/second.dsf"), info: dsdInfo)
        lib.queue = [pcmItem, dsdItem]
        lib.currentIndex = 0
        lib.setPlaybackActive(
            playing: true,
            paused: false,
            config: session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: pcmInfo.sampleRate, codec: pcmInfo.codec)
        )
        lib.syncPreArmedNext()
        await lib.runFileControl {}
        #expect(lib.preArmedNext?.path == dsdItem.url.path)
        #expect(lib.preArmedNext?.dopEnabled == true)

        session.setUpsamplingEnabled(true, persist: false)
        lib.reconfigureActivePlaybackIfNeeded()
        await lib.reconfigureTask?.value
        await lib.runFileControl {}

        #expect(lib.preArmedNext?.path == dsdItem.url.path)
        #expect(lib.preArmedNext?.dopEnabled == false)
        let recorded = setNextCalls.withLock { $0 }
        #expect(recorded.last?.path == dsdItem.url.path)
        #expect(recorded.last?.dopEnabled == false)
    }

    @Test func cueParserSupportsTabsMotorolaAIFFAndGuardsNonMonotonicIndices() throws {
        let cueURL = URL(fileURLWithPath: "/tmp/album/disc.cue")
        let tabCue = [
            "REM\tDATE\t2024",
            "REM\tGENRE\tJazz",
            "TITLE\t\"Tab Album\"",
            "PERFORMER\t\"Tab Artist\"",
            "FILE\t\"disc.aiff\"\tMOTOROLA",
            "\tTRACK\t01\tAUDIO",
            "\t\tTITLE\t\"First\"",
            "\t\tINDEX\t01\t00:00:00",
            "\tTRACK\t02\tAUDIO",
            "\t\tTITLE\t\"OutOfOrder\"",
            "\t\tINDEX\t01\t03:00:00",
            "\tTRACK\t03\tAUDIO",
            "\t\tTITLE\t\"EarlierTimestamp\"",
            "\t\tINDEX\t01\t01:30:00",
            "\tTRACK\t04\tAUDIO",
            "\t\tTITLE\t\"Later\"",
            "\t\tINDEX\t01\t05:00:00",
        ].joined(separator: "\n")

        let sheet = try #require(CueSheetParser.parse(text: tabCue, cueURL: cueURL))
        #expect(sheet.title == "Tab Album")
        #expect(sheet.performer == "Tab Artist")
        #expect(sheet.year == "2024")
        #expect(sheet.genre == "Jazz")
        #expect(sheet.tracks.count == 4)
        #expect(sheet.tracks[0].audioFileURL.lastPathComponent == "disc.aiff")
        #expect(sheet.tracks[0].endSeconds == 180.0)
        // Track 2 starts at 180s; track 3 starts at 90s (non-monotonic), so track 2 must skip to track 4 (300s) instead of <= startSeconds.
        #expect(sheet.tracks[1].endSeconds == 300.0)
        #expect(sheet.tracks[2].endSeconds == 300.0)
        #expect(sheet.tracks[3].endSeconds == nil)
        for track in sheet.tracks {
            if let end = track.endSeconds {
                #expect(end > track.startSeconds)
            }
        }
    }
}
