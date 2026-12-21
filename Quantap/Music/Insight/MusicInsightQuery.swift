import Foundation

enum MusicInsightQuery {
    struct Request: Equatable, Sendable {
        var artist: String
        var title: String
        var album: String = ""
        var durationMs: Int = 0

        var lookupTitle: String {
            let cleaned = MusicInsightQuery.searchTitle(title)
            return cleaned.isEmpty ? title : cleaned
        }

        var lookupAlbum: String {
            let cleaned = MusicInsightQuery.searchTitle(album)
            return cleaned.isEmpty ? album : cleaned
        }
    }

    static let previewLine = "apple music — hi-res lossless preview"
    private static let posixLocale = Locale(identifier: "en_US_POSIX")
    private static let alphanumerics = CharacterSet.alphanumerics
    private static let previewNormalized = normalized(previewLine)

    static func request(
        artist: String,
        title: String,
        cardLine: String,
        album: String = "",
        durationMs: Int = 0
    ) -> Request? {
        let artist = artist.trimmingCharacters(in: .whitespacesAndNewlines)
        let title = title.trimmingCharacters(in: .whitespacesAndNewlines)
        if !artist.isEmpty, !title.isEmpty {
            let made = Request(
                artist: artist,
                title: title,
                album: cleanedAlbum(album),
                durationMs: durationMs > 0 ? durationMs : 0
            )
            return isPreview(made) ? nil : made
        }
        guard var parsed = parseCardLine(cardLine, album: album) else { return nil }
        if durationMs > 0 { parsed.durationMs = durationMs }
        return parsed
    }

    static func parseCardLine(_ raw: String, album: String = "") -> Request? {
        let line = asciiTrimmed(raw)
        guard !line.isEmpty, line != emDash, let sep = line.range(of: " \(emDash) ", options: .literal) else { return nil }
        let artist = asciiTrimmed(String(line[..<sep.lowerBound]))
        let title = asciiTrimmed(String(line[sep.upperBound...]))
        guard !artist.isEmpty, !title.isEmpty else { return nil }
        let made = Request(artist: artist, title: title, album: cleanedAlbum(album))
        return isPreview(made) ? nil : made
    }

    static func cleanedAlbum(_ raw: String) -> String {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed == emDash ? "" : trimmed
    }

    static func isPreview(_ request: Request) -> Bool {
        normalized("\(request.artist) \(request.title)") == previewNormalized
    }

    static func cacheKey(_ request: Request) -> String {
        "\(normalized(request.artist))|\(normalized(request.title))|\(normalized(request.album))"
    }

    static func editionCacheKey(_ request: Request) -> String {
        "\(normalized(request.artist))|\(rawNormalized(request.title))|\(rawNormalized(request.album))"
    }

    static func releaseKey(_ request: Request) -> String {
        let album = request.lookupAlbum.isEmpty ? request.album : request.lookupAlbum
        let trimmed = album.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return "" }
        return "\(normalized(request.artist))|\(normalized(trimmed))"
    }

    static func releaseCacheKey(_ request: Request) -> String? {
        let key = releaseKey(request)
        guard !key.isEmpty else { return nil }
        return "release|\(key)"
    }

    static func sharesRelease(_ lhs: Request, _ rhs: Request) -> Bool {
        let left = releaseKey(lhs)
        let right = releaseKey(rhs)
        return !left.isEmpty && left == right
    }

    static func request(from insight: MusicInsight) -> Request {
        Request(artist: insight.artist, title: insight.title, album: insight.album)
    }

    /// Strips version/featuring tags while preserving real parentheticals like "Untitled (How Does It Feel)".
    static func searchTitle(_ raw: String) -> String {
        guard !raw.isEmpty else { return "" }
        var text = Array(asciiTrimmed(raw).utf8)
        text = MusicInsightTitleClean.stripFeaturingTail(text)
        text = MusicInsightTitleClean.stripVersionBrackets(text)
        text = MusicInsightTitleClean.stripDashSuffix(text)
        text = MusicInsightTitleClean.stripTrailingAnniversary(text)
        return String(decoding: MusicInsightTitleClean.collapseSpace(text), as: UTF8.self)
    }

    static func isVersionTag(_ raw: String) -> Bool {
        let text = Array(asciiTrimmed(raw).utf8).map(MusicInsightTitleClean.lower)
        guard !text.isEmpty else { return false }
        return MusicInsightTitleClean.hasVersionWord(text) || MusicInsightTitleClean.hasYearPrefix(text)
    }

    static func isFeaturingTag(_ raw: String) -> Bool {
        let text = Array(asciiTrimmed(raw).utf8).map(MusicInsightTitleClean.lower)
        guard let first = MusicInsightTitleClean.words(text).first, first.start == 0 else { return false }
        return MusicInsightTitleClean.featuringWords.contains(first.word)
    }

    static func isVersionSuffix(_ raw: String) -> Bool {
        isVersionTag(raw) || isFeaturingTag(raw)
    }

    static func normalized(_ raw: String) -> String {
        let cleaned = searchTitle(raw)
        guard !cleaned.isEmpty else { return "" }
        return rawNormalized(cleaned)
    }

    /// Folds case/diacritics/punctuation without stripping edition or version suffixes.
    static func rawNormalized(_ raw: String) -> String {
        let trimmed = asciiTrimmed(raw)
        guard !trimmed.isEmpty else { return "" }
        let text = trimmed.folding(options: [.caseInsensitive, .diacriticInsensitive], locale: posixLocale).lowercased()
        var out = ""
        out.reserveCapacity(text.utf8.count)
        var pendingSpace = false
        for scalar in text.unicodeScalars {
            if alphanumerics.contains(scalar) {
                if pendingSpace, !out.isEmpty {
                    out.unicodeScalars.append(" ")
                }
                pendingSpace = false
                out.unicodeScalars.append(scalar)
            } else {
                pendingSpace = true
            }
        }
        return out
    }

    static func sameNormalized(_ lhsNorm: String, _ rhsNorm: String) -> Bool {
        !lhsNorm.isEmpty && lhsNorm == rhsNorm
    }

    static func same(_ lhs: String, _ rhs: String) -> Bool {
        sameNormalized(normalized(lhs), normalized(rhs))
    }

    private static let emDash = "\u{2014}"

    static func asciiTrimmed(_ raw: String) -> String {
        let bytes = Array(raw.utf8)
        var lo = 0
        var hi = bytes.count
        while lo < hi, MusicInsightTitleClean.isSpace(bytes[lo]) {
            lo += 1
        }
        while hi > lo, MusicInsightTitleClean.isSpace(bytes[hi - 1]) {
            hi -= 1
        }
        if lo == 0, hi == bytes.count { return raw }
        return String(decoding: bytes[lo..<hi], as: UTF8.self)
    }

    /// Lowercases A–Z only, leaving every other byte as is.
    static func asciiLowered(_ raw: String) -> String {
        String(decoding: raw.utf8.map(MusicInsightTitleClean.lower), as: UTF8.self)
    }
}

/// Only ASCII bytes and whole U+2013/U+2014 dashes are cut so UTF-8 stays valid.
enum MusicInsightTitleClean {
    static func isSpace(_ byte: UInt8) -> Bool {
        byte == 0x20 || (0x09...0x0D).contains(byte)
    }

    static func lower(_ byte: UInt8) -> UInt8 {
        (0x41...0x5A).contains(byte) ? byte + 0x20 : byte
    }

    private static func isDigit(_ byte: UInt8) -> Bool {
        (0x30...0x39).contains(byte)
    }

    private static func isWordByte(_ byte: UInt8) -> Bool {
        isDigit(byte) || (0x41...0x5A).contains(byte) || (0x61...0x7A).contains(byte) || byte == UInt8(ascii: "_")
    }

    private static func wordSet(_ words: [String]) -> Set<[UInt8]> {
        Set(words.map { Array($0.utf8) })
    }

    private static let versionWords = wordSet([
        "remaster", "remasters", "remastered", "version", "versions", "edition", "editions",
        "remix", "remixes", "mix", "mixes", "mono", "stereo", "deluxe", "expanded", "anniversary",
        "reissue", "reissues", "live", "bonus", "atmos", "spatial", "surround", "quadraphonic",
        "quadrophonic", "binaural", "immersive",
    ])

    static let featuringWords = wordSet(["feat", "ft", "featuring", "with"])

    static func words(_ text: [UInt8]) -> [(start: Int, word: [UInt8])] {
        var out: [(start: Int, word: [UInt8])] = []
        var i = 0
        while i < text.count {
            guard isWordByte(text[i]) else {
                i += 1
                continue
            }
            let start = i
            while i < text.count, isWordByte(text[i]) {
                i += 1
            }
            out.append((start, Array(text[start..<i])))
        }
        return out
    }

    static func hasVersionWord(_ text: [UInt8]) -> Bool {
        words(text).contains { versionWords.contains($0.word) }
    }

    static func hasYearPrefix(_ text: [UInt8]) -> Bool {
        guard text.count >= 4, text[0..<4].allSatisfy(isDigit) else { return false }
        return text.count == 4 || !isWordByte(text[4])
    }

    private static func string(_ bytes: ArraySlice<UInt8>) -> String {
        String(decoding: bytes, as: UTF8.self)
    }

    private static let featuringTailTags: Set<[UInt8]> = [
        Array("feat".utf8), Array("feat.".utf8), Array("ft".utf8), Array("ft.".utf8), Array("featuring".utf8),
    ]
    private static let ordinalSuffixes: Set<[UInt8]> = [
        Array("st".utf8), Array("nd".utf8), Array("rd".utf8), Array("th".utf8),
    ]

    static func stripFeaturingTail(_ text: [UInt8]) -> [UInt8] {
        let tags = featuringTailTags
        var i = 0
        while i < text.count {
            if !isSpace(text[i]) {
                i += 1
                continue
            }
            var j = i
            while j < text.count, isSpace(text[j]) {
                j += 1
            }
            if j >= text.count { break }
            var k = j
            while k < text.count, !isSpace(text[k]) {
                k += 1
            }
            if tags.contains(text[j..<k].map(lower)), k < text.count {
                var after = k
                while after < text.count, isSpace(text[after]) {
                    after += 1
                }
                if after < text.count { return Array(text[..<i]) }
            }
            i = j
        }
        return text
    }

    static func stripVersionBrackets(_ text: [UInt8]) -> [UInt8] {
        let openParen = UInt8(ascii: "("), openSquare = UInt8(ascii: "[")
        var ranges: [Range<Int>] = []
        var i = 0
        while i < text.count {
            let open = text[i]
            guard open == openParen || open == openSquare else {
                i += 1
                continue
            }
            let close = open == openParen ? UInt8(ascii: ")") : UInt8(ascii: "]")
            var j = i + 1
            while j < text.count, text[j] != close, text[j] != openParen, text[j] != openSquare {
                j += 1
            }
            guard j < text.count, text[j] == close else {
                i += 1
                continue
            }
            let inner = string(text[(i + 1)..<j])
            if MusicInsightQuery.isVersionTag(inner) || MusicInsightQuery.isFeaturingTag(inner) {
                let start = i > 0 && isSpace(text[i - 1]) ? i - 1 : i
                ranges.append(start..<(j + 1))
            }
            i = j + 1
        }
        var out = text
        for range in ranges.reversed() {
            out.removeSubrange(range)
        }
        return out
    }

    private static func dashLength(_ text: [UInt8], _ i: Int) -> Int {
        if text[i] == UInt8(ascii: "-") { return 1 }
        if i + 2 < text.count, text[i] == 0xE2, text[i + 1] == 0x80, text[i + 2] == 0x93 || text[i + 2] == 0x94 { return 3 }
        return 0
    }

    static func stripDashSuffix(_ input: [UInt8]) -> [UInt8] {
        var text = input
        while true {
            var found: Int?
            var tailStart = 0
            for i in text.indices {
                let len = dashLength(text, i)
                guard len > 0, i > 0, isSpace(text[i - 1]) else { continue }
                let after = i + len
                guard after < text.count, isSpace(text[after]) else { continue }
                var start = i
                while start > 0, isSpace(text[start - 1]) {
                    start -= 1
                }
                found = start
                tailStart = after
                break
            }
            guard let cut = found else { break }
            while tailStart < text.count, isSpace(text[tailStart]) {
                tailStart += 1
            }
            if !MusicInsightQuery.isVersionSuffix(string(text[tailStart...])) { break }
            text = Array(text[..<cut])
        }
        return text
    }

    static func stripTrailingAnniversary(_ text: [UInt8]) -> [UInt8] {
        var end = text.count
        while end > 0, isSpace(text[end - 1]) {
            end -= 1
        }
        func consumeWordBack(_ word: String) -> Bool {
            let lit = Array(word.utf8)
            guard end >= lit.count else { return false }
            let at = end - lit.count
            guard text[at..<end].map(lower) == lit else { return false }
            if at > 0, !isSpace(text[at - 1]) { return false }
            end = at
            while end > 0, isSpace(text[end - 1]) {
                end -= 1
            }
            return true
        }
        _ = consumeWordBack("edition") || consumeWordBack("experience") || consumeWordBack("remastered")
            || consumeWordBack("remaster") || consumeWordBack("version")
        guard consumeWordBack("anniversary"), end >= 3 else { return text }
        let suffix = [lower(text[end - 2]), lower(text[end - 1])]
        guard ordinalSuffixes.contains(suffix) else { return text }
        var numStart = end - 2
        var digits = 0
        while numStart > 0, isDigit(text[numStart - 1]), digits < 3 {
            numStart -= 1
            digits += 1
        }
        guard digits >= 1 else { return text }
        if numStart > 0, !isSpace(text[numStart - 1]) { return text }
        var cut = numStart
        while cut > 0, isSpace(text[cut - 1]) {
            cut -= 1
        }
        return Array(text[..<cut])
    }

    static func collapseSpace(_ text: [UInt8]) -> [UInt8] {
        var out: [UInt8] = []
        out.reserveCapacity(text.count)
        var space = false
        for byte in text {
            if isSpace(byte) {
                space = true
                continue
            }
            if space, !out.isEmpty { out.append(0x20) }
            space = false
            out.append(byte)
        }
        return out
    }
}
