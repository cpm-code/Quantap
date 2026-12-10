import Foundation

enum MusicBrainzRecordingPick {
    private static func isWordByte(_ b: UInt8) -> Bool {
        (b >= 0x30 && b <= 0x39)
            || (b >= 0x41 && b <= 0x5A)
            || (b >= 0x61 && b <= 0x7A)
            || b == 0x5F
    }

    private static func isASCIIWhitespace(_ b: UInt8) -> Bool {
        b == 0x20 || b == 0x09 || b == 0x0A || b == 0x0D || b == 0x0B || b == 0x0C
    }

    private static func hasWordAt(_ bytes: [UInt8], pos: Int, word: [UInt8]) -> Bool {
        guard pos + word.count <= bytes.count else { return false }
        if pos > 0, isWordByte(bytes[pos - 1]) { return false }
        for i in 0..<word.count where bytes[pos + i] != word[i] {
            return false
        }
        return pos + word.count >= bytes.count || !isWordByte(bytes[pos + word.count])
    }

    private static func hasWord(_ bytes: [UInt8], _ word: String) -> Bool {
        let w = Array(word.utf8)
        guard !w.isEmpty, bytes.count >= w.count else { return false }
        for i in 0...(bytes.count - w.count) where hasWordAt(bytes, pos: i, word: w) {
            return true
        }
        return false
    }

    private static func hasPhrase(_ bytes: [UInt8], _ first: String, _ second: String) -> Bool {
        let f = Array(first.utf8)
        let s = Array(second.utf8)
        guard !f.isEmpty, bytes.count >= f.count else { return false }
        for i in 0...(bytes.count - f.count) where hasWordAt(bytes, pos: i, word: f) {
            var j = i + f.count
            while j < bytes.count, isASCIIWhitespace(bytes[j]) {
                j += 1
            }
            if hasWordAt(bytes, pos: j, word: s) { return true }
        }
        return false
    }

    static func isLiveConcertDisambiguation(_ raw: String) -> Bool {
        let t = raw.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !t.isEmpty else { return false }
        if t == "live" || t == "broadcast" { return true }
        return t.hasPrefix("live,") || t.hasPrefix("live:") || t.hasPrefix("live ")
            || t.hasPrefix("broadcast,") || t.hasPrefix("broadcast:") || t.hasPrefix("broadcast ")
    }

    static func isSpatialOrSurroundDisambiguation(_ raw: String) -> Bool {
        let t = raw.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !t.isEmpty else { return false }
        let bytes = Array(t.utf8)
        return hasPhrase(bytes, "dolby", "atmos")
            || hasWord(bytes, "atmos")
            || hasPhrase(bytes, "spatial", "audio")
            || hasWord(bytes, "spatial")
            || hasWord(bytes, "surround")
            || hasWord(bytes, "quadraphonic")
            || hasWord(bytes, "quadrophonic")
            || hasWord(bytes, "binaural")
            || hasWord(bytes, "ambisonic")
            || hasWord(bytes, "immersive")
            || hasWord(bytes, "5.1")
            || hasWord(bytes, "7.1")
    }

    static func queryLooksLive(_ query: MusicInsightQuery.Request) -> Bool {
        albumLooksLive(query.album) || titleHasLiveVersionTag(query.title)
    }

    static func queryLooksSpatial(_ query: MusicInsightQuery.Request) -> Bool {
        hasSpatialVersionTag(query.title) || hasSpatialVersionTag(query.album)
    }

    static func albumLooksLive(_ album: String) -> Bool {
        let t = album.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !t.isEmpty else { return false }
        if t == "live" { return true }
        let bytes = Array(t.utf8)
        let liveBytes = Array("live".utf8)
        if hasWord(bytes, "live") {
            let preps = [Array("at".utf8), Array("from".utf8), Array("in".utf8), Array("on".utf8)]
            if bytes.count >= 4 {
                for i in 0...(bytes.count - 4) where hasWordAt(bytes, pos: i, word: liveBytes) {
                    var j = i + 4
                    while j < bytes.count, isASCIIWhitespace(bytes[j]) {
                        j += 1
                    }
                    if preps.contains(where: { hasWordAt(bytes, pos: j, word: $0) }) { return true }
                }
            }
            for i in 0..<bytes.count where bytes[i] == 0x28 || bytes[i] == 0x5B {
                var j = i + 1
                while j < bytes.count, isASCIIWhitespace(bytes[j]) {
                    j += 1
                }
                if hasWordAt(bytes, pos: j, word: liveBytes) { return true }
            }
            for i in 0..<bytes.count {
                if i + 2 < bytes.count, bytes[i] == 0xE2, bytes[i + 1] == 0x80, bytes[i + 2] == 0x93 || bytes[i + 2] == 0x94 {
                    var j = i + 3
                    while j < bytes.count, isASCIIWhitespace(bytes[j]) {
                        j += 1
                    }
                    if hasWordAt(bytes, pos: j, word: liveBytes) { return true }
                    continue
                }
                if bytes[i] == 0x2D {
                    var j = i + 1
                    while j < bytes.count, isASCIIWhitespace(bytes[j]) {
                        j += 1
                    }
                    if hasWordAt(bytes, pos: j, word: liveBytes) { return true }
                }
            }
        }
        return t.hasSuffix(" live")
    }

    static func titleHasLiveVersionTag(_ title: String) -> Bool {
        let r = title.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !r.isEmpty else { return false }
        let cleaned = MusicInsightQuery.searchTitle(title)
        let rBytes = Array(r.lowercased().utf8)
        let cBytes = Array(cleaned.trimmingCharacters(in: .whitespacesAndNewlines).lowercased().utf8)
        return hasWord(rBytes, "live") && !hasWord(cBytes, "live")
    }

    static func hasSpatialVersionTag(_ raw: String) -> Bool {
        let t = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !t.isEmpty else { return false }
        return isSpatialOrSurroundDisambiguation(t)
    }

    /// Prefers album-matched studio stereo recording; omits Version/Credits when album identity is unconfirmed.
    static func pick(_ candidates: [MusicBrainzHit], query: MusicInsightQuery.Request) -> MusicBrainzHit? {
        guard !candidates.isEmpty else { return nil }
        let albumKey = query.lookupAlbum.trimmingCharacters(in: .whitespacesAndNewlines)
        let albumKnown = !albumKey.isEmpty
        let albumNorm = albumKnown ? MusicInsightQuery.normalized(albumKey) : ""
        let albumSame = candidates.map { hit in
            albumKnown && MusicInsightQuery.sameNormalized(MusicInsightQuery.normalized(hit.album), albumNorm)
        }
        let albumBound = albumKnown && albumSame.contains(true)
        let dis = candidates.map(\.disambiguation)

        let preferred: Int
        var notesIdentitySolid = true
        var clearDisambiguation = false

        if queryLooksLive(query) {
            preferred = dis.indices.first(where: { albumSame[$0] && isLiveConcertDisambiguation(dis[$0]) })
                ?? dis.indices.first(where: { isLiveConcertDisambiguation(dis[$0]) })
                ?? albumSame.firstIndex(of: true)
                ?? 0
        } else if queryLooksSpatial(query) {
            preferred = dis.indices.first(where: { albumSame[$0] && isSpatialOrSurroundDisambiguation(dis[$0]) })
                ?? dis.indices.first(where: { isSpatialOrSurroundDisambiguation(dis[$0]) })
                ?? albumSame.firstIndex(of: true)
                ?? 0
        } else {
            let useAlbum = albumBound
            var plain: Int?
            var studio: Int?
            for i in dis.indices {
                if useAlbum && !albumSame[i] { continue }
                if isLiveConcertDisambiguation(dis[i]) || isSpatialOrSurroundDisambiguation(dis[i]) { continue }
                if studio == nil { studio = i }
                if plain == nil, dis[i].trimmingCharacters(in: .whitespacesAndNewlines).isEmpty { plain = i }
            }
            preferred = plain ?? studio ?? (useAlbum ? albumSame.firstIndex(of: true) : nil) ?? 0
            if (albumKnown && !albumBound)
                || isLiveConcertDisambiguation(dis[preferred])
                || isSpatialOrSurroundDisambiguation(dis[preferred]) {
                notesIdentitySolid = false
                clearDisambiguation = true
            }
        }
        if albumKnown, !albumBound, !clearDisambiguation {
            notesIdentitySolid = false
        }
        let hit = candidates[preferred]
        return withNotesIdentity(
            hit,
            disambiguation: clearDisambiguation ? "" : hit.disambiguation,
            solid: notesIdentitySolid
        )
    }

    private static func withNotesIdentity(
        _ hit: MusicBrainzHit,
        disambiguation: String,
        solid: Bool
    ) -> MusicBrainzHit {
        var out = hit
        out.disambiguation = disambiguation
        out.notesIdentitySolid = solid
        return out
    }
}

enum MusicBrainzParse {
    static func hit(from data: Data, query: MusicInsightQuery.Request) -> MusicBrainzHit? {
        guard let root = MusicInsightJSON.object(data) else { return nil }
        let qArtist = MusicInsightQuery.normalized(query.artist)
        let qTitle = MusicInsightQuery.normalized(query.title)
        guard !qArtist.isEmpty, !qTitle.isEmpty else { return nil }
        var candidates: [MusicBrainzHit] = []
        for row in MusicInsightJSON.dictionaries(root["recordings"]) {
            guard let made = recording(row),
                  MusicInsightQuery.sameNormalized(MusicInsightQuery.normalized(made.artist), qArtist),
                  MusicInsightQuery.sameNormalized(MusicInsightQuery.normalized(made.title), qTitle) else {
                continue
            }
            candidates.append(made)
        }
        return MusicBrainzRecordingPick.pick(candidates, query: query)
    }

    static func recording(_ row: [String: Any]) -> MusicBrainzHit? {
        let title = MusicInsightJSON.text(row["title"])
        let credits = MusicInsightJSON.dictionaries(row["artist-credit"])
        let artist = MusicInsightJSON.text(credits.first?["name"])
        if title.isEmpty || artist.isEmpty { return nil }
        let artistObj = credits.first?["artist"] as? [String: Any]
        let artistID = MusicInsightJSON.text(artistObj?["id"])
        let releases = MusicInsightJSON.dictionaries(row["releases"])
        let release = releases.first
        let group = release?["release-group"] as? [String: Any]
        let labels = MusicInsightJSON.dictionaries(release?["label-info"])
        let labelRow = labels.first?["label"] as? [String: Any]
        return MusicBrainzHit(
            id: MusicInsightJSON.text(row["id"]),
            title: title,
            artist: artist,
            album: MusicInsightJSON.text(release?["title"]),
            date: MusicInsightJSON.text(release?["date"]),
            label: MusicInsightJSON.text(labelRow?["name"]),
            releaseGroupID: MusicInsightJSON.text(group?["id"]),
            artistID: artistID,
            disambiguation: MusicInsightJSON.text(row["disambiguation"])
        )
    }

    static func wikipediaTitle(from data: Data) -> String {
        guard let root = MusicInsightJSON.object(data) else { return "" }
        for row in MusicInsightJSON.dictionaries(root["relations"]) {
            guard MusicInsightJSON.text(row["type"]) == "wikipedia" else { continue }
            let url = row["url"] as? [String: Any]
            if let title = WikipediaParse.pageTitle(from: MusicInsightJSON.text(url?["resource"])) {
                return title
            }
        }
        return ""
    }

    static func creditPairs(from data: Data) -> [(MusicInsightCreditKind, String)] {
        guard let root = MusicInsightJSON.object(data) else { return [] }
        return creditPairs(relations: MusicInsightJSON.dictionaries(root["relations"]))
    }

    static func workIDs(from data: Data) -> [String] {
        guard let root = MusicInsightJSON.object(data) else { return [] }
        var ids: [String] = []
        var seen: Set<String> = []
        for row in MusicInsightJSON.dictionaries(root["relations"]) {
            guard let work = row["work"] as? [String: Any] else { continue }
            let id = MusicInsightJSON.text(work["id"]).trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            guard isRecordingID(id), !seen.contains(id) else { continue }
            seen.insert(id)
            ids.append(id)
        }
        return ids
    }

    static func creditPairs(relations: [[String: Any]]) -> [(MusicInsightCreditKind, String)] {
        var pairs: [(MusicInsightCreditKind, String)] = []
        for row in relations {
            let type = MusicInsightJSON.text(row["type"])
            guard let kind = MusicInsightCreditKind.parse(type) else { continue }
            let artist = row["artist"] as? [String: Any]
            let name = MusicInsightJSON.text(artist?["name"])
            if name.isEmpty { continue }
            pairs.append((kind, name))
        }
        return pairs
    }

    static func isRecordingID(_ raw: String) -> Bool {
        MusicInsightArtwork.isReleaseGroupID(raw)
    }
}

struct MusicBrainzHit: Equatable, Sendable {
    var id: String = ""
    var title: String
    var artist: String
    var album: String
    var date: String
    var label: String
    var releaseGroupID: String
    var artistID: String = ""
    var disambiguation: String = ""
    var notesIdentitySolid: Bool = true
}

enum CoverArtArchiveParse {
    static let maxImages = 12

    static func images(from data: Data, releaseAlbum: String = "") -> [MusicInsightImage] {
        guard let root = MusicInsightJSON.object(data) else { return [] }
        var list: [MusicInsightImage] = []
        for row in MusicInsightJSON.dictionaries(root["images"]) {
            guard let url = imageURL(row) else { continue }
            list.append(MusicInsightImage(
                url: url,
                role: role(row),
                source: .musicBrainz,
                releaseAlbum: releaseAlbum
            ))
            if list.count >= maxImages { break }
        }
        return list
    }

    static func imageURL(_ row: [String: Any]) -> URL? {
        let thumbs = row["thumbnails"] as? [String: Any] ?? [:]
        let candidates = [
            MusicInsightJSON.text(thumbs["1200"]),
            MusicInsightJSON.text(thumbs["large"]),
            MusicInsightJSON.text(thumbs["500"]),
            MusicInsightJSON.text(row["image"]),
        ]
        for raw in candidates {
            if let url = MusicInsightArtwork.httpURL(raw) { return url }
        }
        return nil
    }

    static func role(_ row: [String: Any]) -> MusicInsightImageRole {
        let front = (row["front"] as? Bool) == true
        if front { return .cover }
        let back = (row["back"] as? Bool) == true
        if back { return .back }
        let types = Set((row["types"] as? [Any])?.compactMap { $0 as? String }.map { $0.lowercased() } ?? [])
        if types.contains("front") { return .cover }
        if types.contains("back") { return .back }
        if types.contains("booklet") { return .booklet }
        if types.contains("spine") { return .spine }
        if types.contains("medium") { return .medium }
        return .photo
    }
}
