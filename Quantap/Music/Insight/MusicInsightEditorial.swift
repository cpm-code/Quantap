import Foundation

enum AppleMusicJSONWalk {
    static func walk(_ value: Any, visit: (_ key: String, _ value: Any) -> Void) {
        AppleMusicJSONWalk.walkObjects(value) { object in
            for (key, child) in object {
                visit(key, child)
            }
        }
    }

    static func walkObjects(_ value: Any, visit: ([String: Any]) -> Void) {
        switch value {
        case let object as [String: Any]:
            visit(object)
            for child in object.values {
                walkObjects(child, visit: visit)
            }
        case let list as [Any]:
            for child in list {
                walkObjects(child, visit: visit)
            }
        default:
            break
        }
    }
}

/// Ad-hoc Quantap has no Team ID for MusicKit tokens, so editorial loads from the public album page via `collectionId`.
struct AppleMusicEditorial: Equatable, Sendable {
    var album: String
    var track: String

    static let empty = AppleMusicEditorial(album: "", track: "")

    var hasBody: Bool {
        !album.isEmpty || !track.isEmpty
    }
}

enum AppleMusicEditorialChrome {
    static let albumSectionTitle = "Album"
    static let trackSectionTitle = "Track"
    static let creditsSectionTitle = "Credits"

    static func albumHeading(_ album: String) -> String {
        let trimmed = album.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.isEmpty || trimmed == "—" { return albumSectionTitle }
        return trimmed
    }
}

enum AppleMusicEditorialParse {
    private static let minProseLength = 40
    static let clipLimit = 4_000

    static func acceptsCollectionID(_ raw: Int) -> Bool {
        raw > 0 && raw != Int.max && raw != Int.min
    }

    static func acceptsTrackID(_ raw: Int) -> Bool {
        acceptsCollectionID(raw)
    }

    static func trackID(_ value: Any?) -> Int {
        collectionID(value)
    }

    static func collectionID(_ value: Any?) -> Int {
        switch value {
        case let whole as Int:
            return acceptsCollectionID(whole) ? whole : 0
        case let whole as Int64:
            guard whole > 0, whole <= Int64(Int.max) else { return 0 }
            return acceptsCollectionID(Int(whole)) ? Int(whole) : 0
        case let number as NSNumber:
            // JSONSerialization yields NSNumber; reject NaN / ±Inf before intValue.
            let double = number.doubleValue
            guard double.isFinite, double > 0, double <= Double(Int.max) else { return 0 }
            let whole = number.intValue
            return acceptsCollectionID(whole) ? whole : 0
        case let string as String:
            let trimmed = string.trimmingCharacters(in: .whitespacesAndNewlines)
            guard let whole = Int(trimmed) else { return 0 }
            return acceptsCollectionID(whole) ? whole : 0
        default:
            return 0
        }
    }

    static func text(_ raw: String?) -> String {
        guard let raw else { return "" }
        let stripped = plain(raw).trimmingCharacters(in: .whitespacesAndNewlines)
        guard !stripped.isEmpty, stripped.lowercased() != "null", !isMeta(stripped), stripped.unicodeScalars.count >= minProseLength else { return "" }
        return clip(stripped, limit: clipLimit)
    }

    private static func isMeta(_ trimmed: String) -> Bool {
        if trimmed.isEmpty || trimmed.contains("\u{2117}") { return true }
        if startsDigitSongs(trimmed) { return true }
        let lines = trimmed.split(omittingEmptySubsequences: false, whereSeparator: \.isNewline)
        if lines.count <= 3 {
            return lines.contains { $0.localizedCaseInsensitiveContains("song") }
        }
        return false
    }

    private static func startsDigitSongs(_ text: String) -> Bool {
        var idx = text.startIndex
        var digits = 0
        while idx < text.endIndex, digits < 2, text[idx].isASCII, text[idx].isNumber {
            idx = text.index(after: idx)
            digits += 1
        }
        guard digits > 0, idx < text.endIndex, text[idx].isWhitespace else { return false }
        while idx < text.endIndex, text[idx].isWhitespace {
            idx = text.index(after: idx)
        }
        let rest = text[idx...]
        if rest.lowercased().hasPrefix("songs,") { return true }
        if rest.lowercased().hasPrefix("song,") { return true }
        return false
    }

    static func fromPage(_ data: Data) -> AppleMusicEditorial {
        guard !data.isEmpty else { return .empty }
        if let root = MusicInsightJSON.object(data) {
            return fromJSON(root)
        }
        guard let html = String(data: data, encoding: .utf8) else { return .empty }
        if let script = serializedServerData(html),
           let root = try? JSONSerialization.jsonObject(with: Data(script.utf8)) {
            let fromScript = fromJSON(root)
            if fromScript.hasBody { return fromScript }
        }
        return AppleMusicEditorial(album: text(truncateParagraph(html)), track: "")
    }

    static func fromJSON(_ root: Any) -> AppleMusicEditorial {
        // JSON key order is unstable; keep short as fallback so standard/paragraphText always wins.
        var preferredAlbum: [String] = []
        var shortAlbum: [String] = []
        var trackCandidates: [String] = []
        AppleMusicJSONWalk.walk(root) { key, value in
            guard let string = value as? String else { return }
            let cleaned = text(string)
            guard !cleaned.isEmpty else { return }
            switch key {
            case "paragraphText", "standard":
                preferredAlbum.append(cleaned)
            case "short":
                if cleaned.count >= minProseLength {
                    shortAlbum.append(cleaned)
                }
            case "songEditorialNotes", "trackEditorialNotes":
                trackCandidates.append(cleaned)
            default:
                break
            }
        }
        let album = preferredAlbum.first ?? shortAlbum.first ?? ""
        let track = trackCandidates.first ?? ""
        return AppleMusicEditorial(album: album, track: distinct(track, from: album))
    }

    static func distinct(_ text: String, from other: String) -> String {
        let left = text.trimmingCharacters(in: .whitespacesAndNewlines)
        let right = other.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !left.isEmpty, left != right else { return "" }
        return left
    }

    static func plain(_ raw: String) -> String {
        var text = raw
            .replacingOccurrences(of: "<!-- HTML_TAG_START -->", with: "")
            .replacingOccurrences(of: "<!-- HTML_TAG_END -->", with: "")
        text = replaceBrAndP(text)
        text = stripHTMLTags(text)
        text = text
            .replacingOccurrences(of: "&amp;", with: "&")
            .replacingOccurrences(of: "&quot;", with: "\"")
            .replacingOccurrences(of: "&#39;", with: "'")
            .replacingOccurrences(of: "&nbsp;", with: " ")
            .replacingOccurrences(of: "&lt;", with: "<")
            .replacingOccurrences(of: "&gt;", with: ">")
        return text
            .components(separatedBy: CharacterSet.newlines)
            .map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
            .filter { !$0.isEmpty }
            .joined(separator: "\n")
    }

    private static func replaceBrAndP(_ s: String) -> String {
        var out = ""
        out.reserveCapacity(s.count)
        var i = s.startIndex
        while i < s.endIndex {
            if s[i] == "<" {
                let tail = s[i...]
                if tail.lowercased().hasPrefix("<br") {
                    var j = s.index(i, offsetBy: 3)
                    while j < s.endIndex, s[j].isWhitespace {
                        j = s.index(after: j)
                    }
                    if j < s.endIndex, s[j] == "/" { j = s.index(after: j) }
                    if j < s.endIndex, s[j] == ">" {
                        out.append("\n")
                        i = s.index(after: j)
                        continue
                    }
                }
                if tail.lowercased().hasPrefix("</p>") {
                    out.append("\n")
                    i = s.index(i, offsetBy: 4)
                    continue
                }
            }
            out.append(s[i])
            i = s.index(after: i)
        }
        return out
    }

    private static func stripHTMLTags(_ s: String) -> String {
        var out = ""
        out.reserveCapacity(s.count)
        var i = s.startIndex
        while i < s.endIndex {
            if s[i] == "<", let close = s[s.index(after: i)...].firstIndex(of: ">") {
                i = s.index(after: close)
                continue
            }
            out.append(s[i])
            i = s.index(after: i)
        }
        return out
    }

    static func clip(_ raw: String, limit: Int = clipLimit) -> String {
        TrackNoteParse.clip(raw, limit: limit)
    }

    fileprivate static func serializedServerData(_ html: String) -> String? {
        AppleMusicPageScript.serializedServerData(html)
    }

    private static func truncateParagraph(_ html: String) -> String {
        guard let markerRange = html.range(of: "data-testid=\"truncate-text\""),
              let open = html[markerRange.upperBound...].firstIndex(of: ">") else { return "" }
        let afterOpen = html.index(after: open)
        guard let close = html[afterOpen...].range(of: "</p>") else { return "" }
        return String(html[afterOpen..<close.lowerBound])
    }
}

enum AppleMusicCreditsParse {
    static func fromPage(_ data: Data) -> [MusicInsightCreditLine] {
        guard let root = AppleMusicPageScript.jsonRoot(from: data) else { return [] }
        return lines(fromJSON: root)
    }

    static func lines(fromJSON root: Any) -> [MusicInsightCreditLine] {
        MusicInsightCreditMerge.lines(pairs: collect(root))
    }

    static func collect(_ value: Any) -> [(MusicInsightCreditKind, String)] {
        var pairs: [(MusicInsightCreditKind, String)] = []
        AppleMusicJSONWalk.walkObjects(value) { object in
            let roles = roleNames(object)
            guard !roles.isEmpty else { return }
            let name = personName(object)
            guard !name.isEmpty else { return }
            for role in roles {
                guard let kind = MusicInsightCreditKind.parse(role) else { continue }
                pairs.append((kind, name))
            }
        }
        return pairs
    }

    static func roleNames(_ object: [String: Any]) -> [String] {
        if let list = object["roleNames"] as? [Any] {
            return list.compactMap { name in
                let text = MusicInsightJSON.text(name)
                return text.isEmpty ? nil : text
            }
        }
        let single = MusicInsightJSON.text(object["roleName"])
        return single.isEmpty ? [] : [single]
    }

    static func personName(_ object: [String: Any]) -> String {
        let candidates = [
            MusicInsightJSON.text(object["name"]),
            MusicInsightJSON.text(object["artistName"]),
        ]
        for raw in candidates {
            let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            if !trimmed.isEmpty, trimmed.lowercased() != "null" { return trimmed }
        }
        return ""
    }
}

enum AppleMusicPageScript {
    static func serializedServerData(_ html: String) -> String? {
        guard let markerRange = html.range(of: "id=\"serialized-server-data\""),
              let open = html[markerRange.upperBound...].firstIndex(of: ">") else { return nil }
        let afterOpen = html.index(after: open)
        guard let close = html[afterOpen...].range(of: "</script>") else { return nil }
        let body = String(html[afterOpen..<close.lowerBound]).trimmingCharacters(in: .whitespacesAndNewlines)
        return body.isEmpty ? nil : body
    }

    static func jsonRoot(from data: Data) -> Any? {
        guard !data.isEmpty else { return nil }
        if let object = MusicInsightJSON.object(data) { return object }
        if let list = try? JSONSerialization.jsonObject(with: data) { return list }
        guard let html = String(data: data, encoding: .utf8),
              let script = serializedServerData(html) else { return nil }
        return try? JSONSerialization.jsonObject(with: Data(script.utf8))
    }
}
