import AudioToolbox
import AVFoundation
import Foundation
import os
@testable import Quantap
import Testing

@MainActor
struct LocalLibraryControllerTests {
    private func makeMetadata(
        title: String,
        artist: String,
        album: String,
        year: String = "1959",
        genre: String = "Jazz",
        trackNumber: Int = 1,
        trackTotal: Int = 5
    ) -> LocalAudioTrackMetadata {
        LocalAudioTrackMetadata(
            title: title,
            artist: artist,
            album: album,
            albumArtist: artist,
            year: year,
            genre: genre,
            trackNumber: trackNumber,
            trackTotal: trackTotal,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
    }

    private func withIsolatedDefaults(_ body: (UserDefaults) throws -> Void) throws {
        let suite = "com.quantap.tests.lib.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        try body(defaults)
    }

    private func makeController(
        defaults: UserDefaults,
        store: LocalLibraryStore = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:")),
        nowPlaying: LocalLibraryNowPlayingController? = nil
    ) -> LocalLibraryController {
        LocalLibraryController(bookmarks: LocalLibraryBookmarks(defaults: defaults), store: store, nowPlaying: nowPlaying)
    }

    @Test func timeFormatMMSS() {
        #expect(LocalLibraryTimeFormat.mmss(0) == "0:00")
        #expect(LocalLibraryTimeFormat.mmss(65.9) == "1:05")
        #expect(LocalLibraryTimeFormat.mmss(3_661) == "1:01:01")
    }

    @Test func queueEnqueueNextAndClear() throws {
        try withIsolatedDefaults { defaults in
            let controller = makeController(defaults: defaults)
            let a = LocalLibraryEntry(id: "/a.flac", url: URL(fileURLWithPath: "/a.flac"), isDirectory: false, fileName: "a.flac")
            let b = LocalLibraryEntry(id: "/b.flac", url: URL(fileURLWithPath: "/b.flac"), isDirectory: false, fileName: "b.flac")
            let c = LocalLibraryEntry(id: "/c.flac", url: URL(fileURLWithPath: "/c.flac"), isDirectory: false, fileName: "c.flac")

            controller.appendToQueue(a)
            controller.appendToQueue(c)
            controller.currentIndex = 0
            controller.enqueueNext(b)

            #expect(controller.queue.map(\.url.lastPathComponent) == ["a.flac", "b.flac", "c.flac"])
            controller.clearQueue()
            #expect(controller.queue.map(\.url.lastPathComponent) == ["a.flac"])
        }
    }

    @Test func inputSourceModeToggleUpdatesSessionState() {
        let session = StreamSession(preview: .idle)
        #expect(session.inputSource == .appleMusic)
        session.setInputSource(.localFiles)
        #expect(session.inputSource == .localFiles)
        #expect(session.captureModel.status.contains("Library"))
        session.setInputSource(.appleMusic)
        #expect(session.inputSource == .appleMusic)
    }

    @Test func localAudioFileInfoFormatSummary() {
        let info = LocalAudioFileInfo(
            sampleRate: 384_000,
            bitsPerSample: 24,
            channels: 2,
            totalFrames: 384_000 * 10,
            codec: "FLAC"
        )
        #expect(abs(info.durationSeconds - 10) < 0.001)
        #expect(info.formatSummary.contains("FLAC"))
        #expect(info.formatSummary.contains("24-bit"))
        #expect(info.formatSummary.contains("384"))
    }

    @Test func localLibraryStoreSharesDBWithTrackRateStore() throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-shared-db-\(UUID().uuidString)", isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let dbURL = dir.appendingPathComponent(TrackRateStore.fileName)
        let rateStore = TrackRateStore(url: dbURL)
        #expect(rateStore.warmOpen())

        let libraryStore = LocalLibraryStore(url: dbURL)
        #expect(libraryStore.isReady)

        let rootID = UUID()
        let info = LocalAudioFileInfo(sampleRate: 96_000, bitsPerSample: 24, channels: 2, totalFrames: 96_000 * 5, codec: "WAV")
        let meta = makeMetadata(title: "Kind of Blue", artist: "Miles Davis", album: "So What")
        libraryStore.upsertTracks([
            LocalIndexedTrack(path: "/music/01.wav", rootID: rootID, mtime: 100.0, size: 1_234, info: info, metadata: meta),
            LocalIndexedTrack(path: "/music/02.flac", rootID: rootID, mtime: 200.0, size: 5_678, info: info, metadata: meta),
        ])
        #expect(libraryStore.totalTrackCount() == 2)
        let fps = libraryStore.existingFileFingerprints(rootID: rootID)
        #expect(fps["/music/01.wav"]?.size == 1_234)
        #expect(libraryStore.search(query: "miles").count == 2)

        libraryStore.pruneRoot(rootID: rootID, keepingPaths: ["/music/01.wav"])
        #expect(libraryStore.totalTrackCount() == 1)

        let playlist = try #require(libraryStore.createPlaylist(name: "Favorites"))
        #expect(libraryStore.renamePlaylist(id: playlist.id, name: "Top Favorites"))
        #expect(libraryStore.loadPlaylists().first?.name == "Top Favorites")
        libraryStore.addTrack(path: "/music/01.wav", toPlaylist: playlist.id)
        #expect(libraryStore.playlistEntries(id: playlist.id).map(\.url.lastPathComponent) == ["01.wav"])
        libraryStore.removeTrack(at: 0, fromPlaylist: playlist.id)
        #expect(libraryStore.playlistEntries(id: playlist.id).isEmpty)
        libraryStore.deletePlaylist(id: playlist.id)
        #expect(libraryStore.loadPlaylists().isEmpty)
    }

    @Test func legacyTrackRateSQLiteMigratesToQuantapSQLite() throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-migrate-db-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let legacyURL = dir.appendingPathComponent(TrackRateStore.legacyFileName)
        let targetURL = dir.appendingPathComponent(TrackRateStore.fileName)
        let legacyStore = TrackRateStore(url: legacyURL)
        #expect(legacyStore.warmOpen())

        TrackRateStore.migrateLegacyDatabaseIfNeeded(in: dir)
        #expect(FileManager.default.fileExists(atPath: targetURL.path))
        #expect(!FileManager.default.fileExists(atPath: legacyURL.path))
    }

    @Test func signalPathInLibraryModeReplacesMusicAndOmitsMix() {
        let session = StreamSession(preview: .idle)
        session.setInputSource(.localFiles)
        let snap = session.signalPathSnapshot(chrome: session.captureChrome)
        let ids = snap.hopsList.map(\.hopID)
        #expect(ids.contains(.library))
        #expect(!ids.contains(.music))
        #expect(!ids.contains(.mix))
        #expect(snap.hopsList.first?.label == "Library")
    }

    @Test func isMusicSourceAndFirstRunFactsTrackInputSource() {
        let session = StreamSession(preview: .idle)
        #expect(session.isMusicSource)
        session.setInputSource(.localFiles)
        #expect(!session.isMusicSource)
        let facts = session.firstRunFacts
        #expect(facts.hasLoopbackDriver)
        #expect(facts.systemOutputIsLoopback)
        #expect(facts.musicRunning)
        #expect(facts.tccMinted)
        #expect(facts.tapInstalled)
        session.setInputSource(.appleMusic)
        #expect(session.isMusicSource)
    }

    @Test func roundTripSourceSwitchClearsStaleState() {
        let session = StreamSession(preview: .idle)
        session.setIsStreaming(true)
        session.captureModel.tapIOStartArmed = true
        session.captureModel.signalPathDSPLiveAttached = true
        session.music.setMusicPlaying(true)

        session.setInputSource(.localFiles)
        #expect(!session.isMusicSource)
        #expect(!session.isStreaming)
        #expect(!session.captureModel.tapIOStartArmed)
        #expect(!session.captureModel.signalPathDSPLiveAttached)
        #expect(session.music.track == nil)
        #expect(!session.music.musicPlaying)

        session.setIsStreaming(true)
        session.captureModel.tapIOStartArmed = true
        session.captureModel.signalPathDSPLiveAttached = true

        session.setInputSource(.appleMusic)
        #expect(session.isMusicSource)
        #expect(!session.isStreaming)
        #expect(!session.captureModel.tapIOStartArmed)
        #expect(!session.captureModel.signalPathDSPLiveAttached)
        #expect(session.music.track == nil)

        session.setInputSource(.localFiles)
        #expect(!session.isMusicSource)
        #expect(!session.isStreaming)
        #expect(!session.captureModel.tapIOStartArmed)
        #expect(!session.captureModel.signalPathDSPLiveAttached)
    }

    @Test func libraryAutoMultiplierIgnoresStaleMusicRate() {
        let caps = RendererCapabilities(
            rates: [44_100, 48_000, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000, 705_600, 768_000],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        let session = StreamSession(preview: .idle)
        session.devices.tapSampleRate = 96_000
        let forTrack = caps.resolvedMultiplier(
            mode: .auto,
            nativeRate: 44_100,
            allowed: DSPLive.allowedMultipliers
        )
        #expect(forTrack == 16)
    }

    @Test func trackInsightWindowTitleIsInsights() {
        #expect(MusicInsightWindow.title == "Insights")
        #expect(MusicInsightWindow.openHint == "Open track insights")
    }

    @Test func fts5SearchPrefixDiacriticsUpsertAndDeleteRoot() {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        #expect(store.isReady)

        let rootA = UUID()
        let rootB = UUID()
        let infoAlac = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 10, codec: "ALAC")
        let infoFlac = LocalAudioFileInfo(sampleRate: 96_000, bitsPerSample: 24, channels: 2, totalFrames: 96_000 * 10, codec: "FLAC")
        let meta1 = makeMetadata(title: "Homogenic", artist: "Björk", album: "Jóga", year: "1997", genre: "Electronic", trackTotal: 10)
        let meta2 = makeMetadata(title: "So What", artist: "Miles Davis", album: "Kind of Blue")
        #expect(store.upsertTracks([
            LocalIndexedTrack(path: "/a/01.m4a", rootID: rootA, mtime: 10, size: 100, info: infoAlac, metadata: meta1),
            LocalIndexedTrack(path: "/b/02.flac", rootID: rootB, mtime: 20, size: 200, info: infoFlac, metadata: meta2),
        ]))

        // Prefix + diacritic-insensitive FTS5 search
        #expect(store.search(query: "bjork").map(\.url.path) == ["/a/01.m4a"])
        #expect(store.search(query: "mil blu").map(\.url.path) == ["/b/02.flac"])
        #expect(store.search(query: "ALAC").map(\.url.path) == ["/a/01.m4a"])
        #expect(store.search(query: "FLAC").map(\.url.path) == ["/b/02.flac"])
        // Quotes / punctuation do not crash FTS5 syntax
        #expect(store.search(query: "\"miles\"").map(\.url.path) == ["/b/02.flac"])
        #expect(store.search(query: "   ").isEmpty)

        // Upsert updates FTS5 index cleanly via ON CONFLICT DO UPDATE trigger
        let updatedMeta1 = makeMetadata(title: "Bachelorette", artist: "Björk", album: "Jóga", year: "1997", genre: "Electronic", trackTotal: 10)
        #expect(store.upsertTracks([
            LocalIndexedTrack(path: "/a/01.m4a", rootID: rootA, mtime: 11, size: 105, info: infoAlac, metadata: updatedMeta1),
        ]))
        #expect(store.search(query: "Homogenic").isEmpty)
        #expect(store.search(query: "Bachel").map(\.url.path) == ["/a/01.m4a"])

        // deleteRoot removes only rootA tracks and cleans FTS5
        #expect(store.deleteRoot(rootID: rootA))
        #expect(store.totalTrackCount() == 1)
        #expect(store.search(query: "Bachel").isEmpty)
        #expect(store.search(query: "Miles").map(\.url.path) == ["/b/02.flac"])
    }

    @Test func removeRootCleansOrphanedRowsFromStore() throws {
        try withIsolatedDefaults { defaults in
            let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
            let controller = makeController(defaults: defaults, store: store)
            let rootA = LocalLibraryRoot(id: UUID(), url: URL(fileURLWithPath: "/tmp/rootA"), name: "rootA", isReachable: false)
            let rootB = LocalLibraryRoot(id: UUID(), url: URL(fileURLWithPath: "/tmp/rootB"), name: "rootB", isReachable: false)
            let info = LocalAudioFileInfo(sampleRate: 48_000, bitsPerSample: 24, channels: 2, totalFrames: 48_000, codec: "FLAC")
            let meta = makeMetadata(title: "Track", artist: "Artist", album: "Album", year: "", genre: "", trackTotal: 1)
            store.upsertTracks([
                LocalIndexedTrack(path: "/tmp/rootA/1.flac", rootID: rootA.id, mtime: 1, size: 10, info: info, metadata: meta),
                LocalIndexedTrack(path: "/tmp/rootB/2.flac", rootID: rootB.id, mtime: 1, size: 10, info: info, metadata: meta),
            ])
            #expect(store.totalTrackCount() == 2)
            controller.removeRoot(rootA)
            #expect(store.totalTrackCount() == 1)
            #expect(controller.indexedTrackCount == 1)
        }
    }

    @Test func queuePersistenceReorderShuffleAndRepeat() throws {
        try withIsolatedDefaults { defaults in
            let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
            let controller = makeController(defaults: defaults, store: store)
            for name in ["a.flac", "b.flac", "c.flac", "d.flac"] {
                controller.appendToQueue(LocalLibraryEntry(id: "/\(name)", url: URL(fileURLWithPath: "/\(name)"), isDirectory: false, fileName: name))
            }
            controller.currentIndex = 1
            controller.moveQueueItems(fromOffsets: IndexSet(integer: 1), toOffset: 4)
            #expect(controller.queue.map(\.url.lastPathComponent) == ["a.flac", "c.flac", "d.flac", "b.flac"])
            #expect(controller.currentIndex == 3)
            #expect(controller.currentTrack?.url.lastPathComponent == "b.flac")

            #expect(controller.repeatMode == .off)
            #expect(controller.nextAutoAdvanceIndex(after: 3) == nil)
            #expect(!controller.canPlayNext)
            controller.cycleRepeatMode()
            #expect(controller.repeatMode == .all)
            #expect(controller.nextAutoAdvanceIndex(after: 3) == 0)
            #expect(controller.canPlayNext)
            controller.cycleRepeatMode()
            #expect(controller.repeatMode == .one)
            #expect(controller.nextAutoAdvanceIndex(after: 3) == 3)

            let beforeShuffle = controller.queue.map(\.url.lastPathComponent)
            controller.toggleShuffle()
            #expect(controller.shuffleEnabled)
            #expect(controller.currentIndex == 0)
            #expect(controller.currentTrack?.url.lastPathComponent == "b.flac")
            #expect(Set(controller.queue.map(\.url.lastPathComponent)) == Set(beforeShuffle))
            controller.toggleShuffle()
            #expect(!controller.shuffleEnabled)
            #expect(controller.queue.map(\.url.lastPathComponent) == beforeShuffle)
            #expect(controller.currentIndex == 3)

            controller.pendingResumeSeconds = 42.5
            controller.persistQueueState()
            controller.persistQueue.sync {}

            let restored = makeController(defaults: defaults, store: store)
            restored.restoreQueueState(requireFilesOnDisk: false)
            #expect(restored.queue.map(\.url.lastPathComponent) == beforeShuffle)
            #expect(restored.currentIndex == 3)
            #expect(abs(restored.currentSeconds - 42.5) < 0.001)
            #expect(restored.repeatMode == .one)
            #expect(!restored.shuffleEnabled)
        }
    }

    @Test func nowPlayingActivationDeactivationAndRemoteCommands() throws {
        @MainActor
        final class SpyNowPlayingBackend: NowPlayingBackend {
            var activateCount = 0
            var deactivateCount = 0
            var clearCount = 0
            var snapshots: [NowPlayingSnapshot] = []
            var handler: (@MainActor (NowPlayingRemoteAction) -> Bool)?

            func activate(handler: @escaping @MainActor (NowPlayingRemoteAction) -> Bool) {
                activateCount += 1
                self.handler = handler
            }

            func deactivate() {
                deactivateCount += 1
                handler = nil
                clear()
            }

            func publish(_ snapshot: NowPlayingSnapshot) {
                snapshots.append(snapshot)
            }

            func clear() {
                clearCount += 1
            }
        }

        try withIsolatedDefaults { defaults in
            let spy = SpyNowPlayingBackend()
            let np = LocalLibraryNowPlayingController(backend: spy)
            let controller = makeController(defaults: defaults, nowPlaying: np)
            let session = StreamSession(preview: .idle)
            session.setInputSource(.localFiles)
            controller.session = session
            let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 120, codec: "ALAC")
            let meta = makeMetadata(title: "Blue in Green", artist: "Miles Davis", album: "Kind of Blue", trackNumber: 3)
            controller.queue = [
                LocalQueueItem(url: URL(fileURLWithPath: "/03.m4a"), info: info, metadata: meta),
                LocalQueueItem(url: URL(fileURLWithPath: "/04.m4a"), info: info, metadata: meta),
            ]
            controller.currentIndex = 0

            controller.activateNowPlaying()
            #expect(spy.activateCount == 1)
            #expect(spy.snapshots.last?.title == "Blue in Green")
            #expect(spy.snapshots.last?.artist == "Miles Davis")
            #expect(spy.snapshots.last?.playbackRate == 0.0)
            #expect(spy.snapshots.last?.canPlayNext == true)

            #expect(spy.handler?(.play) == true)
            #expect(controller.isPlaying && !controller.isPaused)
            #expect(spy.snapshots.last?.playbackRate == 1.0)
            #expect(spy.handler?(.nextTrack) == true)
            #expect(controller.currentIndex == 1)

            controller.deactivateNowPlaying()
            #expect(spy.deactivateCount == 1 && spy.handler == nil)
            let countAfterDeactivate = spy.snapshots.count
            controller.publishNowPlaying(force: true)
            #expect(spy.snapshots.count == countAfterDeactivate)
        }
    }

    @Test func restoreQueueStateResetsResumePositionWhenActiveFileIsMissing() throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-restore-missing-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let fileA = dir.appendingPathComponent("a.flac")
        let fileB = dir.appendingPathComponent("b.flac")
        try Data("a".utf8).write(to: fileA)
        try Data("b".utf8).write(to: fileB)

        try withIsolatedDefaults { defaults in
            let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
            #expect(store.saveQueueState(paths: [fileA.path, fileB.path], currentIndex: 1, resumeSeconds: 73.5, shuffleEnabled: false, repeatMode: .off))
            try FileManager.default.removeItem(at: fileB)

            let restored = makeController(defaults: defaults, store: store)
            restored.restoreQueueState(requireFilesOnDisk: true)
            #expect(restored.queue.map(\.url.lastPathComponent) == ["a.flac"])
            #expect(restored.currentIndex == 0 && restored.currentSeconds == 0 && restored.pendingResumeSeconds == 0)
        }
    }

    @Test func alacMetadataAndArtworkExtractionViaFilePlaybackBridge() async throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-alac-meta-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let rawURL = dir.appendingPathComponent("raw.m4a")
        let taggedURL = dir.appendingPathComponent("tagged.m4a")

        var outDesc = AudioStreamBasicDescription(
            mSampleRate: 44_100,
            mFormatID: kAudioFormatAppleLossless,
            mFormatFlags: kAppleLosslessFormatFlag_16BitSourceData,
            mBytesPerPacket: 0,
            mFramesPerPacket: 0,
            mBytesPerFrame: 0,
            mChannelsPerFrame: 2,
            mBitsPerChannel: 0,
            mReserved: 0
        )
        var ext: ExtAudioFileRef?
        #expect(ExtAudioFileCreateWithURL(rawURL as CFURL, kAudioFileM4AType, &outDesc, nil, AudioFileFlags.eraseFile.rawValue, &ext) == noErr)
        let extFile = try #require(ext)
        var clientDesc = AudioStreamBasicDescription(
            mSampleRate: 44_100, mFormatID: kAudioFormatLinearPCM,
            mFormatFlags: kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
            mBytesPerPacket: 8, mFramesPerPacket: 1, mBytesPerFrame: 8, mChannelsPerFrame: 2, mBitsPerChannel: 32, mReserved: 0
        )
        #expect(ExtAudioFileSetProperty(extFile, kExtAudioFileProperty_ClientDataFormat, UInt32(MemoryLayout<AudioStreamBasicDescription>.size), &clientDesc) == noErr)
        var pcm = [Int32](repeating: 0, count: 2_048 * 2)
        let writeStatus = pcm.withUnsafeMutableBytes { buf -> OSStatus in
            var abl = AudioBufferList(mNumberBuffers: 1, mBuffers: AudioBuffer(mNumberChannels: 2, mDataByteSize: UInt32(buf.count), mData: buf.baseAddress))
            return ExtAudioFileWrite(extFile, 2_048, &abl)
        }
        ExtAudioFileDispose(extFile)
        #expect(writeStatus == noErr)

        let asset = AVURLAsset(url: rawURL)
        let exporter = try #require(AVAssetExportSession(asset: asset, presetName: AVAssetExportPresetPassthrough))
        func iTunesItem(_ key: AVMetadataKey, _ value: any NSCopying & NSObjectProtocol) -> AVMetadataItem {
            let item = AVMutableMetadataItem()
            item.keySpace = .iTunes
            item.key = key as any NSCopying & NSObjectProtocol
            item.value = value
            return item
        }
        let pngBytes = Data([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D])
        exporter.metadata = [
            iTunesItem(.iTunesMetadataKeySongName, "Blue in Green" as NSString),
            iTunesItem(.iTunesMetadataKeyArtist, "Miles Davis" as NSString),
            iTunesItem(.iTunesMetadataKeyAlbum, "Kind of Blue" as NSString),
            iTunesItem(.iTunesMetadataKeyReleaseDate, "1959" as NSString),
            iTunesItem(.iTunesMetadataKeyUserGenre, "Jazz" as NSString),
            iTunesItem(.iTunesMetadataKeyCoverArt, pngBytes as NSData),
        ]
        try await exporter.export(to: taggedURL, as: .m4a)

        let probed = try #require(FilePlaybackBridge.probeMetadata(path: taggedURL.path, loadCover: true))
        #expect(probed.info.codec == "ALAC")
        #expect(probed.info.sampleRate == 44_100)
        #expect(probed.info.bitsPerSample == 16)
        #expect(probed.metadata.title == "Blue in Green")
        #expect(probed.metadata.artist == "Miles Davis")
        #expect(probed.metadata.album == "Kind of Blue")
        #expect(probed.metadata.year == "1959")
        #expect(probed.metadata.genre == "Jazz")
        #expect(probed.metadata.coverData == pngBytes)
        #expect(probed.metadata.coverMime == "image/png")
    }

    @Test func unsupportedFileInfoChecks() {
        let okStereo = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100, codec: "FLAC")
        #expect(okStereo.isSupportedForPlayback)
        #expect(okStereo.unsupportedReason == nil)

        let okMono = LocalAudioFileInfo(sampleRate: 96_000, bitsPerSample: 24, channels: 1, totalFrames: 96_000, codec: "WAV")
        #expect(okMono.isSupportedForPlayback)

        let surround = LocalAudioFileInfo(sampleRate: 48_000, bitsPerSample: 24, channels: 6, totalFrames: 48_000, codec: "FLAC")
        #expect(!surround.isSupportedForPlayback)
        #expect(surround.unsupportedReason?.contains("6ch") == true)

        let lowRate = LocalAudioFileInfo(sampleRate: 22_050, bitsPerSample: 16, channels: 2, totalFrames: 22_050, codec: "WAV")
        #expect(!lowRate.isSupportedForPlayback)
        #expect(lowRate.unsupportedReason?.contains("44.1") == true)

        let badDepth = LocalAudioFileInfo(sampleRate: 48_000, bitsPerSample: 8, channels: 2, totalFrames: 48_000, codec: "WAV")
        #expect(!badDepth.isSupportedForPlayback)
        #expect(badDepth.unsupportedReason?.contains("8-bit") == true)
    }

    @Test func skipUnplayableTracksRespectsLoopCap() throws {
        try withIsolatedDefaults { defaults in
            let controller = makeController(defaults: defaults)
            let session = StreamSession(preview: .idle)
            session.setInputSource(.localFiles)
            controller.session = session
            controller.queue = [
                LocalQueueItem(url: URL(fileURLWithPath: "/bad1.flac")),
                LocalQueueItem(url: URL(fileURLWithPath: "/bad2.flac")),
            ]
            controller.currentIndex = 0
            controller.repeatMode = .all
            controller.setPlaybackRunning(playing: true, paused: false)

            controller.handleTrackOpenFailure(at: 0, fileName: "bad1.flac", reason: "test")
            #expect(controller.consecutiveSkipFailures == 1)
            #expect(controller.lastError == "Unable to play bad1.flac")
            #expect(session.captureModel.status == "Skipped bad1.flac")

            controller.handleTrackOpenFailure(at: 1, fileName: "bad2.flac", reason: "test")
            #expect(controller.consecutiveSkipFailures == 2)
            #expect(!controller.isPlaying)
            #expect(!controller.isPaused)
            #expect(session.captureModel.status == "Unable to play bad2.flac")
        }
    }

    @Test func savePlaybackPositionPreservesQueueItemsAndFlags() {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        #expect(store.saveQueueState(paths: ["/a.flac", "/b.flac"], currentIndex: 1, resumeSeconds: 10.0, shuffleEnabled: true, repeatMode: .all))
        #expect(store.savePlaybackPosition(currentIndex: 0, resumeSeconds: 77.25))
        let restored = store.loadQueueState()
        #expect(restored.items.map(\.url.path) == ["/a.flac", "/b.flac"])
        #expect(restored.currentIndex == 0)
        #expect(abs(restored.resumeSeconds - 77.25) < 0.001)
        #expect(restored.shuffleEnabled)
        #expect(restored.repeatMode == .all)
    }

    @Test func pollPlaybackStatusPreservesResumePositionWhenInactive() throws {
        try withIsolatedDefaults { defaults in
            let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
            let controller = makeController(defaults: defaults, store: store)
            controller.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/track.flac"))]
            controller.currentIndex = 0
            controller.setPlaybackActive(playing: true, paused: false, config: nil)
            controller.currentSeconds = 63.5
            controller.pendingResumeSeconds = 0

            controller.pollPlaybackStatus()
            #expect(!controller.isPlaying)
            #expect(!controller.isPaused)
            #expect(abs(controller.pendingResumeSeconds - 63.5) < 0.001)
            controller.persistQueue.sync {}
            #expect(abs(store.loadQueueState().resumeSeconds - 63.5) < 0.001)
        }
    }

    @Test func localAudioFileInfoFrameAtSecondsClampsAndConverts() {
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 24, channels: 2, totalFrames: 44_100 * 10, codec: "FLAC")
        #expect(info.frame(atSeconds: 0) == 0)
        #expect(info.frame(atSeconds: -5) == 0)
        #expect(info.frame(atSeconds: .nan) == 0)
        #expect(info.frame(atSeconds: 2.5) == 110_250)
        #expect(info.frame(atSeconds: 999) == 441_000)
    }

    @Test func filePlaybackMutationsSerializeAcrossStopStartAndSetNextOffMain() async throws {
        struct TraceState {
            var ops: [String] = []
            var inFlight = 0
            var sawOverlap = false
            var sawMainThread = false
        }
        let trace = OSAllocatedUnfairLock(initialState: TraceState())
        let beginOp: @Sendable (String) -> Void = { op in
            trace.withLock {
                $0.inFlight += 1
                if $0.inFlight > 1 { $0.sawOverlap = true }
                if Thread.isMainThread { $0.sawMainThread = true }
                $0.ops.append(op)
            }
        }
        let endOp: @Sendable () -> Void = {
            trace.withLock { $0.inFlight -= 1 }
        }

        let suite = "com.quantap.tests.fileSerial.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let controller = LocalLibraryController(
            bookmarks: LocalLibraryBookmarks(defaults: defaults),
            store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        )
        let status = LocalFilePlaybackStatus(
            active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
            sampleRate: 44_100, currentFrame: 0, totalFrames: 44_100 * 10, transitionGen: 1
        )
        controller.fileBridge = FilePlaybackControlBridge(
            start: { path, _, _, _, _, _, _, _, _, _, _, _ in
                beginOp("start:\(path)")
                if path == "/a.flac" { Thread.sleep(forTimeInterval: 0.03) }
                endOp()
                return true
            },
            stop: {
                beginOp("stop")
                endOp()
            },
            setPaused: { paused in
                beginOp("pause:\(paused)")
                endOp()
            },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { next, _, _, _ in
                beginOp("setNext:\(next ?? "nil")")
                Thread.sleep(forTimeInterval: 0.03)
                endOp()
                return true
            },
            status: { status }
        )
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 10, codec: "FLAC")
        controller.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/a.flac"), info: info, metadata: nil),
            LocalQueueItem(url: URL(fileURLWithPath: "/b.flac"), info: info, metadata: nil),
            LocalQueueItem(url: URL(fileURLWithPath: "/c.flac"), info: info, metadata: nil),
        ]

        controller.startQueueItem(at: 0)
        try await Task.sleep(for: .milliseconds(5))
        controller.stop()
        controller.startQueueItem(at: 1)
        await controller.startTask?.value
        #expect(controller.isPlaying)
        #expect(controller.currentIndex == 1)

        let t0 = CFAbsoluteTimeGetCurrent()
        controller.repeatMode = .one
        controller.syncPreArmedNext()
        let elapsed = CFAbsoluteTimeGetCurrent() - t0
        #expect(elapsed < 0.02)
        await controller.runFileControl {}

        let final = trace.withLock { $0 }
        #expect(!final.sawOverlap)
        #expect(!final.sawMainThread)
        #expect(final.ops.last == "setNext:/b.flac")
        let stopIdx = try #require(final.ops.firstIndex(of: "stop"))
        let startBIdx = try #require(final.ops.firstIndex(of: "start:/b.flac"))
        #expect(stopIdx < startBIdx)
    }

    @Test func bookmarksRefreshRootsReResolvesAfterMountAndDeduplicatesRecords() throws {
        let base = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-bm-\(UUID().uuidString)", isDirectory: true)
        let rootDir = base.appendingPathComponent("MusicRoot", isDirectory: true)
        try FileManager.default.createDirectory(at: rootDir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: base) }

        try withIsolatedDefaults { defaults in
            let initial = LocalLibraryBookmarks(defaults: defaults)
            let added = try #require(initial.addRoot(rootDir))
            #expect(initial.activeURLs[added.id] != nil)
            #expect(initial.roots().count == 1)

            try FileManager.default.removeItem(at: rootDir)
            let cold = LocalLibraryBookmarks(defaults: defaults)
            #expect(cold.activeURLs[added.id] == nil)
            #expect(cold.roots().first?.isReachable == false)

            let controller = LocalLibraryController(bookmarks: cold, store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:")))
            try FileManager.default.createDirectory(at: rootDir, withIntermediateDirectories: true)
            controller.refreshRoots()
            #expect(cold.activeURLs[added.id] != nil)
            #expect(controller.roots.first?.isReachable == true)

            try FileManager.default.removeItem(at: rootDir)
            let dedupTarget = LocalLibraryBookmarks(defaults: defaults)
            #expect(dedupTarget.activeURLs[added.id] == nil)
            let readded = try #require(dedupTarget.addRoot(rootDir))
            #expect(readded.id == added.id)
            #expect(dedupTarget.roots().count == 1)
        }
    }

    @Test func togglePlayPauseCancelsHTTPOutputTaskAndGuardsPausedStart() async throws {
        let suite = "com.quantap.tests.httpTask.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let controller = makeController(defaults: defaults)
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localRenderer)
        controller.session = session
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
                    active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 44_100, currentFrame: 0, totalFrames: 44_100, transitionGen: 1
                )
            }
        )
        controller.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/a.flac"))]
        controller.currentIndex = 0
        controller.setPlaybackActive(playing: true, paused: true, config: nil)

        controller.togglePlayPause()
        let resumeTask = try #require(controller.httpOutputTask)
        #expect(!controller.isPaused)

        controller.togglePlayPause()
        #expect(controller.isPaused)
        #expect(controller.httpOutputTask == nil)
        #expect(resumeTask.isCancelled)
        await resumeTask.value

        await controller.startHTTPOutput(play: true, generation: controller.startGeneration)
        #expect(controller.isPaused)
    }

    @Test func playlistEntriesAssignPositionUniqueIDsForDuplicateTracks() throws {
        try withIsolatedDefaults { defaults in
            let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
            let controller = makeController(defaults: defaults, store: store)
            let playlist = try #require(store.createPlaylist(name: "Dupes"))
            store.addTrack(path: "/music/dup.flac", toPlaylist: playlist.id)
            store.addTrack(path: "/music/other.flac", toPlaylist: playlist.id)
            store.addTrack(path: "/music/dup.flac", toPlaylist: playlist.id)

            controller.selectPlaylist(playlist.id)
            #expect(controller.playlistEntries.count == 3)
            #expect(Set(controller.playlistEntries.map(\.id)).count == 3)
            #expect(controller.playlistEntries[0].id == "0:/music/dup.flac")
            #expect(controller.playlistEntries[2].id == "2:/music/dup.flac")

            let secondDupID = controller.playlistEntries[2].id
            let removeIdx = try #require(controller.playlistEntries.firstIndex(where: { $0.id == secondDupID }))
            #expect(removeIdx == 2)
            controller.removeFromPlaylist(at: removeIdx, playlistID: playlist.id)
            #expect(controller.playlistEntries.map(\.url.path) == ["/music/dup.flac", "/music/other.flac"])
        }
    }

    @Test func playlistWriteFailuresReturnNilAndFalseWhenStoreUnavailable() {
        let badURL = URL(fileURLWithPath: "/dev/null/quantap-unavailable/quantap.sqlite")
        let store = LocalLibraryStore(url: badURL)
        #expect(!store.isReady)
        #expect(store.createPlaylist(name: "Unwritable") == nil)
        #expect(!store.renamePlaylist(id: UUID(), name: "Unwritable"))
        #expect(!store.deletePlaylist(id: UUID()))
        #expect(!store.addTrack(path: "/music/a.flac", toPlaylist: UUID()))
        #expect(!store.removeTrack(at: 0, fromPlaylist: UUID()))
    }
}
