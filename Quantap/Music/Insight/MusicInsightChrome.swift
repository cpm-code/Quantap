import CoreGraphics
import Foundation
import SwiftUI

/// Titled Notes window; must not keep the tap alive after the dashboard closes (`QuantapWindowClose`).
enum MusicInsightWindow {
    static let title = String(localized: "Insights")
    static let id = "track-insight"
    static let openHint = String(localized: "Open track insights")
    static let artHoverTitle = title

    static func isDashboard(title: String, identifier: String?) -> Bool {
        if identifier == id { return false }
        if identifier == QuantapSetupWindow.id { return false }
        if identifier == "dashboard" { return true }
        if title == QuantapSetupWindow.title { return false }
        return title == "Quantap"
    }
}

enum MusicInsightCreditsChrome {
    static let sectionTitle = AppleMusicEditorialChrome.creditsSectionTitle

    static func text(_ lines: [MusicInsightCreditLine]) -> String {
        lines.map(\.line).joined(separator: "\n")
    }
}

enum MusicInsightProseChrome {
    static let blockSpacing: CGFloat = 8

    enum Block: Equatable, Sendable {
        case heading(String)
        case paragraph(String)
        case bullet(String)
    }

    static func blocks(from text: String) -> [Block] {
        let chunks = text
            .components(separatedBy: "\n\n")
            .map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
            .filter { !$0.isEmpty }
        guard !chunks.isEmpty else { return [] }
        return chunks.map(block(from:))
    }

    static func collapseHorizontalSpaces(_ text: String) -> String {
        guard !text.isEmpty else { return text }
        return text.replacing(#/[ \t]+/#, with: " ")
    }

    static func block(from chunk: String) -> Block {
        if chunk.hasPrefix("## ") {
            let title = String(chunk.dropFirst(3)).trimmingCharacters(in: .whitespacesAndNewlines)
            return .heading(title.isEmpty ? chunk : title)
        }
        if chunk.hasPrefix("• ") {
            let item = String(chunk.dropFirst(2)).trimmingCharacters(in: .whitespacesAndNewlines)
            return .bullet(item.isEmpty ? chunk : item)
        }
        // Soft-wrapped single newlines inside a chunk stay one paragraph.
        let collapsed = collapseHorizontalSpaces(chunk.replacingOccurrences(of: "\n", with: " "))
            .trimmingCharacters(in: .whitespacesAndNewlines)
        return .paragraph(collapsed.isEmpty ? chunk : collapsed)
    }
}

enum MusicInsightBackgroundChrome {
    static let sectionTitle = "Background"
    static let proseScrollMaxHeight: CGFloat = 280
    static let proseScrollCharacterThreshold = 420

    static func needsProseScroll(_ text: String) -> Bool {
        text.count >= proseScrollCharacterThreshold
    }

    enum Branch: Equatable, Sendable, CaseIterable {
        case grokipedia
        case wikipedia
        case audioDB
        case empty
    }

    static func sourceCaption(_ source: MusicInsightSource) -> String {
        source.rawValue
    }

    static func branch(grokipedia: String = "", wikiExtract: String, audioDBDescription: String) -> Branch {
        if !grokipedia.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty { return .grokipedia }
        if !wikiExtract.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty { return .wikipedia }
        if !audioDBDescription.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty { return .audioDB }
        return .empty
    }

    static func source(for branch: Branch) -> MusicInsightSource? {
        switch branch {
        case .grokipedia: .grokipedia
        case .wikipedia: .wikipedia
        case .audioDB: .audioDB
        case .empty: nil
        }
    }
}

extension MusicInsightArtGate {
    /// Packaging is kept only when the query album is empty or the bound album matches.
    private static func accepts(
        packaging: Bool,
        wantEmpty: Bool,
        boundEmpty: Bool,
        albumSame: Bool
    ) -> Bool {
        if !packaging || wantEmpty { return true }
        if boundEmpty { return false }
        return albumSame
    }

    static func accepts(_ image: MusicInsightImage, queryAlbum: String) -> Bool {
        let want = queryAlbum.trimmingCharacters(in: .whitespacesAndNewlines)
        let bound = image.releaseAlbum.trimmingCharacters(in: .whitespacesAndNewlines)
        let packaging = MusicInsightArtGate.isPackaging(image.role)
        return accepts(
            packaging: packaging,
            wantEmpty: want.isEmpty,
            boundEmpty: bound.isEmpty,
            albumSame: !want.isEmpty && !bound.isEmpty && MusicInsightQuery.same(bound, want)
        )
    }

    static func filterIdentity(
        _ images: [MusicInsightImage],
        queryAlbum: String
    ) -> [MusicInsightImage] {
        guard !images.isEmpty else { return [] }
        let want = queryAlbum.trimmingCharacters(in: .whitespacesAndNewlines)
        let wantEmpty = want.isEmpty
        let wantNorm = wantEmpty ? "" : MusicInsightQuery.normalized(want)
        return images.filter { image in
            let packaging = isPackaging(image.role)
            if wantEmpty || !packaging { return true }
            let bound = image.releaseAlbum.trimmingCharacters(in: .whitespacesAndNewlines)
            return !bound.isEmpty
                && MusicInsightQuery.sameNormalized(MusicInsightQuery.normalized(bound), wantNorm)
        }
    }

    static func visibleImages(
        _ images: [MusicInsightImage],
        query: MusicInsightQuery.Request
    ) -> [MusicInsightImage] {
        let album = query.lookupAlbum.isEmpty ? query.album : query.lookupAlbum
        let identity = filterIdentity(images, queryAlbum: album)
        guard !identity.isEmpty else { return [] }
        let filter = MusicInsightFeedback.visibilityFilter(query: query)
        if filter.hiddenItems.isEmpty, filter.suppressedSources.isEmpty {
            return identity
        }
        return identity.filter { image in
            !filter.hiddenItems.contains(image.id)
                && !filter.suppressedSources.contains(image.source.rawValue)
        }
    }
}

struct MusicInsightImage: Equatable, Sendable, Identifiable {
    var url: URL
    var role: MusicInsightImageRole
    var source: MusicInsightSource
    /// Declared pixel size when the catalog supplies it. Zero = unknown.
    var pixelWidth: Int = 0
    var pixelHeight: Int = 0
    /// Album / release title this frame is bound to. Empty = unbound (artist fanart / photo).
    /// Packaging roles must match Now Playing album when that album is known.
    var releaseAlbum: String = ""

    var id: String {
        "\(source.rawValue)|\(role.rawValue)|\(url.absoluteString)"
    }

    var pixelArea: Int {
        let w = max(0, pixelWidth)
        let h = max(0, pixelHeight)
        guard w > 0, h > 0 else { return 0 }
        return w * h
    }
}

enum MusicInsightImageRole: String, CaseIterable, Equatable, Sendable {
    case cover
    case back
    case booklet
    case spine
    case medium
    case fanart
    case photo

    var label: String {
        switch self {
        case .cover: "Cover"
        case .back: "Back"
        case .booklet: "Booklet"
        case .spine: "Spine"
        case .medium: "Disc"
        case .fanart: "Fanart"
        case .photo: "Photo"
        }
    }
}

enum MusicInsightArtGate {
    static let generation = "notes3-fanart-deezer"

    static func isPackaging(_ role: MusicInsightImageRole) -> Bool {
        switch role {
        case .cover, .back, .booklet, .spine, .medium: true
        case .fanart, .photo: false
        }
    }

    static func stamped(_ image: MusicInsightImage, album: String) -> MusicInsightImage {
        var next = image
        let cur = next.releaseAlbum.trimmingCharacters(in: .whitespacesAndNewlines)
        let want = album.trimmingCharacters(in: .whitespacesAndNewlines)
        next.releaseAlbum = (cur.isEmpty && !want.isEmpty) ? want : cur
        return next
    }
}

enum MusicInsightFollow {
    static func begin(
        phase: MusicInsightPhase,
        query: MusicInsightQuery.Request?,
        cached: MusicInsightLoad?
    ) -> (MusicInsightPhase, fetch: Bool) {
        guard let query else { return (.idle, false) }
        switch cached {
        case .ready(let insight)?:
            return (.ready(retitled(insight, to: query)), false)
        case .unavailable(let artist, let title)?:
            return (.unavailable(artist: artist, title: title), false)
        case .transport(let artist, let title)?:
            return (.unavailable(artist: artist, title: title), true)
        case nil:
            break
        }
        if case .loading(let current) = phase, current == query {
            return (phase, false)
        }
        if case .ready(let insight) = phase,
           MusicInsightQuery.sharesRelease(MusicInsightQuery.request(from: insight), query),
           hasArtwork(insight) {
            return (.ready(retitled(insight, to: query)), true)
        }
        return (.loading(query), true)
    }
}

struct AppleMusicAlbumPage: Equatable, Sendable {
    let hint: AlbumBadgeHint
    let editorial: AppleMusicEditorial

    static let empty = AppleMusicAlbumPage(hint: .none, editorial: .empty)
}

actor MusicCatalogCoordinator {
    static let shared = MusicCatalogCoordinator()

    private struct CachedSong {
        let song: ITunesSong?
        let durationAware: Bool
    }

    private static let cacheCap = 64
    private var songs: [String: CachedSong] = [:]
    private var songOrder: [String] = []
    private var inFlight: [String: Task<MusicInsightCoverSongLookup, Never>] = [:]
    private var albumPages: [String: AppleMusicAlbumPage] = [:]
    private var albumPageOrder: [String] = []
    private var inFlightPages: [String: Task<(page: AppleMusicAlbumPage, completed: Bool), Never>] = [:]
    private var resetGeneration: UInt64 = 0

    func resolveSong(
        query: MusicInsightQuery.Request,
        country: String,
        fetch: @escaping @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> MusicInsightCoverSongLookup {
        let normalizedCountry = MusicInsightEndpoint.normalizedCountryCode(country)
        let key = "\(normalizedCountry)|\(MusicInsightQuery.editionCacheKey(query))"
        let wantsDuration = query.durationMs > 0
        if let cached = songs[key], !wantsDuration || cached.durationAware {
            return cached.song.map(MusicInsightCoverSongLookup.found) ?? .missing
        }
        let flightKey = wantsDuration ? "\(key)|d" : key
        if let running = inFlight[flightKey] {
            return await running.value
        }
        let gen = resetGeneration
        let task = Task { () -> MusicInsightCoverSongLookup in
            guard let url = MusicInsightEndpoint.itunesSearch(query, country: normalizedCountry) else { return .missing }
            let http = await fetch(URLRequest(url: url))
            guard let body = http.ok else {
                return (http.status == 404 || http.status == 410) ? .missing : .failed
            }
            return await MusicInsightClient.resolveItunesSong(
                query: query,
                country: normalizedCountry,
                primaryData: body,
                fetch: fetch
            )
        }
        inFlight[flightKey] = task
        let result = await task.value
        guard resetGeneration == gen else { return result }
        inFlight[flightKey] = nil
        switch result {
        case .found(let song):
            if wantsDuration || songs[key]?.durationAware != true {
                MusicInsightLRU.insert(
                    CachedSong(song: song, durationAware: wantsDuration),
                    key: key,
                    cap: Self.cacheCap,
                    order: &songOrder,
                    storage: &songs
                )
            }
        case .missing:
            if wantsDuration || songs[key]?.durationAware != true {
                MusicInsightLRU.insert(
                    CachedSong(song: nil, durationAware: wantsDuration),
                    key: key,
                    cap: Self.cacheCap,
                    order: &songOrder,
                    storage: &songs
                )
            }
        case .failed:
            break
        }
        return result
    }

    func resolveAlbumPage(
        collectionID: Int,
        country: String,
        userAgent: String,
        fetch: @escaping @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> (page: AppleMusicAlbumPage, completed: Bool) {
        guard AppleMusicEditorialParse.acceptsCollectionID(collectionID) else {
            return (.empty, true)
        }
        let normalizedCountry = MusicInsightEndpoint.normalizedCountryCode(country)
        let key = "\(normalizedCountry)|\(collectionID)"
        if let cached = albumPages[key] {
            return (cached, true)
        }
        if let running = inFlightPages[key] {
            return await running.value
        }
        let gen = resetGeneration
        let task = Task { () -> (page: AppleMusicAlbumPage, completed: Bool) in
            guard let req = MusicInsightEndpoint.appleMusicAlbumRequest(
                collectionID: collectionID,
                country: normalizedCountry,
                userAgent: userAgent
            ) else {
                return (.empty, true)
            }
            let http = await fetch(req)
            guard let body = http.ok else {
                return (.empty, http.status == 404 || http.status == 410)
            }
            let page = AppleMusicAlbumPage(
                hint: AlbumBadgeParse.hint(fromPage: body),
                editorial: AppleMusicEditorialParse.fromPage(body)
            )
            return (page, true)
        }
        inFlightPages[key] = task
        let result = await task.value
        guard resetGeneration == gen else { return result }
        inFlightPages[key] = nil
        if result.completed {
            MusicInsightLRU.insert(
                result.page,
                key: key,
                cap: Self.cacheCap,
                order: &albumPageOrder,
                storage: &albumPages
            )
        }
        return result
    }

    func reset() {
        resetGeneration &+= 1
        songs.removeAll()
        songOrder.removeAll()
        for task in inFlight.values {
            task.cancel()
        }
        inFlight.removeAll()
        albumPages.removeAll()
        albumPageOrder.removeAll()
        for task in inFlightPages.values {
            task.cancel()
        }
        inFlightPages.removeAll()
    }
}

extension MusicInsightFollow {
    /// Drops stale lookups; merges same-release galleries so album art stays across track skips.
    static func apply(
        load: MusicInsightLoad,
        query: MusicInsightQuery.Request,
        shown: MusicInsightQuery.Request?,
        previous: MusicInsightPhase = .idle
    ) -> MusicInsightPhase? {
        guard shown == query else { return nil }
        if case .transport(let artist, let title) = load {
            return .unavailable(artist: artist, title: title)
        }
        let base = begin(phase: .idle, query: query, cached: load).0
        guard case .ready(var next) = base else { return base }
        let target = query.album.isEmpty ? MusicInsightQuery.request(from: next) : query
        guard case .ready(let prior) = previous,
              MusicInsightQuery.sharesRelease(MusicInsightQuery.request(from: prior), target)
        else {
            return .ready(next)
        }
        next = mergeArtwork(prior: prior, next: next)
        return .ready(next)
    }

    static func retitled(_ insight: MusicInsight, to query: MusicInsightQuery.Request) -> MusicInsight {
        let sameTrack = MusicInsightQuery.same(insight.artist, query.artist)
            && MusicInsightQuery.same(insight.title, query.title)
        var next = insight
        next.artist = query.artist
        next.title = query.title
        if !query.album.isEmpty {
            next.album = query.album
        }
        guard !sameTrack else { return next }
        // Track-scoped prose must not linger under a new title.
        next.background = ""
        next.backgroundSource = nil
        next.trackEditorial = ""
        next.disambiguation = ""
        next.creditLines = []
        next.position = ""
        return next
    }

    static func hasArtwork(_ insight: MusicInsight) -> Bool {
        insight.coverURL != nil || insight.fanartURL != nil || !insight.images.isEmpty
    }

    static func mergeArtwork(prior: MusicInsight, next: MusicInsight) -> MusicInsight {
        var merged = next
        if next.images.isEmpty, !prior.images.isEmpty {
            merged.images = prior.images
            merged.coverURL = next.coverURL ?? prior.coverURL
            merged.fanartURL = next.fanartURL ?? prior.fanartURL
            return merged
        }
        if prior.images.isEmpty {
            return merged
        }
        let gallery = MusicInsightArtwork.dedupeKeepingBest(prior.images + next.images)
        if gallery.isEmpty { return merged }
        merged.images = gallery
        merged.coverURL = MusicInsightArtwork.preferredCover(from: gallery) ?? next.coverURL ?? prior.coverURL
        merged.fanartURL = MusicInsightArtwork.preferredFanart(from: gallery) ?? next.fanartURL ?? prior.fanartURL
        return merged
    }
}

enum MusicInsightLRU {
    static func insert<Value>(
        _ value: Value,
        key: String,
        cap: Int,
        order: inout [String],
        storage: inout [String: Value]
    ) {
        if storage[key] != nil {
            order.removeAll { $0 == key }
        }
        storage[key] = value
        order.append(key)
        while order.count > cap {
            let dropped = order.removeFirst()
            storage[dropped] = nil
        }
    }
}

struct MusicInsightCache: Equatable, Sendable {
    static let cap = 32

    private(set) var order: [String] = []
    private(set) var values: [String: MusicInsightLoad] = [:]

    func get(_ key: String) -> MusicInsightLoad? {
        values[key]
    }

    mutating func insert(_ load: MusicInsightLoad, key: String) {
        MusicInsightLRU.insert(load, key: key, cap: Self.cap, order: &order, storage: &values)
    }
}

@MainActor
enum MusicInsightMemory {
    private static var cache = MusicInsightCache()

    private static func scoped(_ key: String) -> String {
        "\(MusicInsightArtGate.generation)|\(key)"
    }

    static func get(_ key: String) -> MusicInsightLoad? {
        cache.get(scoped(key))
    }

    static func insert(_ load: MusicInsightLoad, key: String) {
        guard MusicInsightLoadBridge.persists(load) else { return }
        cache.insert(load, key: scoped(key))
    }

    static func insert(_ load: MusicInsightLoad, query: MusicInsightQuery.Request) {
        insert(load, key: MusicInsightQuery.cacheKey(query))
        guard case .ready(let insight) = load, MusicInsightFollow.hasArtwork(insight),
              let releaseKey = MusicInsightQuery.releaseCacheKey(query) else { return }
        insert(load, key: releaseKey)
    }

    static func load(for query: MusicInsightQuery.Request) -> MusicInsightLoad? {
        if let hit = get(MusicInsightQuery.cacheKey(query)) { return hit }
        guard let releaseKey = MusicInsightQuery.releaseCacheKey(query) else { return nil }
        return get(releaseKey)
    }

    static func reset() {
        cache = MusicInsightCache()
    }
}
