import Foundation

enum GrokipediaParse {
    static let leadLimit = 6_000

    static func acceptsResponse(_ text: String, query: MusicInsightQuery.Request) -> Bool {
        matchCount(in: text, query: query) >= 2
    }

    static func matchCount(in text: String, query: MusicInsightQuery.Request) -> Int {
        let hay = MusicInsightQuery.normalized(text)
        guard !hay.isEmpty else { return 0 }
        let hayTokens = hay.split(separator: " ")
        var hits = 0
        if tokensContain(hayTokens, haystackNorm: hay, needleNorm: MusicInsightQuery.normalized(query.artist)) {
            hits += 1
        }
        if tokensContain(hayTokens, haystackNorm: hay, needleNorm: MusicInsightQuery.normalized(query.lookupTitle)) {
            hits += 1
        }
        let albumNeedle = MusicInsightQuery.normalized(query.lookupAlbum.isEmpty ? query.album : query.lookupAlbum)
        if tokensContain(hayTokens, haystackNorm: hay, needleNorm: albumNeedle) { hits += 1 }
        return hits
    }

    /// Space-token containment so short album names like "21" do not match inside "2011".
    static func responseContains(_ haystackNorm: String, _ needleNorm: String) -> Bool {
        guard !needleNorm.isEmpty else { return false }
        if haystackNorm == needleNorm { return true }
        return tokensContain(haystackNorm.split(separator: " "), haystackNorm: haystackNorm, needleNorm: needleNorm)
    }

    private static func tokensContain(_ hay: [Substring], haystackNorm: String, needleNorm: String) -> Bool {
        guard !needleNorm.isEmpty else { return false }
        if haystackNorm == needleNorm { return true }
        let needle = needleNorm.split(separator: " ")
        guard !needle.isEmpty, hay.count >= needle.count else { return false }
        if needle.count == 1 { return hay.contains(needle[0]) }
        let n = needle.count
        for i in 0...(hay.count - n) {
            if hay[i..<(i + n)].elementsEqual(needle) { return true }
        }
        return false
    }

    static func searchHits(from data: Data) -> [(slug: String, title: String)] {
        guard let root = MusicInsightJSON.object(data) else { return [] }
        var hits: [(slug: String, title: String)] = []
        for row in MusicInsightJSON.dictionaries(root["results"]) {
            let slug = MusicInsightJSON.text(row["slug"])
            let title = MusicInsightJSON.text(row["title"])
            if slug.isEmpty || title.isEmpty { continue }
            hits.append((slug, title))
        }
        return hits
    }

    static func matchingSlug(hits: [(slug: String, title: String)], query: MusicInsightQuery.Request) -> String {
        guard !hits.isEmpty else { return "" }
        let qTitle = MusicInsightQuery.normalized(query.lookupTitle)
        let qArtist = MusicInsightQuery.normalized(query.artist)
        if let hit = hits.first(where: { songWithArtist($0.title, queryTitleNorm: qTitle, queryArtistNorm: qArtist) }) {
            return hit.slug
        }
        if !qTitle.isEmpty, let hit = hits.first(where: { MusicInsightQuery.normalized($0.title) == qTitle }) {
            return hit.slug
        }
        if let hit = hits.first(where: { bareSong($0.title, queryTitleNorm: qTitle) }) { return hit.slug }
        return ""
    }

    static func pageContent(from data: Data) -> String {
        guard let root = MusicInsightJSON.object(data) else { return "" }
        if let flag = root["found"] as? Bool, !flag { return "" }
        guard let page = root["page"] as? [String: Any] else { return "" }
        return MusicInsightJSON.text(page["content"])
    }

    static let maxSections = 4

    static func lead(from content: String, limit: Int = leadLimit) -> String {
        var blocks: [String] = []
        var paragraphLines: [String] = []
        var skippedTitle = false
        var sectionCount = 0

        func flushParagraph() {
            let joined = paragraphLines
                .map(prose)
                .map { $0.trimmingCharacters(in: .whitespaces) }
                .filter { !$0.isEmpty }
                .joined(separator: " ")
            paragraphLines = []
            if !joined.isEmpty { blocks.append(joined) }
        }

        for line in content.components(separatedBy: .newlines) {
            let trimmed = line.trimmingCharacters(in: .whitespaces)
            if !skippedTitle {
                if trimmed.isEmpty { continue }
                skippedTitle = true
                if trimmed.hasPrefix("# ") { continue }
            }
            if trimmed.hasPrefix("##") {
                flushParagraph()
                if !trimmed.hasPrefix("###") {
                    sectionCount += 1
                    if sectionCount > maxSections { break }
                }
                let heading = trimmed.replacing(#/^#+\s*/#, with: "")
                let clean = prose(heading).trimmingCharacters(in: .whitespaces)
                if !clean.isEmpty {
                    blocks.append("## " + clean)
                }
                continue
            }
            if trimmed.isEmpty {
                flushParagraph()
                continue
            }
            if let item = listItem(trimmed) {
                flushParagraph()
                let clean = prose(item).trimmingCharacters(in: .whitespaces)
                if !clean.isEmpty { blocks.append("• " + clean) }
                continue
            }
            paragraphLines.append(trimmed)
        }
        flushParagraph()
        return clip(blocks.joined(separator: "\n\n"), limit: limit)
    }

    static func listItem(_ trimmed: String) -> String? {
        if trimmed.hasPrefix("- ") || trimmed.hasPrefix("* ") { return String(trimmed.dropFirst(2)) }
        guard let dot = trimmed.firstIndex(of: "."), !trimmed[..<dot].isEmpty,
              trimmed[..<dot].allSatisfy(\Character.isNumber) else { return nil }
        let after = trimmed.index(after: dot)
        guard after < trimmed.endIndex, trimmed[after] == " " else { return nil }
        return String(trimmed[trimmed.index(after: after)...])
    }

    static func songWithArtist(_ title: String, query: MusicInsightQuery.Request) -> Bool {
        songWithArtist(
            title,
            queryTitleNorm: MusicInsightQuery.normalized(query.lookupTitle),
            queryArtistNorm: MusicInsightQuery.normalized(query.artist)
        )
    }

    private static func songWithArtist(_ title: String, queryTitleNorm: String, queryArtistNorm: String) -> Bool {
        guard !queryTitleNorm.isEmpty, !queryArtistNorm.isEmpty,
              let (base, paren) = trailingParenthetical(title),
              MusicInsightQuery.normalized(base) == queryTitleNorm else { return false }
        if isRejectedKind(paren), !paren.lowercased().contains("song") { return false }
        return MusicInsightQuery.normalized(paren).contains(queryArtistNorm)
    }

    static func bareSong(_ title: String, query: MusicInsightQuery.Request) -> Bool {
        bareSong(title, queryTitleNorm: MusicInsightQuery.normalized(query.lookupTitle))
    }

    private static func bareSong(_ title: String, queryTitleNorm: String) -> Bool {
        guard !queryTitleNorm.isEmpty,
              let (base, paren) = trailingParenthetical(title),
              MusicInsightQuery.normalized(base) == queryTitleNorm else { return false }
        let norm = MusicInsightQuery.normalized(paren)
        if norm == "song" { return true }
        return norm.contains(#/^[0-9]{4} song$/#.ignoresCase())
    }

    static func trailingParenthetical(_ raw: String) -> (base: String, paren: String)? {
        let text = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard text.hasSuffix(")"), let open = text.lastIndex(of: "("), open > text.startIndex else { return nil }
        let base = String(text[..<open]).trimmingCharacters(in: .whitespacesAndNewlines)
        let innerStart = text.index(after: open)
        let innerEnd = text.index(before: text.endIndex)
        guard innerStart < innerEnd else { return nil }
        let paren = String(text[innerStart..<innerEnd]).trimmingCharacters(in: .whitespacesAndNewlines)
        if base.isEmpty || paren.isEmpty { return nil }
        return (base, paren)
    }

    static func isRejectedKind(_ paren: String) -> Bool {
        paren.contains(#/\b(?:book|film|movie|novel|album|series|episode|band|game|musical|play|poem)\b/#.ignoresCase())
    }

    static func prose(_ raw: String) -> String {
        var text = raw.replacing(#/!\[[^\]]*\]\((?:\\.|[^()\n]|\([^()\n]*\))*\)/#, with: "")
        // Grokipedia occasionally emits mangled image refs missing `[alt](`.
        text = text.replacing(
            #/(?:^|\s)![^\n]*?\.(?:jpe?g|png|webp|gif|svg|avif)\)/#.ignoresCase(),
            with: ""
        )
        text = text.replacing(#/\[float-(?:left|right|center|none)\]/#.ignoresCase(), with: "")
        text = text.replacing(#/\[([^\]]*)\]\((?:\\.|[^()\n]|\([^()\n]*\))*\)/#) { $0.output.1 }
        text = text.replacing(#/\[\^[^\]]*\]/#, with: "")
        text = text.replacingOccurrences(of: "**", with: "")
        text = text.replacingOccurrences(of: "__", with: "")
        text = text.replacing(#/\*([^*\n]+)\*/#) { $0.output.1 }
        text = text.replacing(#/`([^`]+)`/#) { $0.output.1 }
        text = MusicInsightProseChrome.collapseHorizontalSpaces(text)
        text = text.replacing(#/\s+([.,;:!?])/#) { $0.output.1 }
        return text.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    static func clip(_ raw: String, limit: Int) -> String {
        if raw.count <= limit { return raw }
        let end = raw.index(raw.startIndex, offsetBy: limit)
        // Hard safety only — Notes UI scrolls long prose instead of an ellipsis cut-off.
        return String(raw[..<end]).trimmingCharacters(in: .whitespacesAndNewlines)
    }
}
