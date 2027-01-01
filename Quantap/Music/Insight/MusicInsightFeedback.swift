import Foundation
import Synchronization

enum MusicInsightFeedback {
    static let defaultsKey = "QuantapMusicInsightFeedback.v1"
    static let maxEvents = 256
    static let maxReleaseKeys = 256

    private struct CachedStore: Sendable {
        var rawData: Data?
        var hasLoaded = false
        var store = Store()
    }

    private static let cache = Mutex(CachedStore())

    enum Kind: String, Codable, Equatable, Sendable, CaseIterable {
        case image
        case section
        case pressing
    }

    enum Verdict: String, Codable, Equatable, Sendable, CaseIterable {
        case wrong
        case right
    }

    struct Event: Codable, Equatable, Sendable, Identifiable {
        var id: String
        var artist: String
        var album: String
        // periphery:ignore - Codable/Equatable Event schema field
        var title: String
        // periphery:ignore - Codable/Equatable Event schema field
        var source: String
        // periphery:ignore - Codable/Equatable Event schema field
        var itemID: String
        // periphery:ignore - Codable/Equatable Event schema field
        var kind: Kind
        // periphery:ignore - Codable/Equatable Event schema field
        var verdict: Verdict
        // periphery:ignore - Codable/Equatable Event schema field
        var at: Date
    }

    struct Store: Codable, Equatable, Sendable {
        var events: [Event] = []
        var hiddenItemIDs: [String: [String]] = [:]
        /// Soft-suppressed source rawValue for releaseKey — do not refill from that source.
        var suppressedSources: [String: [String]] = [:]
        var hiddenSections: [String: [String]] = [:]
    }

    static func releaseKey(query: MusicInsightQuery.Request) -> String {
        let album = query.lookupAlbum.isEmpty ? query.album : query.lookupAlbum
        return "\(MusicInsightQuery.normalized(query.artist))|\(MusicInsightQuery.normalized(album))"
    }

    static func load() -> Store {
        cache.withLock { cached in
            let data = AppSettingsStore.defaults.data(forKey: defaultsKey)
            return loadLocked(&cached, data: data)
        }
    }

    static func save(_ store: Store) {
        cache.withLock { cached in
            saveLocked(&cached, store: store)
        }
    }

    private static func loadLocked(_ cached: inout CachedStore, data: Data?) -> Store {
        if cached.hasLoaded, cached.rawData == data {
            return cached.store
        }
        let decoded = if let data, let parsed = QuantapJSON.decode(Store.self, from: data) {
            parsed
        } else {
            Store()
        }
        cached = CachedStore(rawData: data, hasLoaded: true, store: decoded)
        return decoded
    }

    private static func capReleaseKeys(_ map: inout [String: [String]], recentKeys: [String]) {
        guard map.count > maxReleaseKeys else { return }
        var kept: [String: [String]] = [:]
        kept.reserveCapacity(maxReleaseKeys)
        for key in recentKeys.reversed() where kept.count < maxReleaseKeys {
            if let value = map[key] {
                kept[key] = value
            }
        }
        if kept.count < maxReleaseKeys {
            for key in map.keys.sorted() where kept[key] == nil && kept.count < maxReleaseKeys {
                kept[key] = map[key]
            }
        }
        map = kept
    }

    private static func saveLocked(_ cached: inout CachedStore, store: Store) {
        var capped = store
        if capped.events.count > maxEvents {
            capped.events.removeFirst(capped.events.count - maxEvents)
        }
        let recentKeys = capped.events.map {
            "\(MusicInsightQuery.normalized($0.artist))|\(MusicInsightQuery.normalized($0.album))"
        }
        capReleaseKeys(&capped.hiddenItemIDs, recentKeys: recentKeys)
        capReleaseKeys(&capped.suppressedSources, recentKeys: recentKeys)
        capReleaseKeys(&capped.hiddenSections, recentKeys: recentKeys)
        let snapshot = capped
        guard let data = QuantapJSON.encode(snapshot) else { return }
        AppSettingsStore.defaults.set(data, forKey: defaultsKey)
        cached = CachedStore(rawData: data, hasLoaded: true, store: snapshot)
    }

    private static func mutate<T>(_ body: (inout Store) -> T) -> T {
        cache.withLock { cached in
            let data = AppSettingsStore.defaults.data(forKey: defaultsKey)
            var store = loadLocked(&cached, data: data)
            let result = body(&store)
            saveLocked(&cached, store: store)
            return result
        }
    }

    static func reset() {
        cache.withLock { cached in
            AppSettingsStore.defaults.removeObject(forKey: defaultsKey)
            cached = CachedStore(rawData: nil, hasLoaded: true, store: Store())
        }
    }

    static func visibilityFilter(
        query: MusicInsightQuery.Request
    ) -> (hiddenItems: Set<String>, suppressedSources: Set<String>) {
        let key = releaseKey(query: query)
        let store = load()
        return (
            Set(store.hiddenItemIDs[key] ?? []),
            Set(store.suppressedSources[key] ?? [])
        )
    }

    static func hasWrongFeedback(query: MusicInsightQuery.Request) -> Bool {
        let key = releaseKey(query: query)
        let store = load()
        return !(store.hiddenItemIDs[key] ?? []).isEmpty
            || !(store.suppressedSources[key] ?? []).isEmpty
            || !(store.hiddenSections[key] ?? []).isEmpty
    }

    static func clearWrong(for query: MusicInsightQuery.Request) {
        let key = releaseKey(query: query)
        mutate { store in
            store.hiddenItemIDs[key] = nil
            store.suppressedSources[key] = nil
            store.hiddenSections[key] = nil
        }
    }

    private static func makeEvent(
        query: MusicInsightQuery.Request,
        source: String,
        itemID: String,
        kind: Kind,
        verdict: Verdict
    ) -> Event {
        Event(
            id: UUID().uuidString,
            artist: query.artist,
            album: query.lookupAlbum.isEmpty ? query.album : query.lookupAlbum,
            title: query.title,
            source: source,
            itemID: itemID,
            kind: kind,
            verdict: verdict,
            at: Date()
        )
    }

    @discardableResult
    static func markWrong(
        query: MusicInsightQuery.Request,
        source: String,
        itemID: String,
        kind: Kind
    ) -> Event {
        let key = releaseKey(query: query)
        let event = makeEvent(query: query, source: source, itemID: itemID, kind: kind, verdict: .wrong)
        return mutate { store in
            store.events.append(event)
            switch kind {
            case .image:
                var items = Set(store.hiddenItemIDs[key] ?? [])
                items.insert(itemID)
                store.hiddenItemIDs[key] = Array(items)
                if !source.isEmpty {
                    var sources = Set(store.suppressedSources[key] ?? [])
                    sources.insert(source)
                    store.suppressedSources[key] = Array(sources)
                }
            case .section, .pressing:
                var sections = Set(store.hiddenSections[key] ?? [])
                sections.insert(itemID)
                store.hiddenSections[key] = Array(sections)
            }
            return event
        }
    }

    @discardableResult
    static func markRight(
        query: MusicInsightQuery.Request,
        source: String,
        itemID: String,
        kind: Kind
    ) -> Event {
        let event = makeEvent(query: query, source: source, itemID: itemID, kind: kind, verdict: .right)
        return mutate { store in
            store.events.append(event)
            return event
        }
    }

    static func isHidden(query: MusicInsightQuery.Request, itemID: String) -> Bool {
        let key = releaseKey(query: query)
        return (load().hiddenItemIDs[key] ?? []).contains(itemID)
    }

    static func isSourceSuppressed(query: MusicInsightQuery.Request, source: String) -> Bool {
        guard !source.isEmpty else { return false }
        let key = releaseKey(query: query)
        return (load().suppressedSources[key] ?? []).contains(source)
    }

    static func isSectionHidden(query: MusicInsightQuery.Request, section: String) -> Bool {
        let key = releaseKey(query: query)
        return (load().hiddenSections[key] ?? []).contains(section)
    }

    static let wrongLabel = loc("Wrong")
    static let rightLabel = loc("Looks right")
    static let clearWrongLabel = loc("Clear Wrong feedback for this release")
    static let wrongHelp = loc("Hide this for the current album and stop pulling replacements from the same source.")
    static let rightHelp = loc("Mark this as a solid match for this release.")
    static let clearWrongHelp = loc("Bring back artwork and sections you marked Wrong for this release only.")

    enum SectionID {
        static let pressing = "pressing"
        static let credits = "credits"
        static let background = "background"
        static let editorialAlbum = "editorialAlbum"
        static let editorialTrack = "editorialTrack"
        static let albumNotes = "albumNotes"
        static let artist = "artist"
    }
}
