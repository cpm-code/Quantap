import AppKit
import Foundation
@testable import Quantap
import Testing

@Suite("Library Focus, Sheets & Indexing", .serialized)
@MainActor
struct LibraryFocusSheetAndIndexingTests {
    @Test func textEntryFocusTracksFirstResponderBeforeBeginEditing() {
        let focus = TextEntryFocus()
        focus.install()
        defer { focus.uninstall() }

        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 240, height: 120),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: false
        )
        let textView = NSTextView(frame: NSRect(x: 0, y: 0, width: 200, height: 40))
        window.contentView?.addSubview(textView)

        #expect(TextEntryFocus.hasActiveSheet(in: window) == false)
        window.makeFirstResponder(textView)
        focus.refreshAppKitTextEditing(in: window)
        #expect(focus.appKitTextEditing)
        #expect(focus.isTyping)
    }

    @Test func runDetachedCancellablePropagatesCancellation() async {
        let sawCancelled = await withTaskGroup(of: Bool.self) { group in
            group.addTask {
                await runDetachedCancellable(priority: .utility) {
                    while !Task.isCancelled {
                        Thread.sleep(forTimeInterval: 0.005)
                    }
                    return Task.isCancelled
                }
            }
            try? await Task.sleep(for: .milliseconds(25))
            group.cancelAll()
            return await group.next() ?? false
        }
        #expect(sawCancelled)
    }

    @Test func loadCoverDataSkipsCorruptEmbeddedBytesAndUsesSidecar() throws {
        let tempDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-cover-fallback-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: tempDir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: tempDir) }

        let image = NSImage(size: NSSize(width: 4, height: 4))
        image.lockFocus()
        NSColor.blue.setFill()
        NSRect(x: 0, y: 0, width: 4, height: 4).fill()
        image.unlockFocus()
        let tiff = try #require(image.tiffRepresentation)
        let rep = try #require(NSBitmapImageRep(data: tiff))
        let png = try #require(rep.representation(using: .png, properties: [:]))
        try png.write(to: tempDir.appendingPathComponent("folder.jpg"))

        let meta = LocalAudioTrackMetadata(
            title: "Track",
            artist: "Artist",
            album: "Album",
            albumArtist: "",
            year: "",
            genre: "",
            trackNumber: 1,
            trackTotal: 1,
            discNumber: 1,
            coverData: Data([0xDE, 0xAD, 0xBE, 0xEF]),
            coverMime: "image/jpeg"
        )
        let item = LocalQueueItem(
            url: tempDir.appendingPathComponent("track.flac"),
            info: nil,
            metadata: meta
        )
        let loaded = LocalLibraryController.loadCoverData(for: item)
        #expect(loaded == png)
    }

    @Test func protectedConvolutionIDsPreventDeletionDuringOPRASheet() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            _ = session.dsp.clearProtectedConvolutionIDs()
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let id = UUID()
        try DSPConvolutionStore.save(id: id, sampleRate: 48_000, left: [1.0, 0.0], right: nil)
        defer { DSPConvolutionStore.remove(id: id) }

        session.dsp.setProtectedConvolutionIDs([id])
        session.releaseConvolutionIfOrphaned(id: id, live: .default)
        #expect(FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: id).path))

        _ = session.dsp.clearProtectedConvolutionIDs()
        session.releaseConvolutionIfOrphaned(id: id, live: .default)
        #expect(!FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: id).path))
    }

    @Test func deletedRootCannotBeResurrectedByLateUpsert() {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let rootID = UUID()
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 441_000, codec: "FLAC")
        let meta = LocalAudioTrackMetadata(
            title: "Late",
            artist: "Artist",
            album: "Album",
            albumArtist: "",
            year: "",
            genre: "",
            trackNumber: 1,
            trackTotal: 1,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        let track = LocalIndexedTrack(
            path: "/music/late.flac",
            rootID: rootID,
            mtime: 1,
            size: 100,
            info: info,
            metadata: meta
        )
        store.deleteRoot(rootID: rootID)
        store.upsertTracks([track])
        #expect(store.totalTrackCount() == 0)
    }

    @Test func backToBackRemoveRootCallsSerializeFIFO() async throws {
        let defaultsSuite = "com.quantap.test.removeRootFIFO.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: defaultsSuite))
        defer { defaults.removePersistentDomain(forName: defaultsSuite) }
        let bookmarks = LocalLibraryBookmarks(defaults: defaults)
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let controller = LocalLibraryController(bookmarks: bookmarks, store: store)
        controller.runsStoreOpsSynchronously = false
        controller.persistsQueueState = false
        defer { controller.stop() }

        let rootA = LocalLibraryRoot(id: UUID(), url: URL(fileURLWithPath: "/music/a"), name: "A", isReachable: true)
        let rootB = LocalLibraryRoot(id: UUID(), url: URL(fileURLWithPath: "/music/b"), name: "B", isReachable: true)
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 441_000, codec: "FLAC")
        let meta = LocalAudioTrackMetadata(
            title: "Track",
            artist: "Artist",
            album: "Album",
            albumArtist: "",
            year: "",
            genre: "",
            trackNumber: 1,
            trackTotal: 1,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        store.upsertTracks([
            LocalIndexedTrack(path: "/music/a/1.flac", rootID: rootA.id, mtime: 1, size: 100, info: info, metadata: meta),
            LocalIndexedTrack(path: "/music/b/1.flac", rootID: rootB.id, mtime: 1, size: 100, info: info, metadata: meta),
        ])
        #expect(store.totalTrackCount() == 2)

        controller.removeRoot(rootA)
        controller.removeRoot(rootB)
        await controller.teardownBag.task(forKey: "playlistOps")?.value

        #expect(store.totalTrackCount() == 0)
        #expect(controller.indexedTrackCount == 0)
    }
}
