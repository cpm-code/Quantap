import Foundation
import SQLite3

enum LocalLibrarySection: Equatable, Hashable, Sendable {
    case folders
    case albums
    case artists
    case hiRes
    case playlist(UUID)
}

struct LocalLibraryAlbumSummary: Identifiable, Equatable, Hashable, Sendable {
    let id: String
    let album: String
    let artist: String
    let year: String
    let trackCount: Int
    let maxSampleRate: Double
    let maxBitsPerSample: Int
    let codec: String
    let representativePath: String

    var formatBadge: String {
        let rateLabel: String
        if maxSampleRate >= 1_000 {
            let khz = maxSampleRate / 1_000.0
            rateLabel = khz.truncatingRemainder(dividingBy: 1) == 0
                ? String(Int(khz))
                : String(format: "%.1f", khz)
        } else if maxSampleRate > 0 {
            rateLabel = String(Int(maxSampleRate))
        } else {
            rateLabel = ""
        }
        let depthRate: String = if maxBitsPerSample > 0, !rateLabel.isEmpty {
            "\(maxBitsPerSample)/\(rateLabel)"
        } else if maxBitsPerSample > 0 {
            "\(maxBitsPerSample)-bit"
        } else {
            rateLabel
        }
        let upperCodec = codec.uppercased()
        if !depthRate.isEmpty, !upperCodec.isEmpty {
            return "\(depthRate) \(upperCodec)"
        }
        return !depthRate.isEmpty ? depthRate : upperCodec
    }
}

struct LocalLibraryArtistSummary: Identifiable, Equatable, Hashable, Sendable {
    let id: String
    let artist: String
    let albumCount: Int
    let trackCount: Int
}

extension LocalLibraryStore {
    func albums(limit: Int = 500) -> [LocalLibraryAlbumSummary] {
        withDB([]) { db in
            let sql = """
            SELECT
                album,
                COALESCE(NULLIF(album_artist, ''), artist) AS resolved_artist,
                MAX(year) AS year,
                COUNT(*) AS track_count,
                MAX(sample_rate) AS max_sample_rate,
                MAX(bits_per_sample) AS max_bits_per_sample,
                MAX(codec) AS codec,
                MIN(path) AS sample_path
            FROM local_tracks
            WHERE album != ''
            GROUP BY album COLLATE NOCASE, resolved_artist COLLATE NOCASE
            ORDER BY album COLLATE NOCASE, resolved_artist COLLATE NOCASE
            LIMIT ?;
            """
            return withStatement(db, sql, default: []) { stmt in
                sqlite3_bind_int(stmt, 1, Int32(max(1, limit)))
                var out: [LocalLibraryAlbumSummary] = []
                while sqlite3_step(stmt) == SQLITE_ROW {
                    let album = columnString(stmt, 0) ?? ""
                    let artist = columnString(stmt, 1) ?? ""
                    let year = columnString(stmt, 2) ?? ""
                    let trackCount = Int(sqlite3_column_int64(stmt, 3))
                    let maxSampleRate = sqlite3_column_double(stmt, 4)
                    let maxBitsPerSample = Int(sqlite3_column_int(stmt, 5))
                    let codec = columnString(stmt, 6) ?? ""
                    let samplePath = columnString(stmt, 7) ?? ""
                    out.append(LocalLibraryAlbumSummary(
                        id: "\(album)\u{001F}\(artist)",
                        album: album,
                        artist: artist,
                        year: year,
                        trackCount: trackCount,
                        maxSampleRate: maxSampleRate,
                        maxBitsPerSample: maxBitsPerSample,
                        codec: codec,
                        representativePath: samplePath
                    ))
                }
                return out
            }
        }
    }

    func tracksForAlbum(album: String, artist: String) -> [LocalLibraryEntry] {
        withDB([]) { db in
            let sql = """
            SELECT path, title, artist, album, album_artist, year, genre,
                   track_number, track_total, disc_number,
                   sample_rate, bits_per_sample, channels, total_frames, codec,
                   rg_track_db, rg_album_db, rg_track_peak, rg_album_peak
            FROM local_tracks
            WHERE album = ? COLLATE NOCASE AND COALESCE(NULLIF(album_artist, ''), artist) = ? COLLATE NOCASE
            ORDER BY disc_number, track_number, path;
            """
            return withStatement(db, sql, default: []) { stmt in
                bindText(stmt, 1, album)
                bindText(stmt, 2, artist)
                return readEntries(from: stmt)
            }
        }
    }

    func artists(limit: Int = 500) -> [LocalLibraryArtistSummary] {
        withDB([]) { db in
            let sql = """
            SELECT
                COALESCE(NULLIF(album_artist, ''), artist) AS resolved_artist,
                COUNT(DISTINCT LOWER(NULLIF(album, ''))) AS album_count,
                COUNT(*) AS track_count
            FROM local_tracks
            WHERE COALESCE(NULLIF(album_artist, ''), artist) != ''
            GROUP BY resolved_artist COLLATE NOCASE
            ORDER BY resolved_artist COLLATE NOCASE
            LIMIT ?;
            """
            return withStatement(db, sql, default: []) { stmt in
                sqlite3_bind_int(stmt, 1, Int32(max(1, limit)))
                var out: [LocalLibraryArtistSummary] = []
                while sqlite3_step(stmt) == SQLITE_ROW {
                    let artist = columnString(stmt, 0) ?? ""
                    let albumCount = Int(sqlite3_column_int64(stmt, 1))
                    let trackCount = Int(sqlite3_column_int64(stmt, 2))
                    out.append(LocalLibraryArtistSummary(
                        id: artist,
                        artist: artist,
                        albumCount: albumCount,
                        trackCount: trackCount
                    ))
                }
                return out
            }
        }
    }

    func tracksForArtist(_ artist: String) -> [LocalLibraryEntry] {
        withDB([]) { db in
            let sql = """
            SELECT path, title, artist, album, album_artist, year, genre,
                   track_number, track_total, disc_number,
                   sample_rate, bits_per_sample, channels, total_frames, codec,
                   rg_track_db, rg_album_db, rg_track_peak, rg_album_peak
            FROM local_tracks
            WHERE COALESCE(NULLIF(album_artist, ''), artist) = ? COLLATE NOCASE
            ORDER BY album COLLATE NOCASE, disc_number, track_number, path;
            """
            return withStatement(db, sql, default: []) { stmt in
                bindText(stmt, 1, artist)
                return readEntries(from: stmt)
            }
        }
    }

    func hiResTracks(codecFilter: String? = nil, limit: Int = 1_000) -> [LocalLibraryEntry] {
        let trimmed = codecFilter?.trimmingCharacters(in: .whitespacesAndNewlines)
        let normalizedCodec = (trimmed?.isEmpty == false && trimmed?.caseInsensitiveCompare("All") != .orderedSame) ? trimmed : nil
        let isDSDFilter = normalizedCodec?.caseInsensitiveCompare("DSD") == .orderedSame
        return withDB([]) { db in
            let sql = if isDSDFilter {
                """
                SELECT path, title, artist, album, album_artist, year, genre,
                       track_number, track_total, disc_number,
                       sample_rate, bits_per_sample, channels, total_frames, codec,
                       rg_track_db, rg_album_db, rg_track_peak, rg_album_peak
                FROM local_tracks
                WHERE (sample_rate >= 88200 OR bits_per_sample >= 24)
                  AND UPPER(codec) LIKE 'DSD%'
                ORDER BY artist COLLATE NOCASE, album COLLATE NOCASE, disc_number, track_number, path
                LIMIT ?;
                """
            } else if normalizedCodec != nil {
                """
                SELECT path, title, artist, album, album_artist, year, genre,
                       track_number, track_total, disc_number,
                       sample_rate, bits_per_sample, channels, total_frames, codec,
                       rg_track_db, rg_album_db, rg_track_peak, rg_album_peak
                FROM local_tracks
                WHERE (sample_rate >= 88200 OR bits_per_sample >= 24)
                  AND UPPER(codec) = UPPER(?)
                ORDER BY artist COLLATE NOCASE, album COLLATE NOCASE, disc_number, track_number, path
                LIMIT ?;
                """
            } else {
                """
                SELECT path, title, artist, album, album_artist, year, genre,
                       track_number, track_total, disc_number,
                       sample_rate, bits_per_sample, channels, total_frames, codec,
                       rg_track_db, rg_album_db, rg_track_peak, rg_album_peak
                FROM local_tracks
                WHERE sample_rate >= 88200 OR bits_per_sample >= 24
                ORDER BY artist COLLATE NOCASE, album COLLATE NOCASE, disc_number, track_number, path
                LIMIT ?;
                """
            }
            return withStatement(db, sql, default: []) { stmt in
                if !isDSDFilter, let normalizedCodec {
                    bindText(stmt, 1, normalizedCodec)
                    sqlite3_bind_int(stmt, 2, Int32(max(1, limit)))
                } else {
                    sqlite3_bind_int(stmt, 1, Int32(max(1, limit)))
                }
                return readEntries(from: stmt)
            }
        }
    }
}
