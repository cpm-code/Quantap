@testable import Quantap
import Testing

@MainActor
final class SignalPathFeatureHarness {
    let session: StreamSession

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
        session.music.lastMusicFormat = fmt
        session.inputFormat = fmt
        session.format = fmt
        session.tapIOFormat = fmt
        session.lan.setDLNAFormat(fmt)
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
            session.devices.setSelectedMonitorID(2) // preview DAC id from seedPreviewLayout
        }
        return self
    }

    func givenVolumeDAC() -> Self {
        session.volume.hardwareVolumeAvailable = true
        session.volume.outputVolumeMode = .hardware
        return self
    }

    func givenPlayingLock() -> Self {
        session.setIsStreaming(true)
        session.phase = .playing
        session.gridHuntState = .playing
        session.music.setMusicPlaying(true)
        session.reclockPhase = .ready
        session.telemetry.tapSilent = false
        return self
    }

    func givenHunting() -> Self {
        session.setIsStreaming(true)
        session.phase = .playing
        session.gridHuntState = .hunting
        session.music.setMusicPlaying(true)
        session.reclockPhase = .matching
        return self
    }

    func givenDSPOff() -> Self {
        session.dsp.setIsUpsamplingEnabled(false)
        session.dsp.setUpsampleMultiplier(1)
        session.dspAB.dspABPEQSlot = .bypass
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

    func givenPEQBypass() -> Self {
        session.dspAB.dspABPEQSlot = .bypass
        session.dspAB.dspToneABBypass = false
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

    var path: SignalPathSnapshot {
        session.signalPathSnapshot
    }

    func usbSetsForDSPOffToggle(mixLive: Bool) -> Int {
        Int(quantap_dsp_off_restamp_usb_sets_per_off_toggle(mixLive ? 1 : 0))
    }
}
