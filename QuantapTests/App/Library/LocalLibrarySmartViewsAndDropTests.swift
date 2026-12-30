import AppKit
import Foundation
@testable import Quantap
import Testing
import UniformTypeIdentifiers

@Suite("Local Library Smart Views, Drop & Album Art Cache", .serialized)
@MainActor
struct LocalLibrarySmartViewsAndDropTests {
    private func makeDefaults() throws -> (UserDefaults, String) {
        let suite = "com.quantap.tests.smartdrop.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        return (defaults, suite)
    }

    private func makeTempDir() throws -> URL {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-smartdrop-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir
    }

    private func makeTrack(
        path: String,
        rootID: UUID,
        title: String,
        artist: String = "Artist",
        album: String = "Album",
        sampleRate: Double = 96_000,
        bits: Int = 24,
        codec: String = "FLAC",
        trackNo: Int = 1,
        rg: ReplayGainTags? = nil
    ) -> LocalIndexedTrack {
        LocalIndexedTrack(
            path: path,
            rootID: rootID,
            mtime: 10,
            size: 100,
            info: LocalAudioFileInfo(sampleRate: sampleRate, bitsPerSample: bits, channels: 2, totalFrames: UInt64(sampleRate * 10), codec: codec),
            metadata: LocalAudioTrackMetadata(
                title: title,
                artist: artist,
                album: album,
                albumArtist: artist,
                year: "2024",
                genre: "Jazz",
                trackNumber: trackNo,
                trackTotal: 2,
                discNumber: 1,
                coverData: nil,
                coverMime: "",
                replayGain: rg
            )
        )
    }

    private func makePNGData(width: Int, height: Int) throws -> Data {
        let rep = try #require(NSBitmapImageRep(
            bitmapDataPlanes: nil,
            pixelsWide: width,
            pixelsHigh: height,
            bitsPerSample: 8,
            samplesPerPixel: 4,
            hasAlpha: true,
            isPlanar: false,
            colorSpaceName: .deviceRGB,
            bytesPerRow: 0,
            bitsPerPixel: 0
        ))
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
        NSColor.systemBlue.setFill()
        NSRect(x: 0, y: 0, width: width, height: height).fill()
        NSGraphicsContext.restoreGraphicsState()
        return try #require(rep.representation(using: .png, properties: [:]))
    }

    @Test func addDroppedURLsDedupesCueAndCaseMismatchedFlacAndFiltersInvalidEntries() throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let rootDir = dir.appendingPathComponent("MusicRoot", isDirectory: true)
        try FileManager.default.createDirectory(at: rootDir, withIntermediateDirectories: true)

        let cueAudioURL = dir.appendingPathComponent("album.flac")
        let standaloneURL = dir.appendingPathComponent("bonus.flac")
        let unsupportedURL = dir.appendingPathComponent("notes.txt")
        let missingURL = dir.appendingPathComponent("missing.flac")
        let cueURL = dir.appendingPathComponent("album.cue")

        try Data("flac".utf8).write(to: cueAudioURL)
        try Data("flac".utf8).write(to: standaloneURL)
        try Data("txt".utf8).write(to: unsupportedURL)
        let cueText = """
        PERFORMER "Band"
        TITLE "Set"
        FILE "ALBUM.FLAC" WAVE
          TRACK 01 AUDIO
            TITLE "One"
            INDEX 01 00:00:00
          TRACK 02 AUDIO
            TITLE "Two"
            INDEX 01 02:00:00
        """
        try cueText.write(to: cueURL, atomically: true, encoding: .utf8)

        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let controller = LocalLibraryController(
            bookmarks: LocalLibraryBookmarks(defaults: defaults),
            store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        )
        controller.persistsQueueState = false
        controller.addDroppedURLs([rootDir, cueURL, cueAudioURL, standaloneURL, unsupportedURL, missingURL])

        #expect(controller.roots.count == 1)
        #expect(controller.roots.first?.name == "MusicRoot")
        #expect(controller.queue.count == 3)
        #expect(controller.queue[0].metadata?.title == "One")
        #expect(controller.queue[1].metadata?.title == "Two")
        #expect(controller.queue[2].url.lastPathComponent == "bonus.flac")
    }

    @Test func addDroppedURLsAppendsWithShuffleOffAndOn() throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let aURL = dir.appendingPathComponent("a.flac")
        let bURL = dir.appendingPathComponent("b.flac")
        let cURL = dir.appendingPathComponent("c.flac")
        try Data("a".utf8).write(to: aURL)
        try Data("b".utf8).write(to: bURL)
        try Data("c".utf8).write(to: cURL)

        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let controller = LocalLibraryController(
            bookmarks: LocalLibraryBookmarks(defaults: defaults),
            store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        )
        controller.persistsQueueState = false
        controller.queue = [LocalQueueItem(url: aURL)]
        controller.currentIndex = 0

        controller.addDroppedURLs([bURL])
        #expect(controller.queue.map(\.url.lastPathComponent) == ["a.flac", "b.flac"])
        #expect(controller.unshuffledQueue.isEmpty)

        controller.setShuffleEnabled(true)
        controller.addDroppedURLs([cURL])
        #expect(controller.queue.count == 3)
        #expect(controller.unshuffledQueue.count == 3)
        #expect(controller.unshuffledQueue.last?.url.lastPathComponent == "c.flac")
    }

    @Test func dropDecoderHandlesURLNSURLDataAndRejectsNonFileURLs() throws {
        let fileURL = URL(fileURLWithPath: "/tmp/audio.flac")
        let remoteURL = try #require(URL(string: "https://example.com/a.flac"))
        #expect(LocalLibraryDropDecoder.decodeProviderItem(fileURL as NSURL) == fileURL)
        #expect(LocalLibraryDropDecoder.decodeProviderItem(fileURL.dataRepresentation as NSData) == fileURL)
        #expect(LocalLibraryDropDecoder.decodeProviderItem(remoteURL as NSURL) == nil)
        #expect(LocalLibraryDropDecoder.decodeProviderItem(Data("not a url".utf8) as NSData) == nil)
        #expect(LocalLibraryDropDecoder.decodeProviderItem(nil) == nil)
    }

    @Test func dropDecoderCollectFileURLsPreservesProviderOrderUnderOutOfOrderCompletion() async throws {
        func makeDelayedProvider(url: URL?, data: Data? = nil, delayMs: Int) -> NSItemProvider {
            let provider = NSItemProvider()
            provider.registerItem(forTypeIdentifier: UTType.fileURL.identifier) { completion, _, _ in
                DispatchQueue.global().asyncAfter(deadline: .now() + .milliseconds(delayMs)) {
                    if let data {
                        completion?(data as NSData, nil)
                    } else {
                        completion?(url as NSURL?, nil)
                    }
                }
            }
            return provider
        }

        let first = URL(fileURLWithPath: "/tmp/first.flac")
        let remote = try #require(URL(string: "https://example.com/skip.flac"))
        let second = URL(fileURLWithPath: "/tmp/second.flac")
        let providers: [NSItemProvider] = [
            makeDelayedProvider(url: first, delayMs: 60),
            makeDelayedProvider(url: remote, delayMs: 10),
            makeDelayedProvider(url: nil, data: second.dataRepresentation, delayMs: 5),
        ]

        let urls = await withCheckedContinuation { continuation in
            LocalLibraryDropDecoder.collectFileURLs(from: providers) { resolved in
                continuation.resume(returning: resolved)
            }
        }
        #expect(urls == [first, second])
    }

    @Test func smartViewsHiResFilterOpenPlayAlbumArtistAndClearDetail() throws {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let rootID = UUID()
        store.upsertTracks([
            makeTrack(path: "/music/dsd64.dsf", rootID: rootID, title: "DSD Track", artist: "A1", album: "DSD Album", sampleRate: 176_400, bits: 24, codec: "DSD64"),
            makeTrack(path: "/music/dsd128.dff", rootID: rootID, title: "DSD Track 2", artist: "A1", album: "DSD Album", sampleRate: 352_800, bits: 24, codec: "DSD128", trackNo: 2),
            makeTrack(path: "/music/flac.flac", rootID: rootID, title: "FLAC Track", artist: "A2", album: "PCM Album", sampleRate: 96_000, bits: 24, codec: "FLAC"),
            makeTrack(path: "/music/redbook.wav", rootID: rootID, title: "CD Track", artist: "A2", album: "CD Album", sampleRate: 44_100, bits: 16, codec: "WAV"),
        ])

        #expect(store.hiResTracks(codecFilter: "DSD").count == 2)
        #expect(store.hiResTracks(codecFilter: "All").count == 3)
        #expect(store.hiResTracks(codecFilter: "").count == 3)
        #expect(store.hiResTracks(codecFilter: "   ").count == 3)

        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let controller = LocalLibraryController(bookmarks: LocalLibraryBookmarks(defaults: defaults), store: store)
        controller.runsStoreOpsSynchronously = true
        controller.persistsQueueState = false

        controller.setHiResCodecFilter("DSD")
        #expect(controller.hiResCodecFilter == "DSD")
        #expect(controller.sectionEntries.isEmpty)

        controller.selectSection(.hiRes)
        #expect(controller.sectionEntries.count == 2)
        controller.setHiResCodecFilter("All")
        #expect(controller.sectionEntries.count == 3)

        controller.selectSection(.albums)
        let dsdAlbum = try #require(controller.albums.first { $0.album == "DSD Album" })
        controller.openAlbum(dsdAlbum)
        #expect(controller.selectedAlbum == dsdAlbum)
        #expect(controller.sectionEntries.count == 2)
        controller.clearSectionDetail()
        #expect(controller.selectedAlbum == nil)
        #expect(controller.sectionEntries.isEmpty)
        #expect(controller.albums.count == 3)

        controller.playAlbum(dsdAlbum)
        #expect(controller.queue.count == 2)
        #expect(controller.queue.map(\.displayTitle) == ["DSD Track", "DSD Track 2"])

        controller.selectSection(.artists)
        let a2 = try #require(controller.artists.first { $0.artist == "A2" })
        controller.openArtist(a2)
        #expect(controller.selectedArtist == a2)
        #expect(controller.sectionEntries.count == 2)
        controller.clearSectionDetail()
        #expect(controller.selectedArtist == nil)
        #expect(controller.artists.count == 2)
    }

    @Test func removeRootWithUnreachableRemainingRootClearsCurrentDirectory() throws {
        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let bookmarks = LocalLibraryBookmarks(defaults: defaults)
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let missingA = URL(fileURLWithPath: "/tmp/quantap-missing-a-\(UUID().uuidString)")
        let missingB = URL(fileURLWithPath: "/tmp/quantap-missing-b-\(UUID().uuidString)")
        let rootA = try #require(bookmarks.addRoot(missingA))
        let rootB = try #require(bookmarks.addRoot(missingB))

        let controller = LocalLibraryController(bookmarks: bookmarks, store: store)
        controller.runsStoreOpsSynchronously = true
        controller.currentRoot = rootA
        controller.currentDirectory = rootA.url
        controller.removeRoot(rootA)

        #expect(controller.roots.map(\.id) == [rootB.id])
        #expect(controller.currentRoot == nil)
        #expect(controller.currentDirectory == nil)
        #expect(controller.entries.isEmpty)
    }

    @Test func formatBadgeDisplayDurationAndBreadcrumbs() throws {
        let b1 = LocalLibraryAlbumSummary(id: "1", album: "A", artist: "B", year: "", trackCount: 1, maxSampleRate: 96_000, maxBitsPerSample: 24, codec: "flac", representativePath: "/a")
        let b2 = LocalLibraryAlbumSummary(id: "2", album: "A", artist: "B", year: "", trackCount: 1, maxSampleRate: 88_200, maxBitsPerSample: 24, codec: "flac", representativePath: "/b")
        let b3 = LocalLibraryAlbumSummary(id: "3", album: "A", artist: "B", year: "", trackCount: 1, maxSampleRate: 176_400, maxBitsPerSample: 0, codec: "DSD64", representativePath: "/c")
        let b4 = LocalLibraryAlbumSummary(id: "4", album: "A", artist: "B", year: "", trackCount: 1, maxSampleRate: 0, maxBitsPerSample: 0, codec: "DSD128", representativePath: "/d")
        #expect(b1.formatBadge == "24/96 FLAC")
        #expect(b2.formatBadge == "24/88.2 FLAC")
        #expect(b3.formatBadge == "176.4 DSD64")
        #expect(b4.formatBadge == "DSD128")

        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 300, codec: "FLAC")
        let regular = LocalLibraryEntry(id: "r", url: URL(fileURLWithPath: "/r.flac"), isDirectory: false, fileName: "r.flac", info: info)
        let cueBounded = LocalLibraryEntry(id: "c1", url: URL(fileURLWithPath: "/c.flac"), isDirectory: false, fileName: "c1", info: info, cueStartSeconds: 60, cueEndSeconds: 185)
        let cueLast = LocalLibraryEntry(id: "c2", url: URL(fileURLWithPath: "/c.flac"), isDirectory: false, fileName: "c2", info: info, cueStartSeconds: 240, cueEndSeconds: nil)
        let cueEmpty = LocalLibraryEntry(id: "c3", url: URL(fileURLWithPath: "/c.flac"), isDirectory: false, fileName: "c3", info: nil, cueStartSeconds: 60, cueEndSeconds: nil)
        let noInfo = LocalLibraryEntry(id: "n", url: URL(fileURLWithPath: "/n.flac"), isDirectory: false, fileName: "n.flac")
        #expect(regular.displayDuration == "5:00")
        #expect(cueBounded.displayDuration == "2:05")
        #expect(cueLast.displayDuration == "1:00")
        #expect(cueEmpty.displayDuration == "—")
        #expect(noInfo.displayDuration == "—")

        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let controller = LocalLibraryController(bookmarks: LocalLibraryBookmarks(defaults: defaults), store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:")))
        #expect(controller.breadcrumbs.isEmpty)

        let root = LocalLibraryRoot(id: UUID(), url: URL(fileURLWithPath: "/music"), name: "music", isReachable: false)
        controller.currentRoot = root
        controller.currentDirectory = URL(fileURLWithPath: "/music/jazz/miles")
        #expect(controller.breadcrumbs.map(\.path) == ["/music", "/music/jazz", "/music/jazz/miles"])

        controller.currentDirectory = URL(fileURLWithPath: "/other/dir")
        #expect(controller.breadcrumbs.map(\.path) == ["/other/dir"])

        controller.currentRoot = nil
        #expect(controller.breadcrumbs.map(\.path) == ["/other/dir"])
    }

    @Test func tracksWithMtimeByPathsChunksOver200Paths() {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let rootID = UUID()
        let tracks = (0..<450).map { i in
            makeTrack(path: "/music/track_\(i).flac", rootID: rootID, title: "T\(i)")
        }
        #expect(store.upsertTracks(tracks))
        let lookup = store.tracksWithMtimeByPaths(tracks.map(\.path))
        #expect(lookup.count == 450)
        #expect(lookup["/music/track_0.flac"]?.metadata.title == "T0")
        #expect(lookup["/music/track_205.flac"]?.metadata.title == "T205")
        #expect(lookup["/music/track_449.flac"]?.metadata.title == "T449")
    }

    @Test func albumArtCacheMissesStoreClearFIFOEvictionAndSidecarDownsample() throws {
        LocalLibraryAlbumArtCache.clearMisses()
        defer { LocalLibraryAlbumArtCache.clearMisses() }

        #expect(LocalLibraryAlbumArtCache.cachedThumbnail(forPath: "") == nil)
        #expect(!LocalLibraryAlbumArtCache.isKnownMiss(forPath: ""))
        LocalLibraryAlbumArtCache.storeMiss(forPath: "")
        #expect(!LocalLibraryAlbumArtCache.isKnownMiss(forPath: ""))
        #expect(LocalLibraryAlbumArtCache.loadThumbnailData(forPath: "") == nil)

        let path = "/music/art-\(UUID().uuidString).flac"
        LocalLibraryAlbumArtCache.storeMiss(forPath: path)
        #expect(LocalLibraryAlbumArtCache.isKnownMiss(forPath: path))
        let img = NSImage(size: NSSize(width: 8, height: 8))
        LocalLibraryAlbumArtCache.store(img, forPath: path)
        #expect(!LocalLibraryAlbumArtCache.isKnownMiss(forPath: path))
        #expect(LocalLibraryAlbumArtCache.cachedThumbnail(forPath: path) != nil)

        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let controller = LocalLibraryController(bookmarks: LocalLibraryBookmarks(defaults: defaults), store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:")))
        let beforeToken = controller.artworkReloadToken
        LocalLibraryAlbumArtCache.storeMiss(forPath: "/music/miss-token.flac")
        controller.invalidateArtworkMisses()
        #expect(!LocalLibraryAlbumArtCache.isKnownMiss(forPath: "/music/miss-token.flac"))
        #expect(controller.artworkReloadToken == beforeToken &+ 1)

        // FIFO eviction keeps the newest 1,024 misses.
        for i in 0..<1_030 {
            LocalLibraryAlbumArtCache.storeMiss(forPath: "/music/fifo-\(i).flac")
        }
        #expect(!LocalLibraryAlbumArtCache.isKnownMiss(forPath: "/music/fifo-0.flac"))
        #expect(!LocalLibraryAlbumArtCache.isKnownMiss(forPath: "/music/fifo-5.flac"))
        #expect(LocalLibraryAlbumArtCache.isKnownMiss(forPath: "/music/fifo-6.flac"))
        #expect(LocalLibraryAlbumArtCache.isKnownMiss(forPath: "/music/fifo-1029.flac"))

        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let png = try makePNGData(width: 64, height: 32)
        try png.write(to: dir.appendingPathComponent("cover.png"))
        let thumb = try #require(LocalLibraryAlbumArtCache.loadThumbnailData(forPath: dir.appendingPathComponent("track.flac").path, maxPixelSize: 16))
        #expect(max(thumb.width, thumb.height) <= 16)
    }

    @Test func removeFromQueueCoversPlayingPausedLastItemAndPrecedingIndex() async throws {
        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let controller = LocalLibraryController(bookmarks: LocalLibraryBookmarks(defaults: defaults), store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:")))
        let session = StreamSession(preview: .idle)
        controller.session = session
        controller.persistsQueueState = false

        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 100, codec: "FLAC")
        let items = ["a", "b", "c", "d"].map { name in
            LocalQueueItem(url: URL(fileURLWithPath: "/music/\(name).flac"), info: info)
        }

        // Remove index < currentIndex
        controller.queue = items
        controller.currentIndex = 2
        controller.removeFromQueue(at: 0)
        #expect(controller.currentIndex == 1)
        #expect(controller.currentTrack?.url.lastPathComponent == "c.flac")

        // Remove at currentIndex while paused/stopped
        controller.setPlaybackActive(playing: false, paused: false, config: nil)
        controller.pendingResumeSeconds = 25
        controller.currentSeconds = 25
        controller.removeFromQueue(at: 1)
        #expect(!controller.isPlaying)
        #expect(controller.currentIndex == 1)
        #expect(controller.currentTrack?.url.lastPathComponent == "d.flac")
        #expect(controller.pendingResumeSeconds == 0)
        #expect(controller.currentSeconds == 0)
        #expect(controller.durationSeconds == 100)

        // Remove at currentIndex while playing starts replacement track
        controller.currentIndex = 0
        controller.setPlaybackActive(playing: true, paused: false, config: nil)
        controller.removeFromQueue(at: 0)
        #expect(controller.isPlaying)
        #expect(controller.currentIndex == 0)
        #expect(controller.currentTrack?.url.lastPathComponent == "d.flac")

        // Remove final remaining item stops and resets state
        controller.removeFromQueue(at: 0)
        await controller.stopTask?.value
        #expect(!controller.isPlaying)
        #expect(controller.queue.isEmpty)
        #expect(controller.currentIndex == nil)
        #expect(controller.durationSeconds == 0)
        #expect(controller.pendingResumeSeconds == 0)
        #expect(controller.currentSeconds == 0)
    }

    @Test func symlinkedRootCanonicalizesBookmarksBreadcrumbsAndDropDedupe() throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let realRoot = dir.appendingPathComponent("RealRoot", isDirectory: true)
        let subDir = realRoot.appendingPathComponent("Album", isDirectory: true)
        try FileManager.default.createDirectory(at: subDir, withIntermediateDirectories: true)
        let symlinkRoot = dir.appendingPathComponent("LinkRoot", isDirectory: true)
        try FileManager.default.createSymbolicLink(at: symlinkRoot, withDestinationURL: realRoot)

        let cueURL = subDir.appendingPathComponent("album.cue")
        let audioURL = subDir.appendingPathComponent("album.flac")
        let symlinkAudioURL = symlinkRoot.appendingPathComponent("Album/album.flac")
        try Data("flac".utf8).write(to: audioURL)
        let cueText = """
        TITLE "Symlink Album"
        FILE "album.flac" WAVE
          TRACK 01 AUDIO
            TITLE "Track One"
            INDEX 01 00:00:00
        """
        try cueText.write(to: cueURL, atomically: true, encoding: .utf8)

        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let controller = LocalLibraryController(
            bookmarks: LocalLibraryBookmarks(defaults: defaults),
            store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        )
        controller.runsStoreOpsSynchronously = true
        controller.persistsQueueState = false

        let rootA = try #require(controller.bookmarks.addRoot(symlinkRoot))
        let rootB = try #require(controller.bookmarks.addRoot(realRoot))
        #expect(rootA.id == rootB.id)

        controller.currentRoot = rootA
        controller.currentDirectory = symlinkRoot.appendingPathComponent("Album", isDirectory: true)
        let canonicalReal = LocalLibraryController.canonicalFileURL(realRoot).path
        let canonicalSub = LocalLibraryController.canonicalFileURL(subDir).path
        #expect(controller.breadcrumbs.map(\.path) == [canonicalReal, canonicalSub])

        controller.addDroppedURLs([cueURL, symlinkAudioURL])
        #expect(controller.queue.count == 1)
        #expect(controller.queue[0].metadata?.title == "Track One")
    }

    @Test func dropDecoderNormalizesFinderFileReferenceURL() throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let fileURL = dir.appendingPathComponent("track.flac")
        try Data("flac".utf8).write(to: fileURL)
        let fileRefURL = try #require((fileURL as NSURL).fileReferenceURL())
        let decoded = try #require(LocalLibraryDropDecoder.decodeProviderItem(fileRefURL as NSURL))
        #expect(decoded.isFileURL)
        #expect(decoded.path == LocalLibraryController.canonicalFileURL(fileURL).path)
    }

    @Test func asyncAddToPlaylistSerializesBeforeSelectAndPlayPlaylist() async throws {
        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let playlist = try #require(store.createPlaylist(name: "Async Mix"))

        let controller = LocalLibraryController(bookmarks: LocalLibraryBookmarks(defaults: defaults), store: store)
        controller.runsStoreOpsSynchronously = false
        controller.persistsQueueState = false
        controller.playlists = [playlist]
        controller.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: false, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 0, currentFrame: 0, totalFrames: 0, transitionGen: 0
                )
            }
        )

        let entry = LocalLibraryEntry(
            id: "/music/async.flac",
            url: URL(fileURLWithPath: "/music/async.flac"),
            isDirectory: false,
            fileName: "async.flac",
            info: LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 10, codec: "FLAC")
        )
        controller.addToPlaylist(entry, playlistID: playlist.id)
        controller.selectPlaylist(playlist.id)
        await controller.teardownBag.task(forKey: "playlistLoad")?.value
        #expect(controller.playlistEntries.map(\.url.path) == ["/music/async.flac"])

        let entry2 = LocalLibraryEntry(
            id: "/music/async2.flac",
            url: URL(fileURLWithPath: "/music/async2.flac"),
            isDirectory: false,
            fileName: "async2.flac",
            info: LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 10, codec: "FLAC")
        )
        controller.addToPlaylist(entry2, playlistID: playlist.id)
        controller.playPlaylist(id: playlist.id, startingAt: 1)
        await controller.teardownBag.task(forKey: "playlistPlay")?.value
        await controller.startTask?.value
        #expect(controller.queue.map(\.url.path) == ["/music/async.flac", "/music/async2.flac"])
        #expect(controller.currentIndex == 1)
    }

    @Test func applyBootstrapResultPreservesActiveSmartViewSection() throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let controller = LocalLibraryController(
            bookmarks: LocalLibraryBookmarks(defaults: defaults),
            store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        )
        controller.selectSection(.albums)
        #expect(controller.activeSection == .albums)

        let root = LocalLibraryRoot(id: UUID(), url: dir, name: dir.lastPathComponent, isReachable: true)
        controller.applyBootstrapResult(
            loadedRoots: [root],
            loadedPlaylists: [],
            loadedTrackCount: 0,
            restoredQueue: .init(shuffleEnabled: false, repeatMode: .off, items: [], currentIndex: nil, pendingResumeSeconds: 0, coverData: nil)
        )
        #expect(controller.activeSection == .albums)
        #expect(controller.currentRoot == nil)
    }

    @Test func albumArtCacheKeysThumbnailsByMaxPixelSize() {
        let path = "/virtual/album-art-size-key-\(UUID().uuidString).flac"
        let small = NSImage(size: NSSize(width: 32, height: 32))
        let large = NSImage(size: NSSize(width: 320, height: 320))
        LocalLibraryAlbumArtCache.store(small, forPath: path, maxPixelSize: 32)
        LocalLibraryAlbumArtCache.store(large, forPath: path, maxPixelSize: 320)

        #expect(LocalLibraryAlbumArtCache.cachedThumbnail(forPath: path, maxPixelSize: 32) === small)
        #expect(LocalLibraryAlbumArtCache.cachedThumbnail(forPath: path, maxPixelSize: 320) === large)
        #expect(LocalLibraryAlbumArtCache.cachedThumbnail(forPath: path) === large)
        #expect(LocalLibraryAlbumArtCache.cachedThumbnail(forPath: path, maxPixelSize: 64) == nil)
    }
}
