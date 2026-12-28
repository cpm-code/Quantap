import Foundation
@testable import Quantap
import Synchronization
import Testing

@Suite("Local Library DSP Soft-Volume & DSD Gain", .serialized)
@MainActor
struct LocalLibraryDSPSoftVolAndDSDGainTests {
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

    @Test func dsdGainRoutesThroughDSPWhenEnabledAndGuardsCrossFormatPreArm() async {
        let defaults = AppSettingsStore.defaults
        let savedGain = defaults.object(forKey: StreamSession.dsdPCMGainKey)
        defer {
            if let savedGain {
                defaults.set(savedGain, forKey: StreamSession.dsdPCMGainKey)
            } else {
                defaults.removeObject(forKey: StreamSession.dsdPCMGainKey)
            }
        }

        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        session.devices.setDoPEnabledByDACUID(["dop-dac-77": false])
        session.setDSDPCMGain(.db6)
        session.setUpsamplingEnabled(false, persist: false)

        let offCfg = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 352_800, codec: "dsd64")
        #expect(offCfg.dsdGainDb == 6)

        session.setUpsamplingEnabled(true, persist: false)
        session.setInputSource(.localFiles)
        let onCfg = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 352_800, codec: "dsd64")
        #expect(onCfg.dsdGainDb == 0)

        // Decimated DSD with DSP ON routes +6 dB via activeDSDDSPBoostDb, leaving activeReplayGainDb nil.
        session.syncReplayGain(tags: nil, isDecimatedDSD: true)
        #expect(session.dsp.activeDSDDSPBoostDb == 6)
        #expect(session.dsp.activeReplayGainDb == nil)
        #expect(session.liveToneCurveForDSP.on == true)
        #expect(abs(session.liveToneCurveForDSP.trimDb - 6.0) < 0.001)

        // Combines with negative PEQ trim (-5 dB trim + +6 dB DSD = +1 dB).
        session.dsp.dspTone.on = true
        session.dsp.dspTone.trimDb = -5.0
        #expect(abs(session.liveToneCurveForDSP.trimDb - 1.0) < 0.001)

        // PCM or DoP clears the DSD DSP boost.
        session.syncReplayGain(tags: nil, isDecimatedDSD: false)
        #expect(session.dsp.activeDSDDSPBoostDb == 0)
        #expect(abs(session.liveToneCurveForDSP.trimDb - -5.0) < 0.001)

        // Gapless pre-arm allows DSD -> DSD but skips DSD -> PCM when DSP DSD boost is active.
        let lib = session.localLibrary
        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.dsf"), info: dsdInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/c.flac"), info: pcmInfo()),
        ]
        #expect(lib.preArmPath(forCurrentItem: lib.queue[0], nextIndex: 1) == "/music/b.dsf")
        #expect(lib.preArmPath(forCurrentItem: lib.queue[0], nextIndex: 2) == nil)

        // Active DSD -> PCM transition clears stale pre-arm when setDSDPCMGain switches 0 -> +6 dB with DSP ON.
        let setNextPaths = Mutex<[String?]>([])
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { path, _, _, _ in setNextPaths.withLock { $0.append(path) }; return true },
            status: {
                LocalFilePlaybackStatus(
                    active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 352_800, currentFrame: 0, totalFrames: 352_800 * 60,
                    transitionGen: 0, isDoP: false
                )
            }
        )
        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/c.flac"), info: pcmInfo()),
        ]
        session.setDSDPCMGain(.db0)
        lib.startQueueItem(at: 0)
        await lib.startTask?.value
        setNextPaths.withLock { $0.removeAll() }
        session.setDSDPCMGain(.db6)
        await lib.runFileControl {}
        #expect(setNextPaths.withLock { !$0.isEmpty && $0.last! == nil })
    }

    @Test func dspSoftwareVolumeEncodingSilenceAndMutualExclusion() {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        session.devices.setDoPEnabledByDACUID(["dop-dac-77": false])
        session.volume.outputVolumeMode = .software
        session.volume.hardwareVolumeAvailable = false
        session.volume.outputBalance = -50
        session.volume.outputVolume = 0.5
        session.volume.outputMuted = false

        // DSP ON: AUHAL stays at unity 1.0, DSP carries fixed-point dB + full-left balance (-50).
        session.setUpsamplingEnabled(true, persist: false)
        let reqOn = session.volume.dacVolumeRequest(allowClientRestart: false)
        #expect(session.volume.usesDSPSoftwareVolume == true)
        #expect(reqOn.pcmGain == 1.0)
        let codeOn = session.currentLoudnessCode()
        #expect(((codeOn >> 20) & 0x1FF) == UInt64(-50 + 128))
        let gainBitsOn = (codeOn >> 32) & 0xFFFF
        #expect(gainBitsOn >= 2 && gainBitsOn < 65_535)

        // Muted keeps usesDSPSoftwareVolume true and encodes true silence (gainBits == 1).
        session.volume.outputMuted = true
        #expect(session.volume.usesDSPSoftwareVolume == true)
        #expect(((session.currentLoudnessCode() >> 32) & 0xFFFF) == 1)

        // 0% volume detent (unmuted) also encodes true silence (gainBits == 1).
        session.volume.outputMuted = false
        session.volume.outputVolume = 0.0
        #expect(((session.currentLoudnessCode() >> 32) & 0xFFFF) == 1)

        // DSP OFF: AUHAL takes localDACHoldGain directly and DSP gain bits clear to 0.
        session.volume.outputVolume = 0.5
        session.setUpsamplingEnabled(false, persist: false)
        let reqOff = session.volume.dacVolumeRequest(allowClientRestart: false)
        #expect(session.volume.usesDSPSoftwareVolume == false)
        #expect(abs(reqOff.pcmGain - session.volume.localDACHoldGain) < 1e-6)
        #expect(((session.currentLoudnessCode() >> 32) & 0xFFFF) == 0)
    }
}
