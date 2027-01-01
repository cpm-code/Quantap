import Foundation
import Observation

enum CatalogFetchError: LocalizedError, Equatable, Sendable {
    case httpStatus(Int)
    case network(Int32)
    case emptyBody

    var errorDescription: String? {
        switch self {
        case .httpStatus(let code):
            loc("Catalogue server returned HTTP \(code).")
        case .network(let code):
            loc("Network error (\(code)) while fetching catalogue.")
        case .emptyBody:
            loc("Catalogue server returned an empty response.")
        }
    }
}

enum CatalogCacheIO {
    nonisolated static func read(fileURL: URL, metaURL: URL) -> (data: Data, fetchedAt: Date)? {
        guard let data = try? Data(contentsOf: fileURL) else { return nil }
        var fetched = Date.distantPast
        if let metaData = try? Data(contentsOf: metaURL),
           let meta = try? JSONSerialization.jsonObject(with: metaData) as? [String: String],
           let stamp = meta["fetchedAt"],
           let date = QuantapJSON.iso8601Date(from: stamp) {
            fetched = date
        }
        return (data, fetched)
    }

    nonisolated static func write(data: Data, fetchedAt: Date, fileURL: URL, metaURL: URL) throws {
        try QuantapPaths.writeAtomically(data, to: fileURL)
        let meta = ["fetchedAt": QuantapJSON.iso8601String(from: fetchedAt)]
        let metaData = try JSONSerialization.data(withJSONObject: meta)
        try QuantapPaths.writeAtomically(metaData, to: metaURL)
    }

    static func isStale(fetchedAt: Date) -> Bool {
        Date().timeIntervalSince(fetchedAt) >= OPRACatalog.staleAfter
    }

    static func shouldRefresh(fetchedAt: Date?, force: Bool) -> Bool {
        guard let fetchedAt else { return true }
        return force || Date().timeIntervalSince(fetchedAt) >= OPRACatalog.refreshInterval
    }

    static func loadCachedSnapshot<S: Sendable>(
        fileURL: URL,
        metaURL: URL,
        parse: @escaping @Sendable (Data, Date) throws -> S
    ) async -> S? {
        await runDetachedCancellable(priority: .userInitiated) {
            guard let cached = read(fileURL: fileURL, metaURL: metaURL) else { return nil }
            return try? parse(cached.data, cached.fetchedAt)
        }
    }

    static func fetchSnapshot<S: Sendable>(
        url: URL,
        networkFetch: @escaping OPRACatalogStore.OPRACatalogNetworkFetch,
        parse: @escaping @Sendable (Data, Date) throws -> S
    ) async throws -> (snapshot: S, data: Data, fetchedAt: Date) {
        let data = try await networkFetch(url)
        try Task.checkCancellation()
        let fetchedAt = Date()
        let parsed = try await runDetachedCancellableThrowing(priority: .userInitiated) {
            try parse(data, fetchedAt)
        }
        try Task.checkCancellation()
        return (parsed, data, fetchedAt)
    }

    static func writeSnapshot(data: Data, fetchedAt: Date, fileURL: URL, metaURL: URL) async throws {
        try await runDetachedCancellableThrowing(priority: .utility) {
            try write(data: data, fetchedAt: fetchedAt, fileURL: fileURL, metaURL: metaURL)
        }
    }
}

@MainActor
@Observable
final class CatalogStoreCore<Snapshot: Sendable> {
    private(set) var snapshot: Snapshot?
    private(set) var lastError: String?
    private(set) var isLoadingCache = false
    private(set) var isRefreshing = false
    private(set) var isStale = false
    private(set) var isOfflineUsingCache = false

    @ObservationIgnored private let fileURL: URL
    @ObservationIgnored private let metaURL: URL
    @ObservationIgnored private let sourceURL: URL
    @ObservationIgnored private let networkFetch: OPRACatalogStore.OPRACatalogNetworkFetch
    @ObservationIgnored private let parse: @Sendable (Data, Date) throws -> Snapshot
    @ObservationIgnored private let fetchedAtOf: (Snapshot) -> Date
    @ObservationIgnored var onSnapshotChange: (() -> Void)?
    @ObservationIgnored private var cacheLoadTask: Task<Void, Never>?

    init(
        sourceURL: URL,
        fileURL: URL,
        metaURL: URL,
        networkFetch: @escaping OPRACatalogStore.OPRACatalogNetworkFetch,
        parse: @escaping @Sendable (Data, Date) throws -> Snapshot,
        fetchedAtOf: @escaping (Snapshot) -> Date
    ) {
        self.sourceURL = sourceURL
        self.fileURL = fileURL
        self.metaURL = metaURL
        self.networkFetch = networkFetch
        self.parse = parse
        self.fetchedAtOf = fetchedAtOf
    }

    func ensureCatalog(force: Bool = false) async {
        if snapshot == nil { await loadCachedCatalog() }
        guard !Task.isCancelled else { return }
        let fetchedAt = snapshot.map(fetchedAtOf)
        if !CatalogCacheIO.shouldRefresh(fetchedAt: fetchedAt, force: force) {
            if let fetchedAt { isStale = CatalogCacheIO.isStale(fetchedAt: fetchedAt) }
            return
        }
        await refresh()
    }

    func refresh() async {
        if let activeCache = cacheLoadTask {
            await activeCache.value
        }
        guard !Task.isCancelled, !isRefreshing else { return }
        isRefreshing = true
        lastError = nil
        defer { isRefreshing = false }
        let fetched: (snapshot: Snapshot, data: Data, fetchedAt: Date)
        do {
            fetched = try await CatalogCacheIO.fetchSnapshot(
                url: sourceURL,
                networkFetch: networkFetch,
                parse: parse
            )
        } catch {
            guard !Task.isCancelled else { return }
            await noteRefreshFailure(error)
            return
        }
        guard !Task.isCancelled else { return }
        snapshot = fetched.snapshot
        onSnapshotChange?()
        isStale = false
        isOfflineUsingCache = false
        do {
            try await CatalogCacheIO.writeSnapshot(
                data: fetched.data,
                fetchedAt: fetched.fetchedAt,
                fileURL: fileURL,
                metaURL: metaURL
            )
        } catch {
            lastError = error.localizedDescription
        }
    }

    func loadCachedCatalog() async {
        if let existing = cacheLoadTask {
            await existing.value
            return
        }
        isLoadingCache = true
        let cacheFileURL = fileURL
        let stampURL = metaURL
        let parseSnapshot = parse
        let task = Task { @MainActor [weak self] in
            defer {
                self?.isLoadingCache = false
                self?.cacheLoadTask = nil
            }
            let snap = await CatalogCacheIO.loadCachedSnapshot(
                fileURL: cacheFileURL,
                metaURL: stampURL,
                parse: parseSnapshot
            )
            guard let self, !Task.isCancelled, let snap, snapshot == nil else { return }
            snapshot = snap
            onSnapshotChange?()
            isStale = CatalogCacheIO.isStale(fetchedAt: fetchedAtOf(snap))
        }
        cacheLoadTask = task
        await task.value
    }

    private func noteRefreshFailure(_ error: Error) async {
        if snapshot == nil { await loadCachedCatalog() }
        guard !Task.isCancelled else { return }
        if let fetchedAt = snapshot.map(fetchedAtOf) {
            isOfflineUsingCache = true
            isStale = CatalogCacheIO.isStale(fetchedAt: fetchedAt)
        }
        lastError = error.localizedDescription
    }
}

@MainActor
@Observable
final class OPRACatalogStore: Identifiable {
    static let shared = OPRACatalogStore()

    let id = UUID()
    var snapshot: OPRACatalog.Snapshot? {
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

    @ObservationIgnored private let core: CatalogStoreCore<OPRACatalog.Snapshot>
    @ObservationIgnored private var indexKey = ""
    @ObservationIgnored private var indexedHeadphones: [OPRACatalog.IndexedHeadphone] = []
    @ObservationIgnored private var eqsByProductID: [String: [OPRACatalog.EQProfile]] = [:]
    @ObservationIgnored private var lastSearchKey = ""
    @ObservationIgnored private var lastSearchRows: [(product: OPRACatalog.Product, vendor: OPRACatalog.Vendor?)] = []

    typealias OPRACatalogNetworkFetch = @Sendable (URL) async throws -> Data

    init(
        databaseURL: URL = OPRACatalog.defaultDatabaseURL,
        directory: URL? = nil,
        networkFetch: @escaping OPRACatalogNetworkFetch = OPRACatalogStore.defaultNetworkFetch
    ) {
        let dir = directory ?? QuantapPaths.applicationSupportDirectory().appendingPathComponent("OPRA", isDirectory: true)
        try? QuantapPaths.ensureDirectory(dir)
        core = CatalogStoreCore(
            sourceURL: databaseURL,
            fileURL: dir.appendingPathComponent("database_v1.jsonl"),
            metaURL: dir.appendingPathComponent("cache-meta.json"),
            networkFetch: networkFetch,
            parse: OPRACatalog.parseJSONL,
            fetchedAtOf: \.fetchedAt
        )
    }

    static let fetchQueue = DispatchQueue(label: "com.quantap.opra.fetch", attributes: .concurrent)

    static func catalogRequestHeaders() -> String {
        let version = QuantapVersion.current()?.markedVersion ?? "0"
        return "User-Agent: Quantap/\(version) (com.quantap.app)\r\n"
    }

    static func defaultNetworkFetch(url: URL) async throws -> Data {
        let result = await HTTPFetchBridge.get(
            url: url, headers: catalogRequestHeaders(), timeout: 60,
            maxBytes: 32_000_000, noRedirect: false, queue: fetchQueue
        )
        if result.ok {
            guard !result.body.isEmpty else { throw CatalogFetchError.emptyBody }
            return result.body
        }
        if result.status > 0 {
            throw CatalogFetchError.httpStatus(Int(result.status))
        }
        if result.error != 0 {
            throw CatalogFetchError.network(result.error)
        }
        throw CatalogFetchError.emptyBody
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

    func search(query: String) -> [(product: OPRACatalog.Product, vendor: OPRACatalog.Vendor?)] {
        guard let snap = snapshot else { return [] }
        let q = OPRASearchText.normalized(query)
        let rows = indexedRows(snap)
        let cacheKey = "\(indexKey)|\(q)"
        if cacheKey == lastSearchKey { return lastSearchRows }
        let matched: [(product: OPRACatalog.Product, vendor: OPRACatalog.Vendor?)] = if q.isEmpty {
            rows.map { ($0.product, $0.vendor) }
        } else {
            rows.compactMap { row in
                row.haystack.range(of: q, options: .literal) != nil ? (row.product, row.vendor) : nil
            }
        }
        lastSearchKey = cacheKey
        lastSearchRows = matched
        return matched
    }

    func eqs(forProductID id: String) -> [OPRACatalog.EQProfile] {
        guard let snap = snapshot else { return [] }
        _ = indexedRows(snap)
        return eqsByProductID[id] ?? []
    }

    private func indexedRows(_ snap: OPRACatalog.Snapshot) -> [OPRACatalog.IndexedHeadphone] {
        let key = "\(snap.fetchedAt.timeIntervalSinceReferenceDate)|\(snap.vendors.count)|\(snap.products.count)|\(snap.eqs.count)"
        if key == indexKey { return indexedHeadphones }
        indexedHeadphones = OPRACatalog.buildSearchIndex(snap)
        var grouped = Dictionary(grouping: snap.eqs, by: \.productID)
        for (productID, list) in grouped {
            grouped[productID] = list.sorted { lhs, rhs in
                let authors = lhs.author.localizedStandardCompare(rhs.author)
                if authors != .orderedSame { return authors == .orderedAscending }
                return lhs.id.localizedStandardCompare(rhs.id) == .orderedAscending
            }
        }
        eqsByProductID = grouped
        indexKey = key; lastSearchKey = ""; lastSearchRows = []
        return indexedHeadphones
    }
}
