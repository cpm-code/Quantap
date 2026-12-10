import Foundation

enum DSPABSlot: String, CaseIterable, Identifiable, Equatable, Sendable {
    case live
    case preset
    case bypass

    var id: String {
        rawValue
    }

    static func cycle(from slot: DSPABSlot, presetReady: Bool) -> DSPABSlot {
        policyFromCode(quantap_dspab_slot_cycle(policyCode(slot), presetReady ? 1 : 0), unknown: .live)
    }

    static func radioLabel(slot: DSPABSlot, liveName: String?, presetName: String?) -> String {
        switch slot {
        case .live:
            let name = liveName?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
            return name.isEmpty ? DSPABCopy.liveLabel : name
        case .preset:
            let name = presetName?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
            return name.isEmpty ? DSPABCopy.presetLabel : name
        case .bypass:
            return DSPABCopy.bypassLabel
        }
    }
}

enum DSPABBank: String, CaseIterable, Equatable, Sendable {
    case interpolator
    case peq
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

enum DSPABCompareVerdict: Equatable, Sendable {
    case allow
    case block(Int32, liveL: Int, wantL: Int)

    var message: String {
        switch self {
        case .allow: ""
        case .block(let code, let liveL, let wantL):
            DSPABCopy.blockMessage(code: code, liveL: liveL, wantL: wantL)
        }
    }
}

enum DSPABCycleAction: String, CaseIterable, Equatable, Sendable {
    case needsDSP
    case cycle

    static func resolve(dspOn: Bool) -> DSPABCycleAction {
        policyFromCode(quantap_dspab_cycle_action_resolve(dspOn ? 1 : 0), unknown: .needsDSP)
    }
}

struct DSPDelayFillLane: Equatable, Sendable {
    var fill: Double
    var peakFraction: Double
    var delaySeconds: Double
    var remainingSeconds: Double
    var tapCount: Int
    var name: String
}

enum DSPABCompare {
    static func plan(
        interp: DSPABSlot,
        peq: DSPABSlot,
        dspOn: Bool = true,
        wantGateOn: Bool = false,
        hasPipeline: Bool = false,
        running: Bool = false,
        toneShaping: Bool = false,
        presetReady: Bool = false
    ) -> QuantapDSPABPlan {
        var facts = QuantapDSPABPlanFacts()
        facts.interp = policyCode(interp)
        facts.peq = policyCode(peq)
        facts.dspOn = dspOn ? 1 : 0
        facts.wantGateOn = wantGateOn ? 1 : 0
        facts.hasPipeline = hasPipeline ? 1 : 0
        facts.running = running ? 1 : 0
        facts.toneShaping = toneShaping ? 1 : 0
        facts.presetReady = presetReady ? 1 : 0
        var out = QuantapDSPABPlan()
        quantap_dspab_plan(&facts, &out)
        return out
    }

    static func effectiveOutput(
        interp: DSPABSlot,
        peq: DSPABSlot,
        toneShaping: Bool
    ) -> Int32 {
        plan(interp: interp, peq: peq, toneShaping: toneShaping).effectiveOutput
    }

    static func kind(interp: DSPABSlot, peq: DSPABSlot) -> Int32 {
        plan(interp: interp, peq: peq).kind
    }

    static func gateAction(
        dspOn: Bool,
        wantOn: Bool,
        interp: DSPABSlot,
        peq: DSPABSlot
    ) -> Int32 {
        plan(interp: interp, peq: peq, dspOn: dspOn, wantGateOn: wantOn).gateAction
    }

    static func secondInterpolatorLive(output: Int32, running: Bool) -> Bool {
        output == Int32(quantapDSPABOutputDual) && running
    }

    static func keepDualPipeline(output: Int32) -> Bool {
        output == Int32(quantapDSPABOutputDual)
    }

    static func shouldKickSecondInterpolator(hasPipeline: Bool, kind: Int32) -> Bool {
        quantap_dspab_should_kick_second_interpolator(hasPipeline ? 1 : 0, kind) != 0
    }

    static func liveToneABBypass(interp: DSPABSlot, peq: DSPABSlot) -> Bool {
        plan(interp: interp, peq: peq).liveToneBypass != 0
    }

    static func compareToneBypass(interp: DSPABSlot, peq: DSPABSlot) -> Bool {
        plan(interp: interp, peq: peq).compareToneBypass != 0
    }

    static func gateOn(interp: DSPABSlot, peq: DSPABSlot) -> Bool {
        plan(interp: interp, peq: peq).gateOn != 0
    }

    static func reminderTriangle(gateOn: Bool, secondLive: Bool) -> Bool {
        gateOn && secondLive
    }

    static func radiosEnabled(dspOn: Bool) -> Bool {
        dspOn
    }

    static func presetRadioEnabled(dspOn: Bool, presetReady: Bool) -> Bool {
        dspOn && presetReady
    }

    static func target(
        interp: DSPABSlot,
        peq: DSPABSlot,
        interpID: UUID?,
        peqID: UUID?
    ) -> DSPABCompareTarget {
        if interp == .bypass { return .hold }
        if interp == .preset, let interpID { return .dsp(interpID) }
        if peq == .bypass { return .peqOff }
        if peq == .preset, let peqID { return .peq(peqID) }
        return .hold
    }

    static func verdict(
        target: DSPABCompareTarget,
        dspEnabled: Bool,
        liveL: Int,
        toneShaping: Bool,
        dspPreset: DSPUserConfig?,
        peqPreset: DSPToneUserConfig?,
        liveMatchesDSP: Bool,
        resolvedPresetL: Int?
    ) -> DSPABCompareVerdict {
        let v = quantap_dspab_verdict(
            target.dspabTargetKindCode,
            dspEnabled ? 1 : 0,
            Int32(liveL),
            toneShaping ? 1 : 0,
            dspPreset != nil ? 1 : 0,
            (dspPreset?.isUpsamplingEnabled ?? false) ? 1 : 0,
            liveMatchesDSP ? 1 : 0,
            resolvedPresetL != nil ? 1 : 0,
            Int32(resolvedPresetL ?? 0),
            peqPreset != nil ? 1 : 0,
            (peqPreset?.curve.isShaping ?? false) ? 1 : 0
        )
        if v.block < 0 { return .allow }
        return .block(v.block, liveL: Int(v.liveL), wantL: Int(v.wantL))
    }

    static func resolvedLMatches(
        liveMode: DSPMultiplierMode,
        liveL: Int,
        presetMode: DSPMultiplierMode,
        presetResolvedL: Int
    ) -> Bool {
        quantap_dspab_resolved_l_matches(Int32(liveMode.rawValue), Int32(liveL), Int32(presetMode.rawValue), Int32(presetResolvedL)) != 0
    }

    static func resolvedLMatches(
        liveMode: Int,
        liveL: Int,
        presetMode: Int,
        presetResolvedL: Int
    ) -> Bool {
        resolvedLMatches(
            liveMode: DSPMultiplierMode.clamped(liveMode),
            liveL: liveL,
            presetMode: DSPMultiplierMode.clamped(presetMode),
            presetResolvedL: presetResolvedL
        )
    }

    static func tapPadFrames(groupDelayA: Int, groupDelayB: Int) -> (padA: Int, padB: Int) {
        let pad = quantap_dspab_tap_pad_frames(Int32(groupDelayA), Int32(groupDelayB))
        return (Int(pad.padA), Int(pad.padB))
    }

    static func livePadB(groupDelayA: Int, groupDelayB: Int) -> Int {
        tapPadFrames(groupDelayA: groupDelayA, groupDelayB: groupDelayB).padB
    }

    static func groupDelayTapFrames(
        peakIndex: Int,
        multiplier: Int,
        limiterTapFrames: Int
    ) -> Int {
        let L = max(multiplier, 1)
        return max(peakIndex, 0) / L + max(limiterTapFrames, 0)
    }

    static func fillReady(tapFrames: Int, needTapFrames: Int) -> Bool {
        max(tapFrames, 0) >= max(needTapFrames, 0)
    }
}

typealias DSPABCompareTarget = QuantapDSPABCompareTarget

extension QuantapDSPABCompareTarget: Equatable, Hashable {
    public static func == (lhs: Self, rhs: Self) -> Bool {
        lhs.kindCode == rhs.kindCode && lhs.dspID == rhs.dspID && lhs.peqID == rhs.peqID
    }

    public func hash(into hasher: inout Hasher) {
        hasher.combine(kindCode)
        hasher.combine(dspID)
        hasher.combine(peqID)
    }

    static let hold = make(kind: Int32(quantapDSPABTargetHold), uuid: nil)
    static let peqOff = make(kind: Int32(quantapDSPABTargetPEQOff), uuid: nil)

    static func dsp(_ id: UUID) -> QuantapDSPABCompareTarget {
        make(kind: Int32(quantapDSPABTargetDSP), uuid: id)
    }

    static func peq(_ id: UUID) -> QuantapDSPABCompareTarget {
        make(kind: Int32(quantapDSPABTargetPEQ), uuid: id)
    }

    private static func make(kind: Int32, uuid: UUID?) -> QuantapDSPABCompareTarget {
        var target = QuantapDSPABCompareTarget()
        target.kindCode = kind
        if let uuid {
            target.hasUUID = 1
            let bytes = uuid.uuid
            withUnsafeBytes(of: bytes) { src in
                withUnsafeMutableBytes(of: &target.uuidBytes) { dst in
                    dst.copyBytes(from: src.prefix(16))
                }
            }
        }
        return target
    }

    private var uuidValue: UUID? {
        guard hasUUID != 0 else { return nil }
        return withUnsafeBytes(of: uuidBytes) { raw in
            UUID(uuid: raw.load(as: uuid_t.self))
        }
    }

    var dspID: UUID? {
        kindCode == quantapDSPABTargetDSP ? uuidValue : nil
    }

    var peqID: UUID? {
        kindCode == quantapDSPABTargetPEQ ? uuidValue : nil
    }

    var isHold: Bool {
        kindCode == quantapDSPABTargetHold
    }

    var isPEQOff: Bool {
        kindCode == quantapDSPABTargetPEQOff
    }

    var isPEQCompare: Bool {
        kindCode == quantapDSPABTargetPEQOff || kindCode == quantapDSPABTargetPEQ
    }

    var dspabTargetKindCode: Int32 {
        kindCode
    }

    var needsDualInterpolator: Bool {
        quantap_dspab_target_needs_dual_interpolator(kindCode) != 0
    }
}
