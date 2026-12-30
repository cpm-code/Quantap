import AppKit
import Foundation
@testable import Quantap
import SQLite3
import Testing

@Suite("Library Focus, Sheets & Indexing", .serialized)
@MainActor
struct LibraryFocusSheetAndIndexingTests {
    @Test func textEntryFocusTracksFirstResponderBeforeBeginEditing() {
        let focus = TextEntryFocus()
        focus.install()
        defer { focus.uninstall() }

        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 240, height: 120),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: false
        )
        let textView = NSTextView(frame: NSRect(x: 0, y: 0, width: 200, height: 40))
        window.contentView?.addSubview(textView)

        #expect(TextEntryFocus.hasActiveSheet(in: window) == false)
        window.makeFirstResponder(textView)
        focus.refreshAppKitTextEditing(in: window)
        #expect(focus.appKitTextEditing)
        #expect(focus.isTyping)
    }

    @Test func runDetachedCancellablePropagatesCancellation() async {
        let sawCancelled = await withTaskGroup(of: Bool.self) { group in
            group.addTask {
                await runDetachedCancellable(priority: .utility) {
                    while !Task.isCancelled {
                        Thread.sleep(forTimeInterval: 0.005)
                    }
                    return Task.isCancelled
                }
            }
            try? await Task.sleep(for: .milliseconds(25))
            group.cancelAll()
            return await group.next() ?? false
        }
        #expect(sawCancelled)
    }

    @Test func loadCoverDataSkipsCorruptEmbeddedBytesAndUsesSidecar() throws {
        let tempDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-cover-fallback-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: tempDir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: tempDir) }

        let image = NSImage(size: NSSize(width: 4, height: 4))
        image.lockFocus()
        NSColor.blue.setFill()
        NSRect(x: 0, y: 0, width: 4, height: 4).fill()
        image.unlockFocus()
        let tiff = try #require(image.tiffRepresentation)
        let rep = try #require(NSBitmapImageRep(data: tiff))
        let png = try #require(rep.representation(using: .png, properties: [:]))
        try png.write(to: tempDir.appendingPathComponent("folder.jpg"))

        let meta = LocalAudioTrackMetadata(
            title: "Track",
            artist: "Artist",
            album: "Album",
            albumArtist: "",
            year: "",
            genre: "",
            trackNumber: 1,
            trackTotal: 1,
            discNumber: 1,
            coverData: Data([0xDE, 0xAD, 0xBE, 0xEF]),
            coverMime: "image/jpeg"
        )
        let item = LocalQueueItem(
            url: tempDir.appendingPathComponent("track.flac"),
            info: nil,
            metadata: meta
        )
        let loaded = LocalLibraryController.loadCoverData(for: item)
        #expect(loaded == png)
    }

    @Test func protectedConvolutionIDsPreventDeletionDuringOPRASheet() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            _ = session.dsp.clearProtectedConvolutionIDs()
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let id = UUID()
        try DSPConvolutionStore.save(id: id, sampleRate: 48_000, left: [1.0, 0.0], right: nil)
        defer { DSPConvolutionStore.remove(id: id) }

        session.dsp.setProtectedConvolutionIDs([id])
        session.releaseConvolutionIfOrphaned(id: id, live: .default)
        #expect(FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: id).path))

        _ = session.dsp.clearProtectedConvolutionIDs()
        session.releaseConvolutionIfOrphaned(id: id, live: .default)
        #expect(!FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: id).path))
    }

    @Test func deletedRootCannotBeResurrectedByLateUpsert() {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let rootID = UUID()
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 441_000, codec: "FLAC")
        let meta = LocalAudioTrackMetadata(
            title: "Late",
            artist: "Artist",
            album: "Album",
            albumArtist: "",
            year: "",
            genre: "",
            trackNumber: 1,
            trackTotal: 1,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        let track = LocalIndexedTrack(
            path: "/music/late.flac",
            rootID: rootID,
            mtime: 1,
            size: 100,
            info: info,
            metadata: meta
        )
        store.deleteRoot(rootID: rootID)
        store.upsertTracks([track])
        #expect(store.totalTrackCount() == 0)
    }

    @Test func backToBackRemoveRootCallsSerializeFIFO() async throws {
        let defaultsSuite = "com.quantap.test.removeRootFIFO.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: defaultsSuite))
        defer { defaults.removePersistentDomain(forName: defaultsSuite) }
        let bookmarks = LocalLibraryBookmarks(defaults: defaults)
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let controller = LocalLibraryController(bookmarks: bookmarks, store: store)
        controller.runsStoreOpsSynchronously = false
        controller.persistsQueueState = false
        defer { controller.stop() }

        let rootA = LocalLibraryRoot(id: UUID(), url: URL(fileURLWithPath: "/music/a"), name: "A", isReachable: true)
        let rootB = LocalLibraryRoot(id: UUID(), url: URL(fileURLWithPath: "/music/b"), name: "B", isReachable: true)
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 441_000, codec: "FLAC")
        let meta = LocalAudioTrackMetadata(
            title: "Track",
            artist: "Artist",
            album: "Album",
            albumArtist: "",
            year: "",
            genre: "",
            trackNumber: 1,
            trackTotal: 1,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        store.upsertTracks([
            LocalIndexedTrack(path: "/music/a/1.flac", rootID: rootA.id, mtime: 1, size: 100, info: info, metadata: meta),
            LocalIndexedTrack(path: "/music/b/1.flac", rootID: rootB.id, mtime: 1, size: 100, info: info, metadata: meta),
        ])
        #expect(store.totalTrackCount() == 2)

        controller.removeRoot(rootA)
        controller.removeRoot(rootB)
        await controller.teardownBag.task(forKey: "playlistOps")?.value

        #expect(store.totalTrackCount() == 0)
        #expect(controller.indexedTrackCount == 0)
    }

    @Test func libraryStoreReopensAfterExternalInodeReplacementAndRecoversFromCorruptWAL() throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-lib-recover-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let dbURL = dir.appendingPathComponent("quantap.sqlite")
        let store = LocalLibraryStore(url: dbURL)
        let rootID = UUID()
        let info = LocalAudioFileInfo(sampleRate: 96_000, bitsPerSample: 24, channels: 2, totalFrames: 96_000, codec: "FLAC")
        let meta = LocalAudioTrackMetadata(
            title: "Original",
            artist: "Miles Davis",
            album: "Kind of Blue",
            albumArtist: "Miles Davis Sextet",
            year: "1959",
            genre: "Modal Jazz",
            trackNumber: 1,
            trackTotal: 5,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        store.upsertTracks([
            LocalIndexedTrack(path: "/music/1.flac", rootID: rootID, mtime: 1, size: 100, info: info, metadata: meta),
        ])
        #expect(store.totalTrackCount() == 1)

        // Externally replace the DB file with a fresh inode (simulating another opener recreating quantap.sqlite).
        let replacementURL = dir.appendingPathComponent("replacement.sqlite")
        do {
            let other = LocalLibraryStore(url: replacementURL)
            #expect(other.totalTrackCount() == 0)
        }
        try FileManager.default.removeItem(at: dbURL)
        for suffix in ["-wal", "-shm", "-journal"] {
            try? FileManager.default.removeItem(atPath: dbURL.path + suffix)
            try? FileManager.default.removeItem(atPath: replacementURL.path + suffix)
        }
        try FileManager.default.moveItem(at: replacementURL, to: dbURL)

        // Store detects inode change, reopens cleanly, and accepts new writes on the new inode.
        #expect(store.totalTrackCount() == 0)
        store.upsertTracks([
            LocalIndexedTrack(path: "/music/2.flac", rootID: rootID, mtime: 2, size: 200, info: info, metadata: meta),
        ])
        #expect(store.totalTrackCount() == 1)

        // Corrupt the main DB bytes and verify Stage 2 recovery wipes DB + sidecars and creates a working DB.
        let corruptURL = dir.appendingPathComponent("corrupt.sqlite")
        try Data("not a valid sqlite database header at all!!".utf8).write(to: corruptURL)
        try Data("stale wal garbage".utf8).write(to: URL(fileURLWithPath: corruptURL.path + "-wal"))
        let recovered = LocalLibraryStore(url: corruptURL)
        recovered.upsertTracks([
            LocalIndexedTrack(path: "/music/3.flac", rootID: rootID, mtime: 3, size: 300, info: info, metadata: meta),
        ])
        #expect(recovered.totalTrackCount() == 1)
    }

    @Test func libraryFTS5SearchesAlbumArtistGenreUpgradesLegacySchemaAndFixesDSDAlbumBadge() throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-lib-fts-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let dbURL = dir.appendingPathComponent("legacy.sqlite")
        // Seed an older 5-column local_tracks_fts table (missing album_artist and genre) to verify auto-migration.
        var rawDB: OpaquePointer?
        #expect(sqlite3_open(dbURL.path, &rawDB) == SQLITE_OK)
        let setupSQL = """
        CREATE TABLE local_tracks (
            path TEXT PRIMARY KEY,
            root_id TEXT NOT NULL,
            mtime REAL NOT NULL,
            size INTEGER NOT NULL,
            title TEXT NOT NULL,
            artist TEXT NOT NULL,
            album TEXT NOT NULL,
            album_artist TEXT NOT NULL,
            year TEXT NOT NULL,
            genre TEXT NOT NULL,
            track_number INTEGER NOT NULL,
            track_total INTEGER NOT NULL,
            disc_number INTEGER NOT NULL,
            sample_rate REAL NOT NULL,
            bits_per_sample INTEGER NOT NULL,
            channels INTEGER NOT NULL,
            total_frames INTEGER NOT NULL,
            codec TEXT NOT NULL,
            rg_track_db REAL,
            rg_album_db REAL,
            rg_track_peak REAL,
            rg_album_peak REAL
        );
        CREATE VIRTUAL TABLE local_tracks_fts USING fts5(
            title, artist, album, path, codec,
            content='local_tracks', content_rowid='rowid',
            tokenize='unicode61 remove_diacritics 2'
        );
        INSERT INTO local_tracks VALUES (
            '/music/dsd.dsf', '00000000-0000-0000-0000-000000000001', 1, 100,
            'So What', 'Miles Davis', 'Kind of Blue', 'Bill Evans Ensemble', '1959', 'HardBopJazz',
            1, 5, 1, 176400, 1, 2, 1764000, 'DSD64', NULL, NULL, NULL, NULL
        );
        """
        #expect(sqlite3_exec(rawDB, setupSQL, nil, nil, nil) == SQLITE_OK)
        sqlite3_close(rawDB)

        let store = LocalLibraryStore(url: dbURL)
        #expect(store.search(query: "Bill Evans Ensemble").count == 1)
        #expect(store.search(query: "HardBopJazz").count == 1)

        let albums = store.albums()
        let dsdAlbum = try #require(albums.first)
        #expect(dsdAlbum.formatBadge == "176.4 DSD64")
        #expect(!dsdAlbum.formatBadge.contains("/"))

        let pcmAlbum = LocalLibraryAlbumSummary(
            id: "a",
            album: "Test",
            artist: "Artist",
            year: "2024",
            trackCount: 1,
            maxSampleRate: 96_000,
            maxBitsPerSample: 24,
            codec: "FLAC",
            representativePath: "/a.flac"
        )
        #expect(pcmAlbum.formatBadge == "24/96 FLAC")
        #expect(store.hiResTracks(codecFilter: "DSD").count == 1)

        // Verify SQLite query planner uses resolved album index (zero temp B-tree sort) and partial DSD codec index.
        var planDB: OpaquePointer?
        #expect(sqlite3_open(dbURL.path, &planDB) == SQLITE_OK)
        defer { sqlite3_close(planDB) }
        func explain(_ sql: String) -> [String] {
            var stmt: OpaquePointer?
            guard sqlite3_prepare_v2(planDB, "EXPLAIN QUERY PLAN " + sql, -1, &stmt, nil) == SQLITE_OK, let stmt else {
                return []
            }
            defer { sqlite3_finalize(stmt) }
            var rows: [String] = []
            while sqlite3_step(stmt) == SQLITE_ROW {
                if let c = sqlite3_column_text(stmt, 3) {
                    rows.append(String(cString: c))
                }
            }
            return rows
        }
        let albumPlan = explain("""
        SELECT album, COALESCE(NULLIF(album_artist, ''), artist) AS resolved_artist, MAX(year), COUNT(*),
               MAX(sample_rate), MAX(bits_per_sample), MAX(codec), MIN(path)
        FROM local_tracks WHERE album != ''
        GROUP BY album COLLATE NOCASE, resolved_artist COLLATE NOCASE
        ORDER BY album COLLATE NOCASE, resolved_artist COLLATE NOCASE LIMIT 500;
        """)
        #expect(albumPlan.contains { $0.contains("idx_local_tracks_album_resolved") })
        #expect(!albumPlan.contains { $0.contains("USE TEMP B-TREE FOR ORDER BY") })

        let dsdPlan = explain("""
        SELECT path FROM local_tracks
        WHERE (sample_rate >= 88200 OR bits_per_sample >= 24)
          AND UPPER(codec) >= 'DSD' AND UPPER(codec) < 'DSE'
        ORDER BY artist COLLATE NOCASE, album COLLATE NOCASE, disc_number, track_number, path LIMIT 1000;
        """)
        #expect(dsdPlan.contains { $0.contains("idx_local_tracks_hires_codec") })
    }
}
