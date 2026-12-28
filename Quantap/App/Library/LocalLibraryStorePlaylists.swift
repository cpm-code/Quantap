import Foundation
import SQLite3

extension LocalLibraryStore {
    func loadPlaylists() -> [LocalLibraryPlaylist] {
        withDB([]) { db in
            let sql = "SELECT id, name, created_at FROM local_playlists ORDER BY created_at ASC;"
            return withStatement(db, sql, default: []) { stmt in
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
    }

    @discardableResult
    func createPlaylist(name: String) -> LocalLibraryPlaylist? {
        let playlist = LocalLibraryPlaylist(id: UUID(), name: name, createdAt: Date())
        return withDB(nil) { db in
            withStatement(db, "INSERT INTO local_playlists (id, name, created_at) VALUES (?, ?, ?);", default: nil) { stmt in
                bindText(stmt, 1, playlist.id.uuidString)
                bindText(stmt, 2, playlist.name)
                sqlite3_bind_double(stmt, 3, playlist.createdAt.timeIntervalSince1970)
                return sqlite3_step(stmt) == SQLITE_DONE ? playlist : nil
            }
        }
    }

    @discardableResult
    func renamePlaylist(id: UUID, name: String) -> Bool {
        withDB(false) { db in
            withStatement(db, "UPDATE local_playlists SET name = ? WHERE id = ?;", default: false) { stmt in
                bindText(stmt, 1, name)
                bindText(stmt, 2, id.uuidString)
                return sqlite3_step(stmt) == SQLITE_DONE
            }
        }
    }

    @discardableResult
    func deletePlaylist(id: UUID) -> Bool {
        withDB(false) { db in
            withTransaction(db) {
                let ok1 = withStatement(db, "DELETE FROM local_playlist_items WHERE playlist_id = ?;", default: false) { stmt in
                    bindText(stmt, 1, id.uuidString)
                    return sqlite3_step(stmt) == SQLITE_DONE
                }
                guard ok1 else { return false }
                return withStatement(db, "DELETE FROM local_playlists WHERE id = ?;", default: false) { stmt in
                    bindText(stmt, 1, id.uuidString)
                    return sqlite3_step(stmt) == SQLITE_DONE
                }
            }
        }
    }

    @discardableResult
    func addTrack(path: String, toPlaylist id: UUID) -> Bool {
        let url = URL(fileURLWithPath: path)
        return addTrack(
            LocalLibraryEntry(id: path, url: url, isDirectory: false, fileName: url.lastPathComponent),
            toPlaylist: id
        )
    }

    @discardableResult
    func addTrack(_ entry: LocalLibraryEntry, toPlaylist id: UUID) -> Bool {
        withDB(false) { db in
            withTransaction(db) {
                let nextPos: Int? = withStatement(
                    db,
                    "SELECT COALESCE(MAX(position) + 1, 0) FROM local_playlist_items WHERE playlist_id = ?;",
                    default: nil
                ) { qStmt in
                    bindText(qStmt, 1, id.uuidString)
                    return sqlite3_step(qStmt) == SQLITE_ROW ? Int(sqlite3_column_int64(qStmt, 0)) : 0
                }
                guard let nextPos else { return false }
                let sql = """
                INSERT INTO local_playlist_items (
                    playlist_id, position, path, cue_start, cue_end, cue_title, cue_artist, cue_album, cue_track_number
                ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);
                """
                return withStatement(db, sql, default: false) { stmt in
                    bindText(stmt, 1, id.uuidString)
                    sqlite3_bind_int(stmt, 2, Int32(nextPos))
                    bindText(stmt, 3, entry.url.path)
                    bindOptionalDouble(stmt, 4, entry.cueStartSeconds)
                    bindOptionalDouble(stmt, 5, entry.cueEndSeconds)
                    if entry.cueStartSeconds != nil {
                        bindText(stmt, 6, entry.metadata?.title ?? "")
                        bindText(stmt, 7, entry.metadata?.artist ?? "")
                        bindText(stmt, 8, entry.metadata?.album ?? "")
                        sqlite3_bind_int(stmt, 9, Int32(clamping: entry.metadata?.trackNumber ?? 0))
                    } else {
                        sqlite3_bind_null(stmt, 6)
                        sqlite3_bind_null(stmt, 7)
                        sqlite3_bind_null(stmt, 8)
                        sqlite3_bind_null(stmt, 9)
                    }
                    return sqlite3_step(stmt) == SQLITE_DONE
                }
            }
        }
    }

    @discardableResult
    func removeTrack(at index: Int, fromPlaylist id: UUID) -> Bool {
        guard index >= 0 else { return false }
        return withDB(false) { db in
            let targetPos: Int? = withStatement(
                db,
                "SELECT position FROM local_playlist_items WHERE playlist_id = ? ORDER BY position ASC LIMIT 1 OFFSET ?;",
                default: nil
            ) { qStmt in
                bindText(qStmt, 1, id.uuidString)
                sqlite3_bind_int(qStmt, 2, Int32(index))
                return sqlite3_step(qStmt) == SQLITE_ROW ? Int(sqlite3_column_int(qStmt, 0)) : nil
            }
            guard let targetPos else { return false }
            return withTransaction(db) {
                let okDel = withStatement(
                    db,
                    "DELETE FROM local_playlist_items WHERE playlist_id = ? AND position = ?;",
                    default: false
                ) { stmt in
                    bindText(stmt, 1, id.uuidString)
                    sqlite3_bind_int(stmt, 2, Int32(targetPos))
                    return sqlite3_step(stmt) == SQLITE_DONE
                }
                guard okDel else { return false }
                // Negate before shifting so PRIMARY KEY (playlist_id, position) never collides mid-UPDATE.
                let okNeg = withStatement(
                    db,
                    "UPDATE local_playlist_items SET position = -position WHERE playlist_id = ? AND position > ?;",
                    default: false
                ) { stmt in
                    bindText(stmt, 1, id.uuidString)
                    sqlite3_bind_int(stmt, 2, Int32(targetPos))
                    return sqlite3_step(stmt) == SQLITE_DONE
                }
                guard okNeg else { return false }
                return withStatement(
                    db,
                    "UPDATE local_playlist_items SET position = -position - 1 WHERE playlist_id = ? AND position < 0;",
                    default: false
                ) { stmt in
                    bindText(stmt, 1, id.uuidString)
                    return sqlite3_step(stmt) == SQLITE_DONE
                }
            }
        }
    }

    func playlistEntries(id: UUID) -> [LocalLibraryEntry] {
        withDB([]) { db in
            let sql = """
            SELECT i.path, t.title, t.artist, t.album, t.album_artist, t.year, t.genre,
                   t.track_number, t.track_total, t.disc_number,
                   t.sample_rate, t.bits_per_sample, t.channels, t.total_frames, t.codec,
                   t.rg_track_db, t.rg_album_db, t.rg_track_peak, t.rg_album_peak,
                   i.cue_start, i.cue_end, i.cue_title, i.cue_artist, i.cue_album, i.cue_track_number
            FROM local_playlist_items i
            LEFT JOIN local_tracks t ON t.path = i.path
            WHERE i.playlist_id = ?
            ORDER BY i.position ASC;
            """
            return withStatement(db, sql, default: []) { stmt in
                bindText(stmt, 1, id.uuidString)
                return readCueAwareEntries(from: stmt, positionPrefixAllIDs: true)
            }
        }
    }
}
