import Foundation
import Observation

@MainActor
@Observable
final class SessionCaptureChromeModel {
    @ObservationIgnored weak var session: StreamSession!

    var status: String = "Idle — start Music and pick a renderer"
    var captureState: CaptureState = .idle
    var tapDescription = "Not installed"
    var tapLooksInteger = false
    var tapPayloadKind: TapPayloadKind = .unknown
    var tapHandoff = TapHandoff.catap
    var formatRaceSummary = ""
    var mixHopWatchBadgeSuppressUntil: Date?
    var huntCadenceChrome: MixHuntCadenceSnapshot = .inactive
    var signalPathDSPLiveAttached = false
    var signalPathChrome: SignalPathSnapshot = .idle
    var isTapAllowed = false
    var tapTCCClientMinted = false
    var tapIOStartArmed = false

    func resetIdleChrome() {
        status = "Idle — start Music and pick a renderer"
        captureState = .idle
        tapDescription = "Not installed"
        tapLooksInteger = false
        tapPayloadKind = .unknown
        tapHandoff = .catap
        formatRaceSummary = ""
        mixHopWatchBadgeSuppressUntil = nil
        huntCadenceChrome = .inactive
        signalPathDSPLiveAttached = false
        signalPathChrome = .idle
    }
}

extension SessionCaptureChromeModel {
    var tapPayloadBadge: String {
        session.captureModel.tapPayloadKind.badge
    }

    var mixLocalDACHolding: Bool {
        session.mixLocalDACHoldCause.isHolding
    }
}

extension SessionCaptureChromeModel {
    /// Microphone sheet only while idle. After Allow, HAL starts must not request again.
    static let microphoneGate = CaptureMicrophoneGate()

    func preflightMicrophoneAccess() async {
        _ = await Self.microphoneGate.resolve(allowPrompt: true)
    }
}

@MainActor
@Observable
final class SessionDSPModel {
    @ObservationIgnored weak var session: StreamSession!

    var isUpsamplingEnabled = DSPSettings.default.isUpsamplingEnabled
    var dspUserChoseOff = false
    @ObservationIgnored var dspPipeGeneration: UInt64 = 0
    @ObservationIgnored var tonePersistPending = false
    var dspAutoOffNotice: String?
    var upsampleMultiplierMode: DSPMultiplierMode = DSPSettings.default.upsampleMultiplierMode
    var upsampleMultiplier: Int = DSPSettings.default.upsampleMultiplier
    var upsampleFilterLength: Int = DSPSettings.default.upsampleFilterLength
    var dspPhase: DSPPhase = DSPSettings.default.dspPhase
    var dspPassband: DSPPassband = DSPSettings.default.dspPassband
    var dspAllowImaging = DSPSettings.default.dspAllowImaging
    var dspSoloDelta = DSPSettings.default.dspSoloDelta
    var dspDither: DSPDither = DSPSettings.default.dspDither
    var dspPrototype: DSPPrototype = DSPSettings.default.advanced.prototype
    var dspPhaseMath: DSPPhaseMath = DSPSettings.default.advanced.phaseMath
    var dspHybridSplit: DSPHybridSplit = DSPSettings.default.advanced.hybridSplit
    var dspConvolve: DSPConvolve = DSPSettings.default.advanced.convolve
    var dspUserConfigs: [DSPUserConfig] = []
    var dspTone = DSPToneCurve.default
    var toneUndoStack = DSPToneUndoStack()
    var dspToneUserConfigs: [DSPToneUserConfig] = []
    var toneSoloBandIndex: Int?
    var lastOPRAGhostCurve: DSPToneCurve?
    var dspOutputBits: DSPOutputPick = .follow
    /// Headphone crossfeed code (DSPCrossfeed.h); Off until picked, saved per output.
    var dspCrossfeed: Int32 = 0
    /// ISO 226 equal-loudness contour (off by default).
    var dspLoudnessEnabled = false
    var dspLoudnessRefDb: Double = -20.0
    var dspLoudnessStrength: Double = 0.50
    var dspLimitCeiling = DSPLimitCeiling.default
    var always24BitPipe = false
    var always32BitPipe = false

    @ObservationIgnored var dspDelayVisualKey: DSPSincKernel.DelayVisualKey?
    @ObservationIgnored var dspDelayVisualCached: DSPSincKernel.DelayVisual?
    @ObservationIgnored var dspCompareDelayVisualKey: DSPCompareDelayVisualKey?
    @ObservationIgnored var dspCompareDelayVisualCached: DSPCompareDelayVisualSpec?
    @ObservationIgnored var matchedConfigKey: (settings: DSPSettings, configs: [DSPUserConfig])?
    @ObservationIgnored var matchedConfigCached: DSPUserConfig?
    @ObservationIgnored var matchedToneConfigKey: (curve: DSPToneCurve, configs: [DSPToneUserConfig])?
    @ObservationIgnored var matchedToneConfigCached: DSPToneUserConfig?
    @ObservationIgnored var lastPushedLoudnessCode: UInt64 = 0

    func sectionBody(block: DSPEnableBlock?, diagnosticHold: Bool) -> DSPSectionBody {
        DSPSectionBody.resolve(
            enabled: isUpsamplingEnabled,
            block: block,
            autoOff: dspAutoOffNotice,
            diagnosticHold: diagnosticHold
        )
    }

    var spectrumKernelChrome: SpectrumKernelChrome {
        SpectrumKernelChrome(
            passband: dspPassband,
            multiplier: upsampleMultiplier,
            allowImaging: dspAllowImaging
        )
    }
}

@MainActor
@Observable
final class SessionTelemetryModel {
    @ObservationIgnored weak var session: StreamSession!

    var diagnosticsHeaderBadge: DiagnosticsHeaderAlert.Badge?
    var halHealth = HALHealth()
    var halPressure = false
    var dspHealth = DSPLoopHealth()
    var chromeHealth = ChromeHealth()
    var spectrumHealth = SpectrumHealth()
    var meterPresentHealth = MeterPresentHealth()
    var syncOffsetMs: Double = 0
    var pipelineLatencyMs: Double = 0

    var bufferFill: Double = 0
    var bufferSeconds: Double = 0
    var bufferHolding = false
    var httpClientCount = 0
    var httpTxRate = 0.0
    var httpRxRate = 0.0
    var httpTxActive = false
    var httpRxActive = false

    var dspTonePeak: Float = 0
    var dspKernelFill: Double = 0
    var dspPeakFraction: Double = 0
    var dspDelaySeconds: Double = 0
    var dspDelayRemainingSeconds: Double = 0
    var dspCompareKernelFill: Double = 0
    var dspComparePeakFraction: Double = 0
    var dspCompareDelaySeconds: Double = 0
    var dspCompareRemainingSeconds: Double = 0
    var dspCompareTapCount: Int = 0

    var tapModified24 = false
    var tapFloatPCMUnitDyadic = false
    var tapSilent = false
    /// Packed C++ silence door verdict; paint only.
    var sourceToSinkSilence: Int32 = 0
    var tapSlidingGridOn = false
    var tapSlidingGridOff = false
    var tapSlidingGridBuilding = false
    var tapIoprocSawOffUnitDyadic = false
    var tapOffIoprocRun = 0
    var tapBudgetIoprocUsed = 0
    var tapIoprocBudget = 0
    var tapSlidingConfirmWindows = 0
    var tapOffIoprocTotal = 0
    var tapOffBurstHard = 0
    var tapGridConfirm = 0
    var tapGridConfirm16 = 0
    var tapGridConfirm24 = 0
    var tapCadenceMeasuredHz: Double = 0
    var tapCadenceExpectedHz: Double = 0
    var tapCadenceLost = false
    var tapNoData = true
    var tapZeroData = false
    var tapHuntSweeps = 0
    @ObservationIgnored var lastMusicControlsSeq: UInt32 = 0
    var tapSampleDump = ""
    var tapProbeLogPath = ""
}

extension SessionTelemetryModel {
    func resetSourceSlidingTelemetry() {
        session.setIfChanged(\.telemetry.tapSlidingGridOn, false)
        session.setIfChanged(\.telemetry.tapSlidingGridOff, false)
        session.setIfChanged(\.telemetry.tapSlidingGridBuilding, false)
        session.setIfChanged(\.telemetry.tapIoprocSawOffUnitDyadic, false)
        session.setIfChanged(\.telemetry.tapOffIoprocRun, 0)
        session.setIfChanged(\.telemetry.tapBudgetIoprocUsed, 0)
        session.setIfChanged(\.telemetry.tapIoprocBudget, 0)
        session.setIfChanged(\.telemetry.tapSlidingConfirmWindows, 0)
        session.setIfChanged(\.telemetry.tapOffIoprocTotal, 0)
        session.setIfChanged(\.telemetry.tapOffBurstHard, 0)
        session.setIfChanged(\.telemetry.tapCadenceMeasuredHz, 0)
        session.setIfChanged(\.telemetry.tapCadenceExpectedHz, 0)
        session.setIfChanged(\.telemetry.tapCadenceLost, false)
        session.setIfChanged(\.telemetry.tapNoData, true)
        session.setIfChanged(\.telemetry.tapZeroData, false)
        session.setIfChanged(\.telemetry.tapHuntSweeps, 0)
    }

    func applySourceSlidingTelemetry(_ chrome: QuantapSourceToSinkSourceChrome) {
        session.setIfChanged(\.telemetry.tapSlidingGridOn, chrome.slidingOn != 0)
        session.setIfChanged(\.telemetry.tapSlidingGridOff, chrome.slidingOff != 0)
        session.setIfChanged(\.telemetry.tapSlidingGridBuilding, chrome.slidingBuilding != 0)
        session.setIfChanged(\.telemetry.tapIoprocSawOffUnitDyadic, chrome.sawOffUnitDyadic != 0)
        session.setIfChanged(\.telemetry.tapOffIoprocRun, Int(chrome.offIoprocRun))
        session.setIfChanged(\.telemetry.tapBudgetIoprocUsed, Int(chrome.budgetIoprocUsed))
        session.setIfChanged(\.telemetry.tapIoprocBudget, Int(chrome.ioprocBudget))
        session.setIfChanged(\.telemetry.tapSlidingConfirmWindows, Int(chrome.confirmWindows))
        session.setIfChanged(\.telemetry.tapOffIoprocTotal, Int(chrome.offIoprocTotal))
        session.setIfChanged(\.telemetry.tapOffBurstHard, Int(chrome.offBurstHard))
        let quantizedCadenceHz = chrome.cadenceMeasuredHz > 0
            ? (chrome.cadenceMeasuredHz * 10).rounded() / 10
            : chrome.cadenceMeasuredHz
        session.setIfChanged(\.telemetry.tapCadenceMeasuredHz, quantizedCadenceHz)
        session.setIfChanged(\.telemetry.tapCadenceExpectedHz, chrome.cadenceExpectedHz)
        session.setIfChanged(\.telemetry.tapCadenceLost, chrome.cadenceLost != 0)
        session.setIfChanged(\.telemetry.tapNoData, chrome.noData != 0)
        session.setIfChanged(\.telemetry.tapZeroData, chrome.zeroData != 0)
        session.setIfChanged(\.telemetry.tapHuntSweeps, Int(chrome.huntSweeps))
        if chrome.musicControlsSeq != lastMusicControlsSeq {
            lastMusicControlsSeq = chrome.musicControlsSeq
            session.music.refreshMusicPlaybackSettings(force: true)
        }
    }
}

@MainActor
@Observable
final class SessionDiagnosticsModel {
    @ObservationIgnored weak var session: StreamSession!

    var bitExactDiagnosticActive = false
    var bitExactDiagnosticDepth: SyntheticBitDepth = .int24
    var bitExactDiagnosticStereo: SyntheticStereoMode = .identical
    @ObservationIgnored let teardownBag = DeinitTeardownBag()
    @ObservationIgnored var bitExactDiagnosticGeneration: UInt64 = 0
    var bitExactDiagnosticSnapshot: EngineDiagnosticSnapshot?
    var bitExactDiagnosticPipeFormat: StreamFormat?
    var bitExactDiagnosticEndsAt: Date?
    var bitExactDiagnosticSourceLabel = ""
    var bitExactDiagnosticSource: BitExactDiagnosticSourceKind?
    var bitExactDiagnosticLastResult = ""
    var bitExactLastWAVURL: URL? = {
        guard let path = AppSettingsStore.defaults.string(forKey: StreamSession.bitExactLastWAVPathKey),
              !path.isEmpty,
              FileManager.default.fileExists(atPath: path)
        else { return nil }
        return URL(fileURLWithPath: path)
    }()

    var tapPCMTraceEnabled = false
    var tapPackTraceEnabled = false
    var keepDigTracesWhileLive = false
    var logAmount: QuantapLogAmount = .general
    var logComponents: UInt32 = 0
    var events: [SessionEvent] = []
}
