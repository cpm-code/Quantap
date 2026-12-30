import AppKit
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

    @Test func nowPlayingArtworkEqualityHandlesSharedDistinctAndNilData() {
        let shared = Data(repeating: 0xAB, count: 4_096)
        let copy = shared
        let sameBytes = Data(repeating: 0xAB, count: 4_096)
        var diffBytes = Data(repeating: 0xAB, count: 4_096)
        diffBytes[4_095] = 0xAC
        let shorter = Data(repeating: 0xAB, count: 16)

        #expect(NowPlayingArtworkEquality.isEqual(nil, nil))
        #expect(!NowPlayingArtworkEquality.isEqual(shared, nil))
        #expect(!NowPlayingArtworkEquality.isEqual(nil, shared))
        #expect(NowPlayingArtworkEquality.isEqual(Data(), Data()))
        #expect(NowPlayingArtworkEquality.isEqual(shared, copy))
        #expect(NowPlayingArtworkEquality.isEqual(shared, sameBytes))
        #expect(!NowPlayingArtworkEquality.isEqual(shared, diffBytes))
        #expect(!NowPlayingArtworkEquality.isEqual(shared, shorter))
    }

    @Test func albumArtCacheDeduplicatesConcurrentLoadsAndDownsamplesSidecar() async throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-art-cache-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let image = NSImage(size: NSSize(width: 64, height: 64))
        image.lockFocus()
        NSColor.red.setFill()
        NSRect(x: 0, y: 0, width: 64, height: 64).fill()
        image.unlockFocus()
        let tiff = try #require(image.tiffRepresentation)
        let rep = try #require(NSBitmapImageRep(data: tiff))
        let png = try #require(rep.representation(using: .png, properties: [:]))
        try png.write(to: dir.appendingPathComponent("cover.png"))

        let trackPath = dir.appendingPathComponent("song.flac").path
        let images = await withTaskGroup(of: CGImage?.self) { group in
            for _ in 0..<4 {
                group.addTask {
                    await LocalLibraryAlbumArtCache.loadThumbnail(forPath: trackPath, maxPixelSize: 32)
                }
            }
            var out: [CGImage?] = []
            for await img in group {
                out.append(img)
            }
            return out
        }
        #expect(images.count == 4)
        for img in images {
            let cg = try #require(img)
            #expect(max(cg.width, cg.height) <= 32)
        }

        let cancelledTask = Task {
            await LocalLibraryAlbumArtCache.loadThumbnail(forPath: trackPath, maxPixelSize: 16)
        }
        cancelledTask.cancel()
        let cancelledResult = await cancelledTask.value
        #expect(try cancelledResult == nil || max(#require(cancelledResult?.width), #require(cancelledResult?.height)) <= 16)
    }
}
