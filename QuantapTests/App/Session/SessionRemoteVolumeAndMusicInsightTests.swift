import Foundation
@testable import Quantap
import Synchronization
import Testing

private actor AsyncGate {
    private var waiters: [CheckedContinuation<Void, Never>] = []
    private var enteredWaiters: [CheckedContinuation<Void, Never>] = []
    private var didEnter = false
    private var isOpen = false

    func arriveAndWait() async {
        didEnter = true
        for waiter in enteredWaiters {
            waiter.resume()
        }
        enteredWaiters.removeAll()
        if isOpen { return }
        await withCheckedContinuation { cont in
            waiters.append(cont)
        }
    }

    func waitUntilEntered() async {
        if didEnter { return }
        await withCheckedContinuation { cont in
            enteredWaiters.append(cont)
        }
    }

    func open() {
        isOpen = true
        for waiter in waiters {
            waiter.resume()
        }
        waiters.removeAll()
    }
}

@Suite("Session Remote Volume & Music Insight", .serialized)
@MainActor
struct SessionRemoteVolumeAndMusicInsightTests {
    private nonisolated static let sampleSongBody = Data(#"""
    {"results":[{"artistName":"Pink Floyd","trackName":"Time","collectionName":"The Dark Side of the Moon","collectionId":1065973699,"trackId":1065973700}]}
    """#.utf8)

    private nonisolated static let samplePageBody = Data(#"""
    {"audioBadges":{"lossless":true,"hiResLossless":true}}
    """#.utf8)

    @Test func panicMuteRemoteRendererClearsPendingVolume() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.volume.remoteVolumeWriteTask.cancel()
            session.volume.remoteVolumeReadTask.cancel()
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let locationURL = try #require(URL(string: "http://127.0.0.1:1/desc.xml"))
        let controlURL = try #require(URL(string: "http://127.0.0.1:1/avt"))
        let renderingControlURL = try #require(URL(string: "http://127.0.0.1:1/rc"))
        let renderer = DLNARenderer(
            name: "Stub Renderer",
            location: locationURL,
            controlURL: controlURL,
            connectionManagerURL: nil,
            renderingControlURL: renderingControlURL,
            kind: .remoteRenderer
        )
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.renderers = [renderer]
        session.lan.setSelectedRenderer(renderer)
        session.volume.remoteRendererVolumeLoaded = true

        session.volume.setRemoteRendererVolume(75)
        #expect(session.volume.desiredRemoteVolume.percent == 75)

        session.volume.panicMuteRemoteRenderer()
        #expect(session.volume.remoteRendererMuted)
        #expect(session.volume.desiredRemoteVolume.muted == true)
        #expect(session.volume.desiredRemoteVolume.percent == nil)
        session.volume.remoteVolumeWriteTask.cancel()
    }

    @Test func handleTrackOpenFailureStopsAndClearsState() async {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let controller = session.localLibrary
        controller.persistsQueueState = false

        let stopCount = Mutex(0)
        controller.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: { stopCount.withLock { $0 += 1 } },
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: false, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 44_100, currentFrame: 0, totalFrames: 0, transitionGen: 0
                )
            }
        )
        session.playbackEngine.switchSource(to: .localFiles)
        session.setIsStreaming(true)
        controller.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/bad.flac"))]
        controller.currentIndex = 0
        controller.preArmedNext = LocalLibraryController.PreArmedNext(path: "/music/next.flac", dopEnabled: false)
        controller.setPlaybackActive(
            playing: true,
            paused: false,
            config: DownstreamPlaybackConfig(
                outputDevice: 1,
                endpointBits: 24,
                dspOn: false,
                multiplier: 1
            )
        )

        controller.handleTrackOpenFailure(at: 0, fileName: "bad.flac", reason: "open-failed")
        await controller.stopTask?.value

        #expect(stopCount.withLock { $0 } == 1)
        #expect(controller.activeConfig == nil)
        #expect(controller.preArmedNext == nil)
        #expect(!controller.isPlaying)
        #expect(!controller.isPaused)
        #expect(!session.isStreaming)
        #expect(controller.lastError == "Unable to play bad.flac")
        #expect(session.captureModel.status == "Unable to play bad.flac")
    }

    @Test func musicInsightFeedbackConcurrentMutatePreservesAllUpdates() async throws {
        let saved = AppSettingsStore.defaults.data(forKey: MusicInsightFeedback.defaultsKey)
        MusicInsightFeedback.reset()
        defer {
            if let saved {
                AppSettingsStore.defaults.set(saved, forKey: MusicInsightFeedback.defaultsKey)
                _ = MusicInsightFeedback.load()
            } else {
                MusicInsightFeedback.reset()
            }
        }
        let query = try #require(MusicInsightQuery.request(
            artist: "Pink Floyd",
            title: "Time",
            cardLine: "",
            album: "The Dark Side of the Moon"
        ))
        let count = 24
        await withTaskGroup(of: Void.self) { group in
            for i in 0..<count {
                group.addTask {
                    MusicInsightFeedback.markWrong(
                        query: query,
                        source: "src-\(i)",
                        itemID: "item-\(i)",
                        kind: .image
                    )
                }
            }
        }
        let filter = MusicInsightFeedback.visibilityFilter(query: query)
        for i in 0..<count {
            #expect(filter.hiddenItems.contains("item-\(i)"))
            #expect(filter.suppressedSources.contains("src-\(i)"))
        }
    }

    @Test func catalogCoordinatorIgnoresStaleResultsAfterReset() async throws {
        let coordinator = MusicCatalogCoordinator()
        let query = try #require(MusicInsightQuery.request(
            artist: "Pink Floyd",
            title: "Time",
            cardLine: "",
            album: "The Dark Side of the Moon"
        ))
        let songGate = AsyncGate()
        let songCalls = Mutex(0)
        let songTask = Task {
            await coordinator.resolveSong(query: query, country: "US") { _ in
                let call = songCalls.withLock { n -> Int in
                    n += 1
                    return n
                }
                if call == 1 {
                    await songGate.arriveAndWait()
                }
                return MusicInsightHTTP(status: 200, body: Self.sampleSongBody)
            }
        }
        await songGate.waitUntilEntered()
        await coordinator.reset()
        await songGate.open()
        _ = await songTask.value

        _ = await coordinator.resolveSong(query: query, country: "US") { _ in
            songCalls.withLock { $0 += 1 }
            return MusicInsightHTTP(status: 200, body: Self.sampleSongBody)
        }
        #expect(songCalls.withLock { $0 } == 2)

        let pageGate = AsyncGate()
        let pageCalls = Mutex(0)
        let pageTask = Task {
            await coordinator.resolveAlbumPage(collectionID: 1_065_973_699, country: "US", userAgent: "Test") { _ in
                let call = pageCalls.withLock { n -> Int in
                    n += 1
                    return n
                }
                if call == 1 {
                    await pageGate.arriveAndWait()
                }
                return MusicInsightHTTP(status: 200, body: Self.samplePageBody)
            }
        }
        await pageGate.waitUntilEntered()
        await coordinator.reset()
        await pageGate.open()
        _ = await pageTask.value

        _ = await coordinator.resolveAlbumPage(collectionID: 1_065_973_699, country: "US", userAgent: "Test") { _ in
            pageCalls.withLock { $0 += 1 }
            return MusicInsightHTTP(status: 200, body: Self.samplePageBody)
        }
        #expect(pageCalls.withLock { $0 } == 2)
    }

    @Test func albumBadgeLookupStoreIgnoresStaleRememberAfterReset() async throws {
        let store = AlbumBadgeLookupStore()
        let query = try #require(MusicInsightQuery.request(
            artist: "Pink Floyd",
            title: "Time",
            cardLine: "",
            album: "The Dark Side of the Moon"
        ))
        let key = AlbumBadgeLookupStore.queryKey(for: query, country: "US")
        let gate = AsyncGate()
        let staleGen = Mutex<UInt64>(0)
        let workCalls = Mutex(0)

        let task = Task {
            await store.coalesced(key: key) { gen in
                staleGen.withLock { $0 = gen }
                workCalls.withLock { $0 += 1 }
                await gate.arriveAndWait()
                return .hint(.hiResLossless)
            }
        }
        await gate.waitUntilEntered()
        await store.reset()
        await store.remember(
            query: key,
            collectionID: 1_065_973_699,
            country: "US",
            hint: .hiResLossless,
            generation: staleGen.withLock { $0 }
        )
        await gate.open()
        _ = await task.value

        #expect(await store.badge(for: 1_065_973_699, country: "US") == nil)
        _ = await store.coalesced(key: key) { _ in
            workCalls.withLock { $0 += 1 }
            return .hint(.lossless)
        }
        #expect(workCalls.withLock { $0 } == 2)
    }

    @Test func cancelledArmTapDoesNotOverwriteFormatAfterAwait() async {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        session.playbackEngine.switchSource(to: .appleMusic)
        let initial = StreamFormat(sampleRate: 48_000, bitDepth: 24, channels: 2)
        session.format = initial
        session.music.lastMusicFormat = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        session.lastArmAttempt = nil

        session.output.armTap(force: true)
        let armTask = session.transitions.task(for: .armTap)
        armTask?.cancel()
        await armTask?.value

        #expect(session.format == initial)
    }

    @Test func countryNormalizationSharesCaseAndSeparatesStorefronts() async throws {
        #expect(MusicInsightEndpoint.normalizedCountryCode("us") == "US")
        #expect(MusicInsightEndpoint.normalizedCountryCode(" gb ") == "GB")
        #expect(MusicInsightEndpoint.normalizedCountryCode("123") == "US")

        let query = try #require(MusicInsightQuery.request(
            artist: "Pink Floyd",
            title: "Time",
            cardLine: "",
            album: "The Dark Side of the Moon"
        ))
        let coordinator = MusicCatalogCoordinator()
        let songCalls = Mutex(0)
        _ = await coordinator.resolveSong(query: query, country: "us") { _ in
            songCalls.withLock { $0 += 1 }
            return MusicInsightHTTP(status: 200, body: Self.sampleSongBody)
        }
        _ = await coordinator.resolveSong(query: query, country: "US") { _ in
            songCalls.withLock { $0 += 1 }
            return MusicInsightHTTP(status: 200, body: Self.sampleSongBody)
        }
        #expect(songCalls.withLock { $0 } == 1)

        _ = await coordinator.resolveSong(query: query, country: "GB") { _ in
            songCalls.withLock { $0 += 1 }
            return MusicInsightHTTP(status: 200, body: Self.sampleSongBody)
        }
        #expect(songCalls.withLock { $0 } == 2)

        let pageCalls = Mutex(0)
        _ = await coordinator.resolveAlbumPage(collectionID: 1_065_973_699, country: "us", userAgent: "Test") { _ in
            pageCalls.withLock { $0 += 1 }
            return MusicInsightHTTP(status: 200, body: Self.samplePageBody)
        }
        _ = await coordinator.resolveAlbumPage(collectionID: 1_065_973_699, country: "US", userAgent: "Test") { _ in
            pageCalls.withLock { $0 += 1 }
            return MusicInsightHTTP(status: 200, body: Self.samplePageBody)
        }
        #expect(pageCalls.withLock { $0 } == 1)

        _ = await coordinator.resolveAlbumPage(collectionID: 1_065_973_699, country: "GB", userAgent: "Test") { _ in
            pageCalls.withLock { $0 += 1 }
            return MusicInsightHTTP(status: 200, body: Self.samplePageBody)
        }
        #expect(pageCalls.withLock { $0 } == 2)

        let store = AlbumBadgeLookupStore()
        let gen = await store.currentGeneration()
        let usLowerKey = AlbumBadgeLookupStore.queryKey(for: query, country: "us")
        let usUpperKey = AlbumBadgeLookupStore.queryKey(for: query, country: "US")
        let gbKey = AlbumBadgeLookupStore.queryKey(for: query, country: "GB")
        #expect(usLowerKey == usUpperKey)
        #expect(usUpperKey != gbKey)

        await store.remember(query: usLowerKey, collectionID: 1_065_973_699, country: "us", hint: .hiResLossless, generation: gen)
        #expect(await store.badge(for: 1_065_973_699, country: "US") == .hiResLossless)
        #expect(await store.badge(for: 1_065_973_699, country: "GB") == nil)

        #expect(MusicInsightEndpoint.audioDBTrack(query)?.absoluteString.contains("/\(MusicInsightEndpoint.audioDBKey)/searchtrack.php") == true)
        #expect(MusicInsightEndpoint.audioDBArtist(query)?.absoluteString.contains("/\(MusicInsightEndpoint.audioDBKey)/search.php") == true)
        #expect(MusicInsightEndpoint.audioDBAlbum(id: "2115888")?.absoluteString.contains("/\(MusicInsightEndpoint.audioDBKey)/album.php") == true)
        #expect(MusicInsightEndpoint.wikipediaSummary(title: "The Wall", userAgent: "Test")?.url == MusicInsightEndpoint.wikipediaSummaryURL(title: "The Wall"))
    }
}
