import Foundation
import SQLite3

extension LocalLibraryStore {
    func migrate(_ db: OpaquePointer) {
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
            codec TEXT NOT NULL DEFAULT '',
            rg_track_db REAL,
            rg_album_db REAL,
            rg_track_peak REAL,
            rg_album_peak REAL
        );
        """)
        let addedRG = ensureColumns(db, table: "local_tracks", columns: [
            ("rg_track_db", "REAL"),
        ])
        ensureColumns(db, table: "local_tracks", columns: [
            ("rg_album_db", "REAL"),
            ("rg_track_peak", "REAL"),
            ("rg_album_peak", "REAL"),
        ])
        if addedRG {
            _ = exec(db, "UPDATE local_tracks SET mtime = -1;")
        }
        _ = exec(db, "CREATE INDEX IF NOT EXISTS idx_local_tracks_root ON local_tracks(root_id);")
        _ = exec(db, "CREATE INDEX IF NOT EXISTS idx_local_tracks_sort ON local_tracks(artist, album, track_number);")
        _ = exec(db, "CREATE INDEX IF NOT EXISTS idx_local_tracks_album_nocase ON local_tracks(album COLLATE NOCASE, disc_number, track_number, path);")
        _ = exec(db, "CREATE INDEX IF NOT EXISTS idx_local_tracks_artist_nocase ON local_tracks(artist COLLATE NOCASE, album COLLATE NOCASE, disc_number, track_number, path);")
        _ = exec(db, """
        CREATE INDEX IF NOT EXISTS idx_local_tracks_album_resolved
            ON local_tracks(album COLLATE NOCASE, COALESCE(NULLIF(album_artist, ''), artist) COLLATE NOCASE, disc_number, track_number, path)
            WHERE album != '';
        """)
        _ = exec(db, """
        CREATE INDEX IF NOT EXISTS idx_local_tracks_artist_resolved
            ON local_tracks(COALESCE(NULLIF(album_artist, ''), artist) COLLATE NOCASE, album COLLATE NOCASE, disc_number, track_number, path);
        """)
        _ = exec(db, """
        CREATE INDEX IF NOT EXISTS idx_local_tracks_hires
            ON local_tracks(artist COLLATE NOCASE, album COLLATE NOCASE, disc_number, track_number, path)
            WHERE sample_rate >= 88200 OR bits_per_sample >= 24;
        """)
        _ = exec(db, """
        CREATE INDEX IF NOT EXISTS idx_local_tracks_hires_codec
            ON local_tracks(UPPER(codec), artist COLLATE NOCASE, album COLLATE NOCASE, disc_number, track_number, path)
            WHERE sample_rate >= 88200 OR bits_per_sample >= 24;
        """)
        migrateFTS5Schema(db)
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
        ensureColumns(db, table: "local_playlist_items", columns: [
            ("cue_start", "REAL"),
            ("cue_end", "REAL"),
            ("cue_title", "TEXT"),
            ("cue_artist", "TEXT"),
            ("cue_album", "TEXT"),
            ("cue_track_number", "INTEGER"),
        ])
        _ = exec(db, """
        CREATE TABLE IF NOT EXISTS local_queue_items (
            position INTEGER PRIMARY KEY NOT NULL,
            path TEXT NOT NULL,
            cue_start REAL,
            cue_end REAL,
            cue_title TEXT,
            cue_artist TEXT,
            cue_album TEXT,
            cue_track_number INTEGER
        );
        """)
        ensureColumns(db, table: "local_queue_items", columns: [
            ("cue_start", "REAL"),
            ("cue_end", "REAL"),
            ("cue_title", "TEXT"),
            ("cue_artist", "TEXT"),
            ("cue_album", "TEXT"),
            ("cue_track_number", "INTEGER"),
        ])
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

    private func migrateFTS5Schema(_ db: OpaquePointer) {
        let ftsCols: Set<String> = withStatement(db, "PRAGMA table_info(local_tracks_fts);", default: []) { stmt in
            var names: Set<String> = []
            while sqlite3_step(stmt) == SQLITE_ROW {
                if let name = columnString(stmt, 1) {
                    names.insert(name)
                }
            }
            return names
        }
        let needsUpgrade = !ftsCols.isEmpty && (!ftsCols.contains("album_artist") || !ftsCols.contains("genre"))
        if needsUpgrade {
            _ = exec(db, "DROP TRIGGER IF EXISTS local_tracks_ai;")
            _ = exec(db, "DROP TRIGGER IF EXISTS local_tracks_ad;")
            _ = exec(db, "DROP TRIGGER IF EXISTS local_tracks_au;")
            _ = exec(db, "DROP TABLE IF EXISTS local_tracks_fts;")
        }
        _ = exec(db, """
        CREATE VIRTUAL TABLE IF NOT EXISTS local_tracks_fts USING fts5(
            title, artist, album, album_artist, genre, codec, path,
            content='local_tracks',
            content_rowid='rowid',
            tokenize='unicode61 remove_diacritics 2'
        );
        """)
        _ = exec(db, """
        CREATE TRIGGER IF NOT EXISTS local_tracks_ai AFTER INSERT ON local_tracks BEGIN
            INSERT INTO local_tracks_fts(rowid, title, artist, album, album_artist, genre, codec, path)
            VALUES (new.rowid, new.title, new.artist, new.album, new.album_artist, new.genre, new.codec, new.path);
        END;
        """)
        _ = exec(db, """
        CREATE TRIGGER IF NOT EXISTS local_tracks_ad AFTER DELETE ON local_tracks BEGIN
            INSERT INTO local_tracks_fts(local_tracks_fts, rowid, title, artist, album, album_artist, genre, codec, path)
            VALUES ('delete', old.rowid, old.title, old.artist, old.album, old.album_artist, old.genre, old.codec, old.path);
        END;
        """)
        _ = exec(db, """
        CREATE TRIGGER IF NOT EXISTS local_tracks_au AFTER UPDATE ON local_tracks BEGIN
            INSERT INTO local_tracks_fts(local_tracks_fts, rowid, title, artist, album, album_artist, genre, codec, path)
            VALUES ('delete', old.rowid, old.title, old.artist, old.album, old.album_artist, old.genre, old.codec, old.path);
            INSERT INTO local_tracks_fts(rowid, title, artist, album, album_artist, genre, codec, path)
            VALUES (new.rowid, new.title, new.artist, new.album, new.album_artist, new.genre, new.codec, new.path);
        END;
        """)
        rebuildFTSIfNeeded(db, force: needsUpgrade)
    }

    private func rebuildFTSIfNeeded(_ db: OpaquePointer, force: Bool = false) {
        let hasTracks = withStatement(db, "SELECT 1 FROM local_tracks LIMIT 1;", default: false) { stmt in
            sqlite3_step(stmt) == SQLITE_ROW
        }
        guard hasTracks else { return }
        if force {
            _ = exec(db, "INSERT INTO local_tracks_fts(local_tracks_fts) VALUES('rebuild');")
            return
        }
        let ftsCount: Int64 = withStatement(db, "SELECT COUNT(*) FROM local_tracks_fts_docsize;", default: 0) { stmt in
            sqlite3_step(stmt) == SQLITE_ROW ? sqlite3_column_int64(stmt, 0) : 0
        }
        if ftsCount == 0 {
            _ = exec(db, "INSERT INTO local_tracks_fts(local_tracks_fts) VALUES('rebuild');")
        }
    }

    @discardableResult
    private func ensureColumns(_ db: OpaquePointer, table: String, columns: [(name: String, definition: String)]) -> Bool {
        let existing: Set<String> = withStatement(db, "PRAGMA table_info(\(table));", default: []) { stmt in
            var names: Set<String> = []
            while sqlite3_step(stmt) == SQLITE_ROW {
                if let name = columnString(stmt, 1) {
                    names.insert(name)
                }
            }
            return names
        }
        var addedAny = false
        for (name, definition) in columns where !existing.contains(name) {
            if exec(db, "ALTER TABLE \(table) ADD COLUMN \(name) \(definition);") {
                addedAny = true
            }
        }
        return addedAny
    }

    func pathsForRoot(_ db: OpaquePointer, rootID: UUID) -> [String] {
        withStatement(db, "SELECT path FROM local_tracks WHERE root_id = ?;", default: []) { stmt in
            bindText(stmt, 1, rootID.uuidString)
            var out: [String] = []
            while sqlite3_step(stmt) == SQLITE_ROW {
                if let p = columnString(stmt, 0) {
                    out.append(p)
                }
            }
            return out
        }
    }
}
