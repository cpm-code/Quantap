import Foundation
@testable import Quantap
import Testing

@MainActor
struct LocalLibraryBootstrapAndArtworkTests {
    @Test func bootstrapDoesNotResurrectDeletedRootsPlaylistsOrClearedQueue() throws {
        let suite = "com.quantap.tests.bootstrap.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let bookmarks = LocalLibraryBookmarks(defaults: defaults)
        let controller = LocalLibraryController(bookmarks: bookmarks, store: store)
        controller.persistsQueueState = false

        let staleRoot = LocalLibraryRoot(
            id: UUID(),
            url: URL(fileURLWithPath: "/tmp/stale-root"),
            name: "stale-root",
            isReachable: false
        )
        let stalePlaylist = LocalLibraryPlaylist(id: UUID(), name: "Stale Playlist", createdAt: Date())
        let staleItem = LocalQueueItem(url: URL(fileURLWithPath: "/tmp/stale.flac"))
        let restoredPayload = LocalLibraryController.RestoredQueuePayload(
            shuffleEnabled: false,
            repeatMode: .off,
            items: [staleItem],
            currentIndex: 0,
            pendingResumeSeconds: 12,
            coverData: nil
        )

        controller.removeRoot(staleRoot)
        controller.deletePlaylist(id: stalePlaylist.id)
        controller.clearQueue()

        controller.applyBootstrapResult(
            loadedRoots: [staleRoot],
            loadedPlaylists: [stalePlaylist],
            loadedTrackCount: 42,
            restoredQueue: restoredPayload
        )

        #expect(controller.roots.isEmpty)
        #expect(controller.playlists.isEmpty)
        #expect(controller.indexedTrackCount == 0)
        #expect(controller.queue.isEmpty)
        #expect(controller.currentIndex == nil)
    }

    @Test func bootstrapAppliesWhenNoLocalMutationsOccurred() throws {
        let suite = "com.quantap.tests.bootstrapClean.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let bookmarks = LocalLibraryBookmarks(defaults: defaults)
        let controller = LocalLibraryController(bookmarks: bookmarks, store: store)
        controller.persistsQueueState = false

        let root = LocalLibraryRoot(
            id: UUID(),
            url: URL(fileURLWithPath: "/tmp/music-root"),
            name: "music-root",
            isReachable: false
        )
        let playlist = LocalLibraryPlaylist(id: UUID(), name: "Favorites", createdAt: Date())
        let item = LocalQueueItem(url: URL(fileURLWithPath: "/tmp/track.flac"))
        let restoredPayload = LocalLibraryController.RestoredQueuePayload(
            shuffleEnabled: false,
            repeatMode: .all,
            items: [item],
            currentIndex: 0,
            pendingResumeSeconds: 5,
            coverData: nil
        )

        controller.applyBootstrapResult(
            loadedRoots: [root],
            loadedPlaylists: [playlist],
            loadedTrackCount: 7,
            restoredQueue: restoredPayload
        )

        #expect(controller.roots == [root])
        #expect(controller.playlists == [playlist])
        #expect(controller.indexedTrackCount == 7)
        #expect(controller.queue.count == 1)
        #expect(controller.currentIndex == 0)
        #expect(controller.repeatMode == .all)
    }

    @Test func bookmarksInitDoesNotSynchronouslyResolveActiveURLs() throws {
        let suite = "com.quantap.tests.bmLazy.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let base = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-bm-lazy-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: base, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: base) }

        let writer = LocalLibraryBookmarks(defaults: defaults)
        let added = try #require(writer.addRoot(base))
        #expect(writer.activeURLs[added.id] != nil)

        let reader = LocalLibraryBookmarks(defaults: defaults)
        #expect(reader.activeURLs.isEmpty)
        #expect(reader.unresolvedRecords().count == 1)
        let resolved = LocalLibraryBookmarks.resolveBookmarkRecords(reader.unresolvedRecords())
        reader.applyResolvedBookmarks(resolved)
        #expect(reader.activeURLs[added.id] != nil)
    }
}
