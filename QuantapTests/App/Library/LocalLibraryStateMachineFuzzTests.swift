import AppKit
import Foundation
@testable import Quantap
import Synchronization
import Testing

@Suite("Local Library State Machine Fuzz", .serialized)
@MainActor
struct LocalLibraryStateMachineFuzzTests {
    private struct SplitMix64 {
        private var state: UInt64

        init(seed: UInt64) {
            state = seed
        }

        mutating func next() -> UInt64 {
            state &+= 0x9E37_79B9_7F4A_7C15
            var z = state
            z = (z ^ (z >> 30)) &* 0xBF58_476D_1CE4_E5B9
            z = (z ^ (z >> 27)) &* 0x94D0_49BB_1331_11EB
            return z ^ (z >> 31)
        }

        mutating func nextBool() -> Bool {
            (next() & 1) == 1
        }

        mutating func nextInt(upperBound: Int) -> Int {
            guard upperBound > 1 else { return 0 }
            return Int(next() % UInt64(upperBound))
        }
    }

    private struct MockPlaybackState {
        var active = false
        var paused = false
        var formatSwitchPending = false
        var reachedEOF = false
        var sampleRate: Double = 44_100
        var currentFrame: UInt64 = 0
        var totalFrames: UInt64 = 44_100 * 120
        var transitionGen: UInt64 = 0
        var isDoP = false
        var failNextStart = false
        var failNextReconfigure = false
        var failNextAdvance = false
    }

    private final class MockFileBridge: Sendable {
        let state = Mutex(MockPlaybackState())

        var bridge: FilePlaybackControlBridge {
            FilePlaybackControlBridge(
                start: { [self] _, _, _, _, _, _, startFrame, startPaused, dopEnabled, _, _, _ in
                    state.withLock { st in
                        if st.failNextStart {
                            st.failNextStart = false
                            return false
                        }
                        st.active = true
                        st.paused = startPaused
                        st.formatSwitchPending = false
                        st.reachedEOF = false
                        st.currentFrame = startFrame
                        st.isDoP = dopEnabled
                        st.sampleRate = dopEnabled ? 352_800 : 44_100
                        st.transitionGen &+= 1
                        return true
                    }
                },
                stop: { [self] in
                    state.withLock { st in
                        st.active = false
                        st.paused = false
                        st.formatSwitchPending = false
                        st.reachedEOF = false
                        st.isDoP = false
                    }
                },
                setPaused: { [self] paused in
                    state.withLock { st in
                        if st.active { st.paused = paused }
                    }
                },
                seek: { [self] frame in
                    state.withLock { st in
                        guard st.active else { return false }
                        st.currentFrame = min(frame, st.totalFrames)
                        return true
                    }
                },
                reconfigure: { [self] _, _, _, _, dopEnabled in
                    state.withLock { st in
                        if st.failNextReconfigure {
                            st.failNextReconfigure = false
                            return false
                        }
                        st.isDoP = st.active && dopEnabled
                        return st.active
                    }
                },
                advanceFormatSwitch: { [self] _, _, dopEnabled in
                    state.withLock { st in
                        if st.failNextAdvance {
                            st.failNextAdvance = false
                            st.formatSwitchPending = false
                            st.active = false
                            return false
                        }
                        st.active = true
                        st.formatSwitchPending = false
                        st.reachedEOF = false
                        st.isDoP = dopEnabled
                        st.transitionGen &+= 1
                        return true
                    }
                },
                setNext: { _, _, _, _ in true },
                status: { [self] in
                    state.withLock { st in
                        LocalFilePlaybackStatus(
                            active: st.active,
                            paused: st.paused,
                            formatSwitchPending: st.formatSwitchPending,
                            reachedEOF: st.reachedEOF,
                            sampleRate: st.sampleRate,
                            currentFrame: st.currentFrame,
                            totalFrames: st.totalFrames,
                            transitionGen: st.transitionGen,
                            isDoP: st.isDoP
                        )
                    }
                }
            )
        }
    }

    @MainActor
    private final class MockNowPlayingBackend: NowPlayingBackend {
        func activate(handler _: @escaping @MainActor (NowPlayingRemoteAction) -> Bool) {}
        func deactivate() {}
        func publish(_: NowPlayingSnapshot) {}
        func clear() {}
    }

    private enum FuzzAction: CustomStringConvertible {
        case startQueueItem(Int, Bool)
        case togglePlayPause
        case seek(Double)
        case playNext
        case playPrevious
        case toggleShuffle
        case cycleRepeatMode
        case pollNormal
        case pollUnexpectedStop
        case pollTransitionGenAdvance
        case pollFormatSwitchPending(Bool)
        case pollEOF
        case noteStoppedForDeviceChange
        case resumeAfterDeviceChange
        case reconfigure
        case appendItem(Bool)
        case removeItem(Int)
        case moveItem(Int, Int)
        case clearQueue
        case stop
        case toggleDSPOverride

        var description: String {
            switch self {
            case .startQueueItem(let idx, let paused): "start(\(idx), paused=\(paused))"
            case .togglePlayPause: "togglePlayPause"
            case .seek(let sec): "seek(\(sec))"
            case .playNext: "playNext"
            case .playPrevious: "playPrevious"
            case .toggleShuffle: "toggleShuffle"
            case .cycleRepeatMode: "cycleRepeatMode"
            case .pollNormal: "pollNormal"
            case .pollUnexpectedStop: "pollUnexpectedStop"
            case .pollTransitionGenAdvance: "pollTransitionGenAdvance"
            case .pollFormatSwitchPending(let fail): "pollFormatSwitchPending(fail=\(fail))"
            case .pollEOF: "pollEOF"
            case .noteStoppedForDeviceChange: "noteStoppedForDeviceChange"
            case .resumeAfterDeviceChange: "resumeAfterDeviceChange"
            case .reconfigure: "reconfigure"
            case .appendItem(let isDSD): "append(dsd=\(isDSD))"
            case .removeItem(let idx): "remove(\(idx))"
            case .moveItem(let from, let to): "move(\(from)->\(to))"
            case .clearQueue: "clearQueue"
            case .stop: "stop"
            case .toggleDSPOverride: "toggleDSPOverride"
            }
        }
    }

    private func makeQueueItem(index: Int, isDSD: Bool) -> LocalQueueItem {
        let info = isDSD
            ? LocalAudioFileInfo(sampleRate: 352_800, bitsPerSample: 32, channels: 2, totalFrames: 352_800 * 60, codec: "DSD256")
            : LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 24, channels: 2, totalFrames: 44_100 * 120, codec: "FLAC")
        let metadata = LocalAudioTrackMetadata(
            title: "Track \(index)",
            artist: "Fuzz Artist",
            album: index % 3 == 0 ? "Album B" : "Album A",
            albumArtist: "Fuzz Artist",
            year: "2026",
            genre: "Test",
            trackNumber: index,
            trackTotal: 10,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        let ext = isDSD ? "dsf" : "flac"
        return LocalQueueItem(
            url: URL(fileURLWithPath: "/fuzz/library/track-\(index).\(ext)"),
            info: info,
            metadata: metadata
        )
    }

    private func makeController() -> (StreamSession, LocalLibraryController, MockFileBridge) {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        let dev = HALAudioDevice(id: 91, name: "Fuzz DAC", uid: "fuzz-dac-91", inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(91)
        session.devices.dacCaps = RendererCapabilities(
            rates: [44_100, 88_200, 176_400, 352_800, 705_600],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        session.devices.setDoPEnabledByDACUID(["fuzz-dac-91": true])
        session.setUpsamplingEnabled(false, persist: false)
        session.setInputSource(.localFiles)

        let lib = session.localLibrary
        lib.persistsQueueState = false
        lib.runsStoreOpsSynchronously = true
        let mock = MockFileBridge()
        lib.fileBridge = mock.bridge
        let initialItems = (0..<4).map { makeQueueItem(index: $0, isDSD: $0 % 2 == 1) }
        lib.queue = initialItems
        lib.currentIndex = 0
        return (session, lib, mock)
    }

    private func nextAction(rng: inout SplitMix64, queueCount: Int) -> FuzzAction {
        let safeCount = max(queueCount, 1)
        switch rng.nextInt(upperBound: 21) {
        case 0: return .startQueueItem(rng.nextInt(upperBound: safeCount), rng.nextBool())
        case 1: return .togglePlayPause
        case 2:
            let choices: [Double] = [-5.0, 0.0, 1.5, 4.0, 30.0, 999.0]
            return .seek(choices[rng.nextInt(upperBound: choices.count)])
        case 3: return .playNext
        case 4: return .playPrevious
        case 5: return .toggleShuffle
        case 6: return .cycleRepeatMode
        case 7: return .pollNormal
        case 8: return .pollUnexpectedStop
        case 9: return .pollTransitionGenAdvance
        case 10: return .pollFormatSwitchPending(rng.nextBool())
        case 11: return .pollEOF
        case 12: return .noteStoppedForDeviceChange
        case 13: return .resumeAfterDeviceChange
        case 14: return .reconfigure
        case 15: return .appendItem(rng.nextBool())
        case 16: return .removeItem(rng.nextInt(upperBound: safeCount))
        case 17: return .moveItem(rng.nextInt(upperBound: safeCount), rng.nextInt(upperBound: safeCount + 1))
        case 18: return .clearQueue
        case 19: return .stop
        default: return .toggleDSPOverride
        }
    }

    private func assertInvariants(_ lib: LocalLibraryController, context: String) {
        #expect(lib.isPlaying == lib.playbackState.isActive, "\(context): isPlaying diverged from playbackState")
        #expect(lib.isPaused == lib.playbackState.isPaused, "\(context): isPaused diverged from playbackState")
        #expect(!(!lib.isPlaying && lib.isPaused), "\(context): illegal !isPlaying && isPaused state")

        #expect(
            !(lib.wasPlayingBeforeDeviceChange && lib.wasPlayingBeforeUnexpectedStop),
            "\(context): simultaneous deviceChange and unexpectedStop recovery"
        )
        if lib.wasPausedBeforeDeviceChange {
            #expect(lib.wasPlayingBeforeDeviceChange, "\(context): wasPausedBeforeDeviceChange without wasPlaying")
        }
        if lib.wasPausedBeforeUnexpectedStop {
            #expect(lib.wasPlayingBeforeUnexpectedStop, "\(context): wasPausedBeforeUnexpectedStop without wasPlaying")
        }
        if lib.isDoPActive {
            #expect(lib.playbackState != .stopped, "\(context): isDoPActive while stopped")
        }
        if let idx = lib.currentIndex {
            #expect(lib.queue.indices.contains(idx), "\(context): currentIndex \(idx) out of range 0..<\(lib.queue.count)")
        }
        if lib.queue.isEmpty {
            #expect(lib.currentIndex == nil, "\(context): non-nil currentIndex on empty queue")
            #expect(lib.playbackState == .stopped, "\(context): non-stopped state on empty queue")
        }
        #expect(lib.currentSeconds.isFinite && lib.currentSeconds >= 0, "\(context): invalid currentSeconds \(lib.currentSeconds)")
        #expect(
            lib.pendingResumeSeconds.isFinite && lib.pendingResumeSeconds >= 0,
            "\(context): invalid pendingResumeSeconds \(lib.pendingResumeSeconds)"
        )
        if !lib.shuffleEnabled {
            #expect(lib.unshuffledQueue.isEmpty, "\(context): unshuffledQueue not empty while shuffle off")
        } else {
            #expect(
                Set(lib.unshuffledQueue.map(\.id)) == Set(lib.queue.map(\.id)),
                "\(context): shuffle backup IDs drifted from queue IDs"
            )
        }
    }

    private func awaitPendingTasks(_ lib: LocalLibraryController) async {
        await lib.startTask?.value
        await lib.reconfigureTask?.value
        await lib.formatSwitchTask?.value
        await lib.stopTask?.value
    }

    @Test func playbackAndRecoveryStateEnumsRejectInvalidTransitions() {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        let backend = MockNowPlayingBackend()
        let nowPlaying = LocalLibraryNowPlayingController(backend: backend)
        let lib = LocalLibraryController(store: store, nowPlaying: nowPlaying)
        lib.persistsQueueState = false

        #expect(lib.playbackState == .stopped)
        #expect(lib.recoveryState == .none)
        lib.setPausedState(true)
        #expect(lib.playbackState == .stopped)
        #expect(!lib.isPaused)

        lib.setPlaybackActive(playing: true, paused: false, config: nil)
        #expect(lib.playbackState == .playing)
        lib.setPausedState(true)
        #expect(lib.playbackState == .paused)
        lib.recordUnexpectedStop()
        #expect(lib.recoveryState == .unexpectedStop(.paused))
        #expect(lib.wasPlayingBeforeUnexpectedStop)
        #expect(lib.wasPausedBeforeUnexpectedStop)

        lib.setPlaybackActive(playing: false, paused: false, config: nil)
        lib.noteStoppedForDeviceChange()
        #expect(lib.recoveryState == .deviceChange(.paused))
        #expect(lib.wasPlayingBeforeDeviceChange)
        #expect(lib.wasPausedBeforeDeviceChange)
        #expect(!lib.wasPlayingBeforeUnexpectedStop)

        lib.clearRecoveryState()
        #expect(lib.recoveryState == .none)
    }

    @Test func removingLastPlayingItemUpdatesCurrentIndexSynchronously() async {
        let (_, lib, _) = makeController()
        lib.queue = [makeQueueItem(index: 0, isDSD: false), makeQueueItem(index: 1, isDSD: false)]
        lib.currentIndex = 1
        lib.currentSeconds = 12
        lib.setPlaybackActive(playing: true, paused: false, config: nil)

        lib.removeFromQueue(at: 1)
        #expect(lib.queue.count == 1)
        #expect(lib.currentIndex == 0)
        #expect(lib.currentSeconds == 0)
        await awaitPendingTasks(lib)
        lib.stop()
        await awaitPendingTasks(lib)
    }

    @Test func randomizedLibraryTransitionsPreserveInvariants() async {
        let seeds: [UInt64] = [0xA101, 0xB202, 0xC303, 0xD404, 0xE505, 0xF606, 0x1707, 0x2808]
        for seed in seeds {
            let (session, lib, mock) = makeController()
            var rng = SplitMix64(seed: seed)
            var nextItemIndex = 100

            for step in 0..<150 {
                let action = nextAction(rng: &rng, queueCount: lib.queue.count)
                let shouldAwait = rng.nextBool()
                switch action {
                case .startQueueItem(let idx, let paused):
                    if lib.queue.indices.contains(idx) {
                        lib.startQueueItem(at: idx, resumeSeconds: 0, startPaused: paused)
                    }
                case .togglePlayPause:
                    lib.togglePlayPause()
                case .seek(let sec):
                    lib.seek(toSeconds: sec)
                case .playNext:
                    lib.playNext()
                case .playPrevious:
                    lib.playPrevious()
                case .toggleShuffle:
                    lib.toggleShuffle()
                case .cycleRepeatMode:
                    lib.cycleRepeatMode()
                case .pollNormal:
                    mock.state.withLock { st in
                        if st.active {
                            st.currentFrame = min(st.currentFrame + 44_100, st.totalFrames)
                        }
                    }
                    lib.pollPlaybackStatus()
                case .pollUnexpectedStop:
                    mock.state.withLock { $0.active = false }
                    lib.pollPlaybackStatus()
                case .pollTransitionGenAdvance:
                    mock.state.withLock { st in
                        if st.active { st.transitionGen &+= 1 }
                    }
                    lib.pollPlaybackStatus()
                case .pollFormatSwitchPending(let fail):
                    mock.state.withLock { st in
                        if st.active {
                            st.formatSwitchPending = true
                            st.failNextAdvance = fail
                        }
                    }
                    lib.pollPlaybackStatus()
                case .pollEOF:
                    mock.state.withLock { st in
                        if st.active {
                            st.reachedEOF = true
                            st.formatSwitchPending = false
                        }
                    }
                    lib.pollPlaybackStatus()
                case .noteStoppedForDeviceChange:
                    lib.noteStoppedForDeviceChange()
                case .resumeAfterDeviceChange:
                    lib.resumeAfterDeviceChange()
                case .reconfigure:
                    lib.reconfigureActivePlaybackIfNeeded()
                case .appendItem(let isDSD):
                    let item = makeQueueItem(index: nextItemIndex, isDSD: isDSD)
                    nextItemIndex += 1
                    if lib.queue.count < 12 {
                        lib.queue.append(item)
                        if lib.shuffleEnabled {
                            lib.unshuffledQueue.append(item)
                        }
                        lib.syncPreArmedNext()
                    }
                case .removeItem(let idx):
                    if lib.queue.indices.contains(idx) {
                        lib.removeFromQueue(at: idx)
                    }
                case .moveItem(let from, let to):
                    if lib.queue.indices.contains(from), to <= lib.queue.count {
                        lib.moveQueueItems(fromOffsets: IndexSet(integer: from), toOffset: to)
                    }
                case .clearQueue:
                    lib.clearQueue()
                case .stop:
                    lib.stop()
                case .toggleDSPOverride:
                    session.setUpsamplingEnabled(!session.dsp.isUpsamplingEnabled, persist: false)
                }
                if shouldAwait {
                    await awaitPendingTasks(lib)
                }
                assertInvariants(lib, context: "seed=\(seed) step=\(step) action=\(action)")
            }

            lib.stop()
            await awaitPendingTasks(lib)
            assertInvariants(lib, context: "seed=\(seed) teardown")
            if SessionExecutionControl.shared.isManual {
                _ = SessionExecutionControl.sharedLoop.pump()
                SessionExecutionControl.shared.drainCompletions()
            }
        }
    }
}
