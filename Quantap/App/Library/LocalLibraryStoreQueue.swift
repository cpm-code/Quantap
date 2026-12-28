import Foundation
import SQLite3

extension LocalLibraryStore {
    @discardableResult
    func saveQueueState(
        paths: [String],
        currentIndex: Int?,
        resumeSeconds: Double,
        shuffleEnabled: Bool,
        repeatMode: LocalLibraryRepeatMode
    ) -> Bool {
        saveQueueState(
            items: paths.map { LocalQueueItem(url: URL(fileURLWithPath: $0)) },
            currentIndex: currentIndex,
            resumeSeconds: resumeSeconds,
            shuffleEnabled: shuffleEnabled,
            repeatMode: repeatMode
        )
    }

    @discardableResult
    func saveQueueState(
        items: [LocalQueueItem],
        currentIndex: Int?,
        resumeSeconds: Double,
        shuffleEnabled: Bool,
        repeatMode: LocalLibraryRepeatMode
    ) -> Bool {
        withDB(false) { db in
            withTransaction(db) {
                guard exec(db, "DELETE FROM local_queue_items;") else { return false }
                if !items.isEmpty {
                    let insertSQL = """
                    INSERT INTO local_queue_items (
                        position, path, cue_start, cue_end, cue_title, cue_artist, cue_album, cue_track_number
                    ) VALUES (?, ?, ?, ?, ?, ?, ?, ?);
                    """
                    let okItems = withStatement(db, insertSQL, default: false) { insStmt in
                        for (pos, item) in items.enumerated() {
                            sqlite3_reset(insStmt)
                            sqlite3_clear_bindings(insStmt)
                            sqlite3_bind_int(insStmt, 1, Int32(pos))
                            bindText(insStmt, 2, item.url.path)
                            bindOptionalDouble(insStmt, 3, item.cueStartSeconds)
                            bindOptionalDouble(insStmt, 4, item.cueEndSeconds)
                            if item.cueStartSeconds != nil {
                                bindText(insStmt, 5, item.metadata?.title ?? "")
                                bindText(insStmt, 6, item.metadata?.artist ?? "")
                                bindText(insStmt, 7, item.metadata?.album ?? "")
                                sqlite3_bind_int(insStmt, 8, Int32(clamping: item.metadata?.trackNumber ?? 0))
                            } else {
                                sqlite3_bind_null(insStmt, 5)
                                sqlite3_bind_null(insStmt, 6)
                                sqlite3_bind_null(insStmt, 7)
                                sqlite3_bind_null(insStmt, 8)
                            }
                            if sqlite3_step(insStmt) != SQLITE_DONE {
                                return false
                            }
                        }
                        return true
                    }
                    guard okItems else { return false }
                }
                let stateSQL = """
                INSERT INTO local_queue_state (id, current_index, resume_seconds, shuffle_enabled, repeat_mode)
                VALUES (1, ?, ?, ?, ?)
                ON CONFLICT(id) DO UPDATE SET
                    current_index = excluded.current_index,
                    resume_seconds = excluded.resume_seconds,
                    shuffle_enabled = excluded.shuffle_enabled,
                    repeat_mode = excluded.repeat_mode;
                """
                return withStatement(db, stateSQL, default: false) { stateStmt in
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
    }

    @discardableResult
    func savePlaybackPosition(currentIndex: Int?, resumeSeconds: Double) -> Bool {
        withDB(false) { db in
            let stateSQL = """
            INSERT INTO local_queue_state (id, current_index, resume_seconds, shuffle_enabled, repeat_mode)
            VALUES (1, ?, ?, 0, 0)
            ON CONFLICT(id) DO UPDATE SET
                current_index = excluded.current_index,
                resume_seconds = excluded.resume_seconds;
            """
            return withStatement(db, stateSQL, default: false) { stateStmt in
                if let currentIndex {
                    sqlite3_bind_int(stateStmt, 1, Int32(currentIndex))
                } else {
                    sqlite3_bind_null(stateStmt, 1)
                }
                sqlite3_bind_double(stateStmt, 2, max(0, resumeSeconds))
                return sqlite3_step(stateStmt) == SQLITE_DONE
            }
        }
    }

    func loadQueueState() -> LocalQueueSnapshot {
        let empty = LocalQueueSnapshot(items: [], currentIndex: nil, resumeSeconds: 0, shuffleEnabled: false, repeatMode: .off)
        return withDB(empty) { db in
            let itemsSQL = """
            SELECT q.path, t.title, t.artist, t.album, t.album_artist, t.year, t.genre,
                   t.track_number, t.track_total, t.disc_number,
                   t.sample_rate, t.bits_per_sample, t.channels, t.total_frames, t.codec,
                   t.rg_track_db, t.rg_album_db, t.rg_track_peak, t.rg_album_peak,
                   q.cue_start, q.cue_end, q.cue_title, q.cue_artist, q.cue_album, q.cue_track_number
            FROM local_queue_items q
            LEFT JOIN local_tracks t ON t.path = q.path
            ORDER BY q.position ASC;
            """
            let items: [LocalLibraryEntry] = withStatement(db, itemsSQL, default: []) { itemsStmt in
                readCueAwareEntries(from: itemsStmt, positionPrefixAllIDs: false)
            }
            var currentIndex: Int?
            var resumeSeconds: Double = 0
            var shuffleEnabled = false
            var repeatMode: LocalLibraryRepeatMode = .off
            withStatement(
                db,
                "SELECT current_index, resume_seconds, shuffle_enabled, repeat_mode FROM local_queue_state WHERE id = 1;",
                default: ()
            ) { stateStmt in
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

    func readCueAwareEntries(from stmt: OpaquePointer, positionPrefixAllIDs: Bool) -> [LocalLibraryEntry] {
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
            let rg = readReplayGain(from: stmt, startingAt: 15)
            let cueStart = columnOptionalDouble(stmt, 19)
            let cueEnd = columnOptionalDouble(stmt, 20)
            let metadata: LocalAudioTrackMetadata? = if cueStart != nil {
                LocalAudioTrackMetadata(
                    title: columnString(stmt, 21) ?? "",
                    artist: columnString(stmt, 22) ?? "",
                    album: columnString(stmt, 23) ?? "",
                    albumArtist: columnString(stmt, 4) ?? "",
                    year: columnString(stmt, 5) ?? "",
                    genre: columnString(stmt, 6) ?? "",
                    trackNumber: Int(sqlite3_column_int(stmt, 24)),
                    trackTotal: Int(sqlite3_column_int(stmt, 8)),
                    discNumber: Int(sqlite3_column_int(stmt, 9)),
                    coverData: nil,
                    coverMime: "",
                    replayGain: rg
                )
            } else if sampleRate > 0 {
                LocalAudioTrackMetadata(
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
                    coverMime: "",
                    replayGain: rg
                )
            } else {
                nil
            }
            let id = if let cueStart {
                "\(out.count):\(path)#cue-\(cueStart)"
            } else if positionPrefixAllIDs {
                "\(out.count):\(path)"
            } else {
                path
            }
            out.append(LocalLibraryEntry(
                id: id,
                url: url,
                isDirectory: false,
                fileName: url.lastPathComponent,
                info: info,
                metadata: metadata,
                cueStartSeconds: cueStart,
                cueEndSeconds: cueEnd
            ))
        }
        return out
    }
}
