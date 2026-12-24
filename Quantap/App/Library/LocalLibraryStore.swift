import Foundation
import SQLite3
import Synchronization

struct LocalLibraryPlaylist: Identifiable, Equatable, Sendable {
    let id: UUID
    var name: String
    let createdAt: Date
}

struct LocalIndexedTrack: Equatable, Sendable {
    let path: String
    let rootID: UUID
    let mtime: Double
    let size: Int64
    let info: LocalAudioFileInfo
    let metadata: LocalAudioTrackMetadata
}

let localLibrarySQLiteTransient = unsafeBitCast(-1, to: sqlite3_destructor_type.self)

/// Shares the single pre-warmed `quantap.sqlite` database alongside Apple Music's
/// `track_rate` table without altering `track_rate` or `PRAGMA user_version`.
final class LocalLibraryStore: @unchecked Sendable {
    static let shared = LocalLibraryStore(url: TrackRateStore.defaultURL())

    private struct DBBox: @unchecked Sendable {
        var handle: OpaquePointer?
    }

    private let dbLock = Mutex(DBBox())

    init(url: URL = TrackRateStore.defaultURL()) {
        let isMemory = url.path == ":memory:" || url.lastPathComponent == ":memory:"
        let dbPath = isMemory ? ":memory:" : url.path
        let fm = FileManager.default
        let dir = url.deletingLastPathComponent()
        if !isMemory, !dbPath.isEmpty {
            try? fm.createDirectory(at: dir, withIntermediateDirectories: true)
        }
        var handle: OpaquePointer?
        let flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX
        if sqlite3_open_v2(dbPath, &handle, flags, nil) == SQLITE_OK, let handle {
            sqlite3_busy_timeout(handle, TrackRateStore.busyTimeoutMs)
            if !isMemory {
                _ = exec(handle, "PRAGMA journal_mode = WAL;")
                _ = exec(handle, "PRAGMA synchronous = NORMAL;")
            }
            migrate(handle)
            dbLock.withLock { $0.handle = handle }
        } else if let handle {
            sqlite3_close(handle)
        }
    }

    deinit {
        dbLock.withLock { box in
            if let db = box.handle {
                sqlite3_close(db)
                box.handle = nil
            }
        }
    }

    var isReady: Bool {
        dbLock.withLock { $0.handle != nil }
    }

    func withDB<T: Sendable>(_ defaultValue: T, _ body: (OpaquePointer) -> T) -> T {
        dbLock.withLock { box in
            guard let db = box.handle else { return defaultValue }
            return body(db)
        }
    }

    func existingFileFingerprints(rootID: UUID) -> [String: (mtime: Double, size: Int64)] {
        withDB([:]) { db in
            let sql = "SELECT path, mtime, size FROM local_tracks WHERE root_id = ?;"
            var stmt: OpaquePointer?
            guard sqlite3_prepare_v2(db, sql, -1, &stmt, nil) == SQLITE_OK, let stmt else { return [:] }
            defer { sqlite3_finalize(stmt) }
            sqlite3_bind_text(stmt, 1, rootID.uuidString, -1, localLibrarySQLiteTransient)
            var out: [String: (mtime: Double, size: Int64)] = [:]
            while sqlite3_step(stmt) == SQLITE_ROW {
                if let path = columnString(stmt, 0) {
                    out[path] = (sqlite3_column_double(stmt, 1), sqlite3_column_int64(stmt, 2))
                }
            }
            return out
        }
    }

    @discardableResult
    func upsertTracks(_ tracks: [LocalIndexedTrack]) -> Bool {
        guard !tracks.isEmpty else { return true }
        return withDB(false) { db in
            let sql = """
            INSERT INTO local_tracks (
                path, root_id, mtime, size, title, artist, album, album_artist, year, genre,
                track_number, track_total, disc_number, sample_rate, bits_per_sample, channels,
                total_frames, codec
            ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
            ON CONFLICT(path) DO UPDATE SET
                root_id = excluded.root_id,
                mtime = excluded.mtime,
                size = excluded.size,
                title = excluded.title,
                artist = excluded.artist,
                album = excluded.album,
                album_artist = excluded.album_artist,
                year = excluded.year,
                genre = excluded.genre,
                track_number = excluded.track_number,
                track_total = excluded.track_total,
                disc_number = excluded.disc_number,
                sample_rate = excluded.sample_rate,
                bits_per_sample = excluded.bits_per_sample,
                channels = excluded.channels,
                total_frames = excluded.total_frames,
                codec = excluded.codec;
            """
            return withTransaction(db) {
                var stmt: OpaquePointer?
                guard sqlite3_prepare_v2(db, sql, -1, &stmt, nil) == SQLITE_OK, let stmt else {
                    return false
                }
                defer { sqlite3_finalize(stmt) }
                for t in tracks {
                    sqlite3_reset(stmt)
                    sqlite3_clear_bindings(stmt)
                    sqlite3_bind_text(stmt, 1, t.path, -1, localLibrarySQLiteTransient)
                    sqlite3_bind_text(stmt, 2, t.rootID.uuidString, -1, localLibrarySQLiteTransient)
                    sqlite3_bind_double(stmt, 3, t.mtime)
                    sqlite3_bind_int64(stmt, 4, t.size)
                    sqlite3_bind_text(stmt, 5, t.metadata.title, -1, localLibrarySQLiteTransient)
                    sqlite3_bind_text(stmt, 6, t.metadata.artist, -1, localLibrarySQLiteTransient)
                    sqlite3_bind_text(stmt, 7, t.metadata.album, -1, localLibrarySQLiteTransient)
                    sqlite3_bind_text(stmt, 8, t.metadata.albumArtist, -1, localLibrarySQLiteTransient)
                    sqlite3_bind_text(stmt, 9, t.metadata.year, -1, localLibrarySQLiteTransient)
                    sqlite3_bind_text(stmt, 10, t.metadata.genre, -1, localLibrarySQLiteTransient)
                    sqlite3_bind_int(stmt, 11, Int32(t.metadata.trackNumber))
                    sqlite3_bind_int(stmt, 12, Int32(t.metadata.trackTotal))
                    sqlite3_bind_int(stmt, 13, Int32(t.metadata.discNumber))
                    sqlite3_bind_double(stmt, 14, t.info.sampleRate)
                    sqlite3_bind_int(stmt, 15, Int32(t.info.bitsPerSample))
                    sqlite3_bind_int(stmt, 16, Int32(t.info.channels))
                    sqlite3_bind_int64(stmt, 17, Int64(bitPattern: t.info.totalFrames))
                    sqlite3_bind_text(stmt, 18, t.info.codec, -1, localLibrarySQLiteTransient)
                    if sqlite3_step(stmt) != SQLITE_DONE {
                        return false
                    }
                }
                return true
            }
        }
    }

    @discardableResult
    func pruneRoot(rootID: UUID, keepingPaths: Set<String>) -> Bool {
        withDB(false) { db in
            let existing = pathsForRoot(db, rootID: rootID)
            let toDelete = existing.filter { !keepingPaths.contains($0) }
            guard !toDelete.isEmpty else { return true }
            return withTransaction(db) {
                var stmt: OpaquePointer?
                guard sqlite3_prepare_v2(db, "DELETE FROM local_tracks WHERE path = ?;", -1, &stmt, nil) == SQLITE_OK,
                      let stmt
                else { return false }
                defer { sqlite3_finalize(stmt) }
                for path in toDelete {
                    sqlite3_reset(stmt)
                    sqlite3_bind_text(stmt, 1, path, -1, localLibrarySQLiteTransient)
                    if sqlite3_step(stmt) != SQLITE_DONE {
                        return false
                    }
                }
                return true
            }
        }
    }

    @discardableResult
    func deleteRoot(rootID: UUID) -> Bool {
        withDB(false) { db in
            withTransaction(db) {
                var stmt: OpaquePointer?
                guard sqlite3_prepare_v2(db, "DELETE FROM local_tracks WHERE root_id = ?;", -1, &stmt, nil) == SQLITE_OK,
                      let stmt
                else { return false }
                defer { sqlite3_finalize(stmt) }
                sqlite3_bind_text(stmt, 1, rootID.uuidString, -1, localLibrarySQLiteTransient)
                return sqlite3_step(stmt) == SQLITE_DONE
            }
        }
    }

    func tracksByPaths(_ paths: [String]) -> [String: (info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata)] {
        tracksWithMtimeByPaths(paths).mapValues { (info: $0.info, metadata: $0.metadata) }
    }

    func tracksWithMtimeByPaths(
        _ paths: [String]
    ) -> [String: (mtime: Double, info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata)] {
        guard !paths.isEmpty else { return [:] }
        return withDB([:]) { db in
            var out: [String: (mtime: Double, info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata)] = [:]
            let chunkSize = 200
            var start = 0
            while start < paths.count {
                let end = min(start + chunkSize, paths.count)
                let chunk = paths[start..<end]
                let placeholders = Array(repeating: "?", count: chunk.count).joined(separator: ",")
                let sql = """
                SELECT path, title, artist, album, album_artist, year, genre,
                       track_number, track_total, disc_number,
                       sample_rate, bits_per_sample, channels, total_frames, codec, mtime
                FROM local_tracks
                WHERE path IN (\(placeholders));
                """
                var stmt: OpaquePointer?
                if sqlite3_prepare_v2(db, sql, -1, &stmt, nil) == SQLITE_OK, let stmt {
                    for (offset, path) in chunk.enumerated() {
                        sqlite3_bind_text(stmt, Int32(offset + 1), path, -1, localLibrarySQLiteTransient)
                    }
                    while sqlite3_step(stmt) == SQLITE_ROW {
                        let path = String(cString: sqlite3_column_text(stmt, 0))
                        let meta = LocalAudioTrackMetadata(
                            title: columnString(stmt, 1) ?? "",
                            artist: columnString(stmt, 2) ?? "",
                            album: columnString(stmt, 3) ?? "",
                            albumArtist: columnString(stmt, 4) ?? "",
                            year: columnString(stmt, 5) ?? "",
                            genre: columnString(stmt, 6) ?? "",
                            trackNumber: Int(sqlite3_column_int(stmt, 7)),
                            trackTotal: Int(sqlite3_column_int(stmt, 8)),
                            discNumber: Int(sqlite3_column_int(stmt, 9)),
                            coverData: nil,
                            coverMime: ""
                        )
                        let info = LocalAudioFileInfo(
                            sampleRate: sqlite3_column_double(stmt, 10),
                            bitsPerSample: Int(sqlite3_column_int(stmt, 11)),
                            channels: Int(sqlite3_column_int(stmt, 12)),
                            totalFrames: UInt64(bitPattern: sqlite3_column_int64(stmt, 13)),
                            codec: columnString(stmt, 14) ?? ""
                        )
                        let mtime = sqlite3_column_double(stmt, 15)
                        out[path] = (mtime: mtime, info: info, metadata: meta)
                    }
                    sqlite3_finalize(stmt)
                }
                start = end
            }
            return out
        }
    }

    func totalTrackCount() -> Int {
        withDB(0) { db in
            var stmt: OpaquePointer?
            guard sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM local_tracks;", -1, &stmt, nil) == SQLITE_OK, let stmt else { return 0 }
            defer { sqlite3_finalize(stmt) }
            return sqlite3_step(stmt) == SQLITE_ROW ? Int(sqlite3_column_int64(stmt, 0)) : 0
        }
    }

    func search(query: String, limit: Int = 500) -> [LocalLibraryEntry] {
        guard let ftsQuery = Self.buildFTS5Query(query) else { return [] }
        return withDB([]) { db in
            let sql = """
            SELECT t.path, t.title, t.artist, t.album, t.album_artist, t.year, t.genre,
                   t.track_number, t.track_total, t.disc_number,
                   t.sample_rate, t.bits_per_sample, t.channels, t.total_frames, t.codec
            FROM local_tracks_fts f
            JOIN local_tracks t ON t.rowid = f.rowid
            WHERE local_tracks_fts MATCH ?
            ORDER BY bm25(local_tracks_fts), t.artist COLLATE NOCASE, t.album COLLATE NOCASE, t.track_number, t.title COLLATE NOCASE
            LIMIT ?;
            """
            var stmt: OpaquePointer?
            guard sqlite3_prepare_v2(db, sql, -1, &stmt, nil) == SQLITE_OK, let stmt else { return [] }
            defer { sqlite3_finalize(stmt) }
            sqlite3_bind_text(stmt, 1, ftsQuery, -1, localLibrarySQLiteTransient)
            sqlite3_bind_int(stmt, 2, Int32(max(1, limit)))
            return readEntries(from: stmt)
        }
    }

    static func buildFTS5Query(_ raw: String) -> String? {
        let tokens = raw
            .trimmingCharacters(in: .whitespacesAndNewlines)
            .split(whereSeparator: { $0.isWhitespace })
            .map { token -> String in
                token.replacingOccurrences(of: "\"", with: "")
            }
            .filter { !$0.isEmpty }
        guard !tokens.isEmpty else { return nil }
        return tokens.map { "\"\($0)\"*" }.joined(separator: " ")
    }

    private func migrate(_ db: OpaquePointer) {
        _ = exec(db, """
        CREATE TABLE IF NOT EXISTS local_tracks (
            path TEXT PRIMARY KEY NOT NULL,
            root_id TEXT NOT NULL,
            mtime REAL NOT NULL,
            size INTEGER NOT NULL,
            title TEXT NOT NULL DEFAULT '',
            artist TEXT NOT NULL DEFAULT '',
            album TEXT NOT NULL DEFAULT '',
            album_artist TEXT NOT NULL DEFAULT '',
            year TEXT NOT NULL DEFAULT '',
            genre TEXT NOT NULL DEFAULT '',
            track_number INTEGER NOT NULL DEFAULT 0,
            track_total INTEGER NOT NULL DEFAULT 0,
            disc_number INTEGER NOT NULL DEFAULT 0,
            sample_rate REAL NOT NULL DEFAULT 0,
            bits_per_sample INTEGER NOT NULL DEFAULT 0,
            channels INTEGER NOT NULL DEFAULT 0,
            total_frames INTEGER NOT NULL DEFAULT 0,
            codec TEXT NOT NULL DEFAULT ''
        );
        """)
        _ = exec(db, "CREATE INDEX IF NOT EXISTS idx_local_tracks_root ON local_tracks(root_id);")
        _ = exec(db, "CREATE INDEX IF NOT EXISTS idx_local_tracks_sort ON local_tracks(artist, album, track_number);")
        _ = exec(db, """
        CREATE VIRTUAL TABLE IF NOT EXISTS local_tracks_fts USING fts5(
            title, artist, album, codec, path,
            content='local_tracks',
            content_rowid='rowid',
            tokenize='unicode61 remove_diacritics 2'
        );
        """)
        _ = exec(db, """
        CREATE TRIGGER IF NOT EXISTS local_tracks_ai AFTER INSERT ON local_tracks BEGIN
            INSERT INTO local_tracks_fts(rowid, title, artist, album, codec, path)
            VALUES (new.rowid, new.title, new.artist, new.album, new.codec, new.path);
        END;
        """)
        _ = exec(db, """
        CREATE TRIGGER IF NOT EXISTS local_tracks_ad AFTER DELETE ON local_tracks BEGIN
            INSERT INTO local_tracks_fts(local_tracks_fts, rowid, title, artist, album, codec, path)
            VALUES ('delete', old.rowid, old.title, old.artist, old.album, old.codec, old.path);
        END;
        """)
        _ = exec(db, """
        CREATE TRIGGER IF NOT EXISTS local_tracks_au AFTER UPDATE ON local_tracks BEGIN
            INSERT INTO local_tracks_fts(local_tracks_fts, rowid, title, artist, album, codec, path)
            VALUES ('delete', old.rowid, old.title, old.artist, old.album, old.codec, old.path);
            INSERT INTO local_tracks_fts(rowid, title, artist, album, codec, path)
            VALUES (new.rowid, new.title, new.artist, new.album, new.codec, new.path);
        END;
        """)
        rebuildFTSIfNeeded(db)
        _ = exec(db, """
        CREATE TABLE IF NOT EXISTS local_playlists (
            id TEXT PRIMARY KEY NOT NULL,
            name TEXT NOT NULL,
            created_at REAL NOT NULL
        );
        """)
        _ = exec(db, """
        CREATE TABLE IF NOT EXISTS local_playlist_items (
            playlist_id TEXT NOT NULL,
            position INTEGER NOT NULL,
            path TEXT NOT NULL,
            PRIMARY KEY (playlist_id, position)
        );
        """)
        _ = exec(db, """
        CREATE TABLE IF NOT EXISTS local_queue_items (
            position INTEGER PRIMARY KEY NOT NULL,
            path TEXT NOT NULL
        );
        """)
        _ = exec(db, """
        CREATE TABLE IF NOT EXISTS local_queue_state (
            id INTEGER PRIMARY KEY CHECK (id = 1),
            current_index INTEGER,
            resume_seconds REAL NOT NULL DEFAULT 0,
            shuffle_enabled INTEGER NOT NULL DEFAULT 0,
            repeat_mode INTEGER NOT NULL DEFAULT 0
        );
        """)
    }

    private func rebuildFTSIfNeeded(_ db: OpaquePointer) {
        var hasTracks = false
        var stmt: OpaquePointer?
        if sqlite3_prepare_v2(db, "SELECT 1 FROM local_tracks LIMIT 1;", -1, &stmt, nil) == SQLITE_OK, let stmt {
            hasTracks = sqlite3_step(stmt) == SQLITE_ROW
            sqlite3_finalize(stmt)
        }
        guard hasTracks else { return }
        var ftsCount: Int64 = 0
        if sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM local_tracks_fts_docsize;", -1, &stmt, nil) == SQLITE_OK, let stmt {
            if sqlite3_step(stmt) == SQLITE_ROW {
                ftsCount = sqlite3_column_int64(stmt, 0)
            }
            sqlite3_finalize(stmt)
        }
        if ftsCount == 0 {
            _ = exec(db, "INSERT INTO local_tracks_fts(local_tracks_fts) VALUES('rebuild');")
        }
    }

    private func pathsForRoot(_ db: OpaquePointer, rootID: UUID) -> [String] {
        var stmt: OpaquePointer?
        guard sqlite3_prepare_v2(db, "SELECT path FROM local_tracks WHERE root_id = ?;", -1, &stmt, nil) == SQLITE_OK, let stmt else { return [] }
        defer { sqlite3_finalize(stmt) }
        sqlite3_bind_text(stmt, 1, rootID.uuidString, -1, localLibrarySQLiteTransient)
        var out: [String] = []
        while sqlite3_step(stmt) == SQLITE_ROW {
            if let p = columnString(stmt, 0) {
                out.append(p)
            }
        }
        return out
    }

    func readEntries(from stmt: OpaquePointer, positionPrefixIDs: Bool = false) -> [LocalLibraryEntry] {
        var out: [LocalLibraryEntry] = []
        while sqlite3_step(stmt) == SQLITE_ROW {
            guard let path = columnString(stmt, 0) else { continue }
            let url = URL(fileURLWithPath: path)
            let sampleRate = sqlite3_column_double(stmt, 10)
            let info: LocalAudioFileInfo? = sampleRate > 0 ? LocalAudioFileInfo(
                sampleRate: sampleRate,
                bitsPerSample: Int(sqlite3_column_int(stmt, 11)),
                channels: Int(sqlite3_column_int(stmt, 12)),
                totalFrames: UInt64(bitPattern: sqlite3_column_int64(stmt, 13)),
                codec: columnString(stmt, 14) ?? ""
            ) : nil
            let metadata: LocalAudioTrackMetadata? = sampleRate > 0 ? LocalAudioTrackMetadata(
                title: columnString(stmt, 1) ?? "",
                artist: columnString(stmt, 2) ?? "",
                album: columnString(stmt, 3) ?? "",
                albumArtist: columnString(stmt, 4) ?? "",
                year: columnString(stmt, 5) ?? "",
                genre: columnString(stmt, 6) ?? "",
                trackNumber: Int(sqlite3_column_int(stmt, 7)),
                trackTotal: Int(sqlite3_column_int(stmt, 8)),
                discNumber: Int(sqlite3_column_int(stmt, 9)),
                coverData: nil,
                coverMime: ""
            ) : nil
            out.append(LocalLibraryEntry(
                id: positionPrefixIDs ? "\(out.count):\(path)" : path,
                url: url,
                isDirectory: false,
                fileName: url.lastPathComponent,
                info: info,
                metadata: metadata
            ))
        }
        return out
    }

    @discardableResult
    func exec(_ db: OpaquePointer, _ sql: String) -> Bool {
        sqlite3_exec(db, sql, nil, nil, nil) == SQLITE_OK
    }

    func withTransaction(_ db: OpaquePointer, _ body: () -> Bool) -> Bool {
        guard exec(db, "BEGIN IMMEDIATE;") else { return false }
        if body(), exec(db, "COMMIT;") {
            return true
        }
        _ = exec(db, "ROLLBACK;")
        return false
    }

    func columnString(_ stmt: OpaquePointer, _ index: Int32) -> String? {
        guard let ptr = sqlite3_column_text(stmt, index) else { return nil }
        return String(cString: ptr)
    }
}
