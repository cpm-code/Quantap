import Foundation
@testable import Quantap
import Synchronization
import Testing

@Suite("Local Library Cue Playback & ReplayGain", .serialized)
@MainActor
struct LocalLibraryCuePlaybackTests {
    private func makeDefaults() throws -> (UserDefaults, String) {
        let suite = "com.quantap.tests.cueplay.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        return (defaults, suite)
    }

    private func makeTempDir() throws -> URL {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-cueplay-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        if let resolved = dir.withUnsafeFileSystemRepresentation({ realpath($0, nil) }) {
            defer { free(resolved) }
            return URL(fileURLWithPath: String(cString: resolved), isDirectory: true)
        }
        return dir.resolvingSymlinksInPath()
    }

    private func makeMetadata(
        title: String,
        artist: String = "Artist",
        album: String = "Album",
        trackNumber: Int = 1,
        coverData: Data? = nil,
        coverMime: String = "",
        replayGain: ReplayGainTags? = nil
    ) -> LocalAudioTrackMetadata {
        LocalAudioTrackMetadata(
            title: title,
            artist: artist,
            album: album,
            albumArtist: artist,
            year: "2024",
            genre: "Jazz",
            trackNumber: trackNumber,
            trackTotal: 3,
            discNumber: 1,
            coverData: coverData,
            coverMime: coverMime,
            replayGain: replayGain
        )
    }

    private func makePCMInfo(
        sampleRate: Double = 44_100,
        bitsPerSample: Int = 16,
        durationSeconds: Double = 600,
        codec: String = "FLAC"
    ) -> LocalAudioFileInfo {
        LocalAudioFileInfo(
            sampleRate: sampleRate,
            bitsPerSample: bitsPerSample,
            channels: 2,
            totalFrames: UInt64((sampleRate * durationSeconds).rounded(.down)),
            codec: codec
        )
    }

    private func makeSessionWithLocalDAC(deviceID: UInt32 = 42, dopEnabled: Bool = false) -> StreamSession {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        let dev = HALAudioDevice(id: deviceID, name: "Cue DAC", uid: "cue-dac-\(deviceID)", inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(deviceID)
        session.devices.dacCaps = RendererCapabilities(
            rates: [44_100, 88_200, 176_400, 352_800, 705_600],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        session.devices.setDoPEnabledByDACUID(["cue-dac-\(deviceID)": dopEnabled])
        session.setInputSource(.localFiles)
        session.localLibrary.persistsQueueState = false
        return session
    }

    private func makeSynchsafe(_ value: UInt32) -> [UInt8] {
        [
            UInt8((value >> 21) & 0x7F),
            UInt8((value >> 14) & 0x7F),
            UInt8((value >> 7) & 0x7F),
            UInt8(value & 0x7F),
        ]
    }

    private func makeLE16(_ value: UInt16) -> [UInt8] {
        [UInt8(value & 0xFF), UInt8((value >> 8) & 0xFF)]
    }

    private func makeLE32(_ value: UInt32) -> [UInt8] {
        [
            UInt8(value & 0xFF),
            UInt8((value >> 8) & 0xFF),
            UInt8((value >> 16) & 0xFF),
            UInt8((value >> 24) & 0xFF),
        ]
    }

    private func makeReplayGainWAVData(trackGain: String, albumGain: String, trackPeak: String, albumPeak: String) -> Data {
        func txxxFrame(_ key: String, _ value: String) -> [UInt8] {
            var body: [UInt8] = [0x03]
            body.append(contentsOf: key.utf8)
            body.append(0x00)
            body.append(contentsOf: value.utf8)
            var frame = Array("TXXX".utf8)
            frame.append(contentsOf: makeSynchsafe(UInt32(body.count)))
            frame.append(contentsOf: [0x00, 0x00])
            frame.append(contentsOf: body)
            return frame
        }

        var id3Body: [UInt8] = []
        id3Body.append(contentsOf: txxxFrame("REPLAYGAIN_TRACK_GAIN", trackGain))
        id3Body.append(contentsOf: txxxFrame("REPLAYGAIN_ALBUM_GAIN", albumGain))
        id3Body.append(contentsOf: txxxFrame("REPLAYGAIN_TRACK_PEAK", trackPeak))
        id3Body.append(contentsOf: txxxFrame("REPLAYGAIN_ALBUM_PEAK", albumPeak))

        var id3: [UInt8] = Array("ID3".utf8)
        id3.append(contentsOf: [0x04, 0x00, 0x00])
        id3.append(contentsOf: makeSynchsafe(UInt32(id3Body.count)))
        id3.append(contentsOf: id3Body)

        let fmtChunk: [UInt8] = Array("fmt ".utf8)
            + makeLE32(16)
            + makeLE16(1)
            + makeLE16(2)
            + makeLE32(44_100)
            + makeLE32(44_100 * 4)
            + makeLE16(4)
            + makeLE16(16)

        let pcmBytes = [UInt8](repeating: 0, count: 44_100 * 4 / 10)
        let dataChunk = Array("data".utf8) + makeLE32(UInt32(pcmBytes.count)) + pcmBytes
        var id3Chunk = Array("id3 ".utf8) + makeLE32(UInt32(id3.count)) + id3
        if id3.count & 1 == 1 {
            id3Chunk.append(0x00)
        }

        let body = Array("WAVE".utf8) + fmtChunk + dataChunk + id3Chunk
        let riff = Array("RIFF".utf8) + makeLE32(UInt32(body.count)) + body
        return Data(riff)
    }

    private func writeCueFile(in dir: URL, audioFileName: String) throws -> URL {
        let cueURL = dir.appendingPathComponent("album.cue")
        let text = """
        PERFORMER "Sheet Band"
        TITLE "Sheet Record"
        FILE "\(audioFileName)" WAVE
          TRACK 01 AUDIO
            TITLE "Opening"
            PERFORMER "Soloist One"
            INDEX 01 00:00:00
          TRACK 02 AUDIO
            TITLE "Middle"
            INDEX 01 02:00:00
          TRACK 03 AUDIO
            TITLE "Finale"
            INDEX 01 04:00:00
        """
        try text.write(to: cueURL, atomically: true, encoding: .utf8)
        return cueURL
    }

    @Test func scanDirectoryPropagatesReplayGainFromSQLiteCacheAndProbeFallback() async throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let cachedAudioURL = dir.appendingPathComponent("cached.flac")
        try Data("flac".utf8).write(to: cachedAudioURL)
        let cachedCueURL = try writeCueFile(in: dir, audioFileName: "cached.flac")
        let cachedRG = ReplayGainTags(trackGainDb: -8.2, albumGainDb: -7.5, trackPeak: 0.94, albumPeak: 0.96)
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        store.upsertTracks([
            LocalIndexedTrack(
                path: cachedAudioURL.path,
                rootID: UUID(),
                mtime: 10,
                size: 4,
                info: makePCMInfo(durationSeconds: 360),
                metadata: makeMetadata(title: "Raw Title", artist: "Raw Artist", trackNumber: 9, replayGain: cachedRG)
            ),
        ])

        let controller = LocalLibraryController(bookmarks: LocalLibraryBookmarks(defaults: defaults), store: store)
        controller.currentDirectory = dir
        controller.reloadCurrentDirectory()
        await controller.directoryLoadTask?.value
        await controller.probeTask?.value

        #expect(controller.entries.count == 3)
        #expect(controller.entries.allSatisfy { $0.metadata?.replayGain == cachedRG })
        #expect(controller.entries[0].metadata?.title == "Opening")
        #expect(controller.entries[0].metadata?.artist == "Soloist One")
        #expect(controller.entries[0].metadata?.trackNumber == 1)
        #expect(controller.entries[1].metadata?.title == "Middle")
        #expect(controller.entries[1].metadata?.trackNumber == 2)

        try? FileManager.default.removeItem(at: cachedAudioURL)
        try? FileManager.default.removeItem(at: cachedCueURL)

        let probedAudioURL = dir.appendingPathComponent("probed.wav")
        let wavData = makeReplayGainWAVData(trackGain: "-6.25 dB", albumGain: "-5.50 dB", trackPeak: "0.950000", albumPeak: "0.980000")
        try wavData.write(to: probedAudioURL)
        _ = try writeCueFile(in: dir, audioFileName: "probed.wav")

        controller.reloadCurrentDirectory()
        await controller.directoryLoadTask?.value
        await controller.probeTask?.value

        #expect(controller.entries.count == 3)
        let probedRG = try #require(controller.entries[0].metadata?.replayGain)
        #expect(abs((probedRG.trackGainDb ?? 0) - -6.25) < 0.01)
        #expect(abs((probedRG.albumGainDb ?? 0) - -5.50) < 0.01)
        #expect(controller.entries[0].metadata?.title == "Opening")
        #expect(controller.entries[0].metadata?.artist == "Soloist One")
        #expect(controller.entries[0].metadata?.trackNumber == 1)
        #expect(controller.entries[2].metadata?.replayGain == probedRG)
    }

    @Test func makeCueQueueItemsPropagatesReplayGainFromCacheAndProbeFallback() throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let controller = LocalLibraryController(
            bookmarks: LocalLibraryBookmarks(defaults: defaults),
            store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        )

        let cachedAudioURL = dir.appendingPathComponent("cached.wav")
        try Data("wav".utf8).write(to: cachedAudioURL)
        let cachedCueURL = try writeCueFile(in: dir, audioFileName: "cached.wav")
        let cachedRG = ReplayGainTags(trackGainDb: -4.5, albumGainDb: -3.2, trackPeak: 0.9, albumPeak: 0.92)
        controller.storeProbe((makePCMInfo(codec: "WAV"), makeMetadata(title: "Raw", replayGain: cachedRG)), for: cachedAudioURL)

        let cachedItems = controller.makeCueQueueItems(for: cachedCueURL)
        #expect(cachedItems.count == 3)
        #expect(cachedItems.allSatisfy { $0.metadata?.replayGain == cachedRG })
        #expect(cachedItems[0].metadata?.title == "Opening")

        let probedDir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: probedDir) }
        let probedAudioURL = probedDir.appendingPathComponent("probed.wav")
        try makeReplayGainWAVData(trackGain: "-7.00 dB", albumGain: "-6.00 dB", trackPeak: "0.880000", albumPeak: "0.910000")
            .write(to: probedAudioURL)
        let probedCueURL = try writeCueFile(in: probedDir, audioFileName: "probed.wav")

        let probedItems = controller.makeCueQueueItems(for: probedCueURL)
        #expect(probedItems.count == 3)
        let rg = try #require(probedItems[0].metadata?.replayGain)
        #expect(abs((rg.trackGainDb ?? 0) - -7.0) < 0.01)
        #expect(probedItems[1].metadata?.replayGain == rg)
        #expect(probedItems[1].metadata?.title == "Middle")
    }

    @Test func mergeProbedPreservesCueTagsAndBackfillsReplayGainAndCover() {
        let existingCover = Data([1, 2, 3])
        var item = LocalQueueItem(
            url: URL(fileURLWithPath: "/music/set.flac"),
            info: nil,
            metadata: makeMetadata(title: "Cue Track 2", artist: "Cue Soloist", album: "Cue Album", trackNumber: 2),
            cueStartSeconds: 120,
            cueEndSeconds: 240
        )
        let probedRG = ReplayGainTags(trackGainDb: -8.0, albumGainDb: -7.0, trackPeak: 0.99, albumPeak: 1.0)
        item.mergeProbed(
            info: makePCMInfo(durationSeconds: 600),
            metadata: makeMetadata(
                title: "Image Title",
                artist: "Image Artist",
                album: "Image Album",
                trackNumber: 1,
                coverData: existingCover,
                coverMime: "image/png",
                replayGain: probedRG
            )
        )
        #expect(item.info?.durationSeconds == 600)
        #expect(item.metadata?.title == "Cue Track 2")
        #expect(item.metadata?.artist == "Cue Soloist")
        #expect(item.metadata?.album == "Cue Album")
        #expect(item.metadata?.trackNumber == 2)
        #expect(item.metadata?.coverData == existingCover)
        #expect(item.metadata?.coverMime == "image/png")
        #expect(item.metadata?.replayGain == probedRG)

        let replacementRG = ReplayGainTags(trackGainDb: +1.0, albumGainDb: nil, trackPeak: nil, albumPeak: nil)
        item.mergeProbed(
            info: makePCMInfo(durationSeconds: 600),
            metadata: makeMetadata(title: "Other", replayGain: replacementRG)
        )
        #expect(item.metadata?.replayGain == probedRG)
    }

    @Test func sqliteReplayGainJoinsOntoPlaylistEntriesAndLoadedQueueState() throws {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let imagePath = "/music/live.flac"
        let imageURL = URL(fileURLWithPath: imagePath)
        let rg = ReplayGainTags(trackGainDb: -9.1, albumGainDb: -8.0, trackPeak: 0.95, albumPeak: 0.98)
        store.upsertTracks([
            LocalIndexedTrack(
                path: imagePath,
                rootID: UUID(),
                mtime: 42,
                size: 1_000,
                info: makePCMInfo(durationSeconds: 600),
                metadata: makeMetadata(title: "Full Image", artist: "Image Artist", trackNumber: 1, replayGain: rg)
            ),
        ])

        let cueEntry = LocalLibraryEntry(
            id: "cue-1",
            url: imageURL,
            isDirectory: false,
            fileName: "01 - Opening",
            metadata: makeMetadata(title: "Opening", artist: "Cue Artist", album: "Live", trackNumber: 1),
            cueStartSeconds: 0,
            cueEndSeconds: 180
        )
        let playlist = try #require(store.createPlaylist(name: "Cue RG"))
        #expect(store.addTrack(cueEntry, toPlaylist: playlist.id))
        let loadedPlaylist = store.playlistEntries(id: playlist.id)
        #expect(loadedPlaylist.count == 1)
        #expect(loadedPlaylist[0].metadata?.title == "Opening")
        #expect(loadedPlaylist[0].metadata?.artist == "Cue Artist")
        #expect(loadedPlaylist[0].metadata?.trackNumber == 1)
        #expect(loadedPlaylist[0].metadata?.replayGain == rg)

        let cueItem = LocalQueueItem(
            url: imageURL,
            info: nil,
            metadata: makeMetadata(title: "Second", artist: "Cue Artist 2", album: "Live", trackNumber: 2),
            cueStartSeconds: 180,
            cueEndSeconds: 360
        )
        #expect(store.saveQueueState(items: [cueItem], currentIndex: 0, resumeSeconds: 15, shuffleEnabled: false, repeatMode: .off))
        let snapshot = store.loadQueueState()
        #expect(snapshot.items.count == 1)
        #expect(snapshot.items[0].metadata?.title == "Second")
        #expect(snapshot.items[0].metadata?.artist == "Cue Artist 2")
        #expect(snapshot.items[0].metadata?.trackNumber == 2)
        #expect(snapshot.items[0].metadata?.replayGain == rg)
    }

    @Test func contiguousCueAdvanceInheritsReplayGainAndSyncsActiveReplayGainDb() {
        let session = makeSessionWithLocalDAC()
        defer { session.localLibrary.stop() }
        session.setUpsamplingEnabled(true, persist: false)
        session.setReplayGainMode(.track)
        let lib = session.localLibrary
        let url = URL(fileURLWithPath: "/music/set.flac")
        let info = makePCMInfo(durationSeconds: 360)
        let rg = ReplayGainTags(trackGainDb: -8.0, albumGainDb: -8.0, trackPeak: 0.9, albumPeak: 0.9)
        lib.queue = [
            LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T1", trackNumber: 1, replayGain: rg), cueStartSeconds: 0, cueEndSeconds: 120),
            LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T2", trackNumber: 2, replayGain: nil), cueStartSeconds: 120, cueEndSeconds: 240),
            LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T3", trackNumber: 3, replayGain: nil), cueStartSeconds: 240, cueEndSeconds: nil),
        ]
        lib.currentIndex = 0
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 42, endpointBits: 24, dspOn: true, multiplier: 2))
        session.syncReplayGainForActiveTrack()
        #expect(abs((session.dsp.activeReplayGainDb ?? 0) - -8.0) < 0.001)

        let startCalls = Mutex<Int>(0)
        let currentFrame = Mutex<UInt64>(UInt64(120.0 * 44_100))
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in
                startCalls.withLock { $0 += 1 }
                return true
            },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: currentFrame.withLock { $0 },
                    totalFrames: UInt64(360 * 44_100),
                    transitionGen: 0
                )
            }
        )

        lib.pollPlaybackStatus()
        #expect(lib.currentIndex == 1)
        #expect(startCalls.withLock { $0 } == 0)
        #expect(lib.queue[1].metadata?.replayGain == rg)
        #expect(abs((session.dsp.activeReplayGainDb ?? 0) - -8.0) < 0.001)

        currentFrame.withLock { $0 = UInt64(240.0 * 44_100) }
        lib.pollPlaybackStatus()
        #expect(lib.currentIndex == 2)
        #expect(startCalls.withLock { $0 } == 0)
        #expect(lib.queue[2].metadata?.replayGain == rg)
        #expect(abs((session.dsp.activeReplayGainDb ?? 0) - -8.0) < 0.001)
    }

    @Test func cueEndRepeatOneAndFinalRepeatOffAndNonContiguousShuffleAdvance() async {
        let session = makeSessionWithLocalDAC()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary
        let url = URL(fileURLWithPath: "/music/set.flac")
        let info = makePCMInfo(durationSeconds: 360)
        let startFrames = Mutex<[UInt64]>([])
        let stopCount = Mutex<Int>(0)
        let polledFrame = Mutex<UInt64>(UInt64(240.0 * 44_100))

        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, startFrame, _, _, _, _, _ in
                startFrames.withLock { $0.append(startFrame) }
                return true
            },
            stop: {
                stopCount.withLock { $0 += 1 }
            },
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: polledFrame.withLock { $0 },
                    totalFrames: UInt64(360 * 44_100),
                    transitionGen: 0
                )
            }
        )

        let t1 = LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T1", trackNumber: 1), cueStartSeconds: 0, cueEndSeconds: 120)
        let t2 = LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T2", trackNumber: 2), cueStartSeconds: 120, cueEndSeconds: 240)
        let t3 = LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T3", trackNumber: 3), cueStartSeconds: 240, cueEndSeconds: 360)

        lib.queue = [t1, t2, t3]
        lib.currentIndex = 1
        lib.repeatMode = .one
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 42, endpointBits: 24, dspOn: false, multiplier: 1))
        lib.pollPlaybackStatus()
        await lib.startTask?.value
        #expect(startFrames.withLock { $0 } == [UInt64(120 * 44_100)])
        #expect(lib.currentIndex == 1)

        // Reset generation guard before checking Repeat Off final track stop.
        startFrames.withLock { $0.removeAll() }
        lib.queue = [t1, t2, t3]
        lib.currentIndex = 2
        lib.repeatMode = .off
        lib.pendingResumeSeconds = 42
        polledFrame.withLock { $0 = UInt64(360 * 44_100) }
        _ = lib.bumpStartGeneration()
        lib.pollPlaybackStatus()
        await lib.stopTask?.value
        #expect(!lib.isPlaying)
        #expect(lib.pendingResumeSeconds == 0)
        #expect(lib.currentSeconds == 0)
        #expect(stopCount.withLock { $0 } == 1)

        // Non-contiguous shuffle order: T1 (0..120) followed immediately by T3 (240..360).
        lib.queue = [t1, t3]
        lib.currentIndex = 0
        lib.repeatMode = .off
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 42, endpointBits: 24, dspOn: false, multiplier: 1))
        polledFrame.withLock { $0 = UInt64(120 * 44_100) }
        _ = lib.bumpStartGeneration()
        lib.pollPlaybackStatus()
        await lib.startTask?.value
        #expect(lib.currentIndex == 1)
        #expect(startFrames.withLock { $0 } == [UInt64(240 * 44_100)])
    }

    @Test func cuePlayPreviousSeeksToCueStartOrJumpsToPreviousTrack() async {
        let session = makeSessionWithLocalDAC()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary
        let url = URL(fileURLWithPath: "/music/set.flac")
        let info = makePCMInfo(durationSeconds: 360)
        let soughtFrames = Mutex<[UInt64]>([])
        let startedFrames = Mutex<[UInt64]>([])

        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, startFrame, _, _, _, _, _ in
                startedFrames.withLock { $0.append(startFrame) }
                return true
            },
            stop: {},
            setPaused: { _ in },
            seek: { frame in
                soughtFrames.withLock { $0.append(frame) }
                return true
            },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: 0,
                    totalFrames: UInt64(360 * 44_100),
                    transitionGen: 0
                )
            }
        )

        lib.queue = [
            LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T1", trackNumber: 1), cueStartSeconds: 0, cueEndSeconds: 120),
            LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T2", trackNumber: 2), cueStartSeconds: 120, cueEndSeconds: 240),
        ]
        lib.currentIndex = 1
        lib.durationSeconds = 120
        lib.currentSeconds = 5.0
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 42, endpointBits: 24, dspOn: false, multiplier: 1))

        lib.playPrevious()
        await lib.runFileControl {}
        #expect(soughtFrames.withLock { $0 } == [UInt64(120 * 44_100)])
        #expect(lib.currentSeconds == 0)
        #expect(startedFrames.withLock { $0 }.isEmpty)

        lib.currentSeconds = 2.0
        lib.playPrevious()
        await lib.startTask?.value
        #expect(lib.currentIndex == 0)
        #expect(startedFrames.withLock { $0 } == [0])
    }

    @Test func transitionGenEarlyReturnPreventsCueEndTrackSkipOnRepeatAll() {
        let session = makeSessionWithLocalDAC()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary
        let url = URL(fileURLWithPath: "/music/set.flac")
        let info = makePCMInfo(durationSeconds: 360)

        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: UInt64(360 * 44_100),
                    totalFrames: UInt64(360 * 44_100),
                    transitionGen: 7
                )
            }
        )

        lib.queue = [
            LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T1", trackNumber: 1), cueStartSeconds: 0, cueEndSeconds: 120),
            LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T2", trackNumber: 2), cueStartSeconds: 120, cueEndSeconds: 240),
            LocalQueueItem(url: url, info: info, metadata: makeMetadata(title: "T3", trackNumber: 3), cueStartSeconds: 240, cueEndSeconds: 360),
        ]
        lib.currentIndex = 2
        lib.repeatMode = .all
        lib.setLastObservedTransitionGen(6)
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 42, endpointBits: 24, dspOn: false, multiplier: 1))

        lib.pollPlaybackStatus()
        #expect(lib.lastObservedTransitionGen == 7)
        #expect(lib.currentIndex == 0)
        #expect(lib.cueAdvanceTriggeredGen == nil)
    }

    @Test func preArmPathRejectsBoundedCueAndNonZeroCueStart() throws {
        let (defaults, suite) = try makeDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let lib = LocalLibraryController(
            bookmarks: LocalLibraryBookmarks(defaults: defaults),
            store: LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        )

        let bounded = LocalQueueItem(url: URL(fileURLWithPath: "/a.flac"), cueStartSeconds: 0, cueEndSeconds: 120)
        let offsetNext = LocalQueueItem(url: URL(fileURLWithPath: "/a.flac"), cueStartSeconds: 120, cueEndSeconds: 240)
        let plain = LocalQueueItem(url: URL(fileURLWithPath: "/b.flac"))
        lib.queue = [bounded, offsetNext, plain]

        #expect(lib.preArmPath(forCurrentItem: bounded, nextIndex: 1) == nil)
        #expect(lib.preArmPath(forCurrentItem: plain, nextIndex: 1) == nil)
        #expect(lib.preArmPath(forCurrentItem: plain, nextIndex: 0) == "/a.flac")
    }

    @Test func removingStartingItemDuringProbeAbortsBeforeBridgeStart() async {
        let session = makeSessionWithLocalDAC()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary
        let startedPaths = Mutex<[String]>([])

        lib.fileBridge = FilePlaybackControlBridge(
            start: { path, _, _, _, _, _, _, _, _, _, _, _ in
                startedPaths.withLock { $0.append(path) }
                return true
            },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(active: false, paused: false, formatSwitchPending: false, reachedEOF: false, sampleRate: 0, currentFrame: 0, totalFrames: 0, transitionGen: 0)
            }
        )

        let item = LocalQueueItem(url: URL(fileURLWithPath: "/music/missing-probe.flac"), info: nil)
        lib.queue = [item]
        lib.currentIndex = 0
        lib.startQueueItem(at: 0)
        lib.removeFromQueue(at: 0)
        await lib.startTask?.value
        await lib.stopTask?.value

        #expect(startedPaths.withLock { $0 }.isEmpty)
        #expect(!lib.isPlaying)
        #expect(lib.queue.isEmpty)
    }

    @Test func removingItemDuringBridgeStartStopsCleanlyAndResetsState() async {
        let session = makeSessionWithLocalDAC()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary

        let (enteredStream, enteredCont) = AsyncStream.makeStream(of: Void.self)
        let releaseStart = DispatchSemaphore(value: 0)
        let stopCount = Mutex<Int>(0)

        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in
                enteredCont.yield()
                releaseStart.wait()
                return true
            },
            stop: {
                stopCount.withLock { $0 += 1 }
            },
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(active: true, paused: false, formatSwitchPending: false, reachedEOF: false, sampleRate: 44_100, currentFrame: 0, totalFrames: 44_100 * 60, transitionGen: 1)
            }
        )

        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/a.flac"), info: makePCMInfo())]
        lib.startQueueItem(at: 0)
        var it = enteredStream.makeAsyncIterator()
        await it.next()
        lib.queue.removeAll()
        releaseStart.signal()
        await lib.startTask?.value

        #expect(stopCount.withLock { $0 } == 1)
        #expect(!lib.isPlaying)
        #expect(lib.activeConfig == nil)
        #expect(lib.preArmedNext == nil)
    }

    @Test func removingItemBetweenFailedDoPAndPCMFallbackSkipsFallback() async {
        let session = makeSessionWithLocalDAC(dopEnabled: true)
        defer { session.localLibrary.stop() }
        session.setUpsamplingEnabled(false, persist: false)
        let lib = session.localLibrary

        let (enteredStream, enteredCont) = AsyncStream.makeStream(of: Void.self)
        let releaseDoP = DispatchSemaphore(value: 0)
        let startCalls = Mutex<[Bool]>([])

        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, dopEnabled, _, _, _ in
                startCalls.withLock { $0.append(dopEnabled) }
                enteredCont.yield()
                releaseDoP.wait()
                return false
            },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(active: false, paused: false, formatSwitchPending: false, reachedEOF: false, sampleRate: 0, currentFrame: 0, totalFrames: 0, transitionGen: 0)
            }
        )

        let dsdInfo = LocalAudioFileInfo(sampleRate: 352_800, bitsPerSample: 32, channels: 2, totalFrames: 352_800 * 60, codec: "DSD256")
        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/test.dsf"), info: dsdInfo)]
        lib.startQueueItem(at: 0)
        var it = enteredStream.makeAsyncIterator()
        await it.next()
        lib.queue.removeAll()
        releaseDoP.signal()
        await lib.startTask?.value

        #expect(startCalls.withLock { $0 } == [true])
        #expect(!lib.isPlaying)
    }

    @Test func reorderingQueueDuringBridgeStartReconcilesPreArmedNext() async {
        let session = makeSessionWithLocalDAC()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary

        let (enteredStream, enteredCont) = AsyncStream.makeStream(of: Void.self)
        let releaseStart = DispatchSemaphore(value: 0)
        let setNextPaths = Mutex<[String?]>([])

        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in
                enteredCont.yield()
                releaseStart.wait()
                return true
            },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { path, _, _, _ in
                setNextPaths.withLock { $0.append(path) }
                return true
            },
            status: {
                LocalFilePlaybackStatus(active: true, paused: false, formatSwitchPending: false, reachedEOF: false, sampleRate: 44_100, currentFrame: 0, totalFrames: 44_100 * 60, transitionGen: 1)
            }
        )

        let info = makePCMInfo()
        let itemA = LocalQueueItem(url: URL(fileURLWithPath: "/music/a.flac"), info: info)
        let itemB = LocalQueueItem(url: URL(fileURLWithPath: "/music/b.flac"), info: info)
        let itemC = LocalQueueItem(url: URL(fileURLWithPath: "/music/c.flac"), info: info)
        lib.queue = [itemA, itemB, itemC]
        lib.startQueueItem(at: 0)
        var it = enteredStream.makeAsyncIterator()
        await it.next()
        lib.moveQueueItems(fromOffsets: IndexSet(integer: 2), toOffset: 1)
        releaseStart.signal()
        await lib.startTask?.value
        await lib.runFileControl {}

        #expect(lib.preArmedNext?.path == itemC.url.path)
        #expect(setNextPaths.withLock { $0 }.last == itemC.url.path)
    }
}
