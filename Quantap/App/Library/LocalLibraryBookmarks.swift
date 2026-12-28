import Foundation
import Synchronization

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
    private nonisolated let activeURLsLock = Mutex<[UUID: URL]>([:])

    var activeURLs: [UUID: URL] {
        activeURLsLock.withLock { $0 }
    }

    init(defaults: UserDefaults = AppSettingsStore.defaults) {
        self.defaults = defaults
        load()
    }

    deinit {
        stopAllAccess()
    }

    struct ResolvedBookmarkUpdate: Sendable {
        let id: UUID
        let url: URL
        let refreshedBookmarkData: Data?
    }

    struct RootResolutionInput: Sendable {
        let id: UUID
        let url: URL
        let isActiveSecurityScoped: Bool
    }

    func unresolvedRecords() -> [LocalLibraryBookmarkRecord] {
        let active = activeURLsLock.withLock { $0 }
        return records.filter { active[$0.id] == nil && !$0.bookmarkData.isEmpty }
    }

    nonisolated static func resolveBookmarkRecords(_ records: [LocalLibraryBookmarkRecord]) -> [ResolvedBookmarkUpdate] {
        var updates: [ResolvedBookmarkUpdate] = []
        updates.reserveCapacity(records.count)
        for record in records where !record.bookmarkData.isEmpty {
            var stale = false
            if let resolved = try? URL(
                resolvingBookmarkData: record.bookmarkData,
                options: [.withSecurityScope, .withoutMounting],
                relativeTo: nil,
                bookmarkDataIsStale: &stale
            ) {
                _ = resolved.startAccessingSecurityScopedResource()
                var refreshed: Data?
                if stale {
                    refreshed = try? resolved.bookmarkData(
                        options: [.withSecurityScope],
                        includingResourceValuesForKeys: nil,
                        relativeTo: nil
                    )
                }
                updates.append(ResolvedBookmarkUpdate(id: record.id, url: resolved, refreshedBookmarkData: refreshed))
            }
        }
        return updates
    }

    nonisolated static func stopAccess(for updates: [ResolvedBookmarkUpdate]) {
        for update in updates {
            update.url.stopAccessingSecurityScopedResource()
        }
    }

    func applyResolvedBookmarks(_ updates: [ResolvedBookmarkUpdate]) {
        var didRefreshStale = false
        var active = activeURLsLock.withLock { $0 }
        for update in updates {
            guard let idx = records.firstIndex(where: { $0.id == update.id }), active[update.id] == nil else {
                update.url.stopAccessingSecurityScopedResource()
                continue
            }
            active[update.id] = update.url
            if let refreshed = update.refreshedBookmarkData {
                records[idx] = LocalLibraryBookmarkRecord(
                    id: update.id,
                    fallbackPath: update.url.standardizedFileURL.path,
                    bookmarkData: refreshed
                )
                didRefreshStale = true
            }
        }
        activeURLsLock.withLock { $0 = active }
        if didRefreshStale {
            persist()
        }
    }

    func rootResolutionInputs() -> [RootResolutionInput] {
        let active = activeURLsLock.withLock { $0 }
        return records.map { record in
            if let resolved = active[record.id] {
                return RootResolutionInput(id: record.id, url: resolved, isActiveSecurityScoped: true)
            }
            return RootResolutionInput(
                id: record.id,
                url: URL(fileURLWithPath: record.fallbackPath),
                isActiveSecurityScoped: false
            )
        }
    }

    nonisolated static func resolveRoots(_ inputs: [RootResolutionInput]) -> [LocalLibraryRoot] {
        inputs.map { input in
            let reachable = input.isActiveSecurityScoped
                ? ((try? input.url.checkResourceIsReachable()) ?? false)
                : FileManager.default.fileExists(atPath: input.url.path)
            return LocalLibraryRoot(
                id: input.id,
                url: input.url,
                name: input.url.lastPathComponent,
                isReachable: reachable
            )
        }
    }

    func roots() -> [LocalLibraryRoot] {
        Self.resolveRoots(rootResolutionInputs())
    }

    func refreshRoots() -> [LocalLibraryRoot] {
        resolveMissingBookmarks()
        return roots()
    }

    @discardableResult
    func addRoot(_ url: URL) -> LocalLibraryRoot? {
        let standardized = LocalLibraryController.canonicalFileURL(url)
        let standardizedPath = standardized.path
        if let existing = activeURLsLock.withLock({ $0.first(where: { LocalLibraryController.canonicalFileURL($0.value).path == standardizedPath })?.key }) {
            return roots().first(where: { $0.id == existing })
        }
        if let idx = records.firstIndex(where: {
            LocalLibraryController.canonicalFileURL(URL(fileURLWithPath: $0.fallbackPath)).path == standardizedPath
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
            activeURLsLock.withLock { $0[existingID] = standardized }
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
        activeURLsLock.withLock { $0[id] = standardized }
        persist()
        return roots().first(where: { $0.id == id })
    }

    func removeRoot(id: UUID) {
        if let url = activeURLsLock.withLock({ $0.removeValue(forKey: id) }) {
            url.stopAccessingSecurityScopedResource()
        }
        records.removeAll { $0.id == id }
        persist()
    }

    nonisolated func stopAllAccess() {
        let urls = activeURLsLock.withLock { map -> [URL] in
            let values = Array(map.values)
            map.removeAll()
            return values
        }
        for url in urls {
            url.stopAccessingSecurityScopedResource()
        }
    }

    private func load() {
        guard let data = defaults.data(forKey: Self.defaultsKey),
              let decoded = try? JSONDecoder().decode([LocalLibraryBookmarkRecord].self, from: data)
        else {
            records = []
            return
        }
        records = decoded
    }

    private func resolveMissingBookmarks() {
        applyResolvedBookmarks(Self.resolveBookmarkRecords(unresolvedRecords()))
    }

    private func persist() {
        guard let data = try? JSONEncoder().encode(records) else { return }
        defaults.set(data, forKey: Self.defaultsKey)
    }
}
