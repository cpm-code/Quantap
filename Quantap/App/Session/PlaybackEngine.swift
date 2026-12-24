import AppKit
import Foundation

struct DownstreamDSPKernelConfig: Equatable, Sendable {
    let filterLength: Int
    let phase: Int32
    let passband: Int32
    let allowImaging: Bool
    let prototype: Int32
    let phaseMath: Int32
    let hybridSplit: Int32
    let convolve: Int32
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
        dspKernel: DownstreamDSPKernelConfig? = nil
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
    }
}

@MainActor
final class PlaybackEngine {
    weak var session: StreamSession!

    let appleMusicSource = AppleMusicAudioSource()
    let localFileSource = LocalFileAudioSource()
    let syntheticTestSource = SyntheticTestAudioSource()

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
        preferredUserSource = saved
        activeSourceKind = saved.audioSourceKind
        session.inputSource = saved
        if !session.isPreview {
            FilePlaybackDoor.setUpstreamSource(saved)
        }
        if saved == .localFiles {
            localFileSource.activate(in: self)
        } else if !session.isPreview {
            session.localLibrary.deactivateNowPlaying()
        }
    }

    func switchSource(to mode: InputSourceMode) {
        let nextKind = mode.audioSourceKind
        guard preferredUserSource != mode || activeSourceKind != nextKind else { return }

        let diagnosticSnapshot: EngineDiagnosticSnapshot?
        if activeSourceKind == .syntheticTest
            || session.diagnostics.bitExactDiagnosticActive
            || session.diagnostics.bitExactDiagnosticSnapshot != nil {
            session.diagnostics.bitExactDiagnosticGeneration &+= 1
            session.diagnostics.teardownBag.cancelTask(forKey: "bitExactDiagnostic")
            session.diagnostics.bitExactDiagnosticActive = false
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
        session.inputSource = mode

        if !session.isPreview {
            FilePlaybackDoor.setUpstreamSource(mode)
        }

        activeSource.activate(in: self)

        if !session.isPreview {
            AppSettingsStore.defaults.set(mode.rawValue, forKey: StreamSession.inputSourceKey)
        }
        session.refreshSignalPathChrome()
    }

    func beginSyntheticTest(left: [Float], right: [Float], sampleRate: Double) -> Bool {
        if activeSourceKind == .localFiles {
            localFileSource.deactivate(in: self)
        }
        guard SourceToSinkDeadlineDoor.beginSyntheticTap(left: left, right: right, sampleRate: sampleRate) else {
            return false
        }
        activeSourceKind = .syntheticTest
        syntheticTestSource.setSyntheticFormat(sampleRate: sampleRate, bitDepth: session.format.bitDepth, channels: session.format.channels)
        syntheticTestSource.activate(in: self)
        return true
    }

    func endSyntheticTest() {
        guard activeSourceKind == .syntheticTest || syntheticTestSource.isActivePlayback else {
            if !session.isPreview {
                SourceToSinkDeadlineDoor.endSyntheticTap()
            }
            return
        }
        syntheticTestSource.deactivate(in: self)
        let targetKind = preferredUserSource.audioSourceKind
        activeSourceKind = targetKind
        if targetKind == .localFiles {
            resetDownstreamState()
            if !session.isPreview {
                FilePlaybackDoor.setUpstreamSource(.localFiles)
            }
            localFileSource.activate(in: self)
        }
        session.refreshSignalPathChrome()
    }

    func resetDownstreamState() {
        session.meterPump.stop()
        session.meterPump.reset()
        session.meterStore.reset()
        session.spectrumStore.reset()

        session.isStreaming = false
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

        clearPublishedTrackMetadata()
    }

    func clearPublishedTrackMetadata() {
        session.music.track = nil
        session.music.heldPlayerInfo = nil
        session.music.pendingTrackChrome = nil
        session.music.musicTrackTitle = ""
        session.music.musicAlbumName = ""
        session.music.musicPlaying = false
        session.music.lastTrackKey = nil
    }

    func publishTrackMetadata(_ metadata: AudioSourceMetadata, playing: Bool) {
        session.music.musicTrackTitle = metadata.title
        session.music.musicAlbumName = metadata.album
        session.music.musicPlaying = playing
        session.music.lastTrackKey = metadata.trackKey
    }

    func noteSourceStopped(_ kind: AudioSourceKind) {
        guard activeSourceKind == kind else { return }
        session.music.musicPlaying = false
        session.isStreaming = false
        session.captureModel.signalPathDSPLiveAttached = false
        session.meterPump.stop()
        session.meterPump.reset()
        session.captureModel.status = activeSource.idleStatusLine
    }

    func resolveFilePlaybackConfig(forSampleRate sampleRate: Double? = nil) -> DownstreamPlaybackConfig {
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
        let multiplier: Int32 = {
            if let rate = sampleRate, rate >= StreamFormat.minRate {
                return Int32(clamping: session.analyser.endpointCaps().resolvedMultiplier(
                    mode: session.dsp.upsampleMultiplierMode,
                    nativeRate: rate,
                    allowed: DSPLive.allowedMultipliers
                ))
            }
            return Int32(clamping: session.resolvedDSPLiveL())
        }()
        let dspKernel: DownstreamDSPKernelConfig? = dspOn
            ? DownstreamDSPKernelConfig(
                filterLength: DSPSincKernel.TapLength.clamped(session.dsp.upsampleFilterLength),
                phase: session.dsp.dspPhase.doorCode,
                passband: session.dsp.dspPassband.designCode,
                allowImaging: session.dsp.dspAllowImaging,
                prototype: session.dsp.dspPrototype.designCode,
                phaseMath: session.dsp.dspPhaseMath.doorCode,
                hybridSplit: session.dsp.dspHybridSplit.doorCode,
                convolve: session.dsp.dspConvolve.doorCode,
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
            dspKernel: dspKernel
        )
    }

    var effectiveSourceFormat: StreamFormat {
        activeSource.sourceFormat ?? StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
    }

    var holdsEgressUntilProven: Bool {
        activeSource.usesMixerRateFeedback
            ? GridSession.holdsEgressUntilProven(phase: session.gridHuntState)
            : !activeSource.isRateProven
    }

    var holdsPipeReadyUSB: Bool {
        activeSource.usesMixerRateFeedback
            ? GridSession.holdsPipeReadyUSB(phase: session.gridHuntState, streaming: session.enginePlaying)
            : !activeSource.isRateProven
    }

    func applyDIDLFromActiveSource() {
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
        guard activeSourceKind == .localFiles, !session.isPreview else { return }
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

    func isActiveSourcePlaying(dacChrome: QuantapSourceToSinkDACChrome) -> Bool {
        activeSource.isPlaying(in: self, dacChrome: dacChrome)
    }

    func syncDownstreamDSPAndMeterChrome(anyWindowVisible: Bool?) {
        session.meterPump.store.syncSourceToSinkDeadline()
        var dspChrome = QuantapSourceToSinkDSPChrome()
        let dspLive = SourceToSinkDeadlineDoor.copyDSPChrome(&dspChrome)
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
        guard !session.isPreview else { return }
        let dacChrome = preloaded ?? session.output.currentSourceToSinkDACChrome()
        if dacChrome.playing != 0 {
            session.setIfChanged(\.isStreaming, true)
            session.setIfChanged(\.phase, .playing)
            activeSource.applyOpeningLiveStatus(dacLive: dacChrome.live != 0, in: self)
        } else if session.isStreaming {
            session.setIfChanged(\.isStreaming, false)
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

    func sourceStatusLabel(fallback: String) -> String {
        activeSource.sourceStatusLabel(in: self, fallback: fallback)
    }

    var sourceStatusTone: AudioSourceStatusTone {
        activeSource.sourceStatusTone(in: self)
    }

    var embeddedCoverImage: NSImage? {
        activeSource.embeddedCoverImage(in: self)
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
