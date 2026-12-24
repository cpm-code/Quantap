import AppKit
import CoreAudio
import Foundation
import Observation
import os

struct SessionEvent: Identifiable, Equatable {
    enum Kind: CaseIterable { case info, stream, format, error, health }

    let id = UUID()
    let date: Date
    let kind: Kind
    let message: String
}

/// Track metadata buffered during `LiveScroll.pauseForTrackChange` so SwiftUI layout does not stall HAL IO.
struct PendingTrackChrome: Equatable, Sendable {
    var trackKey: String?
    var title: String?
    var album: String?
    var clearAlbum: Bool
    var invalidateMusicLog: Bool
}

@MainActor
@Observable
final class StreamSession {
    /// Process-wide singleton; a second live `StreamSession` would create a duplicate process tap and re-prompt TCC.
    static let hosted = StreamSession()

    @ObservationIgnored let orchestrationChrome = SessionOrchestrationChrome()
    @ObservationIgnored let telemetry = SessionTelemetryModel()
    @ObservationIgnored let diagnostics = SessionDiagnosticsModel()
    @ObservationIgnored let analyser = SessionAnalyserModel()
    @ObservationIgnored let hopCards = SessionHopCardModel()
    @ObservationIgnored let dspAB = SessionDSPABModel()
    @ObservationIgnored let dsp = SessionDSPModel()
    @ObservationIgnored let lan = SessionLANController()
    @ObservationIgnored let volume = SessionVolumeController()
    @ObservationIgnored let devices = SessionDeviceController()
    @ObservationIgnored let music = SessionMusicController()
    @ObservationIgnored let output = SessionOutputController()
    @ObservationIgnored let captureModel = SessionCaptureChromeModel()
    @ObservationIgnored let gridHunt = SessionGridHuntController()
    @ObservationIgnored let localLibrary = LocalLibraryController()
    @ObservationIgnored let playbackEngine = PlaybackEngine()
    @ObservationIgnored nonisolated let hostPipeCommitScratch = HostPipeCommitScratch()
    @ObservationIgnored nonisolated let hostPipeToken: UInt

    let isPreview: Bool

    var inputSource: InputSourceMode = .appleMusic

    var format: StreamFormat = .fallback
    var inputFormat: StreamFormat?
    var pipeMode: PipeModeState = .mixReady
    var tapIOFormat: StreamFormat?
    var tapIOBufferDoublePeriod = true
    var useAudioWorkgroup = true
    var removeFade = true
    var outputFadeInMs = StreamSession.outputFadeDefaultInMs
    var outputFadeOutMs = StreamSession.outputFadeDefaultOutMs
    var allowLossyIntro = false
    var isStreaming = false {
        didSet {
            reclock.setStreaming(isStreaming)
            output.updateStreamingScheduler()
            if displayTimer != nil {
                analyser.updateDisplayTimerCadence()
            }
            applyDigTraceBudget()
        }
    }

    /// C++ owns the play latch. Preview has no slot, so chrome keeps the local flag.
    var enginePlaying: Bool {
        if isPreview { return isStreaming }
        return quantap_sourcesink_is_playing_for(output.sourceToSinkControlLoop()) != 0
    }

    @ObservationIgnored let pipeSourceSnapshot = PipeSourceSnapshot()

    var gridHuntState: GridSessionPhase {
        get { orchestrationChrome.observe(pipeSourceSnapshot.phase, slot: \.gridHuntState, rev: \.gridHuntStateRev) }
        set {
            let previous = pipeSourceSnapshot.phase
            pipeSourceSnapshot.phase = newValue
            orchestrationChrome.note(current: newValue, slot: \.gridHuntState, rev: \.gridHuntStateRev, previous: previous)
        }
    }

    var gridHuntCandidateHz: Double {
        get {
            LocalDACClock.liveRate(orchestrationChrome.candidateHz, or: GridSession.coldStartHz)
        }
        set {
            if orchestrationChrome.candidateHz != newValue {
                orchestrationChrome.candidateHz = newValue
            }
        }
    }

    var gridLockedHz: Double {
        get { orchestrationChrome.observe(pipeSourceSnapshot.lockedHz, slot: \.gridLockedHz, rev: \.gridLockedHzRev) }
        set {
            let previous = pipeSourceSnapshot.lockedHz
            pipeSourceSnapshot.lockedHz = newValue
            orchestrationChrome.note(current: newValue, slot: \.gridLockedHz, rev: \.gridLockedHzRev, previous: previous)
        }
    }

    var gridHuntIdentityTrusted: Bool {
        get { orchestrationChrome.identityTrusted != 0 }
        set {
            let next: Int32 = newValue ? 1 : 0
            if orchestrationChrome.identityTrusted != next {
                orchestrationChrome.identityTrusted = next
            }
        }
    }

    var gridHuntParkEpoch: UInt64 {
        get {
            access(keyPath: \.gridHuntParkEpoch)
            return MixClockHuntEpochDoor.read(SessionExecutionControl.activeLoop.controlLoopRef)
        }
        set {
            withMutation(keyPath: \.gridHuntParkEpoch) {}
        }
    }

    @ObservationIgnored var sessionExecutionRunPool: [SessionExecutionRun] = []

    var firstRunChecklistDismissed = false
    @ObservationIgnored let chromeHealthMonitor = ChromeHealthMonitor()

    @ObservationIgnored let mixClockFollowSnapshot = MixClockFollowSnapshot()
    var mixClockFollowsMusic: Bool {
        get {
            access(keyPath: \.mixClockFollowsMusic)
            return mixClockFollowSnapshot.reads()
        }
        set {
            withMutation(keyPath: \.mixClockFollowsMusic) {
                mixClockFollowSnapshot.publish(newValue)
            }
        }
    }

    let meterStore = VUMeterStore()
    let spectrumStore = SpectrumStore()
    @ObservationIgnored let buffer = PCMRingBuffer()
    @ObservationIgnored nonisolated(unsafe) var httpIdleRearmPack: UnsafeMutableRawPointer?
    @ObservationIgnored let httpRing = PCMRingBuffer()
    @ObservationIgnored var rendererFillCeilingSeconds = PCMRingBuffer.minLiveSeconds + PCMRingBuffer.liveSlackSeconds
    @ObservationIgnored lazy var meterPump = VUMeterPump(
        captureRing: buffer,
        playRing: localRenderer.playRing,
        store: meterStore,
        spectrumStore: spectrumStore
    )
    @ObservationIgnored lazy var fanout = PCMFanout(source: buffer, httpRing: httpRing)
    @ObservationIgnored lazy var http = PCMHTTPServer(buffer: buffer, format: format)
    @ObservationIgnored var sourceToSinkStatusLog = DACStatusLog()
    @ObservationIgnored let localRenderer: LocalMediaRenderer
    @ObservationIgnored let coordinator = FormatCoordinator()
    @ObservationIgnored let reclock = ReclockGate()
    @ObservationIgnored var streamingActivity: NSObjectProtocol?
    @ObservationIgnored var displayTimer: Timer? {
        didSet {
            teardownBag.setTimer(displayTimer, forKey: "display")
        }
    }

    @ObservationIgnored var lastArmAttempt: Date?
    @ObservationIgnored var bringUpStarted = false
    @ObservationIgnored var metersBusy = false
    @ObservationIgnored var bindInProgress = false
    @ObservationIgnored var bindTask: Task<Void, Never>? {
        didSet {
            teardownBag.storeTask(bindTask, forKey: "bind")
        }
    }

    @ObservationIgnored var bindGeneration: UInt64 = 0
    @ObservationIgnored var pipeModeTask: Task<Void, Never>? {
        didSet {
            teardownBag.storeTask(pipeModeTask, forKey: "pipeMode")
        }
    }

    @ObservationIgnored var bindCooldownUntil: Date?
    @ObservationIgnored var sourceRefreshTick = 0
    @ObservationIgnored var lastPolicyAt = Date.distantPast
    @ObservationIgnored var hopSampleAt = Date()
    @ObservationIgnored var hopTxBytes = 0
    @ObservationIgnored var hopRxBytes = 0

    @ObservationIgnored let teardownBag = DeinitTeardownBag()

    init(preview layout: PreviewLayout? = nil, liveRuntimeWithoutHAL: Bool = false) {
        QuantapHostCallbacksInstall.registerIfNeeded()
        let forPreview = !liveRuntimeWithoutHAL && (
            layout != nil
                || ProcessInfo.processInfo.environment["XCODE_RUNNING_FOR_PREVIEWS"] == "1"
                || QuantapLog.isRunningUnderXCTest
        )
        isPreview = forPreview
        let token = CBridgeTokenRegistry.allocate()
        hostPipeToken = token
        localRenderer = LocalMediaRenderer()
        telemetry.session = self
        diagnostics.session = self
        analyser.session = self
        hopCards.session = self
        dspAB.session = self
        dsp.session = self
        lan.session = self
        volume.session = self
        devices.session = self
        music.session = self
        output.session = self
        captureModel.session = self
        gridHunt.session = self
        localLibrary.session = self
        playbackEngine.session = self
        if !forPreview,
           !QuantapLog.isRunningUnderXCTest,
           let raw = AppSettingsStore.defaults.string(forKey: Self.inputSourceKey),
           let saved = InputSourceMode(rawValue: raw) {
            playbackEngine.restoreSavedSource(saved)
        }
        CBridgeTokenRegistry.bind(token, to: self)
        output.bindHTTPIdleRearmPack()
        if forPreview {
            seedPreviewLayout(layout ?? .streaming)
            return
        }
        if liveRuntimeWithoutHAL {
            if let layout { seedPreviewLayout(layout) }
            return
        }
        completeHostedStartup()
    }

    deinit {
        let ring = httpIdleRearmPack
        httpIdleRearmPack = nil
        output.unbindHTTPIdleRearmPack(ring)
        teardownBag.tearDown()
        mixHALListenerStop()
        clearPlayPath()
        CBridgeTokenRegistry.unregister(hostPipeToken)
    }

    func tapLifecycleSnapshot() -> TapLifecycleSnapshot {
        let musicSource = devices.captureSources.first(where: \.isMusic) ?? .music
        return TapLifecycleSnapshot(
            tapInstalled: captureModel.tapIOStartArmed,
            ioRunning: isStreaming || captureModel.tapIOStartArmed,
            tapHALBusy: output.sourceToSinkHALBusy,
            micGranted: CaptureMicrophoneGate.permission() == .granted,
            musicPIDLive: musicSource.resolvedPID() != nil,
            ioStartArmed: captureModel.tapIOStartArmed,
            tccMinted: captureModel.tapTCCClientMinted,
            reclocking: reclock.snapshot().phase == .reclocking
        )
    }

    func dropMusicTap(reason: String) async {
        reclock.parkMatching()
        reclockPhase = .matching
        if isStreaming { await output.stopStreaming() }
        syncCaptureUI()
        analyser.startDisplayTimer()
        log(.stream, "Music Source dropped — \(reason)")
    }
}

enum SourceToSinkDeadlineDoor {
    static func copyDeadline() -> OpaquePointer? {
        quantap_source_to_sink_copy_deadline_for(SessionExecutionControl.activeLoop.controlLoopRef)
    }

    static func hasDeadline() -> Bool {
        guard let deadline = copyDeadline() else { return false }
        VUMeterStore.releaseDeadline(deadline)
        return true
    }

    static func setEgressAccepting(_ on: Bool) {
        guard let deadline = copyDeadline() else { return }
        defer { VUMeterStore.releaseDeadline(deadline) }
        quantap_dac_deadline_set_egress_accepting(deadline, on ? 1 : 0)
    }

    static func setEgressLead(frames: Int) {
        guard let deadline = copyDeadline() else { return }
        defer { VUMeterStore.releaseDeadline(deadline) }
        quantap_dac_deadline_set_egress_lead(deadline, Int32(frames), 0)
    }

    static func copyStatus(_ status: inout QuantapDACStatus) -> Bool {
        guard let deadline = copyDeadline() else { return false }
        defer { VUMeterStore.releaseDeadline(deadline) }
        return quantap_dac_deadline_status(deadline, &status) != 0
    }

    @discardableResult
    static func playRendererRing(
        _ ring: OpaquePointer?,
        format: StreamFormat,
        device: AudioDeviceID,
        accepting: Bool
    ) -> Bool {
        guard let ring else { return false }
        return quantap_source_to_sink_play_renderer_ring(
            UnsafeMutableRawPointer(ring),
            format.sampleRate,
            Int32(format.bitDepth),
            Int32(format.channels),
            Int32(format.bytesPerFrame),
            accepting ? 1 : 0
        ) != 0
    }

    @discardableResult
    static func releaseRendererRing() -> Bool {
        quantap_source_to_sink_release_renderer_ring() != 0
    }

    @discardableResult
    static func copyDSPChrome(_ chrome: inout QuantapSourceToSinkDSPChrome) -> Bool {
        quantap_source_to_sink_copy_dsp_chrome(&chrome) != 0
    }

    static func beginSyntheticTap(left: [Float], right: [Float], sampleRate: Double) -> Bool {
        let frames = min(left.count, right.count)
        guard frames > 0 else { return false }
        return left.withUnsafeBufferPointer { lBuf in
            right.withUnsafeBufferPointer { rBuf in
                guard let lp = lBuf.baseAddress, let rp = rBuf.baseAddress else { return false }
                return quantap_source_to_sink_begin_synthetic_tap(lp, rp, Int32(frames), sampleRate) != 0
            }
        }
    }

    static func endSyntheticTap() {
        quantap_source_to_sink_end_synthetic_tap()
    }
}

enum SourceToSinkControlDoor {
    static func bind(_ loop: OpaquePointer?) -> Bool {
        guard let loop else { return false }
        return quantap_source_to_sink_bind_dac_control(loop) != 0
    }

    static func setVolume(_ loop: OpaquePointer?, _ req: inout QuantapDACVolumeRequest) -> UInt64 {
        guard let loop else { return 0 }
        return quantap_control_dac_set_volume(loop, &req)
    }

    static func handoff(_ loop: OpaquePointer?, _ req: inout QuantapDACVolumeRequest) -> UInt64 {
        guard let loop else { return 0 }
        return quantap_control_dac_handoff(loop, &req)
    }

    static func enterSilent(_ loop: OpaquePointer?, seconds: Double) -> UInt64 {
        guard let loop else { return 0 }
        return quantap_control_dac_enter_silent(loop, seconds)
    }

    static func enterSilentFrames(_ loop: OpaquePointer?, _ frames: Int) -> UInt64 {
        guard let loop else { return 0 }
        return quantap_control_dac_enter_silent_frames(loop, Int32(frames))
    }

    static func resume(_ loop: OpaquePointer?, _ gain: Float) -> UInt64 {
        guard let loop else { return 0 }
        return quantap_control_dac_resume(loop, gain)
    }

    static func fade(_ loop: OpaquePointer?, to target: Float, over seconds: Double) -> UInt64 {
        guard let loop else { return 0 }
        return quantap_control_dac_fade(loop, target, seconds)
    }

    static func fadeFrames(_ loop: OpaquePointer?, to target: Float, _ frames: Int) -> UInt64 {
        guard let loop else { return 0 }
        return quantap_control_dac_fade_frames(loop, target, Int32(frames))
    }
}
