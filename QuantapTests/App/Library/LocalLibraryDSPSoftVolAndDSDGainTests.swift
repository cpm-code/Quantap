import AppKit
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

    @Test func syncPreArmedNextKeepsDSDGainZeroWhenDSPIsOn() async {
        let session = makeDoPSession()
        let lib = session.localLibrary
        defer { lib.stop() }
        session.devices.setDoPEnabledByDACUID(["dop-dac-77": false])
        session.setUpsamplingEnabled(true, persist: false)
        session.setDSDPCMGain(.db6)

        let recordedGains = Mutex<[Int32]>([])
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, gain in recordedGains.withLock { $0.append(gain) }; return true },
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
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.dsf"), info: dsdInfo()),
        ]
        lib.startQueueItem(at: 0)
        await lib.startTask?.value
        recordedGains.withLock { $0.removeAll() }
        lib.preArmedNext = nil
        lib.syncPreArmedNext()
        await lib.runFileControl {}
        let gains = recordedGains.withLock { $0 }
        #expect(!gains.isEmpty)
        #expect(gains.allSatisfy { $0 == 0 })
    }

    @Test func remoteHTTPRendererWithMonitorExcludesDSPSoftwareVolume() throws {
        let session = makeDoPSession()
        defer { session.localLibrary.stop() }
        session.devices.setDoPEnabledByDACUID(["dop-dac-77": false])
        session.volume.outputVolumeMode = .software
        session.volume.hardwareVolumeAvailable = false
        session.volume.outputBalance = -30
        session.volume.outputVolume = 0.4
        session.volume.outputMuted = false
        session.setUpsamplingEnabled(true, persist: false)
        #expect(session.volume.usesDSPSoftwareVolume == true)

        // Switching to Remote Renderer with Monitor enabled keeps showsDAC == true and usesHTTPOut == true;
        // 64-bit DSP software volume/balance must NOT leak into the shared HTTP stream.
        let remoteURL = try #require(URL(string: "http://192.168.86.200:9000/DeviceDescription.xml"))
        let remote = DLNARenderer(name: "LSX", location: remoteURL)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setSelectedRenderer(remote)
        session.lan.setLANMonitorEnabledState(true)
        #expect(session.showsDAC == true)
        #expect(session.usesHTTPOut == true)
        #expect(session.volume.usesDSPSoftwareVolume == false)
        let code = session.currentLoudnessCode()
        #expect(((code >> 20) & 0x1FF) == 0)
        #expect(((code >> 32) & 0xFFFF) == 0)
    }

    @Test func setCurrentCoverDataMarksDecodingStateAndClearsStaleImage() {
        let session = makeDoPSession()
        let lib = session.localLibrary
        defer { lib.stop() }
        lib.currentCoverImage = NSImage(size: NSSize(width: 16, height: 16))
        let fakeBytes = Data([0x89, 0x50, 0x4E, 0x47, 0x00, 0x01])
        lib.setCurrentCoverData(fakeBytes)
        #expect(lib.currentCoverImage == nil)
        #expect(lib.isDecodingCoverArt == true)
        #expect(session.playbackEngine.isLoadingEmbeddedCoverArt == true)
        lib.setCurrentCoverData(nil)
        #expect(lib.isDecodingCoverArt == false)
    }

    private func installManualControl() -> SessionExecutionControl {
        let control = SessionExecutionControl(manual: true, virtualClock: true)
        control.onMainNudge = nil
        SessionExecutionControl.activeOverride = control
        SessionExecutionControl.activeLoopOverride.withLock { $0 = control.loop }
        return control
    }

    private func clearManualControl() {
        SessionExecutionControl.activeOverride = nil
        SessionExecutionControl.activeLoopOverride.withLock { $0 = nil }
    }

    private func makeAppleMusicSoftVolSession() -> StreamSession {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        session.lan.setSelectedRenderer(.localDAC)
        let dev = HALAudioDevice(id: 77, name: "SoftVol DAC", uid: "softvol-dac-77", inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(77)
        session.devices.monitorOutputName = dev.name
        session.devices.dacCaps = RendererCapabilities(
            rates: [44_100, 88_200, 176_400, 352_800, 705_600],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        session.output.rendererCaps = session.devices.dacCaps
        session.volume.hardwareVolumeAvailable = false
        session.volume.outputVolumeMode = .software
        session.volume.outputVolumeSafetyPercent = 100
        session.volume.outputMuted = false
        session.volume.outputVolume = 0.45
        session.setInputSource(.appleMusic)
        session.localLibrary.persistsQueueState = false
        return session
    }

    @Test func pipeModePlanSpawnOffSetsVolumePendingAndAppleMusicDSPOffLowersDACGain() {
        let control = installManualControl()
        defer {
            clearManualControl()
            quantap_source_to_sink_test_clear_slots()
        }
        let session = makeAppleMusicSoftVolSession()
        defer {
            session.pipeModeTask?.cancel()
            session.output.armRendererURITask.cancel()
            session.localLibrary.stop()
            session.http.stop()
        }

        session.dsp.setIsUpsamplingEnabled(true)
        session.volume.applyOutputVolume(allowClientRestart: false)
        _ = control.loop.pump()
        let expectedHoldGain = session.volume.localDACHoldGain
        #expect(expectedHoldGain > 0.0 && expectedHoldGain < 0.9)
        let snapOn = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop())
        #expect(abs(snapOn.volumeGain - 1.0) < 1e-5)

        // Direct finishPipeModePlan with spawn == 2 (SpawnOffPlan) must set volumePending = 1 and lower DAC gain.
        let slot = PipeModePlanMemory()
        session.fillPipeModeHostWork(slot.work)
        slot.result.pointee.enabledValid = 1
        slot.result.pointee.isUpsamplingEnabled = 0
        slot.result.pointee.spawn = 2
        slot.result.pointee.volumePending = 0
        slot.result.pointee.settingsCount = 1
        slot.result.pointee.settings.0 = session.pipeModeSettingsTemplate()
        slot.result.pointee.settings.0.dspOn = 0
        session.finishPipeModePlan(slot, reason: "test-spawn-off")
        session.pipeModeTask?.cancel()
        _ = control.loop.pump()

        #expect(slot.result.pointee.volumePending == 1)
        #expect(abs(slot.result.pointee.volume.pcmGain - expectedHoldGain) < 1e-5)
        let snapAfterPlan = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop())
        #expect(abs(snapAfterPlan.volumeGain - expectedHoldGain) < 1e-5)

        // Apple Music Tap setUpsamplingEnabled(false) must also lower DAC gain before disabling DSP.
        session.dsp.setIsUpsamplingEnabled(true)
        session.volume.applyOutputVolume(allowClientRestart: false)
        _ = control.loop.pump()
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)

        session.setUpsamplingEnabled(false, persist: false)
        session.pipeModeTask?.cancel()
        _ = control.loop.pump()
        let snapAfterToggle = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop())
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(abs(snapAfterToggle.volumeGain - expectedHoldGain) < 1e-5)
    }

    @Test func outputModeAndLANMonitorTransitionsKeepDACAndDSPVolumeInSync() throws {
        let control = installManualControl()
        defer {
            clearManualControl()
            quantap_source_to_sink_test_clear_slots()
        }
        let session = makeAppleMusicSoftVolSession()
        defer {
            session.output.armRendererURITask.cancel()
            session.pipeModeTask?.cancel()
            session.localLibrary.stop()
            session.http.stop()
        }

        let defaults = AppSettingsStore.defaults
        let savedLastRemote = defaults.string(forKey: StreamSession.lastRemoteRendererProfileKey)
        let savedLANMonitor = defaults.object(forKey: StreamSession.lanMonitorEnabledKey)
        let savedProfiles = defaults.data(forKey: StreamSession.rendererProfilesKey)
        defer {
            if let savedLastRemote {
                defaults.set(savedLastRemote, forKey: StreamSession.lastRemoteRendererProfileKey)
            } else {
                defaults.removeObject(forKey: StreamSession.lastRemoteRendererProfileKey)
            }
            if let savedLANMonitor {
                defaults.set(savedLANMonitor, forKey: StreamSession.lanMonitorEnabledKey)
            } else {
                defaults.removeObject(forKey: StreamSession.lanMonitorEnabledKey)
            }
            if let savedProfiles {
                defaults.set(savedProfiles, forKey: StreamSession.rendererProfilesKey)
            } else {
                defaults.removeObject(forKey: StreamSession.rendererProfilesKey)
            }
        }

        session.dsp.setIsUpsamplingEnabled(true)
        session.volume.applyOutputVolume(allowClientRestart: false)
        _ = control.loop.pump()
        let holdGain = session.volume.localDACHoldGain
        #expect(holdGain > 0.0 && holdGain < 0.9)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)
        #expect(((session.dsp.lastPushedLoudnessCode >> 32) & 0xFFFF) >= 2)

        // 1. Local DAC -> Local Renderer must lower DAC gain and clear DSP attenuation.
        session.output.setOutputMode(.localRenderer)
        session.output.armRendererURITask.cancel()
        _ = control.loop.pump()
        #expect(!session.volume.usesDSPSoftwareVolume)
        #expect(((session.dsp.lastPushedLoudnessCode >> 32) & 0xFFFF) == 0)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - holdGain) < 1e-5)

        // 2. Local Renderer -> Local DAC on Apple Music Tap must encode DSP gain and raise DAC to 1.0 (no 2x attenuation).
        session.output.setOutputMode(.localDAC)
        session.output.armRendererURITask.cancel()
        _ = control.loop.pump()
        #expect(session.volume.usesDSPSoftwareVolume)
        #expect(((session.dsp.lastPushedLoudnessCode >> 32) & 0xFFFF) >= 2)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)

        // 3. Local DAC -> Remote Renderer when lanMonitorEnabled is already true must lower DAC gain and clear HTTP DSP leak.
        let remote = try DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.86.201:9000/desc.xml")),
            controlURL: nil,
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:softvol-remote-\(UUID().uuidString)"
        )
        session.lan.renderers = [.localDAC, remote]
        session.lan.setLANMonitorEnabledState(true)
        session.lan.rendererProfiles[remote.profileKey] = RendererProfile(
            key: remote.profileKey, name: remote.name,
            dspEnabled: true, dspMultiplierMode: .auto, lanMonitorEnabled: true
        )
        defaults.set(remote.profileKey, forKey: StreamSession.lastRemoteRendererProfileKey)

        session.output.setOutputMode(.remoteRenderer)
        session.output.armRendererURITask.cancel()
        _ = control.loop.pump()
        #expect(session.usesHTTPOut)
        #expect(session.lan.lanMonitorEnabled)
        #expect(!session.volume.usesDSPSoftwareVolume)
        #expect(((session.dsp.lastPushedLoudnessCode >> 32) & 0xFFFF) == 0)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - holdGain) < 1e-5)

        // 4. Remote Renderer monitor OFF -> ON must re-post lowered DAC gain (not leave stale 1.0).
        session.lan.setLANMonitorEnabled(false)
        session.output.armRendererURITask.cancel()
        _ = control.loop.pump()
        var staleReq = session.volume.dacVolumeRequest(allowClientRestart: false)
        staleReq.pcmGain = 1.0
        session.volume.postSourceToSinkVolumeRequest(&staleReq)
        _ = control.loop.pump()
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)

        session.lan.setLANMonitorEnabled(true)
        session.output.armRendererURITask.cancel()
        _ = control.loop.pump()
        #expect(((session.dsp.lastPushedLoudnessCode >> 32) & 0xFFFF) == 0)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - holdGain) < 1e-5)

        // 5. Remote Renderer (monitor on) -> Local DAC must raise DAC to 1.0 and encode DSP attenuation.
        session.output.setOutputMode(.localDAC)
        session.output.armRendererURITask.cancel()
        _ = control.loop.pump()
        #expect(session.volume.usesDSPSoftwareVolume)
        #expect(((session.dsp.lastPushedLoudnessCode >> 32) & 0xFFFF) >= 2)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)
    }

    @Test func reloadListeningDefaultsFromStoreLowersDACGainWhenDSPTurnsOff() async {
        let control = installManualControl()
        defer {
            clearManualControl()
            quantap_source_to_sink_test_clear_slots()
        }
        let defaults = AppSettingsStore.defaults
        let savedKeys = [
            StreamSession.isUpsamplingEnabledKey,
            StreamSession.localDACEndpointByUIDKey,
            StreamSession.dsdPCMGainKey,
            StreamSession.outputVolumeKey,
            StreamSession.outputBalanceKey,
            StreamSession.outputVolumeSafetyPercentKey,
            StreamSession.lanMonitorEnabledKey,
        ]
        var snapshot: [String: Any] = [:]
        for k in savedKeys {
            if let v = defaults.object(forKey: k) { snapshot[k] = v }
            defaults.removeObject(forKey: k)
        }
        defer {
            for k in savedKeys {
                if let v = snapshot[k] { defaults.set(v, forKey: k) } else { defaults.removeObject(forKey: k) }
            }
        }

        // Apple Music Tap: DSP ON -> reloadListeningDefaultsFromStore() turns DSP OFF and lowers DAC gain.
        let session = makeAppleMusicSoftVolSession()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            session.pipeModeTask?.cancel()
            session.output.armRendererURITask.cancel()
        }
        session.dsp.setIsUpsamplingEnabled(true)
        session.volume.applyOutputVolume(allowClientRestart: false)
        _ = control.loop.pump()
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)

        session.reloadListeningDefaultsFromStore()
        _ = control.loop.pump()
        let defaultHold = session.volume.localDACHoldGain
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(!session.volume.usesDSPSoftwareVolume)
        #expect(defaultHold < 0.99)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - defaultHold) < 1e-5)

        // Local Library decimated DSD with dsdPCMGain > 0 + DSP ON takes startQueueItem path on defaults reload.
        session.setInputSource(.localFiles)
        session.devices.setDoPEnabledByDACUID(["softvol-dac-77": false])
        session.setDSDPCMGain(.db6)
        session.dsp.setIsUpsamplingEnabled(true)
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
                    active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 352_800, currentFrame: 0, totalFrames: 352_800 * 60,
                    transitionGen: 0, isDoP: false
                )
            }
        )
        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/dsd.dsf"), info: dsdInfo())]
        lib.startQueueItem(at: 0)
        await lib.startTask?.value
        session.volume.applyOutputVolume(allowClientRestart: false)
        _ = control.loop.pump()
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)

        defaults.removeObject(forKey: StreamSession.isUpsamplingEnabledKey)
        defaults.removeObject(forKey: StreamSession.localDACEndpointByUIDKey)
        defaults.removeObject(forKey: StreamSession.dsdPCMGainKey)
        session.reloadListeningDefaultsFromStore()
        await lib.startTask?.value
        _ = control.loop.pump()
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - session.volume.localDACHoldGain) < 1e-5)
    }

    @Test func localLibraryDeferredGainRaiseFlushesAcrossDSDStartReconfigureFailNoopAndTrackSwitch() async {
        let control = installManualControl()
        defer {
            clearManualControl()
            quantap_source_to_sink_test_clear_slots()
        }
        let session = makeDoPSession()
        let lib = session.localLibrary
        defer {
            lib.stop()
            session.http.stop()
        }
        session.devices.setDoPEnabledByDACUID(["dop-dac-77": false])
        session.volume.hardwareVolumeAvailable = false
        session.volume.outputVolumeMode = .software
        session.volume.outputVolumeSafetyPercent = 100
        session.volume.outputMuted = false
        session.volume.outputVolume = 0.45

        let reconfigureResult = Mutex<Bool>(true)
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in reconfigureResult.withLock { $0 } },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in true },
            status: {
                LocalFilePlaybackStatus(
                    active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 352_800, currentFrame: 0, totalFrames: 352_800 * 60,
                    transitionGen: 0, isDoP: false
                )
            }
        )

        // 1. Decimated DSD with dsdPCMGain > 0: DSP OFF -> ON takes startQueueItem (dsdGainDb 6 -> 0) and must flush to 1.0.
        session.setDSDPCMGain(.db6)
        session.setUpsamplingEnabled(false, persist: false)
        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.flac"), info: pcmInfo()),
        ]
        lib.startQueueItem(at: 0)
        await lib.startTask?.value
        session.volume.applyOutputVolume(allowClientRestart: false)
        _ = control.loop.pump()
        let holdGain = session.volume.localDACHoldGain
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - holdGain) < 1e-5)

        session.setUpsamplingEnabled(true, persist: false)
        await lib.startTask?.value
        _ = control.loop.pump()
        #expect(!lib.pendingDeferredVolumeSync)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)

        // 2. bridge.reconfigure returning false falls back to startQueueItem and must flush to 1.0.
        session.setUpsamplingEnabled(false, persist: false)
        await lib.startTask?.value
        lib.startQueueItem(at: 1)
        await lib.startTask?.value
        session.volume.applyOutputVolume(allowClientRestart: false)
        _ = control.loop.pump()
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - holdGain) < 1e-5)

        reconfigureResult.withLock { $0 = false }
        session.setUpsamplingEnabled(true, persist: false)
        await lib.reconfigureTask?.value
        await lib.startTask?.value
        _ = control.loop.pump()
        #expect(!lib.pendingDeferredVolumeSync)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)

        // 3. prev == next early exit must flush a pending deferred volume sync.
        var staleReq = session.volume.dacVolumeRequest(allowClientRestart: false)
        staleReq.pcmGain = holdGain
        session.volume.postSourceToSinkVolumeRequest(&staleReq)
        _ = control.loop.pump()
        lib.pendingDeferredVolumeSync = true
        lib.reconfigureActivePlaybackIfNeeded()
        _ = control.loop.pump()
        #expect(!lib.pendingDeferredVolumeSync)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)

        // 4. Track switch cancelling an in-flight reconfigureTask must still flush deferred volume sync in startQueueItem.
        reconfigureResult.withLock { $0 = true }
        session.setUpsamplingEnabled(false, persist: false)
        await lib.reconfigureTask?.value
        _ = control.loop.pump()
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - holdGain) < 1e-5)

        session.setUpsamplingEnabled(true, persist: false)
        lib.startQueueItem(at: 0)
        await lib.startTask?.value
        _ = control.loop.pump()
        #expect(!lib.pendingDeferredVolumeSync)
        #expect(abs(DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop()).volumeGain - 1.0) < 1e-5)
    }

    @Test func syncPreArmedNextPreservesNegativeMinPhaseLowPassAndDefaultDSDGainForNonDSDNext() async {
        let session = makeDoPSession()
        let lib = session.localLibrary
        defer { lib.stop() }
        let defaults = AppSettingsStore.defaults
        let savedPhase = defaults.object(forKey: StreamSession.dsdPCMFilterPhaseKey)
        let savedLP = defaults.object(forKey: StreamSession.dsdPCMLowPassKey)
        let savedGain = defaults.object(forKey: StreamSession.dsdPCMGainKey)
        defer {
            if let savedPhase { defaults.set(savedPhase, forKey: StreamSession.dsdPCMFilterPhaseKey) } else { defaults.removeObject(forKey: StreamSession.dsdPCMFilterPhaseKey) }
            if let savedLP { defaults.set(savedLP, forKey: StreamSession.dsdPCMLowPassKey) } else { defaults.removeObject(forKey: StreamSession.dsdPCMLowPassKey) }
            if let savedGain { defaults.set(savedGain, forKey: StreamSession.dsdPCMGainKey) } else { defaults.removeObject(forKey: StreamSession.dsdPCMGainKey) }
        }

        session.devices.setDoPEnabledByDACUID(["dop-dac-77": false])
        session.setUpsamplingEnabled(false, persist: false)
        session.setDSDPCMFilterPhase(.minimum)
        session.setDSDPCMLowPass(.khz30)
        session.setDSDPCMGain(.db6)

        struct SetNextCall: Sendable {
            let path: String?
            let dop: Bool
            let lp: Int32
            let gain: Int32
        }
        let calls = Mutex<[SetNextCall]>([])
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { path, dop, lp, gain in
                calls.withLock { $0.append(SetNextCall(path: path, dop: dop, lp: lp, gain: gain)) }
                return true
            },
            status: {
                LocalFilePlaybackStatus(
                    active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: 352_800, currentFrame: 0, totalFrames: 352_800 * 60,
                    transitionGen: 0, isDoP: false
                )
            }
        )

        // 1. Decimated DSD next with min-phase 30 kHz (-30000) and +6 dB gain.
        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/b.dsf"), info: dsdInfo()),
        ]
        lib.startQueueItem(at: 0)
        await lib.startTask?.value
        calls.withLock { $0.removeAll() }
        lib.preArmedNext = nil
        lib.syncPreArmedNext()
        await lib.runFileControl {}
        let dsdCall = calls.withLock { $0.last }
        #expect(dsdCall?.lp == -30_000)
        #expect(dsdCall?.gain == 6)

        // 2. Min-phase Auto (-1) must also be preserved.
        session.setDSDPCMLowPass(.auto)
        await lib.startTask?.value
        calls.withLock { $0.removeAll() }
        lib.preArmedNext = nil
        lib.syncPreArmedNext()
        await lib.runFileControl {}
        let autoCall = calls.withLock { $0.last }
        #expect(autoCall?.lp == -1)
        #expect(autoCall?.gain == 6)

        // 3. PCM next must NOT clobber global gDSDPCMGainDb to 0.
        session.setDSDPCMLowPass(.khz30)
        await lib.startTask?.value
        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/c.flac"), info: pcmInfo()),
        ]
        calls.withLock { $0.removeAll() }
        lib.preArmedNext = nil
        lib.syncPreArmedNext()
        await lib.runFileControl {}
        let pcmNextCall = calls.withLock { $0.last }
        #expect(pcmNextCall?.lp == -30_000)
        #expect(pcmNextCall?.gain == 6)

        // 4. Unprobed next (info == nil) must NOT clobber global gDSDPCMGainDb to 0.
        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/a.dsf"), info: dsdInfo()),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/unprobed.dsf"), info: nil),
        ]
        calls.withLock { $0.removeAll() }
        lib.preArmedNext = nil
        lib.syncPreArmedNext()
        await lib.runFileControl {}
        let unprobedCall = calls.withLock { $0.last }
        #expect(unprobedCall?.lp == -30_000)
        #expect(unprobedCall?.gain == 6)
    }

    @Test func handoffHardwareToSoftwareWithDSPOnRespectsMuteAndZeroDetent() {
        let control = installManualControl()
        defer {
            clearManualControl()
            quantap_source_to_sink_test_clear_slots()
        }
        let session = makeAppleMusicSoftVolSession()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            session.pipeModeTask?.cancel()
            session.output.armRendererURITask.cancel()
        }
        session.dsp.setIsUpsamplingEnabled(true)
        session.volume.hardwareVolumeAvailable = true
        session.volume.outputVolumeMode = .software
        session.volume.outputVolume = 0.5
        session.volume.outputMuted = true
        #expect(session.volume.usesDSPSoftwareVolume)

        // Muted USB -> software handoff with DSP ON must stay silent (no 0 dBFS unmute blast).
        session.volume.handoffHardwareToSoftware()
        _ = control.loop.pump()
        let mutedSnap = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop())
        #expect(abs(mutedSnap.volumeGain) < 1e-6)
        #expect(abs(mutedSnap.gainTarget) < 1e-6)
        #expect(((session.dsp.lastPushedLoudnessCode >> 32) & 0xFFFF) == 1)

        // 0% volume detent (unmuted) must also stay silent.
        session.volume.outputMuted = false
        session.volume.outputVolume = 0.0
        session.volume.handoffHardwareToSoftware()
        _ = control.loop.pump()
        let zeroSnap = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop())
        #expect(abs(zeroSnap.volumeGain) < 1e-6)
        #expect(abs(zeroSnap.gainTarget) < 1e-6)
        #expect(((session.dsp.lastPushedLoudnessCode >> 32) & 0xFFFF) == 1)

        // Unmuted non-zero handoff with DSP ON encodes DSP attenuation and converges DAC to 1.0 when idle.
        session.volume.outputVolume = 0.5
        session.volume.handoffHardwareToSoftware()
        _ = control.loop.pump()
        let activeSnap = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop())
        #expect(((session.dsp.lastPushedLoudnessCode >> 32) & 0xFFFF) >= 2)
        #expect(abs(activeSnap.volumeGain - 1.0) < 1e-5)
    }
}
