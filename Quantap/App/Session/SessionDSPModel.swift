import Foundation
import Observation

@MainActor
@Observable
final class SessionDSPModel {
    @ObservationIgnored weak var session: StreamSession?

    private(set) var isUpsamplingEnabled = DSPSettings.default.isUpsamplingEnabled

    func setIsUpsamplingEnabled(_ value: Bool) {
        guard isUpsamplingEnabled != value else { return }
        isUpsamplingEnabled = value
    }

    var dspUserChoseOff = false
    @ObservationIgnored var dspPipeGeneration: UInt64 = 0
    @ObservationIgnored var tonePersistPending = false
    var dspAutoOffNotice: String?
    var upsampleMultiplierMode: DSPMultiplierMode = DSPSettings.default.upsampleMultiplierMode
    private(set) var upsampleMultiplier: Int = DSPSettings.default.upsampleMultiplier

    func setUpsampleMultiplier(_ value: Int) {
        guard upsampleMultiplier != value else { return }
        upsampleMultiplier = value
    }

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
    private(set) var outputProfiles: [OutputProfile] = []
    private(set) var activeOutputProfileByEndpoint: [String: UUID] = [:]
    @ObservationIgnored var applyingOutputProfile = false

    func setOutputProfiles(_ profiles: [OutputProfile]) {
        outputProfiles = profiles
    }

    func setActiveOutputProfileByEndpoint(_ map: [String: UUID]) {
        activeOutputProfileByEndpoint = map
    }

    var dspTone = DSPToneCurve.default
    var toneUndoStack = DSPToneUndoStack()
    private(set) var protectedConvolutionIDs: Set<UUID> = []
    var dspToneUserConfigs: [DSPToneUserConfig] = []
    var toneSoloBandIndex: Int?
    var lastOPRAGhostCurve: DSPToneCurve?

    func setToneUndoStack(_ stack: DSPToneUndoStack) {
        toneUndoStack = stack
    }

    func setProtectedConvolutionIDs(_ ids: Set<UUID>) {
        protectedConvolutionIDs = ids
    }

    func clearProtectedConvolutionIDs() -> Set<UUID> {
        let protected = protectedConvolutionIDs
        protectedConvolutionIDs = []
        return protected
    }

    func setDSPToneUserConfigs(_ configs: [DSPToneUserConfig]) {
        dspToneUserConfigs = configs
    }

    func setToneSoloBandIndex(_ index: Int?) {
        toneSoloBandIndex = index
    }

    func setLastOPRAGhostCurve(_ curve: DSPToneCurve?) {
        lastOPRAGhostCurve = curve
    }

    var dspOutputBits: DSPOutputPick = .follow
    /// Headphone crossfeed code (DSPCrossfeed.h); Off until picked, saved per output.
    var dspCrossfeed: Int32 = 0
    /// Binaural / HRTF speaker virtualization code (DSPBinaural.h); Off until picked.
    var dspBinaural: Int32 = 0
    /// ISO 226 equal-loudness contour (off by default).
    var dspLoudnessEnabled = false
    var dspLoudnessRefDb: Double = -20.0
    var dspLoudnessStrength: Double = 0.50
    private(set) var replayGainMode: ReplayGainMode = .off
    private(set) var replayGainPreventClipping = true
    private(set) var activeReplayGainDb: Double?
    private(set) var activeDSDDSPBoostDb: Double = 0
    private(set) var dsdPCMLowPass: DSDPCMLowPass = .auto
    private(set) var dsdPCMGain: DSDPCMGain = .db0
    private(set) var dsdPCMFilterPhase: DSDPCMFilterPhase = .linear

    func setReplayGainMode(_ mode: ReplayGainMode) {
        guard replayGainMode != mode else { return }
        replayGainMode = mode
    }

    func setReplayGainPreventClipping(_ on: Bool) {
        guard replayGainPreventClipping != on else { return }
        replayGainPreventClipping = on
    }

    func setActiveReplayGainDb(_ db: Double?) {
        activeReplayGainDb = db
    }

    func setActiveDSDDSPBoostDb(_ db: Double) {
        activeDSDDSPBoostDb = db
    }

    func setDSDPCMLowPass(_ value: DSDPCMLowPass) {
        guard dsdPCMLowPass != value else { return }
        dsdPCMLowPass = value
    }

    func setDSDPCMGain(_ value: DSDPCMGain) {
        guard dsdPCMGain != value else { return }
        dsdPCMGain = value
    }

    func setDSDPCMFilterPhase(_ value: DSDPCMFilterPhase) {
        guard dsdPCMFilterPhase != value else { return }
        dsdPCMFilterPhase = value
    }

    var dspLimitCeiling = DSPLimitCeiling.default
    var dspISPHeadroom = false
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
