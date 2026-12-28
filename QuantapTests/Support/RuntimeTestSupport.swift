import CoreAudio
import CoreGraphics
import Foundation
@testable import Quantap

// MARK: - Chrome & Play-Gate Test Overloads

extension CaptureChrome {
    static func qualityLabel(
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        gridPhase: GridSessionPhase = .idle,
        musicPlaying: Bool = true,
        silent: Bool,
        slidingOn: Bool,
        slidingOff: Bool,
        slidingBuilding: Bool,
        endpointLimited: Bool = false,
        scrubProving: Bool = false,
        noData: Bool = false,
        cleanWord: String = "bit-perfect"
    ) -> String {
        MixHuntChrome.qualityLabel(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: gridPhase,
            musicPlaying: musicPlaying,
            silent: silent,
            slidingOn: slidingOn,
            slidingOff: slidingOff,
            slidingBuilding: slidingBuilding,
            endpointLimited: endpointLimited,
            scrubProving: scrubProving,
            noData: noData,
            cleanWord: cleanWord
        )
    }

    static func showsBitPerfect(
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        gridPhase: GridSessionPhase = .idle,
        musicPlaying: Bool = true,
        silent: Bool,
        slidingOn: Bool,
        slidingOff: Bool,
        scrubProving: Bool = false,
        noData: Bool = false
    ) -> Bool {
        MixHuntChrome.showsBitPerfect(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: gridPhase,
            musicPlaying: musicPlaying,
            silent: silent,
            slidingOn: slidingOn,
            slidingOff: slidingOff,
            scrubProving: scrubProving,
            noData: noData
        )
    }

    static func qualityHelp(
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        gridPhase: GridSessionPhase = .idle,
        musicPlaying: Bool = true,
        silent: Bool,
        slidingOn: Bool,
        slidingOff: Bool,
        slidingBuilding: Bool,
        floatPCMUnitDyadic: Bool,
        payloadKind: TapPayloadKind,
        handoff24: Bool,
        scrubProving: Bool = false,
        silence: Int32 = 0,
        noData: Bool = false
    ) -> String {
        qualityHelp(
            TapHopChromeSnapshot(
                huntCadence: huntCadence,
                streaming: streaming,
                gridPhase: gridPhase,
                musicPlaying: musicPlaying,
                silent: silent,
                slidingOn: slidingOn,
                slidingOff: slidingOff,
                slidingBuilding: slidingBuilding,
                scrubProving: scrubProving,
                silence: silence,
                noData: noData
            ),
            floatPCMUnitDyadic: floatPCMUnitDyadic,
            payloadKind: payloadKind,
            handoff24: handoff24
        )
    }

    static func qualityTone(
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        gridPhase: GridSessionPhase = .idle,
        musicPlaying: Bool = true,
        silent: Bool,
        slidingOn: Bool,
        slidingOff: Bool,
        slidingBuilding: Bool,
        endpointLimited: Bool = false,
        scrubProving: Bool = false,
        noData: Bool = false,
        cleanWord: String = "bit-perfect"
    ) -> Tone {
        MixHuntChrome.qualityTone(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: gridPhase,
            musicPlaying: musicPlaying,
            silent: silent,
            slidingOn: slidingOn,
            slidingOff: slidingOff,
            slidingBuilding: slidingBuilding,
            endpointLimited: endpointLimited,
            scrubProving: scrubProving,
            noData: noData,
            cleanWord: cleanWord
        )
    }
}

extension MixHuntChrome {
    static func qualityLabel(
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        gridPhase: GridSessionPhase = .idle,
        musicPlaying: Bool = true,
        silent: Bool,
        slidingOn: Bool,
        slidingOff: Bool,
        slidingBuilding: Bool,
        endpointLimited: Bool = false,
        scrubProving: Bool = false,
        noData: Bool = false,
        cleanWord: String = "bit-perfect"
    ) -> String {
        qualityLabel(
            TapHopChromeSnapshot(
                huntCadence: huntCadence,
                streaming: streaming,
                gridPhase: gridPhase,
                musicPlaying: musicPlaying,
                silent: silent,
                slidingOn: slidingOn,
                slidingOff: slidingOff,
                slidingBuilding: slidingBuilding,
                endpointLimited: endpointLimited,
                scrubProving: scrubProving,
                noData: noData
            ),
            cleanWord: cleanWord
        )
    }

    static func qualityHelp(huntCadence: MixHuntCadenceSnapshot = .inactive) -> String? {
        guard huntCadence.huntActive else { return nil }
        return qualityHelp(
            TapHopChromeSnapshot(
                huntCadence: huntCadence,
                streaming: true,
                gridPhase: .hunting,
                musicPlaying: true,
                silent: false,
                slidingOn: false,
                slidingOff: false,
                slidingBuilding: false
            )
        )
    }

    static func qualityTone(
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        gridPhase: GridSessionPhase = .idle,
        musicPlaying: Bool = true,
        silent: Bool,
        slidingOn: Bool,
        slidingOff: Bool,
        slidingBuilding: Bool,
        endpointLimited: Bool = false,
        scrubProving: Bool = false,
        noData: Bool = false,
        cleanWord: String = "bit-perfect"
    ) -> CaptureChrome.Tone {
        qualityTone(
            TapHopChromeSnapshot(
                huntCadence: huntCadence,
                streaming: streaming,
                gridPhase: gridPhase,
                musicPlaying: musicPlaying,
                silent: silent,
                slidingOn: slidingOn,
                slidingOff: slidingOff,
                slidingBuilding: slidingBuilding,
                endpointLimited: endpointLimited,
                scrubProving: scrubProving,
                noData: noData
            ),
            cleanWord: cleanWord
        )
    }
}

extension BitExactPlayGate {
    static func block(
        ingestOn: Bool,
        musicPlaying: Bool,
        holdCause: LocalDACHoldCause,
        isLocalDACMode: Bool,
        localDACLive: Bool,
        usbVolume: Bool,
        integerClient: Bool,
        integerDeclined: Bool
    ) -> BitExactPlayBlock? {
        block(
            BitExactPlayFacts(
                ingestOn: ingestOn,
                musicPlaying: musicPlaying,
                holdCause: holdCause,
                isLocalDACMode: isLocalDACMode,
                localDACLive: localDACLive,
                usbVolume: usbVolume,
                integerClient: integerClient,
                integerDeclined: integerDeclined
            )
        )
    }

    static func mayBegin(
        ingestOn: Bool,
        musicPlaying: Bool,
        holdCause: LocalDACHoldCause,
        isLocalDACMode: Bool,
        localDACLive: Bool,
        usbVolume: Bool,
        integerClient: Bool,
        integerDeclined: Bool
    ) -> Bool {
        mayBegin(
            BitExactPlayFacts(
                ingestOn: ingestOn,
                musicPlaying: musicPlaying,
                holdCause: holdCause,
                isLocalDACMode: isLocalDACMode,
                localDACLive: localDACLive,
                usbVolume: usbVolume,
                integerClient: integerClient,
                integerDeclined: integerDeclined
            )
        )
    }

    static func disabledReason(
        ingestOn: Bool,
        musicPlaying: Bool,
        holdCause: LocalDACHoldCause,
        isLocalDACMode: Bool,
        localDACLive: Bool,
        usbVolume: Bool,
        integerClient: Bool,
        integerDeclined: Bool
    ) -> String {
        disabledReason(
            BitExactPlayFacts(
                ingestOn: ingestOn,
                musicPlaying: musicPlaying,
                holdCause: holdCause,
                isLocalDACMode: isLocalDACMode,
                localDACLive: localDACLive,
                usbVolume: usbVolume,
                integerClient: integerClient,
                integerDeclined: integerDeclined
            )
        )
    }
}

extension DSPUserConfig {
    func matches(
        isUpsamplingEnabled: Bool,
        upsampleMultiplierMode: DSPMultiplierMode,
        taps: Int,
        phase: DSPPhase,
        passband: DSPPassband,
        allowImaging: Bool,
        prototype: DSPPrototype = .hann,
        phaseMath: DSPPhaseMath = .soxLerp,
        hybridSplit: DSPHybridSplit = .complementary,
        convolve: DSPConvolve = .polyphase
    ) -> Bool {
        matches(
            isUpsamplingEnabled: isUpsamplingEnabled,
            upsampleMultiplierMode: Int(upsampleMultiplierMode.rawValue),
            taps: taps,
            phase: phase,
            passband: passband,
            allowImaging: allowImaging,
            prototype: prototype,
            phaseMath: phaseMath,
            hybridSplit: hybridSplit,
            convolve: convolve
        )
    }

    func matches(
        isUpsamplingEnabled: Bool,
        upsampleMultiplierMode: Int,
        taps: Int,
        phase: DSPPhase,
        passband: DSPPassband,
        allowImaging: Bool,
        prototype: DSPPrototype = .hann,
        phaseMath: DSPPhaseMath = .soxLerp,
        hybridSplit: DSPHybridSplit = .complementary,
        convolve: DSPConvolve = .polyphase
    ) -> Bool {
        self.isUpsamplingEnabled == isUpsamplingEnabled
            && self.upsampleMultiplierMode == DSPMultiplierMode.clamped(upsampleMultiplierMode)
            && self.taps == DSPSincKernel.TapLength.clamped(taps)
            && self.phase == phase
            && self.passband == passband
            && self.allowImaging == allowImaging
            && self.prototype == prototype
            && self.phaseMath == phaseMath
            && self.hybridSplit == hybridSplit
            && self.convolve == convolve
    }
}

// MARK: - TrackInsightAlbumChrome Test Layout Helpers

extension TrackInsightAlbumChrome {
    enum HeroContentMode: String, Equatable, Sendable, CaseIterable {
        case fit
        case fill
    }

    enum HeroBandFill: String, Equatable, Sendable, CaseIterable {
        case blurredCover
        case flatVoid
    }

    static let heroContentMode: HeroContentMode = .fit
    static let heroBandFill: HeroBandFill = .blurredCover

    static var heroUsesAspectFit: Bool {
        heroContentMode == .fit
    }

    static var heroUsesBlurredBandFill: Bool {
        heroBandFill == .blurredCover
    }

    static var heroForbidsHardCrop: Bool {
        heroContentMode != .fill
    }

    static var heroForbidsFlatVoid: Bool {
        heroBandFill != .flatVoid
    }

    static func stripContentWidth(count: Int, layout: StripLayout) -> CGFloat {
        guard count > 0 else { return 0 }
        let gaps = max(0, count - 1)
        return layout.leadingInset
            + layout.trailingInset
            + CGFloat(count) * layout.thumbSide
            + CGFloat(gaps) * layout.spacing
    }

    static func stripSpansCard(count: Int, cardWidth: CGFloat) -> Bool {
        let layout = stripLayout(count: count, cardWidth: cardWidth)
        guard !layout.scrolls else { return false }
        return abs(stripContentWidth(count: count, layout: layout) - cardWidth) < 0.001
    }

    static func heroFittedRect(imageSize: CGSize, canvas: CGSize) -> CGRect {
        guard imageSize.width > 0, imageSize.height > 0, canvas.width > 0, canvas.height > 0 else {
            return .zero
        }
        let scale = min(canvas.width / imageSize.width, canvas.height / imageSize.height)
        let width = imageSize.width * scale
        let height = imageSize.height * scale
        return CGRect(x: (canvas.width - width) / 2, y: (canvas.height - height) / 2, width: width, height: height)
    }

    static func heroFitsWithoutCrop(imageSize: CGSize, canvas: CGSize) -> Bool {
        let fitted = heroFittedRect(imageSize: imageSize, canvas: canvas)
        guard fitted.width > 0, fitted.height > 0 else { return false }
        let eps: CGFloat = 0.001
        let inside = fitted.minX >= -eps
            && fitted.minY >= -eps
            && fitted.maxX <= canvas.width + eps
            && fitted.maxY <= canvas.height + eps
        let aspect = abs((fitted.width / imageSize.width) - (fitted.height / imageSize.height)) < eps
        return inside && aspect
    }
}

// MARK: - Test-Only Contract & Diagnostic Types

enum SessionCoordinatorKind: String, Equatable, Sendable, CaseIterable {
    case pipe
    case hunt
    case egress
    case fanout
}

enum EgressCoordinatorSurface {
    static let requestAPI = "requestEgress"
    static let clockOnlyAPI = "requestEgressClockOnly"
    static let writerFiles: Set<String> = EgressClock.sessionAllowList
    static let requestCallers: Set<String> = EgressClock.requestEgressCallers
}

enum FanoutCoordinator {
    static let barrierAPI = "wipePlayPathWithBarrier"
    static let resetBarrierAPI = "resetPlayPathWithBarrier"
    static let attachAPI = "attachOutputRings"
    static let offTailBarrierBeforeStopPolicy = "quantap_fanout_off_tail_barrier_before_stop"
    static let livePackWipeBarrierPolicy = "quantap_fanout_live_pack_wipe_requires_barrier"
    static let livePackWipeBarrierCheckScript = "scripts/check-fanout-live-pack-wipe-barrier.py"

    static let writerFiles: Set<String> = [
        "SessionOutputControllerRings.swift",
        "PCMRingBuffer.swift",
    ]

    static let barrierCallers: Set<String> = [
        "StreamSessionPostLock.swift",
    ]

    static let resetBarrierCallers: Set<String> = [
        "SessionOutputControllerRings.swift",
    ]

    static let attachCallers: Set<String> = [
        "StreamSessionSourceToSinkBridge.swift",
        "SessionOutputControllerRings.swift",
        "SessionOutputControllerRenderer.swift",
        "StreamSessionPostLock.swift",
    ]

    static let adoptFormatCallers: Set<String> = [
        "SessionDeviceControllerRefresh.swift",
        "SessionExecutionControlLoop.swift",
        "StreamSessionPostLock.swift",
        "PipeCoordinatorHop.swift",
    ]

    static let playPackResetAPI = "resetPackedRings"

    static let dlnaForbiddenDACClockTokens: Set<String> = [
        "requestEgress(",
        "requestEgressClockOnly(",
        "playAndWait(",
        "writeDACOutputClock(",
        "restampOutputClockGated(",
        "stampRingFormatForDSPOff(",
        "setOutputSampleRate(",
        "kAudioDevicePropertyNominalSampleRate",
    ]
}

enum DSPCoordinator {
    static let settingsAPI = "applyDSPSettings"
    static let reconcileAPI = "reconcileDSPWithEndpoint"
    static let livePipelineAccessPolicy = "quantap_dsp_live_pipeline_access_requires_snapshot"
    static let livePipelineAccessCheckScript = "scripts/check-dsp-pipeline-access.py"
    static let writerFiles: Set<String> = [
        "DSPCoordinatorSettings.swift",
        "DSPCoordinatorEndpoint.swift",
        "DSPCoordinatorAB.swift",
        "DSPCoordinatorTone.swift",
        "DSPCoordinatorControlWire.swift",
        "DSPCoordinatorReplayGain.swift",
        "SessionDSPModelParameters.swift",
        "StreamSessionPipeMode.swift",
        "HostPipeSwiftDispatch.swift",
    ]
    static let pipeIntentFiles: Set<String> = [
        "DSPCoordinatorSettings.swift",
        "DSPCoordinatorEndpoint.swift",
        "SessionDSPModelParameters.swift",
    ]
}

private func localDACClockHz(_ rate: Double) -> String {
    let rounded = rate.rounded()
    guard rate.isFinite, rounded < Double(Int.max), rounded > Double(Int.min) else { return "non-finite" }
    return String(Int(rounded))
}

enum LocalDACClockDiag {
    static func writeLine(
        rate: Double,
        wrote: Bool,
        already: Bool,
        isMusicMixDump: Bool
    ) -> String {
        let hz = localDACClockHz(rate)
        if isMusicMixDump {
            return "localDAC-clock skip mix-dump \(hz) Hz"
        }
        if already {
            return "localDAC-clock already \(hz) Hz"
        }
        if wrote {
            return "localDAC-clock Set \(hz) Hz"
        }
        return "localDAC-clock skip \(hz) Hz"
    }

    static func physicalLine(rate: Double, wrote: Bool) -> String {
        let hz = localDACClockHz(rate)
        return wrote
            ? "localDAC-clock physical \(hz) Hz"
            : "localDAC-clock physical skip \(hz) Hz"
    }

    static func nominalLine(rate: Double, wrote: Bool) -> String {
        let hz = localDACClockHz(rate)
        return wrote
            ? "localDAC-clock Nominal \(hz) Hz"
            : "localDAC-clock Nominal skip \(hz) Hz"
    }
}

enum HardLeaveEffect {
    struct KeepProveArmPlan: Equatable {
        let logReason: String
        let armReason: String
        let afterCommit: GridHardLeaveAfterCommit
    }

    static func keepProveArmPlan(from apply: QuantapKeepProveApply) -> KeepProveArmPlan {
        let why =
            switch apply.logWhy {
            case Int32(quantapKeepProveLeaveLogWrongRate): "wrong-rate"
            case Int32(quantapKeepProveLeaveLogKeepWall): "keep-wall"
            default: "keep-unproven"
            }
        let leavePreferredHz: Double? = apply.hasPreselectedHz != 0 ? apply.preselectedHz : nil
        let preferredNote: String = {
            guard let hz = leavePreferredHz else { return "" }
            return String(format: " preferred=%.0f", hz)
        }()
        let dirtyNote = apply.dirtyCold != 0 ? " dirty=1" : ""
        let detail = "why=\(why)\(preferredNote)\(dirtyNote)"
        return KeepProveArmPlan(
            logReason: "keep-prove leave — \(detail)",
            armReason: "grid-hunt leave \(detail)",
            afterCommit: .park(coldStart: apply.dirtyCold != 0, preselectedHz: leavePreferredHz)
        )
    }

    static let scrubWrongRateArmPlan = KeepProveArmPlan(
        logReason: "scrub-seek leave — why=wrong-rate",
        armReason: "grid-hunt leave why=wrong-rate",
        afterCommit: .park(coldStart: true, preselectedHz: nil)
    )
}

enum SpectrumPanelBadge {
    static var reservedTitles: [String] {
        SpectrumDeltaEnd.allCases.flatMap { a in
            SpectrumDeltaEnd.allCases.map { b in SpectrumDeltaEnd.title(a: a, b: b) }
        }
    }

    static func liveEnable(_ chrome: SpectrumChrome) -> SpectrumEnable {
        SpectrumEnable.fromToggle(chrome.dspLive)
    }

    static func resolve(_ chrome: SpectrumChrome) -> String? {
        resolve(enable: liveEnable(chrome), dspLive: chrome.dspLive, title: chrome.deltaTitle)
    }

    static func resolve(enable: SpectrumEnable, deltaKind: SpectrumDeltaKind) -> String? {
        guard enable.runsFFT, deltaKind.isLive else { return nil }
        return deltaKind.paneTitle
    }

    static func resolve(enable: SpectrumEnable, dspLive: Bool, title: String) -> String? {
        guard enable.runsFFT, dspLive, !title.isEmpty else { return nil }
        return title
    }
}

final class DSPABAlignPlan: Sendable {
    let padB: Int
    let needTapFrames: Int

    init(groupDelayA: Int, groupDelayB: Int) {
        let padB = DSPABCompare.livePadB(groupDelayA: groupDelayA, groupDelayB: groupDelayB)
        self.padB = padB
        needTapFrames = max(groupDelayB, 0) + padB
    }
}

enum MusicProcessTap: Equatable, Sendable {
    case deviceStream
    case none

    static func createLine(status: OSStatus, tapID: AudioObjectID) -> String {
        if status == noErr, tapID == kAudioObjectUnknown || tapID == 0 {
            return "create-tap noErr tapID=0 (invalid description)"
        }
        return "create-tap status=\(status) tapID=\(tapID)"
    }
}

enum GridMixHuntSkipReason: String, Equatable, Sendable, CaseIterable {
    case silent
    case dark
    case wrongHz
    case hogPark
    case gridOff
    case musicIdle
}
