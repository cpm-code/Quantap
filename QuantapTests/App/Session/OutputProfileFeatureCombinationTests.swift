import Foundation
@testable import Quantap
import Synchronization
import Testing

@Suite("Output Profile Feature Combinations", .serialized)
@MainActor
struct OutputProfileFeatureCombinationTests {
    private static let sharedDefaultsKeys: [String] = [
        StreamSession.localDACEndpointByUIDKey,
        StreamSession.isUpsamplingEnabledKey,
        StreamSession.upsampleMultiplierModeKey,
        StreamSession.dspOutputBitsKey,
        StreamSession.dacPhysicalBitsKey,
        StreamSession.outputVolumeKey,
        StreamSession.rendererProfilesKey,
        StreamSession.lastRemoteRendererProfileKey,
        StreamSession.outputProfilesKey,
        StreamSession.activeOutputProfileByEndpointKey,
        StreamSession.lanMonitorEnabledKey,
        StreamSession.dspToneCurveKey,
        StreamSession.dspLoudnessEnabledKey,
        StreamSession.replayGainModeKey,
        StreamSession.replayGainPreventClippingKey,
        StreamSession.upsampleFilterLengthKey,
        StreamSession.dspPhaseKey,
        StreamSession.dspPassbandKey,
        StreamSession.dspAllowImagingKey,
        StreamSession.dspPrototypeKey,
        StreamSession.dspPhaseMathKey,
        StreamSession.dspHybridSplitKey,
        StreamSession.dspConvolveKey,
        StreamSession.dspSoloDeltaKey,
    ]

    private func snapshotSharedDefaults() -> [String: Any] {
        let defaults = AppSettingsStore.defaults
        var out: [String: Any] = [:]
        for key in Self.sharedDefaultsKeys {
            if let value = defaults.object(forKey: key) { out[key] = value }
        }
        return out
    }

    private func restoreSharedDefaults(_ saved: [String: Any]) {
        let defaults = AppSettingsStore.defaults
        for key in Self.sharedDefaultsKeys {
            if let value = saved[key] { defaults.set(value, forKey: key) } else { defaults.removeObject(forKey: key) }
        }
    }

    private func makeIsolatedDefaults() throws -> (UserDefaults, String) {
        let suite = "com.quantap.tests.output-profile-combos.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defaults.removePersistentDomain(forName: suite)
        return (defaults, suite)
    }

    private func makeLocalDACSession(
        uid: String = "usb:combo-dac-\(UUID().uuidString)",
        id: UInt32 = 42,
        rates: [Double] = [44_100, 88_200, 176_400, 192_000, 352_800, 705_600],
        bitDepths: [Int] = [24, 32]
    ) -> StreamSession {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        let dev = HALAudioDevice(id: id, name: "Combo DAC", uid: uid, inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(id)
        session.devices.monitorOutputName = dev.name
        session.devices.dacCaps = RendererCapabilities(rates: rates, bitDepths: bitDepths, channels: 2)
        session.devices.setDoPEnabledByDACUID([uid: true])
        session.localLibrary.persistsQueueState = false
        session.playbackEngine.upstreamSourceSetter = { _ in }
        return session
    }

    private func makeRenderer(name: String, udn: String, hostPort: Int, withControlURL: Bool = true) throws -> DLNARenderer {
        try DLNARenderer(
            name: name,
            location: #require(URL(string: "http://127.0.0.1:\(hostPort)/desc.xml")),
            controlURL: withControlURL ? URL(string: "http://127.0.0.1:\(hostPort)/ctl") : nil,
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: udn
        )
    }

    private func makeCustomDSP(outputBits: DSPOutputPick = .bits24) -> OutputProfileCustomDSP {
        OutputProfileCustomDSP(
            filterLength: DSPSincKernel.TapLength.k16,
            phase: .minimum,
            passband: .default,
            allowImaging: false,
            prototype: .default,
            phaseMath: .default,
            hybridSplit: .default,
            convolve: DSPCompatible.clampConvolve(.default, phase: .minimum),
            outputBits: outputBits
        )
    }

    private func makeIRMeta(id: UUID, name: String) -> DSPToneConvolution {
        DSPToneConvolution(
            id: id, name: name, fileName: "\(name).wav",
            fileSampleRate: 48_000, channelCount: 1, tapCountAtFileRate: 2
        )
    }

    private func makeProfile(
        name: String,
        endpointKey: String?,
        dspEnabled: Bool,
        mode: DSPMultiplierMode = .auto,
        toneConfigID: UUID? = nil,
        toneEnabled: Bool = false,
        customToneCurve: DSPToneCurve? = nil,
        customDSPConfig: OutputProfileCustomDSP? = nil,
        crossfeedCode: Int32 = 0
    ) -> OutputProfile {
        OutputProfile(
            id: UUID(), name: name, endpointKey: endpointKey,
            dspEnabled: dspEnabled, dspMultiplierMode: mode,
            dspConfigID: nil, toneConfigID: toneConfigID, toneEnabled: toneEnabled,
            customToneCurve: customToneCurve, customDSPConfig: customDSPConfig,
            crossfeedCode: crossfeedCode, loudnessEnabled: false
        )
    }

    private func makeRGTrack(path: String, gainDb: Double, peak: Double = 0.9) -> LocalQueueItem {
        let rg = ReplayGainTags(trackGainDb: gainDb, albumGainDb: nil, trackPeak: peak, albumPeak: nil)
        let meta = LocalAudioTrackMetadata(
            title: "Track", artist: "Artist", album: "Album", albumArtist: "",
            year: "", genre: "", trackNumber: 1, trackTotal: 1, discNumber: 1,
            coverData: nil, coverMime: "", replayGain: rg
        )
        let info = LocalAudioFileInfo(sampleRate: 48_000, bitsPerSample: 24, channels: 2, totalFrames: 48_000 * 60, codec: "FLAC")
        return LocalQueueItem(url: URL(fileURLWithPath: path), info: info, metadata: meta)
    }

    private func makeIRCurve(id: UUID, name: String) -> DSPToneCurve {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.convolution = makeIRMeta(id: id, name: name)
        return curve
    }

    private func tearDown(_ session: StreamSession, savedDefaults: [String: Any], isolated: (UserDefaults, String)? = nil) {
        session.output.armRendererURITask.cancel()
        session.localLibrary.stop()
        session.http.stop()
        quantap_source_to_sink_test_clear_slots()
        if let isolated { isolated.0.removePersistentDomain(forName: isolated.1) }
        restoreSharedDefaults(savedDefaults)
    }

    private final class StartLogBox: Sendable {
        let storage = Mutex<[(path: String, dopEnabled: Bool, nextPath: String?, nextDoP: Bool)]>([])
        func withLock<R: Sendable>(_ body: (inout sending [(path: String, dopEnabled: Bool, nextPath: String?, nextDoP: Bool)]) -> sending R) -> R {
            storage.withLock(body)
        }
    }

    private final class NextLogBox: Sendable {
        let storage = Mutex<[(path: String?, dopEnabled: Bool)]>([])
        func withLock<R: Sendable>(_ body: (inout sending [(path: String?, dopEnabled: Bool)]) -> sending R) -> R {
            storage.withLock(body)
        }
    }

    private func installSpyBridge(sampleRate: Double = 176_400) -> (
        FilePlaybackControlBridge,
        StartLogBox,
        NextLogBox
    ) {
        let starts = StartLogBox()
        let nexts = NextLogBox()
        let state = Mutex((active: false, paused: false, sampleRate: sampleRate, isDoP: false, transitionGen: UInt64(1)))
        let bridge = FilePlaybackControlBridge(
            start: { path, nextPath, _, _, _, _, _, startPaused, dopEnabled, nextDoP, _, _ in
                starts.withLock { $0.append((path, dopEnabled, nextPath, nextDoP)) }
                state.withLock {
                    $0.active = true
                    $0.paused = startPaused
                    $0.isDoP = dopEnabled
                    $0.transitionGen &+= 1
                }
                return true
            },
            stop: { state.withLock { $0.active = false; $0.paused = false; $0.isDoP = false } },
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
            setNext: { path, dopEnabled, _, _ in
                nexts.withLock { $0.append((path, dopEnabled)) }
                return true
            },
            status: {
                let s = state.withLock { $0 }
                return LocalFilePlaybackStatus(
                    active: s.active, paused: s.paused, formatSwitchPending: false, reachedEOF: false,
                    sampleRate: s.sampleRate, currentFrame: 0, totalFrames: 176_400 * 60,
                    transitionGen: s.transitionGen, isDoP: s.isDoP
                )
            }
        )
        return (bridge, starts, nexts)
    }

    private func waitForFileControl(_ lib: LocalLibraryController) async {
        await lib.startTask?.value
        await lib.reconfigureTask?.value
        await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
            lib.fileControlQueue.async { cont.resume() }
        }
    }

    @Test func switchingFromDSPOnProfileToDSPOffProfileEnablesDoPAndRestartsDSDPlayback() async throws {
        let saved = snapshotSharedDefaults()
        let iso = try makeIsolatedDefaults()
        let session = makeLocalDACSession()
        defer { tearDown(session, savedDefaults: saved, isolated: iso) }

        let (bridge, starts, _) = installSpyBridge()
        let lib = session.localLibrary
        lib.fileBridge = bridge
        session.playbackEngine.switchSource(to: .localFiles)

        let dsdInfo = LocalAudioFileInfo(sampleRate: 176_400, bitsPerSample: 24, channels: 2, totalFrames: 176_400 * 60, codec: "DSD64")
        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/test.dsf"), info: dsdInfo, metadata: nil)]
        lib.currentIndex = 0

        let key = try #require(session.activeOutputEndpointKey)
        let dspOn = makeProfile(name: "DSP On", endpointKey: key, dspEnabled: true, mode: .times2)
        let bitPerfect = makeProfile(name: "Bit-Perfect", endpointKey: key, dspEnabled: false)
        session.dsp.setOutputProfiles([dspOn, bitPerfect])
        session.selectOutputProfile(dspOn, defaults: iso.0)

        lib.startQueueItem(at: 0)
        await waitForFileControl(lib)
        #expect(lib.isPlaying)
        #expect(!lib.isDoPActive)
        #expect(starts.withLock { $0.count == 1 && $0[0].dopEnabled == false })

        session.selectOutputProfile(bitPerfect, defaults: iso.0)
        await waitForFileControl(lib)

        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(lib.isDoPActive)
        #expect(starts.withLock { $0.count == 2 && $0[1].dopEnabled == true })
        #expect(abs(session.format.sampleRate - 176_400) < 1.0)
        #expect(session.format.bitDepth == 24)
    }

    @Test func switchingFromDSPOffProfileToDSPOnProfileExitsDoPAndRestoresSoftwareVolume() async throws {
        let saved = snapshotSharedDefaults()
        let iso = try makeIsolatedDefaults()
        let session = makeLocalDACSession()
        defer { tearDown(session, savedDefaults: saved, isolated: iso) }

        let (bridge, starts, _) = installSpyBridge()
        let lib = session.localLibrary
        lib.fileBridge = bridge
        session.playbackEngine.switchSource(to: .localFiles)
        session.volume.hardwareVolumeAvailable = false
        session.volume.outputVolumeMode = .software
        session.volume.outputVolumeSafetyPercent = 100
        session.volume.setOutputVolume(0.68, snapToPercent: false, persist: false)

        let dsdInfo = LocalAudioFileInfo(sampleRate: 176_400, bitsPerSample: 24, channels: 2, totalFrames: 176_400 * 60, codec: "DSD64")
        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/music/test.dsf"), info: dsdInfo, metadata: nil)]
        lib.currentIndex = 0

        let key = try #require(session.activeOutputEndpointKey)
        let bitPerfect = makeProfile(name: "Bit-Perfect", endpointKey: key, dspEnabled: false)
        let dspOn = makeProfile(name: "DSP On", endpointKey: key, dspEnabled: true, mode: .times2)
        session.dsp.setOutputProfiles([bitPerfect, dspOn])
        session.selectOutputProfile(bitPerfect, defaults: iso.0)

        lib.startQueueItem(at: 0)
        await waitForFileControl(lib)
        #expect(lib.isDoPActive)
        #expect(session.volume.isDoPSoftwareVolumeLocked)

        session.selectOutputProfile(dspOn, defaults: iso.0)
        await waitForFileControl(lib)

        #expect(session.dsp.isUpsamplingEnabled)
        #expect(!lib.isDoPActive)
        #expect(!session.volume.isDoPSoftwareVolumeLocked)
        #expect(starts.withLock { $0.count == 2 && $0[0].dopEnabled == true && $0[1].dopEnabled == false })
        #expect(abs(session.volume.outputVolume - 0.68) < 1e-6)
        session.volume.setOutputVolume(0.42, snapToPercent: false, persist: false)
        #expect(abs(session.volume.outputVolume - 0.42) < 1e-6)
    }

    @Test func switchingProfileDuringPCMTrackWithNextDSDTrackUpdatesPreArmedNextDoPFlag() async throws {
        let saved = snapshotSharedDefaults()
        let iso = try makeIsolatedDefaults()
        let session = makeLocalDACSession()
        defer { tearDown(session, savedDefaults: saved, isolated: iso) }

        let (bridge, starts, nexts) = installSpyBridge(sampleRate: 44_100)
        let lib = session.localLibrary
        lib.fileBridge = bridge
        session.playbackEngine.switchSource(to: .localFiles)

        let pcmInfo = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 60, codec: "FLAC")
        let dsdInfo = LocalAudioFileInfo(sampleRate: 176_400, bitsPerSample: 24, channels: 2, totalFrames: 176_400 * 60, codec: "DSD64")
        let nextPath = "/music/next.dsf"
        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/first.flac"), info: pcmInfo, metadata: nil),
            LocalQueueItem(url: URL(fileURLWithPath: nextPath), info: dsdInfo, metadata: nil),
        ]
        lib.currentIndex = 0

        let key = try #require(session.activeOutputEndpointKey)
        let dspOn = makeProfile(name: "DSP On", endpointKey: key, dspEnabled: true, mode: .times2)
        let bitPerfect = makeProfile(name: "Bit-Perfect", endpointKey: key, dspEnabled: false)
        session.dsp.setOutputProfiles([dspOn, bitPerfect])
        session.selectOutputProfile(dspOn, defaults: iso.0)

        lib.startQueueItem(at: 0)
        await waitForFileControl(lib)
        #expect(starts.withLock { $0.count == 1 && $0[0].nextDoP == false })
        #expect(lib.preArmedNext == LocalLibraryController.PreArmedNext(path: nextPath, dopEnabled: false))

        session.selectOutputProfile(bitPerfect, defaults: iso.0)
        await waitForFileControl(lib)
        #expect(lib.preArmedNext == LocalLibraryController.PreArmedNext(path: nextPath, dopEnabled: true))
        #expect(nexts.withLock { $0.last?.path == nextPath && $0.last?.dopEnabled == true })

        session.selectOutputProfile(dspOn, defaults: iso.0)
        await waitForFileControl(lib)
        #expect(lib.preArmedNext == LocalLibraryController.PreArmedNext(path: nextPath, dopEnabled: false))
        #expect(nexts.withLock { $0.last?.path == nextPath && $0.last?.dopEnabled == false })
    }

    @Test func remoteRendererWithLANMonitorFullHandshakePreservesBoundProfileAndCustomOutputBits() throws {
        let saved = snapshotSharedDefaults()
        let iso = try makeIsolatedDefaults()
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer { tearDown(session, savedDefaults: saved, isolated: iso) }

        let dacUID = "usb:handshake-dac-\(UUID().uuidString)"
        let dev = HALAudioDevice(id: 91, name: "Handshake DAC", uid: dacUID, inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(91)
        session.devices.monitorOutputName = dev.name
        session.lan.setOutputModeState(.localDAC)
        session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(
            dspEnabled: false, dspMultiplierMode: 0,
            dspOutputBits: DSPOutputPick.follow.storedInt, crossfeedCode: 0
        ))

        let renderer = try makeRenderer(name: "Remote Handshake", udn: "uuid:remote-hs-\(UUID().uuidString)", hostPort: 1)
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(true)
        #expect(!session.usesLocalDACEndpointPrefs)

        let remoteProfile = makeProfile(
            name: "Remote · Custom 24",
            endpointKey: OutputProfile.rendererEndpointKey(profileKey: renderer.profileKey),
            dspEnabled: true, mode: .times8,
            customDSPConfig: makeCustomDSP(outputBits: .bits24), crossfeedCode: 2
        )
        session.dsp.setOutputProfiles([remoteProfile])
        session.selectOutputProfile(remoteProfile, defaults: iso.0)

        var pushedCrossfeed: Int32 = -1
        session.syncLocalDACEndpointPrefs()
        session.restoreDSPCrossfeedForOutput(pushLive: { pushedCrossfeed = $0 })
        session.reconcileDSPWithEndpoint()
        session.applyProfileDSPIntent()

        let records = LocalDACEndpointRecord.records(from: AppSettingsStore.defaults.data(forKey: StreamSession.localDACEndpointByUIDKey))
        let storedDAC = LocalDACEndpointRecord.record(in: records, uid: dacUID)
        #expect(storedDAC?.dspEnabled == false)
        #expect(storedDAC?.dspMultiplierMode == 0)
        #expect(storedDAC?.dspOutputBits == DSPOutputPick.follow.storedInt)
        #expect(storedDAC?.crossfeedCode == 0)
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.upsampleMultiplierMode == .times8)
        #expect(session.dsp.dspOutputBits == .bits24)
        #expect(session.dsp.dspCrossfeed == 2)
        #expect(pushedCrossfeed == 2)
    }

    @Test func remoteRendererProfileDSPOffNotOverriddenByReconcileOrApplyProfileDSPIntent() throws {
        let saved = snapshotSharedDefaults()
        let iso = try makeIsolatedDefaults()
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer { tearDown(session, savedDefaults: saved, isolated: iso) }

        let renderer = try makeRenderer(name: "Remote Off", udn: "uuid:remote-off-\(UUID().uuidString)", hostPort: 1)
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.rendererProfiles[renderer.profileKey] = RendererProfile(
            key: renderer.profileKey, name: renderer.name, dspEnabled: true, dspMultiplierMode: .times4
        )
        AppSettingsStore.defaults.set(true, forKey: StreamSession.isUpsamplingEnabledKey)

        let offProfile = makeProfile(
            name: "Remote · Bit-Perfect",
            endpointKey: OutputProfile.rendererEndpointKey(profileKey: renderer.profileKey),
            dspEnabled: false
        )
        session.dsp.setOutputProfiles([offProfile])
        session.selectOutputProfile(offProfile, defaults: iso.0)
        #expect(!session.dsp.isUpsamplingEnabled)

        session.reconcileDSPWithEndpoint()
        session.applyProfileDSPIntent()
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(session.activeOutputProfile?.id == offProfile.id)
    }

    @Test func adoptRemoteRendererWithBoundCustomOutputBitsPersistsAndRestoresAcrossSwitch() async throws {
        let saved = snapshotSharedDefaults()
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer { tearDown(session, savedDefaults: saved) }

        let rendererA = try makeRenderer(name: "Room A", udn: "uuid:adopt-a-\(UUID().uuidString)", hostPort: 1, withControlURL: false)
        let rendererB = try makeRenderer(name: "Room B", udn: "uuid:adopt-b-\(UUID().uuidString)", hostPort: 2, withControlURL: false)
        session.lan.setOutputModeState(.remoteRenderer)

        let profileA = makeProfile(
            name: "Room A · 24-bit",
            endpointKey: OutputProfile.rendererEndpointKey(profileKey: rendererA.profileKey),
            dspEnabled: true, mode: .times4, customDSPConfig: makeCustomDSP(outputBits: .bits24)
        )
        session.dsp.setOutputProfiles([profileA])
        session.dsp.setActiveOutputProfileByEndpoint([
            OutputProfile.rendererEndpointKey(profileKey: rendererA.profileKey): profileA.id,
        ])
        session.lan.rendererProfiles[rendererB.profileKey] = RendererProfile(
            key: rendererB.profileKey, name: rendererB.name,
            dspEnabled: false, dspMultiplierMode: .auto, dspOutputBits: DSPOutputPick.follow.storedInt
        )

        session.lan.adoptRemoteRenderer(rendererA, previous: nil, logOutput: false)
        #expect(session.dsp.dspOutputBits != .bits24)
        await session.output.armRendererURITask.join()
        #expect(session.dsp.dspOutputBits == .bits24)
        #expect(session.lan.rendererProfiles[rendererA.profileKey]?.dspOutputBits == DSPOutputPick.bits24.storedInt)

        session.lan.adoptRemoteRenderer(rendererB, previous: rendererA, logOutput: false)
        await session.output.armRendererURITask.join()
        session.setDSPOutputBits(DSPOutputPick.follow.storedInt)
        #expect(session.dsp.dspOutputBits == .follow)

        session.lan.adoptRemoteRenderer(rendererA, previous: rendererB, logOutput: false)
        await session.output.armRendererURITask.join()
        #expect(session.dsp.dspOutputBits == .bits24)
        #expect(session.lan.rendererProfiles[rendererA.profileKey]?.dspOutputBits == DSPOutputPick.bits24.storedInt)
    }

    @Test func applyingPEQOffProfileWithActiveRGAndABCompareBypassPreservesRGOnBothLanes() throws {
        let saved = snapshotSharedDefaults()
        let session = makeLocalDACSession()
        defer { tearDown(session, savedDefaults: saved) }

        session.localLibrary.queue = [makeRGTrack(path: "/music/rg.flac", gainDb: -5.5)]
        session.localLibrary.currentIndex = 0
        session.playbackEngine.switchSource(to: .localFiles)
        session.setReplayGainMode(.track)
        session.dsp.setIsUpsamplingEnabled(true)

        var shaping = DSPToneCurve.default
        shaping.on = true
        shaping.trimDb = -1.0
        session.dsp.dspTone = shaping
        session.syncReplayGainForActiveTrack()

        session.dspAB.abArmed = true
        session.dspAB.dspABInterpSlot = .live
        session.dspAB.dspABPEQSlot = .bypass
        session.reconcileCompareTone(rate: 48_000)

        let peqOff = makeProfile(name: "PEQ Off", endpointKey: session.activeOutputEndpointKey, dspEnabled: true, toneEnabled: false)
        session.applyOutputProfile(peqOff)

        #expect(!session.dsp.dspTone.on)
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -5.5) < 1e-9)
        let laneA = session.liveToneCurveForDSP
        let laneB = session.applyingActiveReplayGain(to: .default)
        #expect(laneA.on && abs(laneA.trimDb - -5.5) < 1e-9)
        #expect(laneB.on && abs(laneB.trimDb - -5.5) < 1e-9)

        var live = QuantapSourceToSinkLiveRun()
        session.dspAB.stageSourceToSinkControlAB(&live)
        #expect(live.abKind == Int32(quantapDSPABKindPEQCurve))
        #expect(live.abToneBypass == 0)
        #expect(live.compareToneGen >= 1)
    }

    @Test func applyingPEQOnProfileWithActiveRGAndABComparePresetMatchingProfileDisarmsPresetAndKeepsRG() throws {
        let saved = snapshotSharedDefaults()
        let session = makeLocalDACSession()
        defer { tearDown(session, savedDefaults: saved) }

        session.localLibrary.queue = [makeRGTrack(path: "/music/rg-peq.flac", gainDb: -4.5)]
        session.localLibrary.currentIndex = 0
        session.playbackEngine.switchSource(to: .localFiles)
        session.setReplayGainMode(.track)
        session.dsp.setIsUpsamplingEnabled(true)

        var presetCurve = DSPToneCurve.shippedTilt()
        presetCurve.on = true
        presetCurve.trimDb = -1.5
        let presetB = DSPToneUserConfig(id: UUID(), name: "Preset B", curve: presetCurve)
        session.dsp.dspToneUserConfigs = [presetB]
        session.syncReplayGainForActiveTrack()

        session.dsp.dspTone = .default
        session.dspAB.abArmed = true
        session.dspAB.dspABInterpSlot = .live
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = presetB.id
        session.reconcileCompareTone(rate: 48_000)

        let byID = makeProfile(
            name: "PEQ On ID", endpointKey: session.activeOutputEndpointKey,
            dspEnabled: true, toneConfigID: presetB.id, toneEnabled: true
        )
        session.applyOutputProfile(byID)
        #expect(session.dspAB.dspABPEQSlot == .live)
        #expect(session.dspAB.dspABPEQPresetID == nil)
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -4.5) < 1e-9)
        #expect(abs(session.liveToneCurveForDSP.trimDb - -6.0) < 1e-9)

        // Subcase B: customToneCurve matching Preset B's curve also disarms the A/B preset slot.
        session.dsp.dspTone = .default
        session.dspAB.abArmed = true
        session.dspAB.dspABInterpSlot = .live
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = presetB.id
        session.reconcileCompareTone(rate: 48_000)

        let byCustom = makeProfile(
            name: "PEQ On Custom", endpointKey: session.activeOutputEndpointKey,
            dspEnabled: true, toneEnabled: true, customToneCurve: presetCurve
        )
        session.applyOutputProfile(byCustom)
        #expect(session.dspAB.dspABPEQSlot == .live)
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -4.5) < 1e-9)
        #expect(abs(session.liveToneCurveForDSP.trimDb - -6.0) < 1e-9)
    }

    @Test func applyingDSPOffProfileClearsRGAndResetsABCompareHoldBypassPreset() {
        let saved = snapshotSharedDefaults()
        let session = makeLocalDACSession()
        defer { tearDown(session, savedDefaults: saved) }

        session.localLibrary.queue = [makeRGTrack(path: "/music/rg-off.flac", gainDb: -4.0)]
        session.localLibrary.currentIndex = 0
        session.playbackEngine.switchSource(to: .localFiles)
        session.setReplayGainMode(.track)
        session.dsp.setIsUpsamplingEnabled(true)
        session.syncReplayGainForActiveTrack()
        #expect(session.dsp.activeReplayGainDb != nil)

        let presetB = DSPToneUserConfig(id: UUID(), name: "Preset B", curve: .shippedSmallRoom())
        session.dsp.dspToneUserConfigs = [presetB]
        session.dspAB.abArmed = true
        session.dspAB.abMode = .abx
        session.dspAB.abListen = .b
        session.dspAB.dspABInterpSlot = .bypass
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = presetB.id
        session.reconcileCompareTone(rate: 48_000)

        session.applyOutputProfile(makeProfile(name: "Bit-Perfect", endpointKey: session.activeOutputEndpointKey, dspEnabled: false))

        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.activeReplayGainDb == nil)
        #expect(!session.dspAB.abArmed)
        #expect(session.dspAB.dspABInterpSlot == .live)
        #expect(session.dspAB.dspABPEQSlot == .live)
        #expect(session.dspAB.abListen == .a)
        #expect(session.dspAB.abCompareToneGen == 0)

        var live = QuantapSourceToSinkLiveRun()
        session.dspAB.stageSourceToSinkControlAB(&live)
        #expect(live.abOutput == Int32(quantapDSPABOutputLiveFIR))
        #expect(live.abKind == Int32(quantapDSPABKindNone))
        #expect(live.compareToneGen == 0)
    }

    @Test func applyingDSPOnProfileRestoresRGForCurrentTrack() throws {
        let saved = snapshotSharedDefaults()
        let session = makeLocalDACSession()
        defer { tearDown(session, savedDefaults: saved) }

        session.localLibrary.queue = [makeRGTrack(path: "/music/rg-on.flac", gainDb: -6.0, peak: 0.8)]
        session.localLibrary.currentIndex = 0
        session.playbackEngine.switchSource(to: .localFiles)
        session.setReplayGainMode(.track)
        session.dsp.setIsUpsamplingEnabled(false)
        session.syncReplayGainForActiveTrack()
        #expect(session.dsp.activeReplayGainDb == nil)

        session.applyOutputProfile(makeProfile(name: "DSP On", endpointKey: session.activeOutputEndpointKey, dspEnabled: true))

        #expect(session.dsp.isUpsamplingEnabled)
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -6.0) < 1e-9)
        #expect(session.liveToneCurveForDSP.on)
        #expect(abs(session.liveToneCurveForDSP.trimDb - -6.0) < 1e-9)
    }

    @Test func deletingOutputProfileRemovesOnDiskIRWhenUnreferenced() throws {
        let saved = snapshotSharedDefaults()
        let iso = try makeIsolatedDefaults()
        let session = makeLocalDACSession()
        let irID = UUID()
        try DSPConvolutionStore.save(id: irID, sampleRate: 48_000, left: [1.0, 0.0], right: nil)
        defer {
            DSPConvolutionStore.remove(id: irID)
            tearDown(session, savedDefaults: saved, isolated: iso)
        }

        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspTone = makeIRCurve(id: irID, name: "orphan")
        let profile = try #require(session.saveCurrentAsOutputProfile(name: "IR Orphan", bindToCurrentOutput: true, defaults: iso.0))

        session.dsp.dspTone = .default
        session.dsp.toneUndoStack = DSPToneUndoStack()
        #expect(FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: irID).path))

        session.deleteOutputProfile(id: profile.id, defaults: iso.0)
        #expect(!FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: irID).path))
    }

    @Test func deletingOutputProfileKeepsOnDiskIRWhenReferencedByAnotherProfileOrDuplicate() throws {
        let saved = snapshotSharedDefaults()
        let iso = try makeIsolatedDefaults()
        let session = makeLocalDACSession()
        let irID = UUID()
        try DSPConvolutionStore.save(id: irID, sampleRate: 48_000, left: [1.0, 0.0], right: nil)
        defer {
            DSPConvolutionStore.remove(id: irID)
            tearDown(session, savedDefaults: saved, isolated: iso)
        }

        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspTone = makeIRCurve(id: irID, name: "shared")
        let original = try #require(session.saveCurrentAsOutputProfile(name: "IR Orig", bindToCurrentOutput: true, defaults: iso.0))
        let duplicate = try #require(session.duplicateOutputProfile(id: original.id, as: "IR Dup", bindToCurrentOutput: true, defaults: iso.0))

        session.dsp.dspTone = .default
        session.dsp.toneUndoStack = DSPToneUndoStack()
        session.deleteOutputProfile(id: original.id, defaults: iso.0)
        #expect(FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: irID).path))

        session.deleteOutputProfile(id: duplicate.id, defaults: iso.0)
        #expect(!FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: irID).path))
    }

    @Test func deletingOutputProfileKeepsOnDiskIRWhenReferencedByUndoStack() throws {
        let saved = snapshotSharedDefaults()
        let iso = try makeIsolatedDefaults()
        let session = makeLocalDACSession()
        let irID = UUID()
        try DSPConvolutionStore.save(id: irID, sampleRate: 48_000, left: [1.0, 0.0], right: nil)
        defer {
            DSPConvolutionStore.remove(id: irID)
            tearDown(session, savedDefaults: saved, isolated: iso)
        }

        let curve = makeIRCurve(id: irID, name: "undo")
        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspTone = curve
        let profile = try #require(session.saveCurrentAsOutputProfile(name: "IR Undo", bindToCurrentOutput: true, defaults: iso.0))

        session.dsp.toneUndoStack = DSPToneUndoStack()
        _ = session.dsp.toneUndoStack.record(previous: curve, current: .default)
        session.dsp.dspTone = .default

        session.deleteOutputProfile(id: profile.id, defaults: iso.0)
        #expect(FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: irID).path))

        session.resetToneAndABForDefaultsReload()
        #expect(!FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: irID).path))
    }

    @Test func updatingActiveOutputProfileReleasesReplacedIRIfOrphanedAndKeepsIfShared() throws {
        let saved = snapshotSharedDefaults()
        let iso = try makeIsolatedDefaults()
        let session = makeLocalDACSession()
        let orphanID = UUID()
        let sharedID = UUID()
        try DSPConvolutionStore.save(id: orphanID, sampleRate: 48_000, left: [1.0, 0.0], right: nil)
        try DSPConvolutionStore.save(id: sharedID, sampleRate: 48_000, left: [0.5, 0.5], right: nil)
        defer {
            DSPConvolutionStore.remove(id: orphanID)
            DSPConvolutionStore.remove(id: sharedID)
            tearDown(session, savedDefaults: saved, isolated: iso)
        }

        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspTone = makeIRCurve(id: orphanID, name: "orphan-upd")
        _ = try #require(session.saveCurrentAsOutputProfile(name: "Orphan Active", bindToCurrentOutput: true, defaults: iso.0))

        session.dsp.dspTone = .default
        session.dsp.toneUndoStack = DSPToneUndoStack()
        session.updateActiveOutputProfileFromLive(defaults: iso.0)
        #expect(!FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: orphanID).path))

        session.dsp.dspTone = makeIRCurve(id: sharedID, name: "shared-upd")
        let sharedA = try #require(session.saveCurrentAsOutputProfile(name: "Shared A", bindToCurrentOutput: true, defaults: iso.0))
        _ = try #require(session.duplicateOutputProfile(id: sharedA.id, as: "Shared B", bindToCurrentOutput: true, defaults: iso.0))

        session.selectOutputProfile(sharedA, defaults: iso.0)
        session.dsp.dspTone = .default
        session.dsp.toneUndoStack = DSPToneUndoStack()
        session.updateActiveOutputProfileFromLive(defaults: iso.0)
        #expect(FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: sharedID).path))
    }

    @Test func matchedPresetProfilePersistsAndRestoresDSPOutputBits() throws {
        let saved = snapshotSharedDefaults()
        let iso = try makeIsolatedDefaults()
        let session = makeLocalDACSession()
        defer { tearDown(session, savedDefaults: saved, isolated: iso) }

        let mqt = DSPUserConfig(
            id: UUID(), name: "MQT", isUpsamplingEnabled: true, upsampleMultiplierMode: .times4,
            taps: DSPSincKernel.TapLength.k16, phase: .linear, passband: .default,
            allowImaging: false, prototype: .default, phaseMath: .default,
            hybridSplit: .default, convolve: .halfband
        )
        session.dsp.dspUserConfigs = [mqt]
        session.dsp.applyDSPUserConfig(mqt)
        session.setDSPOutputBits(DSPOutputPick.bits24.storedInt)

        let profile = try #require(session.saveCurrentAsOutputProfile(name: "MQT · 24-bit", bindToCurrentOutput: true, defaults: iso.0))
        #expect(profile.dspConfigID == mqt.id)
        #expect(profile.dspOutputBits == .bits24)
        #expect(!session.isActiveOutputProfileModified)

        session.devices.dacCaps = RendererCapabilities(
            rates: [44_100, 88_200, 176_400, 352_800, 705_600],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        session.output.rendererCaps = session.devices.dacCaps
        session.devices.dacPhysicalBits = .bits32
        session.setDSPOutputBits(DSPOutputPick.bits32.storedInt)
        #expect(session.dsp.dspOutputBits == .bits32)
        #expect(session.isActiveOutputProfileModified)

        session.selectOutputProfile(profile, defaults: iso.0)
        #expect(session.dsp.dspOutputBits == .bits24)
        #expect(!session.isActiveOutputProfileModified)

        let reloaded = OutputProfile.decodeList(from: iso.0.data(forKey: StreamSession.outputProfilesKey))
        #expect(reloaded.first(where: { $0.id == profile.id })?.dspOutputBits == .bits24)
    }

    @Test func downstreamConfigEqualsIgnoringDSDPCMDetectsPipeBitChanges() {
        let base = DownstreamPlaybackConfig(
            outputDevice: 77, endpointBits: 24, always24BitPipe: false, always32BitPipe: false,
            dspOn: false, multiplier: 1, dopEnabled: false, dsdLowPassHz: 30_000, dsdGainDb: 0
        )
        let dsdOnlyChanged = DownstreamPlaybackConfig(
            outputDevice: 77, endpointBits: 24, always24BitPipe: false, always32BitPipe: false,
            dspOn: false, multiplier: 1, dopEnabled: false, dsdLowPassHz: 70_000, dsdGainDb: 6
        )
        let pipe24Changed = DownstreamPlaybackConfig(
            outputDevice: 77, endpointBits: 24, always24BitPipe: true, always32BitPipe: false,
            dspOn: false, multiplier: 1, dopEnabled: false, dsdLowPassHz: 30_000, dsdGainDb: 0
        )
        let pipe32Changed = DownstreamPlaybackConfig(
            outputDevice: 77, endpointBits: 24, always24BitPipe: false, always32BitPipe: true,
            dspOn: false, multiplier: 1, dopEnabled: false, dsdLowPassHz: 30_000, dsdGainDb: 0
        )
        #expect(base.equalsIgnoringDSDPCM(dsdOnlyChanged))
        #expect(!base.equalsIgnoringDSDPCM(pipe24Changed))
        #expect(!base.equalsIgnoringDSDPCM(pipe32Changed))
    }
}
