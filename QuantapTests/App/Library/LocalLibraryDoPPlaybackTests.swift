import Foundation
@testable import Quantap
import Synchronization
import Testing

@Suite("Local Library DoP Format Switch & Hot-Unplug", .serialized)
@MainActor
struct LocalLibraryDoPPlaybackTests {
    private func makeDoPSession() -> StreamSession {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        let dev = HALAudioDevice(id: 77, name: "DoP DAC", uid: "dop-dac-77", inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(77)
        session.devices.dacCaps = RendererCapabilities(
            rates: [44_100, 88_200, 176_400, 352_800, 705_600],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        session.devices.setDoPEnabledByDACUID(["dop-dac-77": true])
        session.setUpsamplingEnabled(false, persist: false)
        session.setInputSource(.localFiles)
        session.localLibrary.persistsQueueState = false
        return session
    }

    private func pcmInfo(sampleRate: Double = 44_100, codec: String = "FLAC") -> LocalAudioFileInfo {
        LocalAudioFileInfo(sampleRate: sampleRate, bitsPerSample: 24, channels: 2, totalFrames: UInt64(sampleRate * 60), codec: codec)
    }

    private func dsdInfo() -> LocalAudioFileInfo {
        LocalAudioFileInfo(sampleRate: 352_800, bitsPerSample: 32, channels: 2, totalFrames: 352_800 * 60, codec: "DSD256")
    }

    @Test func formatSwitchDoPFailureFallsBackToPCMAndPollIgnoresInactiveDuringSwitch() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary

        let (enteredStream, enteredCont) = AsyncStream.makeStream(of: Void.self)
        let releaseAdvance = DispatchSemaphore(value: 0)
        let startCalls = Mutex<[(path: String, dopEnabled: Bool, startPaused: Bool)]>([])
        let advanceCalls = Mutex<[Bool]>([])
        let nativeActive = Mutex<Bool>(true)

        lib.fileBridge = FilePlaybackControlBridge(
            start: { path, _, _, _, _, _, _, startPaused, dopEnabled, _, _, _ in
                startCalls.withLock { $0.append((path, dopEnabled, startPaused)) }
                nativeActive.withLock { $0 = true }
                return !dopEnabled
            },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, dopEnabled in
                advanceCalls.withLock { $0.append(dopEnabled) }
                enteredCont.yield()
                releaseAdvance.wait()
                nativeActive.withLock { $0 = false }
                return false
            },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: nativeActive.withLock { $0 },
                    paused: false,
                    formatSwitchPending: true,
                    reachedEOF: false,
                    sampleRate: 352_800,
                    currentFrame: 0,
                    totalFrames: 352_800 * 60,
                    transitionGen: 0,
                    isDoP: false
                )
            }
        )

        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.flac"), info: pcmInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.dsf"), info: dsdInfo()),
        ]
        lib.currentIndex = 0
        lib.currentSeconds = 12
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1))

        lib.pollPlaybackStatus()
        var it = enteredStream.makeAsyncIterator()
        await it.next()

        // Native reports inactive while formatSwitchTask is still running; poll must ignore it.
        nativeActive.withLock { $0 = false }
        lib.pollPlaybackStatus()
        #expect(lib.isPlaying)
        #expect(!lib.wasPlayingBeforeUnexpectedStop)

        releaseAdvance.signal()
        await lib.formatSwitchTask?.value

        #expect(advanceCalls.withLock { $0 } == [true])
        let starts = startCalls.withLock { $0 }
        #expect(starts.count == 1)
        #expect(starts[0].path == "/music/b.dsf")
        #expect(starts[0].dopEnabled == false)
        #expect(starts[0].startPaused == false)
        #expect(lib.isPlaying)
        #expect(!lib.isDoPActive)
        #expect(session.isStreaming)
        #expect(lib.currentIndex == 1)
        #expect(lib.currentSeconds == 0)
        #expect(lib.activeConfig?.dopEnabled == false)
    }

    @Test func formatSwitchDoPFallbackPreservesPausedState() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary
        let recordedStartPaused = Mutex<[Bool]>([])

        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, startPaused, dopEnabled, _, _, _ in
                recordedStartPaused.withLock { $0.append(startPaused) }
                return !dopEnabled
            },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in false },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: true,
                    formatSwitchPending: true,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: 0,
                    totalFrames: 44_100 * 60,
                    transitionGen: 0,
                    isDoP: false
                )
            }
        )

        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.flac"), info: pcmInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.dsf"), info: dsdInfo()),
        ]
        lib.currentIndex = 0
        lib.setPlaybackActive(playing: true, paused: true, config: DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1))

        lib.pollPlaybackStatus()
        await lib.formatSwitchTask?.value

        #expect(recordedStartPaused.withLock { $0 } == [true])
        #expect(lib.isPlaying)
        #expect(lib.isPaused)
        #expect(!lib.isDoPActive)
        #expect(lib.currentIndex == 1)
    }

    @Test func formatSwitchDoPDoubleFailureCallsHandleTrackOpenFailure() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary
        let stopCount = Mutex<Int>(0)

        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in false },
            stop: {
                stopCount.withLock { $0 += 1 }
            },
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in false },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: true,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: 0,
                    totalFrames: 44_100 * 60,
                    transitionGen: 0,
                    isDoP: false
                )
            }
        )

        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.flac"), info: pcmInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.dsf"), info: dsdInfo()),
        ]
        lib.currentIndex = 0
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1))

        lib.pollPlaybackStatus()
        await lib.formatSwitchTask?.value
        await lib.stopTask?.value

        #expect(lib.consecutiveSkipFailures >= 1)
        #expect(lib.lastError == "Unable to play b.dsf")
        #expect(stopCount.withLock { $0 } >= 1)
    }

    @Test func formatSwitchDoPFallbackCancellationAfterStartCallsBridgeStop() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary

        let (enteredStream, enteredCont) = AsyncStream.makeStream(of: Void.self)
        let releaseFallback = DispatchSemaphore(value: 0)
        let stopCount = Mutex<Int>(0)

        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in
                enteredCont.yield()
                releaseFallback.wait()
                return true
            },
            stop: {
                stopCount.withLock { $0 += 1 }
            },
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in false },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: true,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: 0,
                    totalFrames: 44_100 * 60,
                    transitionGen: 0,
                    isDoP: false
                )
            }
        )

        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.flac"), info: pcmInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.dsf"), info: dsdInfo()),
        ]
        lib.currentIndex = 0
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1))

        lib.pollPlaybackStatus()
        var it = enteredStream.makeAsyncIterator()
        await it.next()
        lib.formatSwitchTask?.cancel()
        releaseFallback.signal()
        await lib.formatSwitchTask?.value

        #expect(stopCount.withLock { $0 } == 1)
    }

    @Test func hotUnplugPlayingPathResumesAtPendingPositionWithDoP() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary

        struct StartRecord: Equatable, Sendable {
            let startFrame: UInt64
            let startPaused: Bool
            let dopEnabled: Bool
        }
        let started = Mutex<[StartRecord]>([])
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, startFrame, startPaused, dopEnabled, _, _, _ in
                started.withLock { $0.append(StartRecord(startFrame: startFrame, startPaused: startPaused, dopEnabled: dopEnabled)) }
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
                    active: false,
                    paused: false,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 705_600,
                    currentFrame: 0,
                    totalFrames: 705_600 * 60,
                    transitionGen: 0,
                    isDoP: true
                )
            }
        )

        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo())]
        lib.currentIndex = 0
        lib.currentSeconds = 12.0
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: true))

        lib.pollPlaybackStatus()
        #expect(!lib.isPlaying)
        #expect(lib.wasPlayingBeforeUnexpectedStop)
        #expect(!lib.wasPausedBeforeUnexpectedStop)

        lib.noteStoppedForDeviceChange()
        #expect(lib.wasPlayingBeforeDeviceChange)
        #expect(!lib.wasPausedBeforeDeviceChange)
        #expect(abs(lib.pendingResumeSeconds - 12.0) < 0.001)

        lib.resumeAfterDeviceChange()
        await lib.startTask?.value

        #expect(lib.isPlaying)
        #expect(!lib.isPaused)
        #expect(started.withLock { $0 } == [StartRecord(startFrame: UInt64(12 * 705_600), startPaused: false, dopEnabled: true)])
    }

    @Test func hotUnplugPausedPathStaysPausedOnResume() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary

        struct PauseStartRecord: Equatable, Sendable {
            let startPaused: Bool
            let dopEnabled: Bool
        }
        let started = Mutex<[PauseStartRecord]>([])
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, startPaused, dopEnabled, _, _, _ in
                started.withLock { $0.append(PauseStartRecord(startPaused: startPaused, dopEnabled: dopEnabled)) }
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
                    active: false,
                    paused: true,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 705_600,
                    currentFrame: 0,
                    totalFrames: 705_600 * 60,
                    transitionGen: 0,
                    isDoP: true
                )
            }
        )

        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo())]
        lib.currentIndex = 0
        lib.currentSeconds = 8.0
        lib.setPlaybackActive(playing: true, paused: true, config: DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: true))

        lib.pollPlaybackStatus()
        lib.noteStoppedForDeviceChange()
        #expect(lib.wasPlayingBeforeDeviceChange)
        #expect(lib.wasPausedBeforeDeviceChange)

        lib.resumeAfterDeviceChange()
        await lib.startTask?.value

        #expect(lib.isPlaying)
        #expect(lib.isPaused)
        #expect(started.withLock { $0 } == [PauseStartRecord(startPaused: true, dopEnabled: true)])
    }

    @Test func explicitStopPreventsHotUnplugAutoResume() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary
        let startCalls = Mutex<Int>(0)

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
                    active: false,
                    paused: false,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 705_600,
                    currentFrame: 0,
                    totalFrames: 705_600 * 60,
                    transitionGen: 0,
                    isDoP: true
                )
            }
        )

        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo())]
        lib.currentIndex = 0
        lib.currentSeconds = 5.0
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: true))

        lib.pollPlaybackStatus()
        lib.stop()
        await lib.stopTask?.value
        lib.noteStoppedForDeviceChange()
        lib.resumeAfterDeviceChange()
        await lib.startTask?.value

        #expect(!lib.isPlaying)
        #expect(!lib.wasPlayingBeforeDeviceChange)
        #expect(startCalls.withLock { $0 } == 0)
    }

    @Test func pollIgnoresInactiveTransitionAndFormatSwitchWhileStartTaskIsInFlight() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary

        let (enteredStream, enteredCont) = AsyncStream.makeStream(of: Void.self)
        let releaseStart = DispatchSemaphore(value: 0)
        let advanceCalls = Mutex<Int>(0)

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
            advanceFormatSwitch: { _, _, _ in
                advanceCalls.withLock { $0 += 1 }
                return true
            },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: false,
                    paused: false,
                    formatSwitchPending: true,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: 0,
                    totalFrames: 44_100 * 60,
                    transitionGen: 99,
                    isDoP: false
                )
            }
        )

        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.flac"), info: pcmInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.flac"), info: pcmInfo()),
        ]
        lib.currentIndex = 0
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1))

        lib.startQueueItem(at: 0)
        var it = enteredStream.makeAsyncIterator()
        await it.next()

        lib.pollPlaybackStatus()
        #expect(lib.isPlaying)
        #expect(!lib.wasPlayingBeforeUnexpectedStop)
        #expect(lib.lastObservedTransitionGen == 0)
        #expect(lib.formatSwitchTask == nil)
        #expect(advanceCalls.withLock { $0 } == 0)

        releaseStart.signal()
        await lib.startTask?.value
    }

    @Test func queueMutationRemovingFormatSwitchTargetAfterNativeSwitchCallsStop() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary

        let (enteredStream, enteredCont) = AsyncStream.makeStream(of: Void.self)
        let releaseAdvance = DispatchSemaphore(value: 0)
        let stopCount = Mutex<Int>(0)

        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: { stopCount.withLock { $0 += 1 } },
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in
                enteredCont.yield()
                releaseAdvance.wait()
                return true
            },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: true,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: 0,
                    totalFrames: 44_100 * 60,
                    transitionGen: 0,
                    isDoP: false
                )
            }
        )

        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.flac"), info: pcmInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.flac"), info: pcmInfo(sampleRate: 96_000)),
        ]
        lib.currentIndex = 0
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1))

        lib.pollPlaybackStatus()
        var it = enteredStream.makeAsyncIterator()
        await it.next()

        // Remove the target item while native advanceFormatSwitch is in flight.
        lib.queue.remove(at: 1)
        releaseAdvance.signal()
        await lib.formatSwitchTask?.value

        #expect(stopCount.withLock { $0 } == 1)
        #expect(!lib.isPlaying)
        #expect(lib.activeConfig == nil)
    }

    @Test func reconfigureDoesNotRetryDoPAfterFallbackAndSerializesBehindFormatSwitch() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary

        let startCalls = Mutex<[Bool]>([])
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, dopEnabled, _, _, _ in
                startCalls.withLock { $0.append(dopEnabled) }
                return !dopEnabled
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
                    sampleRate: 352_800,
                    currentFrame: 0,
                    totalFrames: 352_800 * 60,
                    transitionGen: 0,
                    isDoP: false
                )
            }
        )

        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo())]
        lib.currentIndex = 0
        lib.startQueueItem(at: 0)
        await lib.startTask?.value

        #expect(startCalls.withLock { $0 } == [true, false])
        #expect(lib.dopFallbackGeneration == lib.startGeneration)

        lib.reconfigureActivePlaybackIfNeeded()
        await lib.reconfigureTask?.value
        await lib.startTask?.value
        #expect(startCalls.withLock { $0 } == [true, false])

        // Verify reconfigure waits for an in-flight formatSwitchTask and re-evaluates on new index.
        let (enteredStream, enteredCont) = AsyncStream.makeStream(of: Void.self)
        let releaseAdvance = DispatchSemaphore(value: 0)
        let eventOrder = Mutex<[String]>([])
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in
                eventOrder.withLock { $0.append("reconfigure") }
                return true
            },
            advanceFormatSwitch: { _, _, _ in
                enteredCont.yield()
                releaseAdvance.wait()
                eventOrder.withLock { $0.append("formatSwitch") }
                return true
            },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: true,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: 0,
                    totalFrames: 44_100 * 60,
                    transitionGen: 0,
                    isDoP: false
                )
            }
        )
        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.flac"), info: pcmInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.flac"), info: pcmInfo(sampleRate: 96_000)),
        ]
        lib.currentIndex = 0
        lib.dopFallbackGeneration = nil
        lib.setPlaybackActive(playing: true, paused: false, config: DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: false))

        lib.pollPlaybackStatus()
        var it = enteredStream.makeAsyncIterator()
        await it.next()

        session.setUpsamplingEnabled(true, persist: false)
        lib.reconfigureActivePlaybackIfNeeded()
        releaseAdvance.signal()
        await lib.formatSwitchTask?.value
        await lib.reconfigureTask?.value

        let events = eventOrder.withLock { $0 }
        #expect(events.first == "formatSwitch")
        #expect(lib.currentIndex == 1)
    }

    @Test func togglePlayPauseAndStartQueueItemSwitchInputSourceToLocalFiles() async {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        let lib = session.localLibrary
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
                    currentFrame: 0,
                    totalFrames: 44_100 * 60,
                    transitionGen: 0,
                    isDoP: false
                )
            }
        )

        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/a.flac"), info: pcmInfo())]
        lib.currentIndex = 0
        session.setInputSource(.appleMusic)
        #expect(session.inputSource == .appleMusic)

        lib.togglePlayPause()
        await lib.startTask?.value
        #expect(session.inputSource == .localFiles)

        lib.stop()
        await lib.stopTask?.value
        session.setInputSource(.appleMusic)
        lib.startQueueItem(at: 0)
        await lib.startTask?.value
        #expect(session.inputSource == .localFiles)
    }

    @Test func dsdPCMConfigPersistencePropagationAndLiveRestart() async {
        #expect([DSDPCMLowPass.clamped(999), .clamped(30_000), .clamped(50_000), .clamped(70_000)] == [.auto, .khz30, .khz50, .khz70])
        #expect([DSDPCMGain.clamped(-3), .clamped(3), .clamped(6)] == [.db0, .db3, .db6])
        #expect(DSDPCMLowPass.auto.displayLabel == "Auto (32 / 45 kHz)" && DSDPCMLowPass.khz50.shortLabel == "50 kHz" && DSDPCMGain.db3.shortLabel == "+3 dB")

        let defaults = AppSettingsStore.defaults
        let savedLP = defaults.object(forKey: StreamSession.dsdPCMLowPassKey)
        let savedGain = defaults.object(forKey: StreamSession.dsdPCMGainKey)
        defer {
            if let savedLP { defaults.set(savedLP, forKey: StreamSession.dsdPCMLowPassKey) } else { defaults.removeObject(forKey: StreamSession.dsdPCMLowPassKey) }
            if let savedGain { defaults.set(savedGain, forKey: StreamSession.dsdPCMGainKey) } else { defaults.removeObject(forKey: StreamSession.dsdPCMGainKey) }
        }

        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        session.devices.setDoPEnabledByDACUID(["dop-dac-77": false])
        let lib = session.localLibrary
        let starts = Mutex<[(lowPassHz: Int32, gainDb: Int32, dop: Bool)]>([])
        let reconfigureCount = Mutex<Int>(0)
        let setNextCalls = Mutex<[(path: String?, lowPassHz: Int32, gainDb: Int32)]>([])
        let statusIsDoP = Mutex<Bool>(false)
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, dopEnabled, _, lp, gain in
                starts.withLock { $0.append((lp, gain, dopEnabled)) }
                statusIsDoP.withLock { $0 = dopEnabled }
                return true
            },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in reconfigureCount.withLock { $0 += 1 }; return true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { path, _, lp, gain in
                setNextCalls.withLock { $0.append((path, lp, gain)) }
                return true
            },
            status: {
                LocalFilePlaybackStatus(
                    active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 352_800, currentFrame: 0, totalFrames: 352_800 * 60,
                    transitionGen: 0, isDoP: statusIsDoP.withLock { $0 }
                )
            }
        )

        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.flac"), info: pcmInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/c.dsf"), info: dsdInfo()),
        ]
        lib.startQueueItem(at: 0)
        await lib.startTask?.value
        #expect(starts.withLock { $0.count } == 1)
        #expect(starts.withLock { $0.first?.lowPassHz } == 0)
        #expect(starts.withLock { $0.first?.gainDb } == 0)
        #expect(starts.withLock { $0.first?.dop } == false)

        session.setDSDPCMLowPass(.khz30)
        await lib.startTask?.value
        #expect(defaults.integer(forKey: StreamSession.dsdPCMLowPassKey) == 30_000)
        session.setDSDPCMGain(.db6)
        await lib.startTask?.value
        #expect(defaults.integer(forKey: StreamSession.dsdPCMGainKey) == 6)
        #expect(starts.withLock { $0.count } == 3)
        #expect(starts.withLock { $0.last?.lowPassHz } == 30_000)
        #expect(starts.withLock { $0.last?.gainDb } == 6)

        let restored = makeDoPSession()
        restored.restoreDSP()
        #expect(restored.dsp.dsdPCMLowPass == .khz30)
        #expect(restored.dsp.dsdPCMGain == .db6)
        restored.localLibrary.stop()

        // Active DoP track (next=PCM): must NOT restart, reconfigure, or needlessly re-arm PCM next.
        session.devices.setDoPEnabledByDACUID(["dop-dac-77": true])
        lib.startQueueItem(at: 0)
        await lib.startTask?.value
        let countAfterDoPStart = starts.withLock { $0.count }
        reconfigureCount.withLock { $0 = 0 }
        setNextCalls.withLock { $0.removeAll() }
        session.setDSDPCMLowPass(.khz70)
        await lib.runFileControl {}
        #expect(starts.withLock { $0.count } == countAfterDoPStart)
        #expect(reconfigureCount.withLock { $0 } == 0)
        #expect(setNextCalls.withLock { $0.isEmpty })

        // Active PCM track (next=DSD-decimated): must NOT restart/reconfigure, DOES update config & re-arm DSD next.
        session.devices.setDoPEnabledByDACUID(["dop-dac-77": false])
        lib.startQueueItem(at: 1)
        await lib.startTask?.value
        let countAfterPCMStart = starts.withLock { $0.count }
        reconfigureCount.withLock { $0 = 0 }
        setNextCalls.withLock { $0.removeAll() }
        session.setDSDPCMGain(.db3)
        await lib.runFileControl {}
        #expect(starts.withLock { $0.count } == countAfterPCMStart)
        #expect(reconfigureCount.withLock { $0 } == 0)
        #expect(setNextCalls.withLock { $0.last?.path } == "/music/c.dsf")
        #expect(setNextCalls.withLock { $0.last?.lowPassHz } == 70_000)
        #expect(setNextCalls.withLock { $0.last?.gainDb } == 3)
    }
}
