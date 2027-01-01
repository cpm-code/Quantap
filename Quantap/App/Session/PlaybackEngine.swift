import AppKit
import Foundation
import Observation

struct DownstreamDSPKernelConfig: Equatable, Sendable {
    // periphery:ignore - compared via synthesized Equatable
    let filterLength: Int
    // periphery:ignore - compared via synthesized Equatable
    let phase: Int32
    // periphery:ignore - compared via synthesized Equatable
    let passband: Int32
    // periphery:ignore - compared via synthesized Equatable
    let allowImaging: Bool
    // periphery:ignore - compared via synthesized Equatable
    let prototype: Int32
    // periphery:ignore - compared via synthesized Equatable
    let phaseMath: Int32
    // periphery:ignore - compared via synthesized Equatable
    let hybridSplit: Int32
    // periphery:ignore - compared via synthesized Equatable
    let convolve: Int32
    // periphery:ignore - compared via synthesized Equatable
    let outputBits: Int32
}

struct DownstreamPlaybackConfig: Equatable, Sendable {
    let outputDevice: UInt32
    let endpointBits: Int32
    let always24BitPipe: Bool
    let always32BitPipe: Bool
    let dspOn: Bool
    let multiplier: Int32
    let outputMode: OutputMode
    let usesLocalDAC: Bool
    let remoteRendererID: String?
    let dspKernel: DownstreamDSPKernelConfig?
    let dopEnabled: Bool
    let dsdLowPassHz: Int32
    let dsdGainDb: Int32

    init(
        outputDevice: UInt32,
        endpointBits: Int32,
        always24BitPipe: Bool = false,
        always32BitPipe: Bool = false,
        dspOn: Bool,
        multiplier: Int32,
        outputMode: OutputMode = .localDAC,
        usesLocalDAC: Bool = true,
        remoteRendererID: String? = nil,
        dspKernel: DownstreamDSPKernelConfig? = nil,
        dopEnabled: Bool = false,
        dsdLowPassHz: Int32 = 0,
        dsdGainDb: Int32 = 0
    ) {
        self.outputDevice = outputDevice
        self.endpointBits = endpointBits
        self.always24BitPipe = always24BitPipe
        self.always32BitPipe = always32BitPipe
        self.dspOn = dspOn
        self.multiplier = multiplier
        self.outputMode = outputMode
        self.usesLocalDAC = usesLocalDAC
        self.remoteRendererID = remoteRendererID
        self.dspKernel = dspKernel
        self.dopEnabled = dopEnabled
        self.dsdLowPassHz = dsdLowPassHz
        self.dsdGainDb = dsdGainDb
    }

    func equalsIgnoringDSDPCM(_ other: DownstreamPlaybackConfig) -> Bool {
        outputDevice == other.outputDevice
            && endpointBits == other.endpointBits
            && always24BitPipe == other.always24BitPipe
            && always32BitPipe == other.always32BitPipe
            && dspOn == other.dspOn
            && multiplier == other.multiplier
            && outputMode == other.outputMode
            && usesLocalDAC == other.usesLocalDAC
            && remoteRendererID == other.remoteRendererID
            && dspKernel == other.dspKernel
            && dopEnabled == other.dopEnabled
    }
}

@MainActor
@Observable
final class PlaybackEngine {
    @ObservationIgnored weak var session: StreamSession?

    @ObservationIgnored let appleMusicSource = AppleMusicAudioSource()
    @ObservationIgnored let localFileSource = LocalFileAudioSource()
    @ObservationIgnored let syntheticTestSource = SyntheticTestAudioSource()
    @ObservationIgnored var upstreamSourceSetter: @Sendable (InputSourceMode) -> Void = { FilePlaybackBridge.setUpstreamSource($0) }
    @ObservationIgnored var beginSyntheticTapHandler: @Sendable ([Float], [Float], Double) -> Bool = { left, right, sampleRate in
        SourceToSinkDeadlineBridge.beginSyntheticTap(left: left, right: right, sampleRate: sampleRate)
    }

    @ObservationIgnored private var upstreamSourceGeneration: UInt64 = 0

    private(set) var activeSourceKind: AudioSourceKind = .appleMusic
    private(set) var preferredUserSource: InputSourceMode = .appleMusic

    init() {
        appleMusicSource.bind(engine: self)
        localFileSource.bind(engine: self)
        syntheticTestSource.bind(engine: self)
    }

    var activeSource: any AudioSource {
        source(for: activeSourceKind)
    }

    func source(for kind: AudioSourceKind) -> any AudioSource {
        switch kind {
        case .appleMusic: appleMusicSource
        case .localFiles: localFileSource
        case .syntheticTest: syntheticTestSource
        }
    }

    func restoreSavedSource(_ saved: InputSourceMode) {
        guard let session else { return }
        preferredUserSource = saved
        activeSourceKind = saved.audioSourceKind
        session.applyInputSourceMode(saved)
        if !session.isPreview {
            upstreamSourceSetter(saved)
        }
        if saved == .localFiles {
            localFileSource.activate(in: self)
        } else if !session.isPreview {
            session.localLibrary.deactivateNowPlaying()
        }
    }

    private func scheduleUpstreamSource(_ mode: InputSourceMode, afterLeavingLocalFiles: Bool) {
        guard let session else { return }
        upstreamSourceGeneration &+= 1
        let gen = upstreamSourceGeneration
        let setter = upstreamSourceSetter
        if afterLeavingLocalFiles, let pendingStop = session.localLibrary.stopTask {
            // Wait for queued bridge.stop() on fileControlQueue so upstream switch never races it.
            let task = Task { @MainActor [weak self] in
                await pendingStop.value
                guard let self, let session = self.session, gen == upstreamSourceGeneration, !Task.isCancelled else { return }
                await session.localLibrary.runFileControl {
                    setter(mode)
                }
            }
            session.teardownBag.replaceTask(task, forKey: "upstreamSourceSwitch")
            return
        }
        session.teardownBag.cancelTask(forKey: "upstreamSourceSwitch")
        setter(mode)
    }

    func switchSource(to mode: InputSourceMode) {
        guard let session else { return }
        let nextKind = mode.audioSourceKind
        guard preferredUserSource != mode || activeSourceKind != nextKind else { return }
        let bumpsViaModeChange = session.inputSource != mode
        if !bumpsViaModeChange {
            session.bumpSourceEpoch()
        }

        let diagnosticSnapshot: EngineDiagnosticSnapshot?
        if activeSourceKind == .syntheticTest
            || session.diagnostics.bitExactDiagnosticActive
            || session.diagnostics.bitExactDiagnosticSnapshot != nil {
            session.diagnostics.bitExactDiagnosticGeneration &+= 1
            session.diagnostics.teardownBag.cancelTask(forKey: "bitExactDiagnostic")
            session.diagnostics.setBitExactDiagnosticActive(false)
            session.diagnostics.bitExactDiagnosticEndsAt = nil
            diagnosticSnapshot = session.diagnostics.bitExactDiagnosticSnapshot
            session.diagnostics.bitExactDiagnosticSnapshot = nil
            session.diagnostics.bitExactDiagnosticPipeFormat = nil
        } else {
            diagnosticSnapshot = nil
        }

        let outgoing = activeSource
        outgoing.deactivate(in: self)
        resetDownstreamState()

        if let diagnosticSnapshot {
            _ = session.dsp.applyDiagnosticSnapshotImmediately(diagnosticSnapshot)
            session.log(.stream, "Bit tests ended (source switch) — DSP, Always-24/32, and volume restored")
        }

        preferredUserSource = mode
        activeSourceKind = nextKind
        session.applyInputSourceMode(mode)

        if !session.isPreview {
            scheduleUpstreamSource(mode, afterLeavingLocalFiles: outgoing.kind == .localFiles && mode == .appleMusic)
        }

        activeSource.activate(in: self)

        if !session.isPreview {
            AppSettingsStore.defaults.set(mode.rawValue, forKey: StreamSession.inputSourceKey)
        }
        session.syncReplayGainForActiveTrack()
        session.stageSourceToSinkTrackPreGain()
        session.refreshSignalPathChrome()
    }

    func beginSyntheticTest(left: [Float], right: [Float], sampleRate: Double) -> Bool {
        guard let session else { return false }
        let wasLocalFiles = activeSourceKind == .localFiles
        if wasLocalFiles {
            localFileSource.deactivate(in: self)
        }
        session.music.clearConfirmedMusicBits()
        guard beginSyntheticTapHandler(left, right, sampleRate) else {
            if wasLocalFiles {
                if !session.isPreview {
                    scheduleUpstreamSource(.localFiles, afterLeavingLocalFiles: false)
                }
                localFileSource.activate(in: self)
            }
            return false
        }
        activeSourceKind = .syntheticTest
        syntheticTestSource.setSyntheticFormat(sampleRate: sampleRate, bitDepth: session.format.bitDepth, channels: session.format.channels)
        syntheticTestSource.activate(in: self)
        return true
    }

    func endSyntheticTest() {
        guard let session else { return }
        guard activeSourceKind == .syntheticTest || syntheticTestSource.isActivePlayback else {
            if !session.isPreview {
                SourceToSinkDeadlineBridge.endSyntheticTap()
            }
            return
        }
        syntheticTestSource.deactivate(in: self)
        let targetKind = preferredUserSource.audioSourceKind
        activeSourceKind = targetKind
        if targetKind == .localFiles {
            resetDownstreamState()
            if !session.isPreview {
                scheduleUpstreamSource(.localFiles, afterLeavingLocalFiles: false)
            }
            localFileSource.activate(in: self)
        } else if targetKind == .appleMusic {
            session.music.clearConfirmedMusicBits()
        }
        session.refreshSignalPathChrome()
    }

    func resetDownstreamState() {
        guard let session else { return }
        session.meterPump.stop()
        session.meterPump.reset()
        session.meterStore.reset()
        session.spectrumStore.reset()

        session.setIsStreaming(false)
        session.captureModel.tapIOStartArmed = false
        session.captureModel.signalPathDSPLiveAttached = false
        session.captureModel.captureState = .idle
        session.captureModel.tapPayloadKind = .unknown
        session.captureModel.tapLooksInteger = false
        session.captureModel.huntCadenceChrome = .inactive

        session.tapIOFormat = nil
        session.devices.tapSampleRate = 0
        session.gridHuntState = .idle
        session.gridLockedHz = 0

        session.telemetry.resetSourceSlidingTelemetry()
        session.telemetry.tapGridConfirm = 0
        session.telemetry.tapGridConfirm16 = 0
        session.telemetry.tapGridConfirm24 = 0
        session.telemetry.tapSilent = false
        session.telemetry.tapModified24 = false
        session.music.clearConfirmedMusicBits()

        clearPublishedTrackMetadata()
    }

    func clearPublishedTrackMetadata() {
        guard let session else { return }
        session.music.track = nil
        session.music.heldPlayerInfo = nil
        session.music.pendingTrackChrome = nil
        session.music.musicTrackTitle = ""
        session.music.musicAlbumName = ""
        session.music.setMusicPlaying(false)
        session.music.lastTrackKey = nil
    }

    func publishTrackMetadata(_ metadata: AudioSourceMetadata) {
        guard let session else { return }
        session.music.musicTrackTitle = metadata.title
        session.music.musicAlbumName = metadata.album
        session.music.lastTrackKey = metadata.trackKey
    }

    func noteSourceStopped(_ kind: AudioSourceKind) {
        guard let session, activeSourceKind == kind else { return }
        session.music.setMusicPlaying(false)
        if kind == .appleMusic {
            session.music.clearConfirmedMusicBits()
        }
        session.setIsStreaming(false)
        session.captureModel.signalPathDSPLiveAttached = false
        session.meterPump.stop()
        session.meterPump.reset()
        session.captureModel.status = activeSource.idleStatusLine
    }

    func resolveFilePlaybackConfig(forSampleRate sampleRate: Double? = nil, codec: String? = nil) -> DownstreamPlaybackConfig {
        guard let session else {
            return DownstreamPlaybackConfig(
                outputDevice: 0,
                endpointBits: 24,
                dspOn: false,
                multiplier: 1
            )
        }
        let outputDevice = UInt32(
            session.devices.selectedMonitorID != 0
                ? session.devices.selectedMonitorID
                : session.output.sourceToSinkOutputDeviceID
        )
        let endpointBits: Int32 = {
            if session.dsp.always32BitPipe { return 32 }
            if session.dsp.always24BitPipe { return 24 }
            return Int32(max(session.rendererMaxBitDepth, 24))
        }()
        let dspOn = session.dsp.isUpsamplingEnabled
        let caps = session.usesLocalDAC && !session.devices.dacCaps.isUnknown
            ? session.devices.dacCaps
            : session.analyser.endpointCaps()
        let multiplier: Int32 = {
            if let rate = sampleRate, rate >= StreamFormat.minRate {
                return Int32(clamping: caps.resolvedMultiplier(
                    mode: session.dsp.upsampleMultiplierMode,
                    nativeRate: rate,
                    allowed: DSPLive.allowedMultipliers
                ))
            }
            return Int32(clamping: session.resolvedDSPLiveL())
        }()
        let dopEnabled = DoPPolicy.isEligible(
            usesLocalDAC: session.usesLocalDAC,
            dspOn: dspOn,
            dacDoPEnabled: session.isCurrentDACDoPEnabled,
            codec: codec,
            sampleRate: sampleRate,
            caps: caps,
            fallbackMaxBitDepth: session.rendererMaxBitDepth
        )
        let dspKernel: DownstreamDSPKernelConfig? = dspOn
            ? DownstreamDSPKernelConfig(
                filterLength: DSPSincKernel.TapLength.clamped(session.dsp.upsampleFilterLength),
                phase: session.dsp.dspPhase.bridgeCode,
                passband: session.dsp.dspPassband.designCode,
                allowImaging: session.dsp.dspAllowImaging,
                prototype: session.dsp.dspPrototype.designCode,
                phaseMath: session.dsp.dspPhaseMath.bridgeCode,
                hybridSplit: session.dsp.dspHybridSplit.bridgeCode,
                convolve: session.dsp.dspConvolve.bridgeCode,
                outputBits: Int32(session.dsp.dspOutputBits.rawValue)
            )
            : nil
        return DownstreamPlaybackConfig(
            outputDevice: outputDevice,
            endpointBits: endpointBits,
            always24BitPipe: session.dsp.always24BitPipe,
            always32BitPipe: session.dsp.always32BitPipe,
            dspOn: dspOn,
            multiplier: multiplier,
            outputMode: session.lan.outputMode,
            usesLocalDAC: session.usesLocalDAC,
            remoteRendererID: session.usesRemoteHTTP ? session.lan.selectedRenderer?.id : nil,
            dspKernel: dspKernel,
            dopEnabled: dopEnabled,
            dsdLowPassHz: session.dsp.dsdPCMFilterPhase.encodeLowPassHz(session.dsp.dsdPCMLowPass),
            dsdGainDb: dspOn ? 0 : Int32(session.dsp.dsdPCMGain.rawValue)
        )
    }

    var effectiveSourceFormat: StreamFormat {
        activeSource.sourceFormat ?? StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
    }

    var holdsEgressUntilProven: Bool {
        guard let session else { return !activeSource.isRateProven }
        return activeSource.usesMixerRateFeedback
            ? GridSession.holdsEgressUntilProven(phase: session.gridHuntState)
            : !activeSource.isRateProven
    }

    var holdsPipeReadyUSB: Bool {
        guard let session else { return !activeSource.isRateProven }
        return activeSource.usesMixerRateFeedback
            ? GridSession.holdsPipeReadyUSB(phase: session.gridHuntState, streaming: session.enginePlaying)
            : !activeSource.isRateProven
    }

    func applyDIDLFromActiveSource() {
        guard let session else { return }
        let meta = activeSource.didlMetadata
        guard !meta.title.isEmpty || !meta.artist.isEmpty else { return }
        session.http.didlTitle = meta.title
        session.http.didlArtist = meta.artist
    }

    func applyDownstreamChange(
        reason: String,
        dspOn: Bool? = nil,
        multiplierMode: DSPMultiplierMode? = nil
    ) {
        activeSource.applyDownstreamSettingsChange(
            reason: reason,
            dspOn: dspOn,
            multiplierMode: multiplierMode,
            in: self
        )
    }

    func applyPipeModeChange(
        dspOn: Bool,
        reason: String,
        persist: Bool = true,
        postControlSettings: Bool = false
    ) {
        activeSource.applyPipeModeChange(
            dspOn: dspOn,
            reason: reason,
            persist: persist,
            postControlSettings: postControlSettings,
            in: self
        )
        session?.syncReplayGainForActiveTrack()
    }

    func syncFormatChain(
        reason: String = "",
        rebuildPackedPipe: Bool = false,
        rebuildKernel: Bool = false,
        postControlSettings: Bool = false
    ) {
        activeSource.syncFormatChain(
            reason: reason,
            rebuildPackedPipe: rebuildPackedPipe,
            rebuildKernel: rebuildKernel,
            postControlSettings: postControlSettings,
            in: self
        )
    }

    func applyEndpointCapsReconciled(sessionOnBeforeReconcile: Bool) {
        activeSource.applyEndpointCapsReconciled(
            sessionOnBeforeReconcile: sessionOnBeforeReconcile,
            in: self
        )
    }

    func applyLiveDSPSettingsToActiveFilePlayback() {
        guard let session, activeSourceKind == .localFiles, !session.isPreview else { return }
        var payload = QuantapControlSessionPayload()
        payload.op = Int32(quantapControlSessionSettings)
        _ = SessionExecutionControl.active.loop.postSession(payload)
    }

    func startLifecycleWatchers() {
        appleMusicSource.watchSourceAvailability(in: self)
        activeSource.startLifecycleWatchers(in: self)
    }

    func pollActiveSource() {
        activeSource.pollStatus(in: self)
    }

    func isDisplayChromeLive() -> Bool {
        activeSource.isDisplayChromeLive(in: self)
    }

    var isSourcePlaying: Bool {
        activeSource.isCurrentlyPlaying(in: self)
    }

    func syncActiveSourcePlayingChrome(dacChrome: QuantapSourceToSinkDACChrome) {
        activeSource.syncPlayingChrome(dacChrome: dacChrome, in: self)
    }

    var usesHostPackedPipe: Bool {
        activeSource.usesHostPackedPipe
    }

    var usesTapCapture: Bool {
        activeSource.usesTapCapture
    }

    var capturesFromLoopback: Bool {
        activeSource.capturesFromLoopback(in: self)
    }

    var usesProcessTapCapture: Bool {
        activeSource.usesProcessTapCapture(in: self)
    }

    func syncSourceControlSettings() {
        activeSource.syncControlSettingsOnNoop(in: self)
    }

    func syncDownstreamDSPAndMeterChrome(anyWindowVisible: Bool?) {
        guard let session else { return }
        session.meterPump.store.syncSourceToSinkDeadline()
        var dspChrome = QuantapSourceToSinkDSPChrome()
        let dspLive = SourceToSinkDeadlineBridge.copyDSPChrome(&dspChrome)
        activeSource.syncDownstreamChrome(
            dspLive: dspLive,
            dspChrome: dspChrome,
            anyWindowVisible: anyWindowVisible,
            in: self
        )
    }

    @discardableResult
    func paintActiveSourceChrome(anyWindowVisible: Bool? = nil) -> QuantapSourceToSinkSourceChrome? {
        syncDownstreamDSPAndMeterChrome(anyWindowVisible: anyWindowVisible)
        return activeSource.paintSourceChrome(in: self, anyWindowVisible: anyWindowVisible)
    }

    func applyDownstreamOpeningChrome(
        dacChrome preloaded: QuantapSourceToSinkDACChrome? = nil,
        syncMenuBar: Bool = true
    ) {
        guard let session, !session.isPreview else { return }
        let dacChrome = preloaded ?? session.output.currentSourceToSinkDACChrome()
        if dacChrome.playing != 0 {
            session.setIsStreaming(true)
            session.setIfChanged(\.phase, .playing)
            activeSource.applyOpeningLiveStatus(dacLive: dacChrome.live != 0, in: self)
        } else if session.isStreaming {
            session.setIsStreaming(false)
            session.setIfChanged(\.phase, .monitoring)
            session.output.beginChromeListenStop()
            if session.lan.dlnaStatus.kind != Int32(quantapDLNATransportFailed) {
                session.setIfChanged(\.captureModel.status, activeSource.idleStatusLine)
            }
        } else if !session.enginePlaying, session.captureModel.status.hasPrefix("Opening ") {
            session.setIfChanged(\.captureModel.status, activeSource.idleStatusLine)
        }
        if syncMenuBar {
            MenuBarStatusController.shared.sync()
        }
    }

    func handleControlSession(op: Int32) -> Bool {
        activeSource.handleControlSession(op: op, in: self)
    }

    func firstRunFacts() -> FirstRunFacts {
        activeSource.firstRunFacts(in: self)
    }

    func applySignalPathOverlay(_ snapshot: inout SignalPathSnapshot) {
        activeSource.applySignalPathOverlay(&snapshot, in: self)
    }

    var usesDirectSourceCard: Bool {
        activeSource.usesDirectSourceCard
    }

    var showsLocalTransportAccessory: Bool {
        activeSource.showsLocalTransportAccessory
    }

    var usesEmbeddedCoverArt: Bool {
        activeSource.usesEmbeddedCoverArt
    }

    var usesAppIconCoverArt: Bool {
        activeSource.usesAppIconCoverArt
    }

    var supportsReplayGain: Bool {
        activeSource.supportsReplayGain
    }

    var showsSettingsConflictBadge: Bool {
        activeSource.showsSettingsConflictBadge
    }

    var usesDirectPlaybackToggle: Bool {
        activeSource.usesDirectPlaybackToggle
    }

    var sourceCardTitle: String {
        activeSource.sourceCardTitle(in: self)
    }

    var sourceCardSystemImage: String {
        activeSource.sourceCardSystemImage(in: self)
    }

    var sourceCardPresentation: AudioSourceCardPresentation? {
        activeSource.sourceCardPresentation(in: self)
    }

    func sourceStatusLabel(fallback: String) -> String {
        activeSource.sourceStatusLabel(in: self, fallback: fallback)
    }

    var sourceStatusTone: AudioSourceStatusTone {
        activeSource.sourceStatusTone(in: self)
    }

    var embeddedCoverImage: NSImage? {
        activeSource.embeddedCoverImage(in: self)
    }

    var isLoadingEmbeddedCoverArt: Bool {
        activeSource.isLoadingEmbeddedCoverArt(in: self)
    }

    var trackInsightInput: AudioSourceInsightInput {
        activeSource.trackInsightInput(in: self)
    }

    var primaryTransportControl: AudioSourcePrimaryControl {
        activeSource.primaryTransportControl(in: self)
    }

    func performPrimaryTransport() {
        activeSource.performPrimaryTransport(in: self)
    }

    var liveStatusSourceName: String {
        activeSource.liveStatusSourceName(in: self)
    }

    func stopActivePlaybackIfOwned() -> Bool {
        activeSource.stopActivePlaybackIfOwned(in: self)
    }
}
