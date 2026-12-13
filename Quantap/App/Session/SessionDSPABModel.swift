import AppKit
import CoreAudio
import Foundation
import Network
import Observation

enum DSPABMode: String, CaseIterable, Identifiable {
    case ab = "A | B"
    case abx = "ABX"

    var id: String {
        rawValue
    }
}

enum DSPABListenTarget: String, CaseIterable, Identifiable {
    case a = "A"
    case b = "B"
    case x = "X"

    var id: String {
        rawValue
    }
}

struct DSPABXSession: Equatable {
    struct Trial: Equatable {
        let secretIsB: Bool
        let guessIsB: Bool
        var correct: Bool {
            secretIsB == guessIsB
        }
    }

    var totalTrials: Int = 10
    private(set) var trials: [Trial] = []
    private(set) var currentSecretIsB: Bool = false
    private(set) var isRunning: Bool = false
    private(set) var isRevealed: Bool = false

    var correctCount: Int {
        trials.count(where: \.correct)
    }

    /// Exact one-tailed binomial probability P(X >= k | n, p = 0.5).
    var pValue: Double {
        let n = trials.count
        let k = correctCount
        guard n > 0, k > 0 else { return 1.0 }
        let logTwo = Double(n) * Foundation.log(2.0)
        var sum = 0.0
        for i in k...n {
            let logChoose = lgamma(Double(n + 1)) - lgamma(Double(i + 1)) - lgamma(Double(n - i + 1))
            sum += Foundation.exp(logChoose - logTwo)
        }
        return min(max(sum, 0.0), 1.0)
    }

    mutating func start(totalTrials: Int? = nil, nextRandom: () -> Bool = { Bool.random() }) {
        if let totalTrials {
            self.totalTrials = min(max(totalTrials, 1), 50)
        }
        trials.removeAll()
        currentSecretIsB = nextRandom()
        isRunning = true
        isRevealed = false
    }

    mutating func vote(guessIsB: Bool, nextRandom: () -> Bool = { Bool.random() }) {
        guard isRunning else { return }
        trials.append(Trial(secretIsB: currentSecretIsB, guessIsB: guessIsB))
        if trials.count >= totalTrials {
            isRunning = false
            isRevealed = true
        } else {
            currentSecretIsB = nextRandom()
        }
    }

    mutating func revealEarly() {
        guard isRunning || !trials.isEmpty else { return }
        isRunning = false
        isRevealed = true
    }

    mutating func reset() {
        trials.removeAll()
        currentSecretIsB = false
        isRunning = false
        isRevealed = false
    }

    func effectiveListenIsB(for target: DSPABListenTarget) -> Bool {
        switch target {
        case .a: false
        case .b: true
        case .x: currentSecretIsB
        }
    }
}

@MainActor
@Observable
final class SessionDSPABModel {
    @ObservationIgnored weak var session: StreamSession!

    var abArmed = false
    var abMode: DSPABMode = .ab
    var abListen: DSPABListenTarget = .a
    var abCompareCrossfeedCode: Int32 = -1
    var abCompareGainDb: Double = 0.0
    var abCompareToneGen: UInt32 = 0
    var abx = DSPABXSession()

    var dspABBypass = false
    var dspABInterpSlot: DSPABSlot = .live
    var dspABPEQSlot: DSPABSlot = .live
    var dspABInterpPresetID: UUID?
    var dspABPEQPresetID: UUID?
    var dspToneABBypass = false
    var dspABCompareReady = false
    var dspABCompareDesigning = false
    var dspABPipeCompare = false
    var dspABCompareDelta: Float = 0
    var dspABFIRHoldDelta: Float = 0
    var dspABFIRTapDelta: Float = 0
    var dspABPipeHold = false

    var abxBlindActive: Bool {
        abArmed && abMode == .abx && abx.isRunning && !abx.isRevealed
    }

    var abEffectiveListenIsB: Bool {
        guard abArmed else { return false }
        return abMode == .abx ? abx.effectiveListenIsB(for: abListen) : (abListen == .b)
    }

    var compareTarget: DSPABCompareTarget {
        DSPABCompare.target(
            interp: dspABInterpSlot,
            peq: dspABPEQSlot,
            interpID: dspABInterpPresetID,
            peqID: dspABPEQPresetID
        )
    }

    func effectiveOutput(toneShaping: Bool) -> Int32 {
        DSPABCompare.effectiveOutput(interp: dspABInterpSlot, peq: dspABPEQSlot, toneShaping: toneShaping)
    }

    func usesSecondInterpolator(toneShaping: Bool) -> Bool {
        effectiveOutput(toneShaping: toneShaping) == Int32(quantapDSPABOutputDual)
    }

    func secondInterpolatorLive(toneShaping: Bool, running: Bool) -> Bool {
        DSPABCompare.secondInterpolatorLive(output: effectiveOutput(toneShaping: toneShaping), running: running)
    }

    func costCaption(toneShaping: Bool, running: Bool) -> String {
        DSPABCopy.costCaption(
            cost: DSPABCompare.plan(
                interp: dspABInterpSlot,
                peq: dspABPEQSlot,
                running: running,
                toneShaping: toneShaping
            ).cost,
            live: secondInterpolatorLive(toneShaping: toneShaping, running: running)
        )
    }

    func slot(_ bank: DSPABBank) -> DSPABSlot {
        bank == .interpolator ? dspABInterpSlot : dspABPEQSlot
    }

    func presetID(_ bank: DSPABBank) -> UUID? {
        bank == .interpolator ? dspABInterpPresetID : dspABPEQPresetID
    }
}

extension SessionDSPABModel {
    var canDSPAB: Bool {
        session.dsp.isUpsamplingEnabled
    }

    var dspABCompareTarget: DSPABCompareTarget {
        compareTarget
    }

    var dspABEffectiveOutput: Int32 {
        abArmed ? effectiveOutput(toneShaping: session.dsp.dspTone.isShaping) : Int32(quantapDSPABOutputLiveFIR)
    }

    var dspABUsesSecondInterpolator: Bool {
        usesSecondInterpolator(toneShaping: session.dsp.dspTone.isShaping)
    }

    var dspABSecondInterpolatorLive: Bool {
        abArmed && !session.isPreview && dspABInterpSlot != .bypass
    }

    var dspABCostCaption: String {
        costCaption(toneShaping: session.dsp.dspTone.isShaping, running: !session.isPreview)
    }

    var dspABFillWaitCaption: String? {
        guard dspABUsesSecondInterpolator, let spec = dspABCompareKernelSpec() else { return nil }
        let sec = spec.visual.delaySeconds(inputRate: session.resolvedTapHz, multiplier: max(session.dsp.upsampleMultiplier, 1))
        if sec < 0.03 { return "one block" }
        return DSPSincKernel.DelayVisual.formatSeconds(sec)
    }

    func dspABSlot(_ bank: DSPABBank) -> DSPABSlot {
        slot(bank)
    }

    func dspABPresetID(_ bank: DSPABBank) -> UUID? {
        presetID(bank)
    }

    func dspABLiveMatchedName(_ bank: DSPABBank) -> String? {
        bank == .interpolator ? session.dsp.matchedDSPUserConfig?.name : session.dsp.matchedDSPToneUserConfig?.name
    }

    func dspABLiveName(_ bank: DSPABBank) -> String {
        dspABLiveMatchedName(bank) ?? DSPABCopy.liveLabel
    }

    func dspABPresetName(_ bank: DSPABBank) -> String? {
        guard let id = dspABPresetID(bank) else { return nil }
        return bank == .interpolator ? session.dspConfig(id: id)?.name : session.peqConfig(id: id)?.name
    }

    func dspABPresetReady(_ bank: DSPABBank) -> Bool {
        dspABPresetBlockReason(bank) == nil
    }

    func dspABPresetBlockReason(_ bank: DSPABBank) -> String? {
        guard let id = dspABPresetID(bank) else {
            return bank == .interpolator ? "Pick a DSP preset first." : "Pick a PEQ preset first."
        }
        return session.dspABCompareBlockReason(bank == .interpolator ? .dsp(id) : .peq(id))
    }

    func dspABRadioTitle(_ bank: DSPABBank, _ slot: DSPABSlot) -> String {
        DSPABSlot.radioLabel(slot: slot, liveName: dspABLiveMatchedName(bank), presetName: dspABPresetName(bank))
    }

    func dspABHearingLabel(_ bank: DSPABBank) -> String {
        dspABRadioTitle(bank, dspABSlot(bank))
    }

    var dspABCompareName: String {
        if dspABCompareTarget.isHold {
            "Hold"
        } else if dspABCompareTarget.isPEQOff {
            "PEQ off"
        } else if let id = dspABCompareTarget.dspID {
            session.dspConfig(id: id)?.name ?? "DSP preset"
        } else if let id = dspABCompareTarget.peqID {
            session.peqConfig(id: id)?.name ?? "PEQ preset"
        } else {
            "Hold"
        }
    }

    /// Matched DSP preset name, or “Live” when knobs are not a saved snapshot.
    var dspABLiveName: String {
        dspABLiveName(.interpolator)
    }

    var dspABModeRow: String {
        DSPABCopy.modeRow(
            interpLabel: dspABHearingLabel(.interpolator),
            peqLabel: dspABHearingLabel(.peq),
            output: dspABEffectiveOutput,
            designing: dspABSecondInterpolatorLive && session.dspAB.dspABCompareDesigning,
            filling: dspABSecondInterpolatorLive && !session.dspAB.dspABCompareReady
        )
    }

    var dspABCardStatus: String {
        DSPABCopy.cardStatus(
            dspOn: session.dsp.isUpsamplingEnabled,
            output: dspABEffectiveOutput,
            interpLabel: dspABHearingLabel(.interpolator),
            peqLabel: dspABHearingLabel(.peq)
        )
    }

    var dspABCardBadge: String? {
        if dspABSecondInterpolatorLive {
            return "2nd interpolator"
        }
        return DSPABCopy.cardBadge(
            output: dspABEffectiveOutput,
            interpLabel: dspABHearingLabel(.interpolator),
            peqLabel: dspABHearingLabel(.peq),
            cheapCurveOff: session.dspAB.dspToneABBypass,
            peqOn: session.dsp.dspTone.on
        )
    }

    var dspABGateOn: Bool {
        abArmed
    }

    var dspABReminderTriangle: Bool {
        DSPABCompare.reminderTriangle(gateOn: dspABGateOn, secondLive: dspABSecondInterpolatorLive)
    }

    var dspABGateHelp: String {
        DSPABCopy.gateHelp(
            dspOn: session.dsp.isUpsamplingEnabled,
            gateOn: dspABGateOn,
            secondLive: dspABSecondInterpolatorLive,
            costCaption: dspABCostCaption
        )
    }

    var dspABCardBadgeHelp: String {
        if dspABSecondInterpolatorLive {
            return DSPABCopy.secondInterpolatorWarning
        }
        if dspABEffectiveOutput == Int32(quantapDSPABOutputHold) {
            return "Hearing Hold. I returns to \(dspABLiveName(.interpolator))."
        }
        if dspABEffectiveOutput == Int32(quantapDSPABOutputDual) {
            return "Hearing \(dspABHearingLabel(.interpolator)) · \(dspABHearingLabel(.peq)). \(dspABCostCaption)."
        }
        if session.dspAB.dspToneABBypass {
            return "PEQ Bypass — PEQ stays on, curve not in the path."
        }
        if session.dsp.dspTone.on {
            return "Room / Headphones PEQ is in Process at Source rate, before the interpolator."
        }
        return dspABHelp
    }

    var dspABHelp: String {
        DSPABCopy.abHelp(
            dspOn: session.dsp.isUpsamplingEnabled,
            output: dspABEffectiveOutput,
            secondLive: dspABSecondInterpolatorLive,
            fillWait: dspABUsesSecondInterpolator ? dspABFillWaitCaption : nil,
            interpLabel: dspABHearingLabel(.interpolator),
            peqLabel: dspABHearingLabel(.peq),
            costCaption: dspABCostCaption
        )
    }

    var dspABInterpHelp: String {
        DSPABCopy.interpHelp(
            dspOn: session.dsp.isUpsamplingEnabled,
            slot: dspABInterpSlot,
            presetReady: dspABPresetReady(.interpolator),
            liveName: dspABLiveName(.interpolator),
            presetName: dspABPresetName(.interpolator),
            output: dspABEffectiveOutput
        )
    }

    var dspToneABHelp: String {
        DSPABCopy.peqHelp(
            dspOn: session.dsp.isUpsamplingEnabled,
            slot: dspABPEQSlot,
            presetReady: dspABPresetReady(.peq),
            liveName: dspABLiveName(.peq),
            presetName: dspABPresetName(.peq),
            toneOn: session.dsp.dspTone.on,
            toneShaping: session.dsp.dspTone.isShaping,
            output: dspABEffectiveOutput
        )
    }

    var canToneAB: Bool {
        session.dsp.isUpsamplingEnabled
    }

    var dspABFIRHoldText: String {
        DSPCoordinator.dspABDeltaText(dspABFIRHoldDelta)
    }

    var dspABFIRTapText: String {
        DSPCoordinator.dspABDeltaText(dspABFIRTapDelta)
    }

    var dspABCompareDeltaText: String {
        DSPCoordinator.dspABDeltaText(dspABCompareDelta)
    }

    /// One-line note under the A/B row. Empty when the pipe matches the button.
    var dspABStatusNote: String {
        guard session.dsp.isUpsamplingEnabled else { return "" }
        if dspABSecondInterpolatorLive {
            if dspABCompareDesigning {
                return "Designing compare…"
            }
            if !dspABCompareReady {
                return "Filling compare…"
            }
            if dspABBypass, dspABCompareReady, !dspABPipeCompare {
                return "DSP thread still writing current."
            }
            return ""
        }
        if max(session.dsp.upsampleMultiplier, 1) <= 1 {
            return "L is 1× — FIR Δ is Source vs dither. Hold both Δ stay 0."
        }
        if dspABBypass, !dspABPipeHold {
            return "DSP thread still writing interpolator."
        }
        return ""
    }

    /// PEQ is on and shaping, and Bypass is not holding the curve out.
    var isHearingToneShaping: Bool {
        guard abEffectiveListenIsB else {
            return session.dsp.dspTone.isShaping && !dspToneABBypass
        }
        switch dspABPEQSlot {
        case .bypass:
            return false
        case .preset:
            if let id = dspABPEQPresetID {
                return session.peqConfig(id: id)?.curve.isShaping ?? false
            }
            return false
        case .live:
            return session.dsp.dspTone.isShaping && !dspToneABBypass
        }
    }

    func dspABCompareKernelSpec() -> (visual: DSPSincKernel.DelayVisual, taps: Int)? {
        guard let spec = session.analyser.resolveDSPCompareDelayVisual() else { return nil }
        return (spec.visual, spec.taps)
    }

    var dspABCompareFillLane: DSPDelayFillLane? {
        guard dspABSecondInterpolatorLive else { return nil }
        let taps = session.telemetry.dspCompareTapCount > 0 ? session.telemetry.dspCompareTapCount : session.dsp.upsampleFilterLength
        return DSPDelayFillLane(
            fill: session.telemetry.dspCompareKernelFill,
            peakFraction: session.telemetry.dspComparePeakFraction,
            delaySeconds: session.telemetry.dspCompareDelaySeconds,
            remainingSeconds: session.telemetry.dspCompareRemainingSeconds,
            tapCount: taps,
            name: dspABCompareName
        )
    }

    var dspABCompareSketchSnap: DSPComboSnapshot? {
        guard let id = dspABCompareTarget.dspID, let config = session.dspConfig(id: id) else {
            return nil
        }
        var snap = session.dsp.dspComboSnapshot
        snap.taps = DSPSincKernel.TapLength.clamped(config.taps)
        snap.phase = config.phase
        snap.passband = config.passband
        snap.allowImaging = config.allowImaging
        snap.prototype = config.prototype
        snap.phaseMath = config.phaseMath
        snap.hybridSplit = config.hybridSplit
        snap.convolve = DSPCompatible.clampConvolve(config.convolve, phase: config.phase)
        snap.delaySeconds = session.telemetry.dspCompareDelaySeconds
        snap.delayRemainingSeconds = session.telemetry.dspCompareRemainingSeconds
        return snap
    }

    /// A/B flags and delay peaks for the Source→Sink run; C++ builds lane B itself.
    func stageSourceToSinkControlAB(_ live: inout QuantapSourceToSinkLiveRun) {
        let L = max(session.dsp.upsampleMultiplier, 1)
        let hearB = abEffectiveListenIsB
        live.holdPeak = Int32(DSPSincKernel.delayVisual(
            length: session.dsp.upsampleFilterLength,
            multiplier: SpectrumLRebin.stride(L),
            phase: session.dsp.dspPhase,
            passband: session.dsp.dspPassband,
            allowImaging: session.dsp.dspAllowImaging
        ).peakIndex)
        live.peakA = Int32(session.analyser.resolveDSPDelayVisual()?.peakIndex ?? 0)
        guard abArmed, !session.isPreview else {
            live.abOutput = Int32(quantapDSPABOutputLiveFIR)
            live.abKind = Int32(quantapDSPABKindNone)
            live.abToneBypass = 0
            live.abListenLane = 0
            live.compareCrossfeedOverride = 0
            live.compareGainDb = 0
            live.compareToneGen = 0
            return
        }
        if dspABInterpSlot == .bypass, hearB {
            live.abOutput = Int32(quantapDSPABOutputHold)
        } else if dspABInterpSlot == .bypass {
            live.abOutput = Int32(quantapDSPABOutputLiveFIR)
        } else {
            live.abOutput = Int32(quantapDSPABOutputDual)
        }
        if dspABInterpSlot == .preset, let id = dspABInterpPresetID, let config = session.dspConfig(id: id) {
            live.abKind = Int32(quantapDSPABKindDSP)
            live.peakB = Int32(session.analyser.resolveDSPCompareDelayVisual()?.visual.peakIndex ?? 0)
            live.compare.phase = config.phase.doorCode
            live.compare.filterLength = Int32(DSPSincKernel.TapLength.clamped(config.taps))
            live.compare.multiplier = Int32(L)
            live.compare.passband = config.passband.designCode
            live.compare.allowImaging = config.allowImaging ? 1 : 0
            live.compare.prototype = config.prototype.designCode
            live.compare.phaseMath = config.phaseMath.doorCode
            live.compare.hybridSplit = config.hybridSplit.doorCode
            live.compare.convolve = DSPCompatible.clampConvolve(config.convolve, phase: config.phase).doorCode
            live.compare.blockFrames = Int32(DSPLive.blockFrames)
        } else {
            live.abKind = if dspABPEQSlot == .bypass {
                Int32(quantapDSPABKindPEQOff)
            } else if dspABPEQSlot == .preset, dspABPEQPresetID != nil {
                Int32(quantapDSPABKindPEQCurve)
            } else {
                Int32(quantapDSPABKindDSP)
            }
            live.peakB = live.peakA
            live.compare.phase = session.dsp.dspPhase.doorCode
            live.compare.filterLength = Int32(DSPSincKernel.TapLength.clamped(session.dsp.upsampleFilterLength))
            live.compare.multiplier = Int32(L)
            live.compare.passband = session.dsp.dspPassband.designCode
            live.compare.allowImaging = session.dsp.dspAllowImaging ? 1 : 0
            live.compare.prototype = session.dsp.dspPrototype.designCode
            live.compare.phaseMath = session.dsp.dspPhaseMath.doorCode
            live.compare.hybridSplit = session.dsp.dspHybridSplit.doorCode
            live.compare.convolve = DSPCompatible.clampConvolve(session.dsp.dspConvolve, phase: session.dsp.dspPhase).doorCode
            live.compare.blockFrames = Int32(DSPLive.blockFrames)
        }
        live.abToneBypass = (dspABInterpSlot != .bypass && dspABPEQSlot == .bypass) ? 1 : 0
        live.abListenLane = hearB ? 2 : 1
        live.compareCrossfeedOverride = abCompareCrossfeedCode >= 0 ? (abCompareCrossfeedCode + 1) : 0
        live.compareGainDb = abCompareGainDb
        live.compareToneGen = abCompareToneGen
    }
}
