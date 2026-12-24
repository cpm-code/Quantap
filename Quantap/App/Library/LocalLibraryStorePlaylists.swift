import Foundation
import SQLite3

extension LocalLibraryStore {
    func loadPlaylists() -> [LocalLibraryPlaylist] {
        withDB([]) { db in
            let sql = "SELECT id, name, created_at FROM local_playlists ORDER BY created_at ASC;"
            var stmt: OpaquePointer?
            guard sqlite3_prepare_v2(db, sql, -1, &stmt, nil) == SQLITE_OK, let stmt else { return [] }
            defer { sqlite3_finalize(stmt) }
            var out: [LocalLibraryPlaylist] = []
            while sqlite3_step(stmt) == SQLITE_ROW {
                guard let idStr = columnString(stmt, 0),
                      let id = UUID(uuidString: idStr),
                      let name = columnString(stmt, 1)
                else { continue }
                let created = Date(timeIntervalSince1970: sqlite3_column_double(stmt, 2))
                out.append(LocalLibraryPlaylist(id: id, name: name, createdAt: created))
            }
            return out
        }
    }

    @discardableResult
    func createPlaylist(name: String) -> LocalLibraryPlaylist? {
        let playlist = LocalLibraryPlaylist(id: UUID(), name: name, createdAt: Date())
        return withDB(nil) { db in
            var stmt: OpaquePointer?
            guard sqlite3_prepare_v2(db, "INSERT INTO local_playlists (id, name, created_at) VALUES (?, ?, ?);", -1, &stmt, nil) == SQLITE_OK,
                  let stmt
            else { return nil }
            defer { sqlite3_finalize(stmt) }
            sqlite3_bind_text(stmt, 1, playlist.id.uuidString, -1, localLibrarySQLiteTransient)
            sqlite3_bind_text(stmt, 2, playlist.name, -1, localLibrarySQLiteTransient)
            sqlite3_bind_double(stmt, 3, playlist.createdAt.timeIntervalSince1970)
            return sqlite3_step(stmt) == SQLITE_DONE ? playlist : nil
        }
    }

    @discardableResult
    func renamePlaylist(id: UUID, name: String) -> Bool {
        withDB(false) { db in
            var stmt: OpaquePointer?
            guard sqlite3_prepare_v2(db, "UPDATE local_playlists SET name = ? WHERE id = ?;", -1, &stmt, nil) == SQLITE_OK,
                  let stmt
            else { return false }
            defer { sqlite3_finalize(stmt) }
            sqlite3_bind_text(stmt, 1, name, -1, localLibrarySQLiteTransient)
            sqlite3_bind_text(stmt, 2, id.uuidString, -1, localLibrarySQLiteTransient)
            return sqlite3_step(stmt) == SQLITE_DONE
        }
    }

    func deletePlaylist(id: UUID) {
        withDB(()) { db in
            _ = withTransaction(db) {
                var stmt: OpaquePointer?
                guard sqlite3_prepare_v2(db, "DELETE FROM local_playlist_items WHERE playlist_id = ?;", -1, &stmt, nil) == SQLITE_OK,
                      let stmt
                else { return false }
                sqlite3_bind_text(stmt, 1, id.uuidString, -1, localLibrarySQLiteTransient)
                let ok1 = sqlite3_step(stmt) == SQLITE_DONE
                sqlite3_finalize(stmt)
                guard ok1 else { return false }

                var stmt2: OpaquePointer?
                guard sqlite3_prepare_v2(db, "DELETE FROM local_playlists WHERE id = ?;", -1, &stmt2, nil) == SQLITE_OK,
                      let stmt2
                else { return false }
                sqlite3_bind_text(stmt2, 1, id.uuidString, -1, localLibrarySQLiteTransient)
                let ok2 = sqlite3_step(stmt2) == SQLITE_DONE
                sqlite3_finalize(stmt2)
                return ok2
            }
        }
    }

    func addTrack(path: String, toPlaylist id: UUID) {
        withDB(()) { db in
            _ = withTransaction(db) {
                var nextPos = 0
                var qStmt: OpaquePointer?
                guard sqlite3_prepare_v2(
                    db,
                    "SELECT COALESCE(MAX(position) + 1, 0) FROM local_playlist_items WHERE playlist_id = ?;",
                    -1,
                    &qStmt,
                    nil
                ) == SQLITE_OK, let qStmt else {
                    return false
                }
                sqlite3_bind_text(qStmt, 1, id.uuidString, -1, localLibrarySQLiteTransient)
                if sqlite3_step(qStmt) == SQLITE_ROW {
                    nextPos = Int(sqlite3_column_int64(qStmt, 0))
                }
                sqlite3_finalize(qStmt)

                var stmt: OpaquePointer?
                guard sqlite3_prepare_v2(
                    db,
                    "INSERT INTO local_playlist_items (playlist_id, position, path) VALUES (?, ?, ?);",
                    -1,
                    &stmt,
                    nil
                ) == SQLITE_OK, let stmt else {
                    return false
                }
                defer { sqlite3_finalize(stmt) }
                sqlite3_bind_text(stmt, 1, id.uuidString, -1, localLibrarySQLiteTransient)
                sqlite3_bind_int(stmt, 2, Int32(nextPos))
                sqlite3_bind_text(stmt, 3, path, -1, localLibrarySQLiteTransient)
                return sqlite3_step(stmt) == SQLITE_DONE
            }
        }
    }

    func removeTrack(at index: Int, fromPlaylist id: UUID) {
        withDB(()) { db in
            var paths: [String] = []
            var qStmt: OpaquePointer?
            if sqlite3_prepare_v2(
                db,
                "SELECT path FROM local_playlist_items WHERE playlist_id = ? ORDER BY position ASC;",
                -1,
                &qStmt,
                nil
            ) == SQLITE_OK, let qStmt {
                sqlite3_bind_text(qStmt, 1, id.uuidString, -1, localLibrarySQLiteTransient)
                while sqlite3_step(qStmt) == SQLITE_ROW {
                    if let p = columnString(qStmt, 0) {
                        paths.append(p)
                    }
                }
                sqlite3_finalize(qStmt)
            }
            guard paths.indices.contains(index) else { return }
            paths.remove(at: index)
            _ = withTransaction(db) {
                var delStmt: OpaquePointer?
                guard sqlite3_prepare_v2(db, "DELETE FROM local_playlist_items WHERE playlist_id = ?;", -1, &delStmt, nil) == SQLITE_OK,
                      let delStmt
                else { return false }
                sqlite3_bind_text(delStmt, 1, id.uuidString, -1, localLibrarySQLiteTransient)
                let okDel = sqlite3_step(delStmt) == SQLITE_DONE
                sqlite3_finalize(delStmt)
                guard okDel else { return false }

                var insStmt: OpaquePointer?
                guard sqlite3_prepare_v2(db, "INSERT INTO local_playlist_items (playlist_id, position, path) VALUES (?, ?, ?);", -1, &insStmt, nil) == SQLITE_OK,
                      let insStmt
                else { return false }
                defer { sqlite3_finalize(insStmt) }
                for (pos, path) in paths.enumerated() {
                    sqlite3_reset(insStmt)
                    sqlite3_bind_text(insStmt, 1, id.uuidString, -1, localLibrarySQLiteTransient)
                    sqlite3_bind_int(insStmt, 2, Int32(pos))
                    sqlite3_bind_text(insStmt, 3, path, -1, localLibrarySQLiteTransient)
                    if sqlite3_step(insStmt) != SQLITE_DONE {
                        return false
                    }
                }
                return true
            }
        }
    }

    func playlistEntries(id: UUID) -> [LocalLibraryEntry] {
        withDB([]) { db in
            let sql = """
            SELECT i.path, t.title, t.artist, t.album, t.album_artist, t.year, t.genre,
                   t.track_number, t.track_total, t.disc_number,
                   t.sample_rate, t.bits_per_sample, t.channels, t.total_frames, t.codec
            FROM local_playlist_items i
            LEFT JOIN local_tracks t ON t.path = i.path
            WHERE i.playlist_id = ?
            ORDER BY i.position ASC;
            """
            var stmt: OpaquePointer?
            guard sqlite3_prepare_v2(db, sql, -1, &stmt, nil) == SQLITE_OK, let stmt else { return [] }
            defer { sqlite3_finalize(stmt) }
            sqlite3_bind_text(stmt, 1, id.uuidString, -1, localLibrarySQLiteTransient)
            return readEntries(from: stmt, positionPrefixIDs: true)
        }
    }

    @discardableResult
    func saveQueueState(
        paths: [String],
        currentIndex: Int?,
        resumeSeconds: Double,
        shuffleEnabled: Bool,
        repeatMode: LocalLibraryRepeatMode
    ) -> Bool {
        withDB(false) { db in
            withTransaction(db) {
                guard exec(db, "DELETE FROM local_queue_items;") else { return false }
                if !paths.isEmpty {
                    var insStmt: OpaquePointer?
                    guard sqlite3_prepare_v2(db, "INSERT INTO local_queue_items (position, path) VALUES (?, ?);", -1, &insStmt, nil) == SQLITE_OK,
                          let insStmt
                    else { return false }
                    defer { sqlite3_finalize(insStmt) }
                    for (pos, path) in paths.enumerated() {
                        sqlite3_reset(insStmt)
                        sqlite3_bind_int(insStmt, 1, Int32(pos))
                        sqlite3_bind_text(insStmt, 2, path, -1, localLibrarySQLiteTransient)
                        if sqlite3_step(insStmt) != SQLITE_DONE {
                            return false
                        }
                    }
                }
                var stateStmt: OpaquePointer?
                let stateSQL = """
                INSERT INTO local_queue_state (id, current_index, resume_seconds, shuffle_enabled, repeat_mode)
                VALUES (1, ?, ?, ?, ?)
                ON CONFLICT(id) DO UPDATE SET
                    current_index = excluded.current_index,
                    resume_seconds = excluded.resume_seconds,
                    shuffle_enabled = excluded.shuffle_enabled,
                    repeat_mode = excluded.repeat_mode;
                """
                guard sqlite3_prepare_v2(db, stateSQL, -1, &stateStmt, nil) == SQLITE_OK, let stateStmt else {
                    return false
                }
                defer { sqlite3_finalize(stateStmt) }
                if let currentIndex {
                    sqlite3_bind_int(stateStmt, 1, Int32(currentIndex))
                } else {
                    sqlite3_bind_null(stateStmt, 1)
                }
                sqlite3_bind_double(stateStmt, 2, max(0, resumeSeconds))
                sqlite3_bind_int(stateStmt, 3, shuffleEnabled ? 1 : 0)
                sqlite3_bind_int(stateStmt, 4, Int32(repeatMode.rawValue))
                return sqlite3_step(stateStmt) == SQLITE_DONE
            }
        }
    }

    @discardableResult
    func savePlaybackPosition(currentIndex: Int?, resumeSeconds: Double) -> Bool {
        withDB(false) { db in
            var stateStmt: OpaquePointer?
            let stateSQL = """
            INSERT INTO local_queue_state (id, current_index, resume_seconds, shuffle_enabled, repeat_mode)
            VALUES (1, ?, ?, 0, 0)
            ON CONFLICT(id) DO UPDATE SET
                current_index = excluded.current_index,
                resume_seconds = excluded.resume_seconds;
            """
            guard sqlite3_prepare_v2(db, stateSQL, -1, &stateStmt, nil) == SQLITE_OK, let stateStmt else {
                return false
            }
            defer { sqlite3_finalize(stateStmt) }
            if let currentIndex {
                sqlite3_bind_int(stateStmt, 1, Int32(currentIndex))
            } else {
                sqlite3_bind_null(stateStmt, 1)
            }
            sqlite3_bind_double(stateStmt, 2, max(0, resumeSeconds))
            return sqlite3_step(stateStmt) == SQLITE_DONE
        }
    }

    func loadQueueState() -> LocalQueueSnapshot {
        let empty = LocalQueueSnapshot(items: [], currentIndex: nil, resumeSeconds: 0, shuffleEnabled: false, repeatMode: .off)
        return withDB(empty) { db in
            let itemsSQL = """
            SELECT q.path, t.title, t.artist, t.album, t.album_artist, t.year, t.genre,
                   t.track_number, t.track_total, t.disc_number,
                   t.sample_rate, t.bits_per_sample, t.channels, t.total_frames, t.codec
            FROM local_queue_items q
            LEFT JOIN local_tracks t ON t.path = q.path
            ORDER BY q.position ASC;
            """
            var items: [LocalLibraryEntry] = []
            var itemsStmt: OpaquePointer?
            if sqlite3_prepare_v2(db, itemsSQL, -1, &itemsStmt, nil) == SQLITE_OK, let itemsStmt {
                items = readEntries(from: itemsStmt)
                sqlite3_finalize(itemsStmt)
            }
            var currentIndex: Int?
            var resumeSeconds: Double = 0
            var shuffleEnabled = false
            var repeatMode: LocalLibraryRepeatMode = .off
            var stateStmt: OpaquePointer?
            if sqlite3_prepare_v2(
                db,
                "SELECT current_index, resume_seconds, shuffle_enabled, repeat_mode FROM local_queue_state WHERE id = 1;",
                -1,
                &stateStmt,
                nil
            ) == SQLITE_OK, let stateStmt {
                if sqlite3_step(stateStmt) == SQLITE_ROW {
                    if sqlite3_column_type(stateStmt, 0) != SQLITE_NULL {
                        let idx = Int(sqlite3_column_int(stateStmt, 0))
                        if items.indices.contains(idx) {
                            currentIndex = idx
                        }
                    }
                    resumeSeconds = max(0, sqlite3_column_double(stateStmt, 1))
                    shuffleEnabled = sqlite3_column_int(stateStmt, 2) != 0
                    repeatMode = LocalLibraryRepeatMode(rawValue: Int(sqlite3_column_int(stateStmt, 3))) ?? .off
                }
                sqlite3_finalize(stateStmt)
            }
            return LocalQueueSnapshot(
                items: items,
                currentIndex: currentIndex,
                resumeSeconds: resumeSeconds,
                shuffleEnabled: shuffleEnabled,
                repeatMode: repeatMode
            )
        }
    }
}
