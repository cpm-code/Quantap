import Foundation

enum MusicInsightArtworkSourceRank: Int, CaseIterable, Equatable, Sendable {
    case onDevice = 0
    case wikipedia = 2
    case audioDB = 4
    case deezer = 5
    case musicBrainz = 7
    case itunes = 8
    /// Text-only source; ranked negative so it never beats gallery artwork.
    case grokipedia = -1

    init(_ source: MusicInsightSource) {
        switch source {
        case .onDevice: self = .onDevice
        case .wikipedia: self = .wikipedia
        case .audioDB: self = .audioDB
        case .deezer: self = .deezer
        case .musicBrainz: self = .musicBrainz
        case .itunes: self = .itunes
        case .grokipedia: self = .grokipedia
        }
    }
}

enum MusicInsightArtworkRoleRank: Int, CaseIterable, Equatable, Sendable {
    case fanart = 0
    case photo = 1
    case medium = 2
    case spine = 3
    case booklet = 4
    case back = 5
    case cover = 6

    init(_ role: MusicInsightImageRole) {
        switch role {
        case .fanart: self = .fanart
        case .photo: self = .photo
        case .medium: self = .medium
        case .spine: self = .spine
        case .booklet: self = .booklet
        case .back: self = .back
        case .cover: self = .cover
        }
    }
}

enum MusicInsightArtwork {
    static let itunesDisplaySide = "1000x1000bb"

    static func itunesDisplayURL(_ raw: String) -> URL? {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return nil }
        let sized = trimmed.replacingOccurrences(of: "100x100bb", with: itunesDisplaySide)
        return httpURL(sized)
    }

    static func archiveFront(releaseGroupID: String) -> URL? {
        let id = releaseGroupID.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard isReleaseGroupID(id) else { return nil }
        return URL(string: "https://coverartarchive.org/release-group/\(id)/front-1200")
    }

    static func archiveList(releaseGroupID: String) -> URL? {
        let id = releaseGroupID.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard isReleaseGroupID(id) else { return nil }
        return URL(string: "https://coverartarchive.org/release-group/\(id)")
    }

    static func isReleaseGroupID(_ raw: String) -> Bool {
        let chars = Array(raw.utf8)
        guard chars.count == 36 else { return false }
        for (idx, byte) in chars.enumerated() {
            if idx == 8 || idx == 13 || idx == 18 || idx == 23 {
                if byte != 0x2D { return false }
            } else {
                let isHex = (byte >= 0x30 && byte <= 0x39)
                    || (byte >= 0x41 && byte <= 0x46)
                    || (byte >= 0x61 && byte <= 0x66)
                if !isHex { return false }
            }
        }
        return true
    }

    static func cover(itunes: URL?, archive: URL?, audioDB: URL?) -> URL? {
        itunes ?? archive ?? audioDB
    }

    static func gallery(
        itunes: URL?,
        archive: [MusicInsightImage],
        audioDB: [MusicInsightImage],
        wikipedia: [MusicInsightImage],
        deezer: [MusicInsightImage] = [],
        queryAlbum: String = ""
    ) -> [MusicInsightImage] {
        var candidates: [MusicInsightImage] = []
        if let itunes {
            candidates.append(
                MusicInsightArtGate.stamped(
                    MusicInsightImage(url: itunes, role: .cover, source: .itunes),
                    album: queryAlbum
                )
            )
        }
        // Place covers ahead of other roles so same-URL dedupe retains the cover role.
        let ordered = archive + deezer + audioDB + wikipedia
        candidates += ordered.filter { $0.role == .cover }
        candidates += ordered.filter { $0.role != .cover }
        let gated = MusicInsightArtGate.filterIdentity(candidates, queryAlbum: queryAlbum)
        return dedupeKeepingBest(gated)
    }

    static func dedupeKeepingBest(_ images: [MusicInsightImage]) -> [MusicInsightImage] {
        guard !images.isEmpty else { return [] }
        var bestByIdentity: [String: MusicInsightImage] = [:]
        var order: [String] = []
        for image in images {
            let key = identityKey(for: image.url)
            if let existing = bestByIdentity[key] {
                if prefers(image, to: existing) {
                    bestByIdentity[key] = image
                }
            } else {
                bestByIdentity[key] = image
                order.append(key)
            }
        }
        let deduped = order.compactMap { bestByIdentity[$0] }
        let covers = deduped.filter { $0.role == .cover }
        let rest = deduped.filter { $0.role != .cover }
        return covers + rest
    }

    static func prefers(_ lhs: MusicInsightImage, to rhs: MusicInsightImage) -> Bool {
        let la = effectiveArea(lhs), ra = effectiveArea(rhs)
        if la != ra { return la > ra }
        let lf = formatBonus(lhs.url), rf = formatBonus(rhs.url)
        if lf != rf { return lf > rf }
        let ls = MusicInsightArtworkSourceRank(lhs.source).rawValue
        let rs = MusicInsightArtworkSourceRank(rhs.source).rawValue
        if ls != rs { return ls > rs }
        return MusicInsightArtworkRoleRank(lhs.role).rawValue > MusicInsightArtworkRoleRank(rhs.role).rawValue
    }

    static func effectiveArea(_ image: MusicInsightImage) -> Int {
        let declared = max(image.pixelArea, 0)
        let side = urlImpliedSide(image.url)
        let implied: Int
        if side > 0 {
            let (product, overflow) = side.multipliedReportingOverflow(by: side)
            implied = overflow ? Int.max : product
        } else {
            implied = 0
        }
        return max(declared, implied)
    }

    static func identityKey(for url: URL) -> String {
        var h = (url.host ?? "").lowercased()
        if h.hasPrefix("www.") { h.removeFirst(4) }
        var p = url.path.lowercased()
        while p.count > 1, p.hasSuffix("/") {
            p.removeLast()
        }
        p = replaceSizeBBToken(p)
        p = stripTrailingSizeTag(p)
        p = p.replacingOccurrences(of: "/thumbhq/", with: "/thumb/")
            .replacingOccurrences(of: "/fanarthq/", with: "/fanart/")
        if h.contains("coverartarchive.org") {
            for ext in [".jpeg", ".jpg", ".png", ".gif", ".webp"] where p.hasSuffix(ext) {
                p.removeLast(ext.count)
                break
            }
        }
        return "\(h)|\(p)"
    }

    private static func replaceSizeBBToken(_ p: String) -> String {
        let bytes = Array(p.utf8)
        var out: [UInt8] = []
        out.reserveCapacity(bytes.count)
        var i = 0
        while i < bytes.count {
            if bytes[i] >= 0x30, bytes[i] <= 0x39 {
                var a = i
                while a < bytes.count, bytes[a] >= 0x30, bytes[a] <= 0x39 {
                    a += 1
                }
                if a < bytes.count, bytes[a] == 0x78 { // 'x'
                    let b = a + 1
                    var c = b
                    while c < bytes.count, bytes[c] >= 0x30, bytes[c] <= 0x39 {
                        c += 1
                    }
                    if c > b, c + 1 < bytes.count, bytes[c] == 0x62, bytes[c + 1] == 0x62 { // 'bb'
                        out.append(contentsOf: "SIZEbb".utf8)
                        i = c + 2
                        continue
                    }
                }
            }
            out.append(bytes[i])
            i += 1
        }
        return String(decoding: out, as: UTF8.self)
    }

    private static func stripTrailingSizeTag(_ p: String) -> String {
        let bytes = Array(p.utf8)
        var out: [UInt8] = []
        out.reserveCapacity(bytes.count)
        let tags: [[UInt8]] = [Array("-250".utf8), Array("-500".utf8), Array("-1200".utf8)]
        var i = 0
        while i < bytes.count {
            if bytes[i] == 0x2D { // '-'
                var matched = false
                for tag in tags where i + tag.count <= bytes.count && Array(bytes[i..<(i + tag.count)]) == tag {
                    if i + tag.count == bytes.count || bytes[i + tag.count] == 0x2E { // '.'
                        i += tag.count
                        matched = true
                        break
                    }
                }
                if matched { continue }
            }
            out.append(bytes[i])
            i += 1
        }
        return String(decoding: out, as: UTF8.self)
    }

    static func urlImpliedSide(_ url: URL) -> Int {
        let bytes = Array(url.path.lowercased().utf8)
        if bytes.count >= 4 {
            for i in 0..<(bytes.count - 3) {
                guard bytes[i] >= 0x30, bytes[i] <= 0x39 else { continue }
                var a = i
                while a < bytes.count, bytes[a] >= 0x30, bytes[a] <= 0x39 {
                    a += 1
                }
                guard a < bytes.count, bytes[a] == 0x78 else { continue }
                let b = a + 1
                var c = b
                while c < bytes.count, bytes[c] >= 0x30, bytes[c] <= 0x39 {
                    c += 1
                }
                if c > b, c + 1 < bytes.count, bytes[c] == 0x62, bytes[c + 1] == 0x62 {
                    let w = Int(String(decoding: bytes[i..<a], as: UTF8.self)) ?? 0
                    let h = Int(String(decoding: bytes[b..<c], as: UTF8.self)) ?? 0
                    return max(w, h)
                }
            }
        }
        if bytes.count >= 5 {
            for i in 0..<(bytes.count - 4) where bytes[i] == 0x2D {
                let s = i + 1
                var e = s
                while e < bytes.count, bytes[e] >= 0x30, bytes[e] <= 0x39 {
                    e += 1
                }
                let n = e - s
                if n == 3 || n == 4, e == bytes.count || bytes[e] == 0x2E {
                    return Int(String(decoding: bytes[s..<e], as: UTF8.self)) ?? 0
                }
            }
        }
        let p = String(decoding: bytes, as: UTF8.self)
        if p.contains("thumbhq") || p.contains("/hq/") || p.contains("_hq") { return 1_000 }
        if p.contains("lossless") || p.contains("original") { return 2_000 }
        if p.contains("large") { return 800 }
        return 0
    }

    static func formatBonus(_ url: URL) -> Int {
        switch url.pathExtension.lowercased() {
        case "png", "tif", "tiff": 2
        case "webp": 1
        default: 0
        }
    }

    static func preferredCover(from images: [MusicInsightImage]) -> URL? {
        images.first(where: { $0.role == .cover })?.url ?? images.first?.url
    }

    static func preferredFanart(from images: [MusicInsightImage]) -> URL? {
        images.first(where: { $0.role == .fanart })?.url
    }

    static func httpURL(_ raw: String) -> URL? {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return nil }
        var candidate = trimmed
        if candidate.hasPrefix("//") {
            candidate = "https:" + candidate
        } else if candidate.lowercased().hasPrefix("http://") {
            candidate = "https://" + candidate.dropFirst("http://".count)
        }
        guard let url = URL(string: candidate), let scheme = url.scheme?.lowercased(), scheme == "https" || scheme == "http", url.host != nil else { return nil }
        return url
    }
}
