import AppKit
import Foundation

enum AudioSourceKind: String, CaseIterable, Identifiable, Sendable {
    case appleMusic
    case localFiles
    case syntheticTest

    var id: String {
        rawValue
    }

    var supportsOffGridMeasurement: Bool {
        self == .appleMusic
    }

    var usesMixerRateFeedback: Bool {
        self == .appleMusic
    }

    var inputSourceMode: InputSourceMode? {
        switch self {
        case .appleMusic: .appleMusic
        case .localFiles: .localFiles
        case .syntheticTest: nil
        }
    }
}

extension InputSourceMode {
    var audioSourceKind: AudioSourceKind {
        switch self {
        case .appleMusic: .appleMusic
        case .localFiles: .localFiles
        }
    }
}

struct AudioSourceMetadata: Equatable, Sendable {
    var title: String = ""
    var album: String = ""
    var artist: String = ""
    var trackKey: String?
    var codecLabel: String = ""

    static let empty = AudioSourceMetadata()
}

enum AudioSourceStatusTone: Equatable, Sendable {
    case fallback
    case active
    case paused
    case idle
}

struct AudioSourceInsightInput: Equatable, Sendable {
    let artist: String
    let title: String
    let cardLine: String
    let album: String
    let durationMs: Int
}

struct AudioSourcePrimaryControl: Equatable, Sendable {
    let title: String
    let systemImage: String
    let isEnabled: Bool
    let isStopAction: Bool
    let accessibilityLabel: String
}

@MainActor
protocol AudioSource: AnyObject {
    var kind: AudioSourceKind { get }
    var supportsOffGridMeasurement: Bool { get }
    var usesMixerRateFeedback: Bool { get }
    var sourceFormat: StreamFormat? { get }
    var isRateProven: Bool { get }
    var didlMetadata: (title: String, artist: String) { get }
    var isActivePlayback: Bool { get }
    var idleStatusLine: String { get }
    var usesDirectSourceCard: Bool { get }
    var showsLocalTransportAccessory: Bool { get }
    var usesEmbeddedCoverArt: Bool { get }
    var showsSettingsConflictBadge: Bool { get }
    var usesDirectPlaybackToggle: Bool { get }

    func activate(in engine: PlaybackEngine)
    func deactivate(in engine: PlaybackEngine)
    func prepareCaptureIfNeeded(in engine: PlaybackEngine) async
    func startLifecycleWatchers(in engine: PlaybackEngine)
    func noteAppBecameActive(in engine: PlaybackEngine)
    func readyLogMessage(in engine: PlaybackEngine) -> String
    func pollStatus(in engine: PlaybackEngine)
    func reconfigureForDownstreamChange(in engine: PlaybackEngine)
    func applyPipeModeChange(
        dspOn: Bool,
        reason: String,
        persist: Bool,
        postControlSettings: Bool,
        in engine: PlaybackEngine
    )
    func applyDownstreamSettingsChange(
        reason: String,
        dspOn: Bool?,
        multiplierMode: DSPMultiplierMode?,
        in engine: PlaybackEngine
    )
    func syncFormatChain(
        reason: String,
        rebuildPackedPipe: Bool,
        rebuildKernel: Bool,
        postControlSettings: Bool,
        in engine: PlaybackEngine
    )
    func applyEndpointCapsReconciled(sessionOnBeforeReconcile: Bool, in engine: PlaybackEngine)
    func syncDownstreamChrome(
        dspLive: Bool,
        dspChrome: QuantapSourceToSinkDSPChrome,
        anyWindowVisible: Bool?,
        in engine: PlaybackEngine
    )
    func applyOpeningLiveStatus(dacLive: Bool, in engine: PlaybackEngine)
    func handleControlSession(op: Int32, in engine: PlaybackEngine) -> Bool
    func liveStatusLine(sinkName: String, in engine: PlaybackEngine) -> String
    func isDisplayChromeLive(in engine: PlaybackEngine) -> Bool
    func isPlaying(in engine: PlaybackEngine, dacChrome: QuantapSourceToSinkDACChrome) -> Bool
    func paintSourceChrome(
        in engine: PlaybackEngine,
        anyWindowVisible: Bool?
    ) -> QuantapSourceToSinkSourceChrome?
    func firstRunFacts(in engine: PlaybackEngine) -> FirstRunFacts
    func applySignalPathOverlay(_ snapshot: inout SignalPathSnapshot, in engine: PlaybackEngine)
    func sourceCardTitle(in engine: PlaybackEngine) -> String
    func sourceCardSystemImage(in engine: PlaybackEngine) -> String
    func sourceStatusLabel(in engine: PlaybackEngine, fallback: String) -> String
    func sourceStatusTone(in engine: PlaybackEngine) -> AudioSourceStatusTone
    func embeddedCoverImage(in engine: PlaybackEngine) -> NSImage?
    func trackInsightInput(in engine: PlaybackEngine) -> AudioSourceInsightInput
    func primaryTransportControl(in engine: PlaybackEngine) -> AudioSourcePrimaryControl
    func performPrimaryTransport(in engine: PlaybackEngine)
    func liveStatusSourceName(in engine: PlaybackEngine) -> String
    func stopActivePlaybackIfOwned(in engine: PlaybackEngine) -> Bool
}

extension AudioSource {
    var supportsOffGridMeasurement: Bool {
        kind.supportsOffGridMeasurement
    }

    var usesMixerRateFeedback: Bool {
        kind.usesMixerRateFeedback
    }

    var usesDirectSourceCard: Bool {
        false
    }

    var showsLocalTransportAccessory: Bool {
        false
    }

    var usesEmbeddedCoverArt: Bool {
        false
    }

    var showsSettingsConflictBadge: Bool {
        true
    }

    var usesDirectPlaybackToggle: Bool {
        false
    }

    func sourceCardTitle(in engine: PlaybackEngine) -> String {
        engine.session.captureSourceName
    }

    func sourceCardSystemImage(in _: PlaybackEngine) -> String {
        DashboardSymbol.music
    }

    func sourceStatusLabel(in _: PlaybackEngine, fallback: String) -> String {
        fallback
    }

    func sourceStatusTone(in _: PlaybackEngine) -> AudioSourceStatusTone {
        .fallback
    }

    func embeddedCoverImage(in _: PlaybackEngine) -> NSImage? {
        nil
    }

    func trackInsightInput(in engine: PlaybackEngine) -> AudioSourceInsightInput {
        let session = engine.session!
        return AudioSourceInsightInput(
            artist: session.music.track?.artist ?? "",
            title: session.music.track?.name ?? "",
            cardLine: session.musicCardTrackName,
            album: session.music.musicAlbumName,
            durationMs: session.music.lastTrackDurationMs
        )
    }

    func primaryTransportControl(in engine: PlaybackEngine) -> AudioSourcePrimaryControl {
        let session = engine.session!
        let title = ListenButtonTitle.title(streaming: session.isStreaming)
        return AudioSourcePrimaryControl(
            title: title,
            systemImage: session.isStreaming ? DashboardSymbol.stop : DashboardSymbol.start,
            isEnabled: session.isStreaming || session.output.isStartingStreaming || session.output.canStartTap,
            isStopAction: session.isStreaming,
            accessibilityLabel: title
        )
    }

    func performPrimaryTransport(in engine: PlaybackEngine) {
        engine.session.output.toggleStreaming()
    }

    func liveStatusSourceName(in engine: PlaybackEngine) -> String {
        engine.session.captureSourceName
    }

    func stopActivePlaybackIfOwned(in _: PlaybackEngine) -> Bool {
        false
    }

    func prepareCaptureIfNeeded(in _: PlaybackEngine) async {}

    func startLifecycleWatchers(in _: PlaybackEngine) {}

    func noteAppBecameActive(in _: PlaybackEngine) {}

    func readyLogMessage(in engine: PlaybackEngine) -> String {
        "Outputs ready — \(liveStatusSourceName(in: engine)) ready"
    }

    func applyPipeModeChange(
        dspOn: Bool,
        reason: String,
        persist: Bool,
        postControlSettings _: Bool,
        in engine: PlaybackEngine
    ) {
        let session = engine.session!
        session.dsp.isUpsamplingEnabled = dspOn
        if !dspOn { session.captureModel.signalPathDSPLiveAttached = false }
        if persist, !session.isPreview {
            AppSettingsStore.defaults.set(dspOn, forKey: StreamSession.isUpsamplingEnabledKey)
            if DSPEnablePersist.mayWriteEnabled(fromAutoClamp: false) {
                session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspEnabled: dspOn))
            }
        }
        if dspOn {
            session.dsp.dspUserChoseOff = false
            session.dsp.dspAutoOffNotice = nil
        }
        applyDownstreamSettingsChange(reason: reason, dspOn: dspOn, multiplierMode: nil, in: engine)
    }

    func applyDownstreamSettingsChange(
        reason _: String,
        dspOn: Bool?,
        multiplierMode _: DSPMultiplierMode?,
        in engine: PlaybackEngine
    ) {
        let session = engine.session!
        let effectiveDSPOn = dspOn ?? session.dsp.isUpsamplingEnabled
        session.pipeModeTask?.cancel()
        session.pipeMode = effectiveDSPOn ? .mixTimesLReady : .mixReady
        session.stageSourceToSinkControlDSPIfOwned(dspOn: effectiveDSPOn)
        reconfigureForDownstreamChange(in: engine)
    }

    func syncFormatChain(
        reason: String,
        rebuildPackedPipe: Bool,
        rebuildKernel _: Bool,
        postControlSettings: Bool,
        in engine: PlaybackEngine
    ) {
        if rebuildPackedPipe || postControlSettings {
            applyDownstreamSettingsChange(reason: reason, dspOn: nil, multiplierMode: nil, in: engine)
        }
    }

    func applyEndpointCapsReconciled(sessionOnBeforeReconcile _: Bool, in engine: PlaybackEngine) {
        let session = engine.session!
        if session.dsp.isUpsamplingEnabled || !session.usesLocalDAC {
            engine.applyDownstreamChange(reason: "endpoint caps")
        }
    }

    func syncDownstreamChrome(
        dspLive _: Bool,
        dspChrome _: QuantapSourceToSinkDSPChrome,
        anyWindowVisible _: Bool?,
        in _: PlaybackEngine
    ) {}

    func applyOpeningLiveStatus(dacLive _: Bool, in _: PlaybackEngine) {}

    func handleControlSession(op _: Int32, in _: PlaybackEngine) -> Bool {
        false
    }

    func liveStatusLine(sinkName: String, in engine: PlaybackEngine) -> String {
        "Streaming — \(liveStatusSourceName(in: engine)) → \(sinkName)"
    }
}
