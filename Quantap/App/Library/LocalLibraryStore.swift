import Darwin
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
final class LocalLibraryStore: Sendable {
    static let shared = LocalLibraryStore(url: TrackRateStore.defaultURL(), deferOpen: true)

    private struct DBBox: Sendable {
        var handleRef: SendableOpaquePointer?
        var opened = false
        var fileDev: Int32?
        var fileIno: UInt64?
        var removedRootIDs: Set<UUID> = []

        var handle: OpaquePointer? {
            get { handleRef?.pointer }
            set { handleRef = newValue.map(SendableOpaquePointer.init) }
        }
    }

    private let url: URL
    private let dbLock = Mutex(DBBox())

    init(url: URL = TrackRateStore.defaultURL(), deferOpen: Bool = false) {
        self.url = url
        if !deferOpen {
            dbLock.withLock { ensureOpenLocked(&$0) }
        }
    }

    private static func statInode(atPath path: String) -> (dev: Int32, ino: UInt64)? {
        var st = stat()
        guard Darwin.fstatat(AT_FDCWD, path, &st, 0) == 0 else { return nil }
        return (st.st_dev, st.st_ino)
    }

    private static func removeSQLiteSidecars(atPath path: String) {
        let fm = FileManager.default
        for suffix in ["-wal", "-shm", "-journal"] {
            try? fm.removeItem(atPath: path + suffix)
        }
    }

    private static func isCorruptErrorCode(_ code: Int32) -> Bool {
        let primary = code & 0xFF
        return primary == SQLITE_CORRUPT || primary == SQLITE_NOTADB
    }

    private func openAndVerifyHandle(dbPath: String, isMemory: Bool) -> (handle: OpaquePointer?, errCode: Int32) {
        var handle: OpaquePointer?
        // All SQLite operations on this handle are serialized by dbLock.
        let flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX
        let openRC = sqlite3_open_v2(dbPath, &handle, flags, nil)
        guard openRC == SQLITE_OK, let handle else {
            let err = handle.map { sqlite3_errcode($0) } ?? openRC
            if let handle { sqlite3_close(handle) }
            return (nil, err)
        }
        sqlite3_busy_timeout(handle, TrackRateStore.busyTimeoutMs)
        let probeRC = sqlite3_exec(handle, "SELECT count(*) FROM sqlite_master;", nil, nil, nil)
        if probeRC != SQLITE_OK {
            let err = sqlite3_errcode(handle)
            sqlite3_close(handle)
            return (nil, err)
        }
        if !isMemory {
            _ = exec(handle, "PRAGMA journal_mode = WAL;")
            _ = exec(handle, "PRAGMA synchronous = NORMAL;")
            _ = exec(handle, "PRAGMA temp_store = MEMORY;")
            _ = exec(handle, "PRAGMA cache_size = -16000;")
            _ = exec(handle, "PRAGMA mmap_size = 67108864;")
        }
        return (handle, SQLITE_OK)
    }

    private func ensureOpenLocked(_ box: inout DBBox) {
        let isMemory = url.path == ":memory:" || url.lastPathComponent == ":memory:"
        let dbPath = isMemory ? ":memory:" : url.path
        if box.opened, !isMemory, let expectedDev = box.fileDev, let expectedIno = box.fileIno {
            // Reopen if another opener (e.g. TrackRateStore corrupt recovery) replaced the underlying file inode.
            let current = Self.statInode(atPath: dbPath)
            if current?.dev != expectedDev || current?.ino != expectedIno {
                if let db = box.handle {
                    sqlite3_close(db)
                }
                box.handle = nil
                box.opened = false
                box.fileDev = nil
                box.fileIno = nil
            }
        }
        guard !box.opened else { return }
        let fm = FileManager.default
        let dir = url.deletingLastPathComponent()
        if !isMemory, !dbPath.isEmpty {
            try? fm.createDirectory(at: dir, withIntermediateDirectories: true)
        }
        var opened = openAndVerifyHandle(dbPath: dbPath, isMemory: isMemory)
        if opened.handle == nil, !isMemory, Self.isCorruptErrorCode(opened.errCode) {
            Self.removeSQLiteSidecars(atPath: dbPath)
            opened = openAndVerifyHandle(dbPath: dbPath, isMemory: isMemory)
            if opened.handle == nil, Self.isCorruptErrorCode(opened.errCode) {
                try? fm.removeItem(atPath: dbPath)
                Self.removeSQLiteSidecars(atPath: dbPath)
                opened = openAndVerifyHandle(dbPath: dbPath, isMemory: isMemory)
            }
        }
        guard let handle = opened.handle else { return }
        box.opened = true
        migrate(handle)
        box.handle = handle
        let inode = isMemory ? nil : Self.statInode(atPath: dbPath)
        box.fileDev = inode?.dev
        box.fileIno = inode?.ino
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
            ensureOpenLocked(&box)
            guard let db = box.handle else { return defaultValue }
            return body(db)
        }
    }

    func existingFileFingerprints(rootID: UUID) -> [String: (mtime: Double, size: Int64)] {
        #if DEBUG
        assert(!Thread.isMainThread || QuantapLog.isRunningUnderXCTest, "LocalLibraryStore.existingFileFingerprints must run off the main thread")
        #endif
        return withDB([:]) { db in
            let sql = "SELECT path, mtime, size FROM local_tracks WHERE root_id = ?;"
            return withStatement(db, sql, default: [:]) { stmt in
                bindText(stmt, 1, rootID.uuidString)
                var out: [String: (mtime: Double, size: Int64)] = [:]
                while sqlite3_step(stmt) == SQLITE_ROW {
                    if let path = columnString(stmt, 0) {
                        out[path] = (sqlite3_column_double(stmt, 1), sqlite3_column_int64(stmt, 2))
                    }
                }
                return out
            }
        }
    }

    @discardableResult
    func upsertTracks(_ tracks: [LocalIndexedTrack]) -> Bool {
        #if DEBUG
        assert(!Thread.isMainThread || QuantapLog.isRunningUnderXCTest, "LocalLibraryStore.upsertTracks must run off the main thread")
        #endif
        guard !tracks.isEmpty else { return true }
        return dbLock.withLock { box in
            ensureOpenLocked(&box)
            guard let db = box.handle else { return false }
            // Drop batches from deleted roots under dbLock so an in-flight index cannot resurrect rows.
            let activeTracks = box.removedRootIDs.isEmpty
                ? tracks
                : tracks.filter { !box.removedRootIDs.contains($0.rootID) }
            guard !activeTracks.isEmpty else { return true }
            let sql = """
            INSERT INTO local_tracks (
                path, root_id, mtime, size, title, artist, album, album_artist, year, genre,
                track_number, track_total, disc_number, sample_rate, bits_per_sample, channels,
                total_frames, codec, rg_track_db, rg_album_db, rg_track_peak, rg_album_peak
            ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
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
                codec = excluded.codec,
                rg_track_db = excluded.rg_track_db,
                rg_album_db = excluded.rg_album_db,
                rg_track_peak = excluded.rg_track_peak,
                rg_album_peak = excluded.rg_album_peak;
            """
            return withTransaction(db) {
                withStatement(db, sql, default: false) { stmt in
                    for t in activeTracks {
                        sqlite3_reset(stmt)
                        sqlite3_clear_bindings(stmt)
                        bindText(stmt, 1, t.path)
                        bindText(stmt, 2, t.rootID.uuidString)
                        sqlite3_bind_double(stmt, 3, t.mtime)
                        sqlite3_bind_int64(stmt, 4, t.size)
                        bindText(stmt, 5, t.metadata.title)
                        bindText(stmt, 6, t.metadata.artist)
                        bindText(stmt, 7, t.metadata.album)
                        bindText(stmt, 8, t.metadata.albumArtist)
                        bindText(stmt, 9, t.metadata.year)
                        bindText(stmt, 10, t.metadata.genre)
                        sqlite3_bind_int(stmt, 11, Int32(clamping: t.metadata.trackNumber))
                        sqlite3_bind_int(stmt, 12, Int32(clamping: t.metadata.trackTotal))
                        sqlite3_bind_int(stmt, 13, Int32(clamping: t.metadata.discNumber))
                        sqlite3_bind_double(stmt, 14, t.info.sampleRate)
                        sqlite3_bind_int(stmt, 15, Int32(clamping: t.info.bitsPerSample))
                        sqlite3_bind_int(stmt, 16, Int32(clamping: t.info.channels))
                        sqlite3_bind_int64(stmt, 17, Int64(bitPattern: t.info.totalFrames))
                        bindText(stmt, 18, t.info.codec)
                        bindOptionalDouble(stmt, 19, t.metadata.replayGain?.trackGainDb)
                        bindOptionalDouble(stmt, 20, t.metadata.replayGain?.albumGainDb)
                        bindOptionalDouble(stmt, 21, t.metadata.replayGain?.trackPeak)
                        bindOptionalDouble(stmt, 22, t.metadata.replayGain?.albumPeak)
                        if sqlite3_step(stmt) != SQLITE_DONE {
                            return false
                        }
                    }
                    return true
                }
            }
        }
    }

    @discardableResult
    func pruneRoot(rootID: UUID, keepingPaths: Set<String>) -> Bool {
        #if DEBUG
        assert(!Thread.isMainThread || QuantapLog.isRunningUnderXCTest, "LocalLibraryStore.pruneRoot must run off the main thread")
        #endif
        return dbLock.withLock { box in
            ensureOpenLocked(&box)
            guard let db = box.handle else { return false }
            if box.removedRootIDs.contains(rootID) { return true }
            let existing = pathsForRoot(db, rootID: rootID)
            let toDelete = existing.filter { !keepingPaths.contains($0) }
            guard !toDelete.isEmpty else { return true }
            return withTransaction(db) {
                withStatement(db, "DELETE FROM local_tracks WHERE path = ?;", default: false) { stmt in
                    for path in toDelete {
                        sqlite3_reset(stmt)
                        bindText(stmt, 1, path)
                        if sqlite3_step(stmt) != SQLITE_DONE {
                            return false
                        }
                    }
                    return true
                }
            }
        }
    }

    @discardableResult
    func deleteRoot(rootID: UUID) -> Bool {
        dbLock.withLock { box in
            box.removedRootIDs.insert(rootID)
            ensureOpenLocked(&box)
            guard let db = box.handle else { return false }
            return withTransaction(db) {
                withStatement(db, "DELETE FROM local_tracks WHERE root_id = ?;", default: false) { stmt in
                    bindText(stmt, 1, rootID.uuidString)
                    return sqlite3_step(stmt) == SQLITE_DONE
                }
            }
        }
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
                       sample_rate, bits_per_sample, channels, total_frames, codec, mtime,
                       rg_track_db, rg_album_db, rg_track_peak, rg_album_peak
                FROM local_tracks
                WHERE path IN (\(placeholders));
                """
                withStatement(db, sql, default: ()) { stmt in
                    for (offset, path) in chunk.enumerated() {
                        bindText(stmt, Int32(offset + 1), path)
                    }
                    while sqlite3_step(stmt) == SQLITE_ROW {
                        guard let path = columnString(stmt, 0) else { continue }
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
                            coverMime: "",
                            replayGain: readReplayGain(from: stmt, startingAt: 16)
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
                }
                start = end
            }
            return out
        }
    }

    func totalTrackCount() -> Int {
        withDB(0) { db in
            withStatement(db, "SELECT COUNT(*) FROM local_tracks;", default: 0) { stmt in
                sqlite3_step(stmt) == SQLITE_ROW ? Int(sqlite3_column_int64(stmt, 0)) : 0
            }
        }
    }

    func search(query: String, limit: Int = 500) -> [LocalLibraryEntry] {
        guard let ftsQuery = Self.buildFTS5Query(query) else { return [] }
        return withDB([]) { db in
            let sql = """
            SELECT t.path, t.title, t.artist, t.album, t.album_artist, t.year, t.genre,
                   t.track_number, t.track_total, t.disc_number,
                   t.sample_rate, t.bits_per_sample, t.channels, t.total_frames, t.codec,
                   t.rg_track_db, t.rg_album_db, t.rg_track_peak, t.rg_album_peak
            FROM local_tracks_fts f
            JOIN local_tracks t ON t.rowid = f.rowid
            WHERE local_tracks_fts MATCH ?
            ORDER BY bm25(local_tracks_fts), t.artist COLLATE NOCASE, t.album COLLATE NOCASE, t.track_number, t.title COLLATE NOCASE
            LIMIT ?;
            """
            return withStatement(db, sql, default: []) { stmt in
                bindText(stmt, 1, ftsQuery)
                sqlite3_bind_int(stmt, 2, Int32(max(1, limit)))
                return readEntries(from: stmt)
            }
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
                coverMime: "",
                replayGain: readReplayGain(from: stmt, startingAt: 15)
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

    func withStatement<T>(_ db: OpaquePointer, _ sql: String, default defaultValue: T, _ body: (OpaquePointer) -> T) -> T {
        var stmt: OpaquePointer?
        guard sqlite3_prepare_v2(db, sql, -1, &stmt, nil) == SQLITE_OK, let stmt else {
            return defaultValue
        }
        defer { sqlite3_finalize(stmt) }
        return body(stmt)
    }

    @discardableResult
    func bindText(_ stmt: OpaquePointer, _ index: Int32, _ value: String) -> Int32 {
        sqlite3_bind_text(stmt, index, value, -1, localLibrarySQLiteTransient)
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

    func columnOptionalDouble(_ stmt: OpaquePointer, _ index: Int32) -> Double? {
        guard sqlite3_column_type(stmt, index) != SQLITE_NULL else { return nil }
        return sqlite3_column_double(stmt, index)
    }

    func bindOptionalDouble(_ stmt: OpaquePointer, _ index: Int32, _ value: Double?) {
        if let value {
            sqlite3_bind_double(stmt, index, value)
        } else {
            sqlite3_bind_null(stmt, index)
        }
    }

    func readReplayGain(from stmt: OpaquePointer, startingAt base: Int32) -> ReplayGainTags? {
        let rg = ReplayGainTags(
            trackGainDb: columnOptionalDouble(stmt, base),
            albumGainDb: columnOptionalDouble(stmt, base + 1),
            trackPeak: columnOptionalDouble(stmt, base + 2),
            albumPeak: columnOptionalDouble(stmt, base + 3)
        )
        return rg.isEmpty ? nil : rg
    }

    @discardableResult
    func updateReplayGain(path: String, tags: ReplayGainTags?) -> Bool {
        withDB(false) { db in
            let sql = """
            UPDATE local_tracks
            SET rg_track_db = ?, rg_album_db = ?, rg_track_peak = ?, rg_album_peak = ?
            WHERE path = ?;
            """
            return withStatement(db, sql, default: false) { stmt in
                bindOptionalDouble(stmt, 1, tags?.trackGainDb)
                bindOptionalDouble(stmt, 2, tags?.albumGainDb)
                bindOptionalDouble(stmt, 3, tags?.trackPeak)
                bindOptionalDouble(stmt, 4, tags?.albumPeak)
                bindText(stmt, 5, path)
                return sqlite3_step(stmt) == SQLITE_DONE
            }
        }
    }
}
