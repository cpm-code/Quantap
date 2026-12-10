import CoreAudio
@testable import Quantap
import XCTest

@MainActor
final class SignalPathFeatureHarness {
    let session: StreamSession
    var handoff: OpaquePointer?
    let ioProcFrames = Int(quantapTapIOProcFrames)

    let gridMaterialLSB: Float = .init(Double(0x12_3456) / Double(AudioFormatAnalyzer.scale24))

    init(layout: StreamSession.PreviewLayout = .streaming) {
        session = StreamSession(preview: layout)
    }

    deinit {
        quantap_source_to_sink_test_set_chrome(nil, nil)
    }

    /// Source chrome that only mirrors the session's sliding flags, so the
    /// host app's own Source→Sink slot cannot repaint the given lock state.
    @discardableResult
    func givenSlidingOnlySourceChrome() -> Self {
        var source = QuantapSourceToSinkSourceChrome()
        source.paintSlidingOnly = 1
        source.slidingOn = session.telemetry.tapSlidingGridOn ? 1 : 0
        source.slidingOff = session.telemetry.tapSlidingGridOff ? 1 : 0
        source.slidingBuilding = session.telemetry.tapSlidingGridBuilding ? 1 : 0
        quantap_source_to_sink_test_set_chrome(nil, &source)
        return self
    }

    @discardableResult
    func givenMixRate(_ hz: Double) -> Self {
        let depth = max(session.music.lastMusicFormat.bitDepth, 16)
        let fmt = StreamFormat(sampleRate: hz, bitDepth: depth, channels: 2)
        session.devices.loopbackSampleRate = hz
        session.devices.tapSampleRate = hz
        session.devices.deviceSampleRate = hz
        session.music.lastMusicFormat = fmt
        session.inputFormat = fmt
        session.format = fmt
        session.tapIOFormat = fmt
        session.lan.dlnaFormat = fmt
        session.gridLockedHz = hz
        session.gridHuntCandidateHz = hz
        session.devices.loopbackSampleRate = hz
        session.devices.tapSampleRate = hz
        return self
    }

    func givenSink(name: String) -> Self {
        session.devices.monitorOutputName = name
        session.devices.monitorOutputName = name
        if session.devices.selectedMonitorID == 0 {
            session.devices.selectedMonitorID = 2 // preview DAC id from seedPreviewLayout
        }
        return self
    }

    func givenVolumeDAC() -> Self {
        session.volume.hardwareVolumeAvailable = true
        session.volume.outputVolumeMode = .hardware
        return self
    }

    func givenVolumeSoftware() -> Self {
        session.volume.hardwareVolumeAvailable = true
        session.volume.outputVolumeMode = .software
        return self
    }

    func givenPlayingLock() -> Self {
        session.isStreaming = true
        session.phase = .playing
        session.gridHuntState = .playing
        session.music.musicPlaying = true
        session.reclockPhase = .ready
        session.telemetry.tapSilent = false
        return self
    }

    func givenHunting() -> Self {
        session.isStreaming = true
        session.phase = .playing
        session.gridHuntState = .hunting
        session.music.musicPlaying = true
        session.reclockPhase = .matching
        return self
    }

    func givenDSPOff() -> Self {
        session.dsp.isUpsamplingEnabled = false
        session.dsp.upsampleMultiplier = 1
        session.dspAB.dspABPEQSlot = .bypass
        return self
    }

    @discardableResult
    func givenDSPFIR(multiplier: Int, presetName: String = "MQT") -> Self {
        let mode: DSPMultiplierMode = switch max(multiplier, 1) {
        case 2: .times2
        case 8: .times8
        case 16: .times16
        default: .times4
        }
        session.dsp.isUpsamplingEnabled = true
        session.dsp.upsampleMultiplierMode = mode
        session.dsp.upsampleMultiplier = Int(mode.rawValue)
        session.dsp.upsampleFilterLength = DSPSincKernel.TapLength.k16
        session.dsp.dspPhase = .linear
        session.dsp.dspConvolve = .halfband
        session.dspAB.dspABPEQSlot = .bypass
        let config = DSPUserConfig(
            id: UUID(),
            name: presetName,
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: mode,
            taps: session.dsp.upsampleFilterLength,
            phase: session.dsp.dspPhase,
            passband: session.dsp.dspPassband,
            allowImaging: session.dsp.dspAllowImaging, prototype: session.dsp.dspPrototype,
            phaseMath: session.dsp.dspPhaseMath, hybridSplit: session.dsp.dspHybridSplit, convolve: .halfband
        )
        session.dsp.dspUserConfigs = [config]
        return self
    }

    func givenMusicLossless100(soundCheck: Bool = false) -> Self {
        session.music.applyMusicPlaybackSnapshot(
            MusicPlaybackSnapshot(
                losslessEnabled: true, streamQuality: .lossless, downloadQuality: .lossless,
                atmos: .off, soundCheck: soundCheck, eqEnabled: false, soundVolume: 100
            )
        )
        return self
    }

    func givenMusicSoundCheckOn() -> Self {
        givenMusicLossless100(soundCheck: true)
    }

    func givenPEQBypass() -> Self {
        session.dspAB.dspABPEQSlot = .bypass
        session.dspAB.dspToneABBypass = false
        return self
    }

    func givenPEQLive(shaping: Bool = true) -> Self {
        session.dspAB.dspABPEQSlot = .live
        session.dspAB.dspToneABBypass = false
        if shaping {
            session.dsp.dspTone = .shippedTilt()
        } else {
            session.dsp.dspTone = .default
        }
        return self
    }

    @discardableResult
    func givenPipeCeiling(
        dac: RendererCapabilities,
        remote: RendererCapabilities = .unknown,
        remoteArmed: Bool = false,
        localDACArmed: Bool = true,
        remoteName: String? = nil,
        dacName: String? = nil
    ) -> Self {
        session.output.pipeCeiling = PipeCeiling.publish(
            remote: remote,
            dac: dac,
            remoteArmed: remoteArmed,
            localDACArmed: localDACArmed,
            remoteName: remoteName,
            dacName: dacName ?? session.devices.monitorOutputName,
            previousGeneration: session.output.pipeCeiling.generation
        )
        session.output.rendererCaps = session.output.pipeCeiling.caps
        return self
    }

    func whenFeedIOProcUntilSourceProven(
        maxIOProcs: Int = 64,
        file: StaticString = #filePath,
        line: UInt = #line
    ) throws {
        let ptr = try XCTUnwrap(handoff, "call whenArmTapIOProc first", file: file, line: line)
        var proved = false
        for _ in 0..<maxIOProcs {
            pushGridIOProc(handoff: ptr)
            session.syncCaptureUI()
            if session.captureChrome.showsBitPerfect {
                proved = true
                break
            }
        }
        XCTAssertTrue(
            proved,
            "IOProc must climb slidingOn so CaptureChrome.showsBitPerfect (got slidingOn=\(session.telemetry.tapSlidingGridOn) silent=\(session.telemetry.tapSilent) payload=\(session.captureModel.tapPayloadKind) grid=\(session.gridHuntState))",
            file: file,
            line: line
        )
    }

    func whenFeedIOProcPacks(_ count: Int, file: StaticString = #filePath, line: UInt = #line) throws {
        let ptr = try XCTUnwrap(handoff, "call whenArmTapIOProc first", file: file, line: line)
        for _ in 0..<count {
            pushGridIOProc(handoff: ptr)
            session.syncCaptureUI()
        }
    }

    func whenSyncChrome(sinkName: String? = nil) {
        session.syncCaptureUI()
        if let sinkName {
            whenRestampSink(sinkName)
        }
    }

    @discardableResult
    func whenRestampSink(_ name: String) -> Self {
        session.devices.monitorOutputName = name
        session.devices.monitorOutputName = name
        return self
    }

    @discardableResult
    func whenToggleDSPFIR(multiplier: Int, presetName: String = "MQT") -> Self {
        _ = givenDSPFIR(multiplier: multiplier, presetName: presetName)
        return whenAttachLiveDSPPipelineForHonesty()
    }

    @discardableResult
    func whenToggleDSPOff() -> Self {
        _ = givenDSPOff()
        return whenAttachLiveDSPPipelineForHonesty()
    }

    @discardableResult
    func whenAttachLiveDSPPipelineForHonesty() -> Self {
        session.pushDSPSettingsToCapture()
        return self
    }

    var path: SignalPathSnapshot {
        session.signalPathSnapshot
    }

    // Bit-perfect pack→DACIntegerFill remains SyntheticTapPipelineTests.

    func softKeepForAlbumCadenceTwitch(
        lockedHz: Double,
        cadenceAlive: Bool,
        bitPerfect: Bool = false,
        gridClean: Bool = false,
        sessionOwnsLockRate: Bool = true
    ) -> Bool {
        let a = TrackRateIdentity.make(
            persistentID: nil, trackKey: "Album\u{1e}A"
        )!
        let b = TrackRateIdentity.make(
            persistentID: nil, trackKey: "Album\u{1e}B"
        )!
        return TrackRateRace.softKeep(bitPerfect: bitPerfect, clean: gridClean, cadenceAlive: cadenceAlive, ownsLock: sessionOwnsLockRate, locked: lockedHz, prev: a, next: b, albumUnchanged: true)
    }

    func usbSetsForDSPOffToggle(mixLive: Bool) -> Int {
        Int(quantap_dsp_off_restamp_usb_sets_per_off_toggle(mixLive ? 1 : 0))
    }

    func usbSetsForOffAcrossGenerations(_ n: Int, mixLive: Bool = true) -> Int {
        Int(quantap_dsp_off_restamp_usb_sets_across_generations(Int32(n), mixLive ? 1 : 0))
    }

    func whenCadence(at hz: Double, lost: Bool = false) -> Self {
        self
    }

    func pushGridIOProc(handoff: OpaquePointer) {
        let frames = ioProcFrames
        var left = [Float](repeating: gridMaterialLSB, count: frames)
        var right = [Float](repeating: gridMaterialLSB, count: frames)
        left.withUnsafeMutableBufferPointer { lBuf in
            right.withUnsafeMutableBufferPointer { rBuf in
                guard let lp = lBuf.baseAddress, let rp = rBuf.baseAddress else { return }
                let bytes = UInt32(frames * MemoryLayout<Float>.size)
                let storage = AudioBufferList.allocate(maximumBuffers: 2)
                defer { storage.unsafeMutablePointer.deallocate() }
                storage[0] = AudioBuffer(
                    mNumberChannels: 1,
                    mDataByteSize: bytes,
                    mData: UnsafeMutableRawPointer(lp)
                )
                storage[1] = AudioBuffer(
                    mNumberChannels: 1,
                    mDataByteSize: bytes,
                    mData: UnsafeMutableRawPointer(rp)
                )
                let status = quantapTapIOProc(
                    0,
                    nil,
                    UnsafePointer(storage.unsafeMutablePointer),
                    nil,
                    nil,
                    nil,
                    UnsafeMutableRawPointer(handoff)
                )
                XCTAssertEqual(status, noErr, "quantapTapIOProc")
            }
        }
        // Drain so prove/chrome reads cannot race the pack thread.
        quantap_tap_handoff_drain(handoff)
    }
}
