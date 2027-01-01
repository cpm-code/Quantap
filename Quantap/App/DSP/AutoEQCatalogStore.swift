import Foundation
import Observation
import QuantapCore

@MainActor
@Observable
final class AutoEQCatalogStore: Identifiable {
    static let shared = AutoEQCatalogStore()

    private struct IndexedGroup {
        let group: AutoEQCatalog.HeadphoneGroup
        let normalizedName: String
        let normalizedEntries: [(source: String, formFactor: String)]
    }

    let id = UUID()
    var snapshot: AutoEQCatalog.Snapshot? {
        core.snapshot
    }

    var lastError: String? {
        core.lastError
    }

    var isLoadingCache: Bool {
        core.isLoadingCache
    }

    var isRefreshing: Bool {
        core.isRefreshing
    }

    var isStale: Bool {
        core.isStale
    }

    var isOfflineUsingCache: Bool {
        core.isOfflineUsingCache
    }

    @ObservationIgnored private let core: CatalogStoreCore<AutoEQCatalog.Snapshot>
    @ObservationIgnored private let curvesDirURL: URL
    @ObservationIgnored private let networkFetch: OPRACatalogStore.OPRACatalogNetworkFetch
    @ObservationIgnored private let rawCurveCache = LockedBoundedCache<String, String>(capacity: 64)
    @ObservationIgnored private var searchIndexKey = ""
    @ObservationIgnored private var indexedGroups: [IndexedGroup] = []
    @ObservationIgnored private var lastSearchKey = ""
    @ObservationIgnored private var lastSearchRows: [AutoEQCatalog.HeadphoneGroup] = []

    init(
        indexURL: URL = AutoEQCatalog.defaultIndexURL,
        directory: URL? = nil,
        networkFetch: @escaping OPRACatalogStore.OPRACatalogNetworkFetch = OPRACatalogStore.defaultNetworkFetch
    ) {
        self.networkFetch = networkFetch
        let dir = directory ?? QuantapPaths.applicationSupportDirectory().appendingPathComponent("AutoEq", isDirectory: true)
        try? QuantapPaths.ensureDirectory(dir)
        curvesDirURL = dir.appendingPathComponent("curves", isDirectory: true)
        core = CatalogStoreCore(
            sourceURL: indexURL,
            fileURL: dir.appendingPathComponent("INDEX.md"),
            metaURL: dir.appendingPathComponent("cache-meta.json"),
            networkFetch: networkFetch,
            parse: AutoEQCatalog.parseIndex,
            fetchedAtOf: \.fetchedAt
        )
        core.onSnapshotChange = { [weak self] in
            self?.resetSearchIndex()
        }
    }

    func ensureCatalog(force: Bool = false) async {
        await core.ensureCatalog(force: force)
    }

    func refresh() async {
        await core.refresh()
    }

    func loadCachedCatalog() async {
        await core.loadCachedCatalog()
    }

    func fetchGraphicEQ(for entry: AutoEQCatalog.Entry) async throws -> String {
        if let cached = rawCurveCache.value(for: entry.id) {
            return cached
        }
        let diskURL = curveCacheURL(for: entry.id)
        if let diskText = await runDetachedCancellable(priority: .userInitiated, {
            try? String(contentsOf: diskURL, encoding: .utf8)
        }), !diskText.isEmpty {
            rawCurveCache.store(diskText, for: entry.id)
            return diskText
        }
        guard let url = entry.graphicEQURL else {
            throw AutoEQCatalog.ParseError.malformed
        }
        let data = try await networkFetch(url)
        guard let text = String(data: data, encoding: .utf8), !text.isEmpty else {
            throw AutoEQCatalog.ParseError.malformed
        }
        rawCurveCache.store(text, for: entry.id)
        let dir = curvesDirURL
        await runDetachedCancellable(priority: .utility) {
            try? QuantapPaths.ensureDirectory(dir)
            try? QuantapPaths.writeAtomically(data, to: diskURL)
        }
        return text
    }

    func search(query: String) -> [AutoEQCatalog.HeadphoneGroup] {
        guard let snap = snapshot else { return [] }
        let q = OPRASearchText.normalized(query)
        let indexed = buildIndexIfNeeded(snap)
        let cacheKey = "\(searchIndexKey)|\(q)"
        if cacheKey == lastSearchKey { return lastSearchRows }
        if q.isEmpty {
            lastSearchKey = cacheKey
            lastSearchRows = snap.groups
            return snap.groups
        }
        let tokens = q.split(separator: " ")
        let matched: [AutoEQCatalog.HeadphoneGroup] = indexed.compactMap { row in
            let ok = tokens.allSatisfy { token in
                row.normalizedName.contains(token)
                    || row.normalizedEntries.contains { entry in
                        entry.source.contains(token) || entry.formFactor.contains(token)
                    }
            }
            return ok ? row.group : nil
        }
        lastSearchKey = cacheKey
        lastSearchRows = matched
        return matched
    }

    private func buildIndexIfNeeded(_ snap: AutoEQCatalog.Snapshot) -> [IndexedGroup] {
        let key = "\(snap.fetchedAt.timeIntervalSinceReferenceDate)|\(snap.totalEntries)|\(snap.groups.count)"
        if key == searchIndexKey { return indexedGroups }
        indexedGroups = snap.groups.map { group in
            IndexedGroup(
                group: group,
                normalizedName: OPRASearchText.normalized(group.name),
                normalizedEntries: group.entries.map { entry in
                    (
                        source: OPRASearchText.normalized(entry.source),
                        formFactor: entry.formFactor.lowercased()
                    )
                }
            )
        }
        searchIndexKey = key
        lastSearchKey = ""
        lastSearchRows = []
        return indexedGroups
    }

    private func curveCacheURL(for entryID: String) -> URL {
        // Stable FNV-1a 64-bit hex key avoids slashes or path-length issues for arbitrary entry IDs.
        var hash: UInt64 = 0xCBF2_9CE4_8422_2325
        for b in entryID.utf8 {
            hash ^= UInt64(b)
            hash &*= 0x0000_0100_0000_01B3
        }
        return curvesDirURL.appendingPathComponent(String(format: "%016llx.txt", hash))
    }

    private func resetSearchIndex() {
        searchIndexKey = ""
        indexedGroups = []
        lastSearchKey = ""
        lastSearchRows = []
    }
}
