import Foundation

struct LocalLibraryBookmarkRecord: Codable, Equatable, Sendable {
    let id: UUID
    let fallbackPath: String
    let bookmarkData: Data
}

@MainActor
final class LocalLibraryBookmarks {
    static let defaultsKey = "quantap.localLibrary.bookmarks.v1"

    private let defaults: UserDefaults
    private var records: [LocalLibraryBookmarkRecord] = []
    private(set) var activeURLs: [UUID: URL] = [:]

    init(defaults: UserDefaults = AppSettingsStore.defaults) {
        self.defaults = defaults
        load()
    }

    func roots() -> [LocalLibraryRoot] {
        records.map { record in
            if let resolved = activeURLs[record.id] {
                let reachable = (try? resolved.checkResourceIsReachable()) ?? false
                return LocalLibraryRoot(
                    id: record.id,
                    url: resolved,
                    name: resolved.lastPathComponent,
                    isReachable: reachable
                )
            }
            let fallback = URL(fileURLWithPath: record.fallbackPath)
            let reachable = FileManager.default.fileExists(atPath: fallback.path)
            return LocalLibraryRoot(
                id: record.id,
                url: fallback,
                name: fallback.lastPathComponent,
                isReachable: reachable
            )
        }
    }

    func refreshRoots() -> [LocalLibraryRoot] {
        resolveMissingBookmarks()
        return roots()
    }

    @discardableResult
    func addRoot(_ url: URL) -> LocalLibraryRoot? {
        let standardized = url.standardizedFileURL
        let standardizedPath = standardized.path
        if let existing = activeURLs.first(where: { $0.value.standardizedFileURL == standardized })?.key {
            return roots().first(where: { $0.id == existing })
        }
        if let idx = records.firstIndex(where: {
            URL(fileURLWithPath: $0.fallbackPath).standardizedFileURL.path == standardizedPath
        }) {
            let existingID = records[idx].id
            if let data = try? standardized.bookmarkData(
                options: [.withSecurityScope],
                includingResourceValuesForKeys: nil,
                relativeTo: nil
            ) {
                records[idx] = LocalLibraryBookmarkRecord(
                    id: existingID,
                    fallbackPath: standardizedPath,
                    bookmarkData: data
                )
                persist()
            }
            _ = standardized.startAccessingSecurityScopedResource()
            activeURLs[existingID] = standardized
            return roots().first(where: { $0.id == existingID })
        }
        let data = try? standardized.bookmarkData(
            options: [.withSecurityScope],
            includingResourceValuesForKeys: nil,
            relativeTo: nil
        )
        let id = UUID()
        let record = LocalLibraryBookmarkRecord(
            id: id,
            fallbackPath: standardizedPath,
            bookmarkData: data ?? Data()
        )
        records.append(record)
        _ = standardized.startAccessingSecurityScopedResource()
        activeURLs[id] = standardized
        persist()
        return roots().first(where: { $0.id == id })
    }

    func removeRoot(id: UUID) {
        if let url = activeURLs.removeValue(forKey: id) {
            url.stopAccessingSecurityScopedResource()
        }
        records.removeAll { $0.id == id }
        persist()
    }

    func stopAllAccess() {
        for (_, url) in activeURLs {
            url.stopAccessingSecurityScopedResource()
        }
        activeURLs.removeAll()
    }

    private func load() {
        guard let data = defaults.data(forKey: Self.defaultsKey),
              let decoded = try? JSONDecoder().decode([LocalLibraryBookmarkRecord].self, from: data)
        else {
            records = []
            return
        }
        records = decoded
        resolveMissingBookmarks()
    }

    private func resolveMissingBookmarks() {
        var didRefreshStale = false
        for idx in records.indices {
            let record = records[idx]
            guard activeURLs[record.id] == nil, !record.bookmarkData.isEmpty else { continue }
            var stale = false
            if let resolved = try? URL(
                resolvingBookmarkData: record.bookmarkData,
                options: [.withSecurityScope],
                relativeTo: nil,
                bookmarkDataIsStale: &stale
            ) {
                _ = resolved.startAccessingSecurityScopedResource()
                activeURLs[record.id] = resolved
                if stale,
                   let refreshed = try? resolved.bookmarkData(
                       options: [.withSecurityScope],
                       includingResourceValuesForKeys: nil,
                       relativeTo: nil
                   ) {
                    records[idx] = LocalLibraryBookmarkRecord(
                        id: record.id,
                        fallbackPath: resolved.standardizedFileURL.path,
                        bookmarkData: refreshed
                    )
                    didRefreshStale = true
                }
            }
        }
        if didRefreshStale {
            persist()
        }
    }

    private func persist() {
        guard let data = try? JSONEncoder().encode(records) else { return }
        defaults.set(data, forKey: Self.defaultsKey)
    }
}
