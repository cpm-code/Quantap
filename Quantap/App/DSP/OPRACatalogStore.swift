import Foundation
import Observation

@MainActor
@Observable
final class OPRACatalogStore: Identifiable {
    let id = UUID()
    private(set) var snapshot: OPRACatalog.Snapshot?
    private(set) var lastError: String?
    private(set) var isRefreshing = false
    private(set) var isStale = false
    private(set) var isOfflineUsingCache = false

    @ObservationIgnored private let fileURL: URL
    @ObservationIgnored private let metaURL: URL
    @ObservationIgnored private let databaseURL: URL
    @ObservationIgnored private let networkFetch: OPRACatalogNetworkFetch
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
        self.databaseURL = databaseURL
        self.networkFetch = networkFetch
        let dir = directory ?? QuantapPaths.applicationSupportDirectory().appendingPathComponent("OPRA", isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        fileURL = dir.appendingPathComponent("database_v1.jsonl")
        metaURL = dir.appendingPathComponent("cache-meta.json")
    }

    static let fetchQueue = DispatchQueue(label: "com.quantap.opra.fetch", attributes: .concurrent)

    static func catalogRequestHeaders() -> String {
        let version = QuantapVersion.current()?.markedVersion ?? "0"
        return "User-Agent: Quantap/\(version) (com.quantap.app)\r\n"
    }

    static func defaultNetworkFetch(url: URL) async throws -> Data {
        let result = await HTTPFetchDoor.get(
            url: url, headers: catalogRequestHeaders(), timeout: 60,
            maxBytes: 32_000_000, noRedirect: false, queue: fetchQueue
        )
        guard result.ok else { throw URLError(.badServerResponse) }
        return result.body
    }

    func ensureCatalog(force: Bool = false) async {
        if isRefreshing { return }
        if snapshot == nil { await loadCachedCatalog() }
        guard !Task.isCancelled else { return }
        let age = snapshot.map { Date().timeIntervalSince($0.fetchedAt) } ?? .infinity
        if !force, snapshot != nil, age < OPRACatalog.refreshInterval {
            isStale = age >= OPRACatalog.staleAfter
            return
        }
        if snapshot == nil || force || age >= OPRACatalog.refreshInterval { await refresh() }
    }

    func refresh() async {
        guard !Task.isCancelled, !isRefreshing else { return }
        isRefreshing = true
        lastError = nil
        defer { isRefreshing = false }
        let data: Data
        do {
            data = try await networkFetch(databaseURL)
        } catch {
            guard !Task.isCancelled else { return }
            await noteRefreshFailure(error)
            return
        }
        guard !Task.isCancelled else { return }
        let fetchedAt = Date()
        let parsed: OPRACatalog.Snapshot
        do {
            parsed = try await Task.detached(priority: .userInitiated) {
                try OPRACatalog.parseJSONL(data, fetchedAt: fetchedAt)
            }.value
        } catch {
            guard !Task.isCancelled else { return }
            await noteRefreshFailure(error)
            return
        }
        guard !Task.isCancelled else { return }
        snapshot = parsed
        isStale = false
        isOfflineUsingCache = false
        let jsonlURL = fileURL
        let stampURL = metaURL
        do {
            try await Task.detached(priority: .utility) {
                try data.write(to: jsonlURL, options: .atomic)
                let meta = ["fetchedAt": QuantapJSON.iso8601String(from: fetchedAt)]
                let metaData = try JSONSerialization.data(withJSONObject: meta)
                try metaData.write(to: stampURL, options: .atomic)
            }.value
        } catch {
            lastError = error.localizedDescription
        }
    }

    private func noteRefreshFailure(_ error: Error) async {
        if snapshot == nil { await loadCachedCatalog() }
        guard !Task.isCancelled else { return }
        if snapshot != nil {
            isOfflineUsingCache = true
            if let fetched = snapshot?.fetchedAt {
                isStale = Date().timeIntervalSince(fetched) >= OPRACatalog.staleAfter
            }
        }
        lastError = error.localizedDescription
    }

    func loadCachedCatalog() async {
        let showSpinner = !isRefreshing
        if showSpinner { isRefreshing = true }
        defer { if showSpinner { isRefreshing = false } }
        let jsonlURL = fileURL
        let stampURL = metaURL
        let snap = await Task.detached(priority: .userInitiated) {
            Self.readCache(fileURL: jsonlURL, metaURL: stampURL)
        }.value
        guard !Task.isCancelled, let snap else { return }
        snapshot = snap
        isStale = Date().timeIntervalSince(snap.fetchedAt) >= OPRACatalog.staleAfter
    }

    private nonisolated static func readCache(fileURL: URL, metaURL: URL) -> OPRACatalog.Snapshot? {
        guard let data = try? Data(contentsOf: fileURL) else { return nil }
        var fetched = Date.distantPast
        if let metaData = try? Data(contentsOf: metaURL),
           let meta = try? JSONSerialization.jsonObject(with: metaData) as? [String: String],
           let stamp = meta["fetchedAt"],
           let date = QuantapJSON.iso8601Date(from: stamp) {
            fetched = date
        }
        return try? OPRACatalog.parseJSONL(data, fetchedAt: fetched)
    }

    func search(query: String) -> [(product: OPRACatalog.Product, vendor: OPRACatalog.Vendor?)] {
        guard let snap = snapshot else { return [] }
        let q = OPRASearchText.normalized(query)
        let rows = indexedRows(snap)
        let cacheKey = "\(indexKey)|\(q)"
        if cacheKey == lastSearchKey { return lastSearchRows }
        let matched: [(product: OPRACatalog.Product, vendor: OPRACatalog.Vendor?)] = q.withCString { qPtr in
            rows.compactMap { row in
                let keep = row.name.withCString { nPtr in
                    row.vendorName.withCString { vPtr in
                        row.productID.withCString { idPtr in
                            row.subtype.withCString { sPtr in
                                row.blurb.withCString { bPtr in
                                    quantap_opra_search_keep(qPtr, nPtr, vPtr, idPtr, sPtr, bPtr, row.index)
                                }
                            }
                        }
                    }
                } != 0
                return keep ? (row.product, row.vendor) : nil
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
