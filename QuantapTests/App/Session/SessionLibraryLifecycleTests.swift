import Foundation
import Observation
@testable import Quantap
import Synchronization
import Testing

@Suite("Session & Library Lifecycle", .serialized)
@MainActor
struct SessionLibraryLifecycleTests {
    private func makeIsolatedController(
        defaults: UserDefaults,
        store: LocalLibraryStore? = nil
    ) -> LocalLibraryController {
        let bookmarks = LocalLibraryBookmarks(defaults: defaults)
        return LocalLibraryController(
            bookmarks: bookmarks,
            store: store ?? LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        )
    }

    @Test func playbackEngineSourceSwitchTeardownAndUpstreamOrdering() async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let controller = session.localLibrary
        controller.persistsQueueState = false

        let events = Mutex<[String]>([])
        controller.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {
                Thread.sleep(forTimeInterval: 0.03)
                events.withLock { $0.append("bridge.stop") }
            },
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
        session.playbackEngine.upstreamSourceSetter = { mode in
            events.withLock { $0.append("upstream:\(mode.rawValue)") }
        }

        // Apple Music deactivate cancels in-flight tasks and clears live state.
        session.playbackEngine.switchSource(to: .appleMusic)
        session.phase = .playing
        session.setIsStreaming(true)
        session.output.setIsStartingStreaming(true)
        let dummyListen = session.output.listenTransitionTask.run { _ in
            try? await Task.sleep(for: .seconds(5))
        }
        let dummyHTTP = session.output.playRemoteHTTPTask.run { _ in
            try? await Task.sleep(for: .seconds(5))
        }
        let dummyBind = Task {
            _ = try? await Task.sleep(for: .seconds(5))
        }
        session.bindTask = dummyBind
        let dummyPipe = Task {
            _ = try? await Task.sleep(for: .seconds(5))
        }
        session.pipeModeTask = dummyPipe

        session.playbackEngine.switchSource(to: .localFiles)
        #expect(dummyListen.isCancelled)
        #expect(dummyHTTP.isCancelled)
        #expect(dummyBind.isCancelled)
        #expect(dummyPipe.isCancelled)
        #expect(!session.output.isStartingStreaming)
        #expect(session.phase == .monitoring)
        #expect(!session.isStreaming)

        // Switching .localFiles -> .appleMusic serializes setUpstreamSource after bridge.stop().
        events.withLock { $0.removeAll() }
        session.playbackEngine.switchSource(to: .appleMusic)
        let stopTask = session.localLibrary.stopTask
        await stopTask?.value
        let upstreamTask = session.teardownBag.task(forKey: "upstreamSourceSwitch")
        await upstreamTask?.value
        let recorded = events.withLock { $0 }
        let stopIdx = try #require(recorded.firstIndex(of: "bridge.stop"))
        let upstreamIdx = try #require(recorded.firstIndex(of: "upstream:\(InputSourceMode.appleMusic.rawValue)"))
        #expect(stopIdx < upstreamIdx)
    }

    @Test func beginSyntheticTestFailureRollsBackLocalFileSource() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let controller = session.localLibrary
        controller.persistsQueueState = false
        let upstreamCalls = Mutex<[InputSourceMode]>([])
        session.playbackEngine.upstreamSourceSetter = { mode in
            upstreamCalls.withLock { $0.append(mode) }
        }
        session.playbackEngine.switchSource(to: .localFiles)
        upstreamCalls.withLock { $0.removeAll() }

        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 24, channels: 2, totalFrames: 44_100, codec: "FLAC")
        let track = LocalQueueItem(url: URL(fileURLWithPath: "/music/rollback.flac"), info: info, metadata: nil)
        controller.queue = [track]
        controller.currentIndex = 0

        session.playbackEngine.beginSyntheticTapHandler = { _, _, _ in false }
        let ok = session.playbackEngine.beginSyntheticTest(left: [0], right: [0], sampleRate: 44_100)
        #expect(!ok)
        #expect(session.playbackEngine.activeSourceKind == .localFiles)
        #expect(controller.nowPlaying.isActive)
        #expect(upstreamCalls.withLock { $0 } == [.localFiles])
        #expect(session.captureModel.status == "Library — \(track.displayTitle)")
    }

    @Test func localLibraryCancelledStartRollsBackAndFlushPersists() async throws {
        let suite = "com.quantap.tests.library.libCancel.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let controller = makeIsolatedController(defaults: defaults, store: store)
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        controller.session = session

        let startedLatch = Mutex(false)
        let ops = Mutex<[String]>([])
        controller.fileBridge = FilePlaybackControlBridge(
            start: { path, _, _, _, _, _, _, _, _, _, _, _ in
                ops.withLock { $0.append("start:\(path)") }
                startedLatch.withLock { $0 = true }
                Thread.sleep(forTimeInterval: 0.04)
                return true
            },
            stop: {
                ops.withLock { $0.append("stop") }
            },
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: false, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 44_100, currentFrame: 0, totalFrames: 44_100, transitionGen: 0
                )
            }
        )
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 24, channels: 2, totalFrames: 44_100, codec: "FLAC")
        controller.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/a.flac"), info: info, metadata: nil)]
        controller.currentIndex = 0
        controller.persistsQueueState = true

        // Start, cancel with stop() while start is in flight, and verify stop cleanup runs.
        controller.startQueueItem(at: 0)
        for _ in 0..<40 where !startedLatch.withLock({ $0 }) {
            try await Task.sleep(for: .milliseconds(2))
        }
        let inFlightStart = controller.startTask
        controller.stop()
        let activeStop = controller.stopTask
        await inFlightStart?.value
        await activeStop?.value

        #expect(controller.stopTask == nil)
        #expect(!controller.isPlaying)
        #expect(ops.withLock { $0.contains("stop") })

        // flushPendingPersistence drains async persistQueue writes synchronously.
        controller.pendingResumeSeconds = 12.5
        controller.persistQueueState()
        controller.flushPendingPersistence()
        let snapshot = store.loadQueueState()
        #expect(snapshot.items.map(\.url.path) == ["/a.flac"])
        #expect(abs(snapshot.resumeSeconds - 12.5) < 0.01)
    }

    @Test func playbackEnginePublishesActiveSourceKindObservation() {
        let session = StreamSession(preview: .idle)
        let changed = Mutex(false)
        withObservationTracking {
            _ = session.playbackEngine.activeSourceKind
        } onChange: {
            changed.withLock { $0 = true }
        }
        session.playbackEngine.switchSource(to: .localFiles)
        #expect(changed.withLock { $0 })
        #expect(session.playbackEngine.activeSourceKind == .localFiles)
    }

    @Test func ssdpCallbacksAreSendableAndThreadSafe() async {
        let advertiser = SSDPAdvertiser()
        let browser = SSDPBrowser()

        let datagramHits = Mutex(0)
        let updateHits = Mutex(0)
        let searchHits = Mutex(0)

        advertiser.onDatagram = { _, _ in
            datagramHits.withLock { $0 += 1 }
        }
        browser.onUpdate = { _ in
            updateHits.withLock { $0 += 1 }
        }
        browser.onSearch = { _ in
            searchHits.withLock { $0 += 1 }
        }

        await withTaskGroup(of: Void.self) { group in
            for i in 0..<20 {
                group.addTask {
                    if i.isMultiple(of: 2) {
                        advertiser.onDatagram = { _, _ in
                            datagramHits.withLock { $0 += 1 }
                        }
                        browser.onUpdate = { _ in
                            updateHits.withLock { $0 += 1 }
                        }
                        browser.onSearch = { _ in
                            searchHits.withLock { $0 += 1 }
                        }
                    } else {
                        advertiser.onDatagram?(Data([1, 2, 3]), "127.0.0.1")
                        browser.onUpdate?([])
                        browser.onSearch?("search")
                    }
                }
            }
        }
        #expect(advertiser.onDatagram != nil)
        #expect(browser.onUpdate != nil)
        #expect(browser.onSearch != nil)
        browser.stop()
        advertiser.stop()
    }

    @Test func reloadListeningDefaultsResetsUnitVolumeBumpAndMute() {
        let wasDouble = quantap_tap_hal_buffer_double_enabled()
        defer { quantap_tap_hal_buffer_double_set(wasDouble) }
        let session = StreamSession(preview: .idle)
        session.volume.unitVolumeDACBumpEnabled = !UnitVolumeDACBump.defaultEnabled
        session.volume.outputMuted = true
        session.reloadListeningDefaultsFromStore()
        #expect(session.volume.unitVolumeDACBumpEnabled == UnitVolumeDACBump.defaultEnabled)
        #expect(!session.volume.outputMuted)
    }

    @Test func audioSourceSingleWriteAndSyntheticRouting() {
        let session = StreamSession(preview: .idle)
        // LocalFiles uses default AudioSource.applyPipeModeChange -> updates dspUserChoseOff.
        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.dspUserChoseOff = false
        session.setUpsamplingEnabled(false, persist: false)
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.dspUserChoseOff)

        // SyntheticTestAudioSource routes through AppleMusicAudioSource instead of LocalFileAudioSource.
        session.playbackEngine.switchSource(to: .appleMusic)
        session.dsp.dspUserChoseOff = false
        let synthetic = session.playbackEngine.syntheticTestSource
        synthetic.applyPipeModeChange(
            dspOn: false,
            reason: "synthetic test off",
            persist: false,
            postControlSettings: false,
            in: session.playbackEngine
        )
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(!session.dsp.dspUserChoseOff)
    }

    @Test func reconfigureActivePlaybackHonorsPauseDuringAsyncHTTPSetup() async throws {
        let suite = "com.quantap.tests.library.reconfPause.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let controller = makeIsolatedController(defaults: defaults)
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        session.lan.setOutputModeState(.localRenderer)
        session.devices.setSelectedMonitorID(42)
        session.dsp.setIsUpsamplingEnabled(false)
        controller.session = session

        let enteredReconf = Mutex(false)
        let releaseReconf = Mutex(false)
        controller.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in
                enteredReconf.withLock { $0 = true }
                let deadline = Date().addingTimeInterval(0.5)
                while !releaseReconf.withLock({ $0 }), Date() < deadline {
                    Thread.sleep(forTimeInterval: 0.002)
                }
                return true
            },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 44_100, currentFrame: 0, totalFrames: 44_100, transitionGen: 0
                )
            }
        )
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 24, channels: 2, totalFrames: 44_100, codec: "FLAC")
        controller.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/reconf.flac"), info: info, metadata: nil)]
        controller.currentIndex = 0
        controller.setPlaybackActive(
            playing: true,
            paused: false,
            config: DownstreamPlaybackConfig(
                outputDevice: 42,
                endpointBits: 24,
                dspOn: false,
                multiplier: 1,
                outputMode: .localDAC,
                usesLocalDAC: true
            )
        )

        // Trigger reconfigure; pause occurs while reconfigure runs so startHTTPOutput must not resume play.
        controller.reconfigureActivePlaybackIfNeeded()
        for _ in 0..<40 where !enteredReconf.withLock({ $0 }) {
            try await Task.sleep(for: .milliseconds(2))
        }
        controller.setPausedState(true)
        releaseReconf.withLock { $0 = true }
        await controller.reconfigureTask?.value
        #expect(controller.isPaused)
        #expect(session.lan.dlnaStatus != .playing)
    }

    @Test func reloadDefaultsDSPOnDefersLocalLibraryGainAndDeviceChangeFlushesAndMusicTapOnSyncs() async throws {
        let control = SessionExecutionControl(manual: true, virtualClock: true)
        control.onMainNudge = nil
        SessionExecutionControl.activeOverride = control
        SessionExecutionControl.activeLoopOverride.withLock { $0 = control.loop }
        let defaults = AppSettingsStore.defaults
        let savedKeys = [
            StreamSession.isUpsamplingEnabledKey,
            StreamSession.localDACEndpointByUIDKey,
            StreamSession.outputVolumeKey,
            StreamSession.outputBalanceKey,
            StreamSession.outputVolumeSafetyPercentKey,
            StreamSession.unitVolumeDACBumpKey,
        ]
        var snapshot: [String: Any] = [:]
        for k in savedKeys {
            if let v = defaults.object(forKey: k) { snapshot[k] = v }
            defaults.removeObject(forKey: k)
        }
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.pipeModeTask?.cancel()
            session.output.armRendererURITask.cancel()
            session.http.stop()
            SessionExecutionControl.activeOverride = nil
            SessionExecutionControl.activeLoopOverride.withLock { $0 = nil }
            quantap_source_to_sink_test_clear_slots()
            for k in savedKeys {
                if let v = snapshot[k] { defaults.set(v, forKey: k) } else { defaults.removeObject(forKey: k) }
            }
        }

        let dev = HALAudioDevice(id: 88, name: "Soft DAC", uid: "soft-dac-88", inputChannels: 0, outputChannels: 2)
        session.lan.setOutputModeState(.localDAC)
        session.lan.setSelectedRenderer(.localDAC)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(88)
        session.devices.dacCaps = RendererCapabilities(
            rates: [44_100, 88_200, 176_400, 352_800],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        session.output.rendererCaps = session.devices.dacCaps
        session.volume.hardwareVolumeAvailable = false
        session.volume.outputVolumeMode = .software
        session.volume.outputVolumeSafetyPercent = 100
        session.volume.outputMuted = false
        session.volume.outputVolume = 0.45
        session.setInputSource(.localFiles)
        session.localLibrary.persistsQueueState = false

        let enteredReconf = Mutex(false)
        let releaseReconf = Mutex(false)
        session.localLibrary.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in
                enteredReconf.withLock { $0 = true }
                let deadline = Date().addingTimeInterval(0.5)
                while !releaseReconf.withLock({ $0 }), Date() < deadline {
                    Thread.sleep(forTimeInterval: 0.002)
                }
                return true
            },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 44_100, currentFrame: 0, totalFrames: 44_100, transitionGen: 0
                )
            }
        )
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 24, channels: 2, totalFrames: 44_100, codec: "FLAC")
        session.localLibrary.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/reload-on.flac"), info: info)]
        session.setUpsamplingEnabled(false, persist: false)
        session.localLibrary.startQueueItem(at: 0)
        await session.localLibrary.startTask?.value
        session.volume.applyOutputVolume(allowClientRestart: false)
        _ = control.loop.pump()
        let lowGain = session.volume.localDACHoldGain
        #expect(lowGain > 0.0 && lowGain < 0.9)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - lowGain) < 1e-5)

        // 1. reloadListeningDefaultsFromStore() turning DSP OFF -> ON must NOT raise DAC gain to 1.0 before reconfigure finishes.
        defaults.set(true, forKey: StreamSession.isUpsamplingEnabledKey)
        session.reloadListeningDefaultsFromStore()
        _ = control.loop.pump()
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.localLibrary.pendingDeferredVolumeSync)
        #expect(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain < 0.95)

        for _ in 0..<40 where !enteredReconf.withLock({ $0 }) {
            try await Task.sleep(for: .milliseconds(2))
        }
        releaseReconf.withLock { $0 = true }
        await session.localLibrary.reconfigureTask?.value
        _ = control.loop.pump()
        #expect(!session.localLibrary.pendingDeferredVolumeSync)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)

        // 2. noteStoppedForDeviceChange() must flush any pending deferred volume sync.
        var staleReq = session.volume.dacVolumeRequest(allowClientRestart: false)
        staleReq.pcmGain = lowGain
        session.volume.postSourceToSinkVolumeRequest(&staleReq)
        _ = control.loop.pump()
        session.localLibrary.pendingDeferredVolumeSync = true
        session.localLibrary.noteStoppedForDeviceChange()
        _ = control.loop.pump()
        #expect(!session.localLibrary.pendingDeferredVolumeSync)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)

        // 3. Apple Music Tap applyPipeModeChange(dspOn: true) must sync DAC to 1.0 even when applyPipeMode short-circuits.
        session.setInputSource(.appleMusic)
        session.dsp.setIsUpsamplingEnabled(false)
        session.volume.outputVolume = 0.45
        let expectedAppleMusicLowGain = session.volume.localDACHoldGain
        session.volume.applyOutputVolume(allowClientRestart: false)
        _ = control.loop.pump()
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - expectedAppleMusicLowGain) < 1e-5)
        session.pipeMode = .mixTimesLReady
        session.playbackEngine.applyPipeModeChange(dspOn: true, reason: "test-short-circuit", persist: false, postControlSettings: false)
        session.pipeModeTask?.cancel()
        _ = control.loop.pump()
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)
    }
}
