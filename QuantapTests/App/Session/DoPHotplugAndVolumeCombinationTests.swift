import CoreAudio
import Foundation
@testable import Quantap
import Synchronization
import Testing

@Suite("DoP Hotplug & Volume Combinations", .serialized)
@MainActor
final class DoPHotplugAndVolumeCombinationTests {
    private static let manualControl = SessionExecutionControl(manual: true, virtualClock: true)

    isolated deinit {
        SessionExecutionControl.activeOverride = nil
        SessionExecutionControl.activeLoopOverride.withLock { $0 = nil }
    }

    private func installManualControl() -> SessionExecutionControl {
        let control = Self.manualControl
        control.onMainNudge = nil
        SessionExecutionControl.activeOverride = control
        SessionExecutionControl.activeLoopOverride.withLock { $0 = control.loop }
        return control
    }

    private func makeDoPSession(
        dacID: AudioObjectID = 77,
        dacUID: String = "usb:dop-dac-\(UUID().uuidString)"
    ) -> StreamSession {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        let dev = HALAudioDevice(id: dacID, name: "DoP DAC", uid: dacUID, inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(dacID)
        session.devices.monitorOutputName = dev.name
        session.devices.dacCaps = RendererCapabilities(
            rates: [44_100, 88_200, 176_400, 192_000, 352_800, 705_600],
            bitDepths: [24, 32],
            channels: 2
        )
        session.devices.setDoPEnabledByDACUID([dacUID: true])
        session.setUpsamplingEnabled(false, persist: false)
        session.localLibrary.persistsQueueState = false
        session.playbackEngine.upstreamSourceSetter = { _ in }
        return session
    }

    private func makeDSDItem() -> LocalQueueItem {
        let info = LocalAudioFileInfo(
            sampleRate: 176_400,
            bitsPerSample: 24,
            channels: 2,
            totalFrames: 176_400 * 120,
            codec: "DSD64"
        )
        return LocalQueueItem(url: URL(fileURLWithPath: "/music/dop-track.dsf"), info: info, metadata: nil)
    }

    private struct BridgeState {
        var active: Bool
        var paused: Bool
        var isDoP: Bool
        var currentFrame: UInt64
        var transitionGen: UInt64 = 1
        var startCalls: [(dopEnabled: Bool, startPaused: Bool, startFrame: UInt64)] = []
    }

    private final class BridgeStateBox: Sendable {
        let storage: Mutex<BridgeState>
        init(_ initial: BridgeState) {
            storage = Mutex(initial)
        }

        func withLock<R: Sendable>(_ body: (inout sending BridgeState) -> sending R) -> R {
            storage.withLock(body)
        }
    }

    private func makeSpyBridge(initial: BridgeState) -> (FilePlaybackControlBridge, BridgeStateBox) {
        let state = BridgeStateBox(initial)
        let bridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, startFrame, startPaused, dopEnabled, _, _, _ in
                state.withLock {
                    $0.active = true
                    $0.paused = startPaused
                    $0.isDoP = dopEnabled
                    $0.currentFrame = startFrame
                    $0.transitionGen &+= 1
                    $0.startCalls.append((dopEnabled, startPaused, startFrame))
                }
                return true
            },
            stop: {
                state.withLock {
                    $0.active = false
                    $0.paused = false
                    $0.isDoP = false
                }
            },
            setPaused: { paused in state.withLock { $0.paused = paused } },
            seek: { _ in true },
            reconfigure: { _, _, _, _, dopEnabled in
                state.withLock { $0.isDoP = dopEnabled }
                return true
            },
            advanceFormatSwitch: { _, _, dopEnabled in
                state.withLock { $0.isDoP = dopEnabled }
                return true
            },
            setNext: { _, _, _, _ in true },
            status: {
                let s = state.withLock { $0 }
                return LocalFilePlaybackStatus(
                    active: s.active,
                    paused: s.paused,
                    formatSwitchPending: false,
                    reachedEOF: false,
                    sampleRate: 176_400,
                    currentFrame: s.currentFrame,
                    totalFrames: 176_400 * 120,
                    transitionGen: s.transitionGen,
                    isDoP: s.isDoP
                )
            }
        )
        return (bridge, state)
    }

    private func waitForFileControl(_ lib: LocalLibraryController) async {
        await lib.startTask?.value
        await lib.stopTask?.value
        await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
            lib.fileControlQueue.async { cont.resume() }
        }
    }

    @Test func dopUnplugPlayingCapturedByPollBeforeDebounceResumesOnReplacementDAC() async {
        let replacementUID = "usb:dop-replacement-\(UUID().uuidString)"
        let session = makeDoPSession(dacID: 77, dacUID: "usb:dop-primary")
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let (bridge, state) = makeSpyBridge(initial: BridgeState(active: true, paused: false, isDoP: true, currentFrame: 176_400 * 12))
        let lib = session.localLibrary
        lib.fileBridge = bridge
        lib.queue = [makeDSDItem()]
        lib.currentIndex = 0
        session.playbackEngine.switchSource(to: .localFiles)

        let cfg = DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: true)
        lib.setPlaybackActive(playing: true, paused: false, config: cfg)
        lib.currentSeconds = 12.0
        #expect(lib.isPlaying && !lib.isPaused && lib.isDoPActive)

        // Hardware disappears before the device-list debounce fires.
        state.withLock { $0.active = false }
        lib.pollPlaybackStatus()
        #expect(!lib.isPlaying)
        #expect(!lib.isDoPActive)
        #expect(lib.wasPlayingBeforeUnexpectedStop)
        #expect(!lib.wasPausedBeforeUnexpectedStop)
        #expect(abs(lib.pendingResumeSeconds - 12.0) < 1e-6)

        let replacement = HALAudioDevice(id: 88, name: "Replacement DAC", uid: replacementUID, inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [replacement]
        session.devices.setSelectedMonitorID(88)
        session.devices.monitorOutputName = replacement.name
        session.devices.setDoPEnabledByDACUID([replacementUID: true])

        lib.noteStoppedForDeviceChange()
        #expect(lib.wasPlayingBeforeDeviceChange)
        #expect(!lib.wasPausedBeforeDeviceChange)

        session.playbackEngine.activeSource.handleDACUnplugRecovery(shouldResume: true, in: session.playbackEngine)
        await waitForFileControl(lib)

        #expect(lib.isPlaying)
        #expect(!lib.isPaused)
        #expect(lib.isDoPActive)
        let calls = state.withLock { $0.startCalls }
        #expect(calls.count == 1)
        #expect(calls[0].dopEnabled)
        #expect(!calls[0].startPaused)
        #expect(calls[0].startFrame == 176_400 * 12)
    }

    @Test func dopUnplugPausedCapturedByPollBeforeDebounceResumesPausedNotPlaying() async {
        let replacementUID = "usb:dop-paused-replacement-\(UUID().uuidString)"
        let session = makeDoPSession(dacID: 77, dacUID: "usb:dop-primary-paused")
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let (bridge, state) = makeSpyBridge(initial: BridgeState(active: true, paused: true, isDoP: true, currentFrame: 176_400 * 8))
        let lib = session.localLibrary
        lib.fileBridge = bridge
        lib.queue = [makeDSDItem()]
        lib.currentIndex = 0
        session.playbackEngine.switchSource(to: .localFiles)

        let cfg = DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: true)
        lib.setPlaybackActive(playing: true, paused: true, config: cfg)
        lib.currentSeconds = 8.0
        #expect(lib.isPlaying && lib.isPaused && lib.isDoPActive)

        state.withLock { $0.active = false }
        lib.pollPlaybackStatus()
        #expect(!lib.isPlaying)
        #expect(!lib.isDoPActive)
        #expect(lib.wasPlayingBeforeUnexpectedStop)
        #expect(lib.wasPausedBeforeUnexpectedStop)

        let replacement = HALAudioDevice(id: 89, name: "Replacement DAC", uid: replacementUID, inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [replacement]
        session.devices.setSelectedMonitorID(89)
        session.devices.monitorOutputName = replacement.name
        session.devices.setDoPEnabledByDACUID([replacementUID: true])

        lib.noteStoppedForDeviceChange()
        #expect(lib.wasPlayingBeforeDeviceChange)
        #expect(lib.wasPausedBeforeDeviceChange)

        session.playbackEngine.activeSource.handleDACUnplugRecovery(shouldResume: true, in: session.playbackEngine)
        await waitForFileControl(lib)

        #expect(lib.isPlaying)
        #expect(lib.isPaused)
        #expect(lib.isDoPActive)
        let calls = state.withLock { $0.startCalls }
        #expect(calls.count == 1)
        #expect(calls[0].dopEnabled)
        #expect(calls[0].startPaused)
        #expect(calls[0].startFrame == 176_400 * 8)
    }

    @Test func dopUnplugWithUnsafeReplacementDoesNotResumeAndClearsDoPVolumeLock() async {
        let session = makeDoPSession(dacID: 77, dacUID: "usb:dop-unsafe-test")
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let (bridge, state) = makeSpyBridge(initial: BridgeState(active: true, paused: false, isDoP: true, currentFrame: 176_400 * 5))
        let lib = session.localLibrary
        lib.fileBridge = bridge
        lib.queue = [makeDSDItem()]
        lib.currentIndex = 0
        session.playbackEngine.switchSource(to: .localFiles)

        session.volume.hardwareVolumeAvailable = false
        session.volume.outputVolumeMode = .software
        session.volume.outputVolumeSafetyPercent = 100
        session.volume.setOutputVolume(0.6, snapToPercent: false, persist: false)

        let cfg = DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: true)
        lib.setPlaybackActive(playing: true, paused: false, config: cfg)
        #expect(session.volume.isDoPSoftwareVolumeLocked)
        #expect(session.volume.louderOutputNudgeBlocked)

        state.withLock { $0.active = false }
        lib.pollPlaybackStatus()
        #expect(!lib.isDoPActive)
        #expect(!session.volume.isDoPSoftwareVolumeLocked)

        let unsafeSpeakers = HALAudioDevice(id: 99, name: "MacBook Pro Speakers", uid: "builtin:speakers", inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [unsafeSpeakers]
        session.devices.setSelectedMonitorID(99)
        session.devices.monitorOutputName = unsafeSpeakers.name
        session.setIsStreaming(true)

        await session.devices.handleMonitorUnplugged(replacement: 99)
        await waitForFileControl(lib)

        #expect(!lib.isPlaying)
        #expect(!lib.isDoPActive)
        #expect(!session.volume.isDoPSoftwareVolumeLocked)
        #expect(state.withLock { $0.startCalls.isEmpty })

        session.volume.setOutputVolume(0.35, snapToPercent: false, persist: false)
        #expect(abs(session.volume.outputVolume - 0.35) < 1e-6)
    }

    @Test func dopHardwareVolumeAllowsAdjustmentAndBlocksSwitchToSoftware() {
        let session = makeDoPSession()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        session.volume.hardwareVolumeAvailable = true
        session.volume.outputVolumeMode = .hardware
        session.volume.outputVolumeSafetyPercent = 100
        session.volume.outputVolume = 0.7
        session.volume.outputMuted = false
        session.localLibrary.isDoPActive = true

        #expect(!session.volume.isDoPSoftwareVolumeLocked)

        session.volume.setOutputVolume(0.4, snapToPercent: false, persist: false)
        #expect(abs(session.volume.outputVolume - 0.4) < 1e-6)

        let beforeNudge = session.volume.outputVolume
        session.volume.nudgeOutputVolume(1)
        #expect(session.volume.outputVolume > beforeNudge)

        session.volume.setOutputVolumeMode(.software)
        #expect(session.volume.outputVolumeMode == .hardware)

        let req = session.volume.dacVolumeRequest(allowClientRestart: false)
        #expect(req.mode == Int32(quantapDACVolumeHardware))
        #expect(abs(req.pcmGain - session.volume.localDACHoldGain) < 1e-6)
    }

    @Test func dopPanicMuteEngagesMuteInBothSoftwareAndHardwareModesWithoutCorruptingSavedVolume() {
        let session = makeDoPSession()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        session.localLibrary.isDoPActive = true
        session.volume.outputVolumeSafetyPercent = 100

        session.volume.hardwareVolumeAvailable = false
        session.volume.outputVolumeMode = .software
        session.volume.outputVolume = 0.72
        session.volume.outputMuted = false
        session.volume.triggerPanicMute()
        #expect(session.volume.outputMuted)
        #expect(abs(session.volume.outputVolume - 0.72) < 1e-6)
        #expect(session.volume.dacVolumeRequest(allowClientRestart: false).muted == 1)

        session.volume.hardwareVolumeAvailable = true
        session.volume.outputVolumeMode = .hardware
        session.volume.outputVolume = 0.65
        session.volume.outputMuted = false
        session.volume.triggerPanicMute()
        #expect(session.volume.outputMuted)
        #expect(abs(session.volume.outputVolume - 0.65) < 1e-6)
        let hwReq = session.volume.dacVolumeRequest(allowClientRestart: false)
        #expect(hwReq.mode == Int32(quantapDACVolumeHardware))
        #expect(hwReq.muted == 1)
    }

    @Test func dopExitToPCMOrStopRestoresExactSavedSoftwareVolumeAndTriggersVolumeSync() async {
        let control = installManualControl()
        let session = makeDoPSession()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let (bridge, state) = makeSpyBridge(initial: BridgeState(active: true, paused: false, isDoP: true, currentFrame: 176_400))
        let lib = session.localLibrary
        lib.fileBridge = bridge
        lib.queue = [makeDSDItem()]
        lib.currentIndex = 0
        session.playbackEngine.switchSource(to: .localFiles)

        session.volume.hardwareVolumeAvailable = false
        session.volume.outputVolumeMode = .software
        session.volume.outputVolumeSafetyPercent = 100
        session.volume.setOutputVolume(0.63, snapToPercent: false, persist: false)
        let expectedGain = session.volume.localDACHoldGain

        let dopCfg = DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: true)
        lib.setPlaybackActive(playing: true, paused: false, config: dopCfg)
        _ = control.loop.pump()
        let ticketDuringDoP = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).doneTicket

        session.volume.setOutputVolume(0.25, snapToPercent: false, persist: false)
        #expect(abs(session.volume.outputVolume - 0.63) < 1e-6)

        // Exiting DoP to PCM via poll must restore the saved volume and post a volume sync.
        state.withLock { $0.isDoP = false }
        lib.pollPlaybackStatus()
        _ = control.loop.pump()
        let snapAfterPCM = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop())
        #expect(!lib.isDoPActive)
        #expect(!session.volume.isDoPSoftwareVolumeLocked)
        #expect(abs(session.volume.outputVolume - 0.63) < 1e-6)
        #expect(snapAfterPCM.doneTicket > ticketDuringDoP)
        #expect(abs(snapAfterPCM.volumeGain - expectedGain) < 1e-5)

        // Stopping from DoP must likewise restore saved volume and trigger a volume sync.
        state.withLock { $0.isDoP = true }
        lib.setPlaybackActive(playing: true, paused: false, config: dopCfg)
        _ = control.loop.pump()
        let ticketBeforeStop = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).doneTicket

        lib.stop()
        await waitForFileControl(lib)
        _ = control.loop.pump()
        let snapAfterStop = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop())
        #expect(!lib.isDoPActive)
        #expect(!session.volume.isDoPSoftwareVolumeLocked)
        #expect(abs(session.volume.outputVolume - 0.63) < 1e-6)
        #expect(snapAfterStop.doneTicket > ticketBeforeStop)
        #expect(abs(snapAfterStop.volumeGain - expectedGain) < 1e-5)
    }

    @Test func mutedDSPSoftwareVolumeForcesZeroPCMGainInDACVolumeRequest() {
        let session = makeDoPSession()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        session.setUpsamplingEnabled(true, persist: false)
        session.volume.hardwareVolumeAvailable = false
        session.volume.outputVolumeMode = .software
        session.volume.outputVolumeSafetyPercent = 100
        session.volume.outputVolume = 0.65
        session.volume.outputMuted = true
        #expect(session.volume.usesDSPSoftwareVolume)

        let mutedReq = session.volume.dacVolumeRequest(allowClientRestart: false)
        #expect(mutedReq.muted == 1)
        #expect(mutedReq.pcmGain == 0.0)

        session.volume.outputMuted = false
        let liveReq = session.volume.dacVolumeRequest(allowClientRestart: false)
        #expect(liveReq.muted == 0)
        #expect(abs(liveReq.pcmGain - 1.0) < 1e-6)
    }

    @Test func dopFormatSwitchFallbackToPCMRecordsGenerationAndStartsNonDoP() async {
        let session = makeDoPSession()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let formatSwitchPending = Mutex(true)
        let startDoPCalls = Mutex<[Bool]>([])
        let lib = session.localLibrary
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, dopEnabled, _, _, _ in
                startDoPCalls.withLock { $0.append(dopEnabled) }
                formatSwitchPending.withLock { $0 = false }
                return true
            },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in false },
            setNext: { _, _, _, _ in true },
            status: {
                let pending = formatSwitchPending.withLock { $0 }
                return LocalFilePlaybackStatus(
                    active: true,
                    paused: false,
                    formatSwitchPending: pending,
                    reachedEOF: false,
                    sampleRate: 44_100,
                    currentFrame: 0,
                    totalFrames: 44_100 * 60,
                    transitionGen: 0,
                    isDoP: false
                )
            }
        )

        let pcmItem = LocalQueueItem(
            url: URL(fileURLWithPath: "/music/first.flac"),
            info: LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 60, codec: "FLAC")
        )
        let dsdItem = makeDSDItem()
        lib.queue = [pcmItem, dsdItem]
        lib.currentIndex = 0
        let pcmCfg = DownstreamPlaybackConfig(outputDevice: 77, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: false)
        lib.setPlaybackActive(playing: true, paused: false, config: pcmCfg)
        session.playbackEngine.switchSource(to: .localFiles)

        let beforeFallbackGen = lib.dopFallbackGeneration
        lib.pollPlaybackStatus()
        await lib.formatSwitchTask?.value
        await waitForFileControl(lib)

        #expect(lib.currentIndex == 1)
        #expect(!lib.isDoPActive)
        #expect(lib.dopFallbackGeneration != beforeFallbackGen)
        #expect(startDoPCalls.withLock { $0 } == [false])
    }

    @Test func refreshHardwareVolumeSupportAdvancesProbeGenerationAndClearsOnZeroDevice() {
        let session = makeDoPSession()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let g0 = session.volume.hardwareProbeGeneration
        session.volume.refreshHardwareVolumeSupport()
        let g1 = session.volume.hardwareProbeGeneration
        #expect(g1 == g0 &+ 1)

        session.volume.refreshHardwareVolumeSupport()
        let g2 = session.volume.hardwareProbeGeneration
        #expect(g2 == g1 &+ 1)

        session.devices.setSelectedMonitorID(0)
        session.volume.refreshHardwareVolumeSupport()
        #expect(session.volume.hardwareProbeGeneration == g2 &+ 1)
        #expect(!session.volume.hardwareVolumeAvailable)
    }
}
