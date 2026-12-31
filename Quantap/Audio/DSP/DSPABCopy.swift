import Foundation

enum DSPABCopy {
    static let liveLabel = "Live"
    static let presetLabel = "Preset"
    static let bypassLabel = "Bypass"
    static let gateLabel = "A|B"
    static let outlineTitle = gateLabel

    static let peqToggleHelp =
        "PEQ runs at Source rate before the interpolator. Off is flat. System B PEQ picks Same, a PEQ preset, or Bypass. Bypass runs a second parallel interpolator so System A and System B stay aligned."

    static let curveOffBanner =
        "PEQ Bypass — curve loaded, not in the path. Switch System B PEQ to Same to restore."

    static let secondInterpolatorWarning =
        "Second interpolator is running so System A and System B stay aligned. Switch to Hold or disarm A|B to stop it."

    static func peqCompareBanner(name: String) -> String {
        "Hearing \(name) — second interpolator filling or active. Switch System B PEQ to Same to restore."
    }

    static func costCaption(cost: Int32, live: Bool) -> String {
        switch (cost, live) {
        case (Int32(quantapDSPABCostHoldPack), false):
            "Hold (16/24/32-bit lossless pass-through) — no second interpolator"
        case (Int32(quantapDSPABCostHoldPack), true):
            "Hold (16/24/32-bit lossless pass-through) — no second interpolator"
        case (Int32(quantapDSPABCostSecondInterpolator), false):
            "Second interpolator while Bypass or a preset needs it"
        case (Int32(quantapDSPABCostSecondInterpolator), true):
            "Second interpolator running"
        default:
            "Live interpolator — no second interpolator"
        }
    }

    static func blockMessage(code: Int32, liveL: Int = 0, wantL: Int = 0) -> String {
        switch code {
        case Int32(quantapDSPABBlockPEQNeedsShaping):
            "Load a curve first."
        case Int32(quantapDSPABBlockPresetMissing):
            "That preset is gone."
        case Int32(quantapDSPABBlockPresetDSPOff):
            "That DSP preset turns DSP off — use Hold."
        case Int32(quantapDSPABBlockPresetSameParameters):
            "That DSP preset is the current parameters."
        case Int32(quantapDSPABBlockPresetDifferentL):
            "Same pipe clock only — live is \(liveL)×, that preset is \(wantL)×."
        case Int32(quantapDSPABBlockPEQNotShaping):
            "That PEQ preset is flat."
        default:
            "Turn DSP on first."
        }
    }

    static func gateHelp(
        dspOn: Bool,
        gateOn: Bool,
        secondLive: Bool,
        costCaption: String
    ) -> String {
        if !dspOn { return "Turn DSP on first." }
        if secondLive { return secondInterpolatorWarning }
        if gateOn {
            return "\(gateLabel) is armed. System B menus pick PEQ, Crossfeed, and Filter (or Hold). Orange triangle indicates a second interpolator is running. \(costCaption)."
        }
        return "Arm \(gateLabel) (or ABX) to run System B in parallel for instant switching or blind testing."
    }

    static func abHelp(
        dspOn: Bool,
        output: Int32,
        secondLive: Bool,
        fillWait: String?,
        interpLabel: String,
        peqLabel: String,
        costCaption: String
    ) -> String {
        if !dspOn { return "Turn DSP on first." }
        if secondLive { return secondInterpolatorWarning }
        switch output {
        case Int32(quantapDSPABOutputHold):
            return "Hold versus \(interpLabel). I for the interpolator. No second interpolator."
        case Int32(quantapDSPABOutputDual):
            if let fillWait {
                return "Second interpolator is active so A and B stay time-aligned (~\(fillWait) fill). Hearing \(interpLabel) · \(peqLabel). Orange triangle shown while filling."
            }
            return "Hearing \(interpLabel) · \(peqLabel). \(costCaption)."
        default:
            return "System A/B switches between two setups with A, B, and X shortcuts. Interpolator bypass holds native audio; PEQ bypass and presets run a second interpolator."
        }
    }

    static func interpHelp(
        dspOn: Bool,
        slot: DSPABSlot,
        presetReady: Bool,
        liveName: String,
        presetName: String?,
        output: Int32
    ) -> String {
        if !dspOn { return "Turn DSP on first." }
        switch slot {
        case .live:
            if presetReady {
                return "Hearing \(liveName). I for \(presetName ?? DSPABCopy.presetLabel) or Hold."
            }
            return "Hearing \(liveName). Pick a DSP preset, or I for Hold."
        case .preset:
            return "Hearing \(presetName ?? DSPABCopy.presetLabel) on a second interpolator. Same pipe clock only."
        case .bypass:
            if output == Int32(quantapDSPABOutputHold) {
                return "Interpolator Bypass is Hold. No second interpolator."
            }
            return "Hold pack."
        }
    }

    static func peqHelp(
        dspOn: Bool,
        slot: DSPABSlot,
        presetReady: Bool,
        liveName: String,
        presetName: String?,
        toneOn: Bool,
        toneShaping: Bool,
        output: Int32
    ) -> String {
        if !dspOn { return "Turn DSP on first." }
        switch slot {
        case .live:
            if !toneOn { return "PEQ is off. P for Bypass or a curve." }
            if presetReady {
                return "Hearing \(liveName). P for \(presetName ?? DSPABCopy.presetLabel) or Bypass."
            }
            return "Hearing \(liveName). Pick a PEQ preset, or P for Bypass."
        case .preset:
            if output == Int32(quantapDSPABOutputHold) {
                return "Hearing \(presetName ?? DSPABCopy.presetLabel) on Hold. No second interpolator."
            }
            return "Hearing \(presetName ?? DSPABCopy.presetLabel) on a second interpolator."
        case .bypass:
            if output == Int32(quantapDSPABOutputHold) {
                return "PEQ Bypass on Hold — curve not in the packed copies."
            }
            if !toneShaping { return "Load a curve first — Bypass matches Live until then." }
            return "PEQ Bypass is a second interpolator with the curve off."
        }
    }

    static func toggleLog(
        bank: DSPABBank,
        slot: DSPABSlot,
        label: String,
        multiplier: Int,
        proof: String,
        dualInterpolator: Bool,
        peqShaping: Bool
    ) -> String {
        let key = bank == .interpolator ? "I" : "P"
        if slot == .live {
            return "\(key) \(label). \(proof)"
        }
        if dualInterpolator {
            return "\(key) \(label) — same Source rate, \(multiplier)× pipe, second interpolator. \(proof)"
        }
        if slot == .bypass, bank == .interpolator {
            let peq = peqShaping ? "PEQ, " : ""
            return "\(key) Hold — same Source rate, \(multiplier)× pipe, \(peq)no interpolator, no dither. \(proof)"
        }
        return "\(key) \(label). \(proof)"
    }

    static func modeRow(
        interpLabel: String,
        peqLabel: String,
        output: Int32,
        designing: Bool,
        filling: Bool
    ) -> String {
        let vs = "\(interpLabel) · \(peqLabel)"
        if designing { return "\(vs) · designing" }
        if filling { return "\(vs) · filling" }
        switch output {
        case Int32(quantapDSPABOutputHold):
            return "Hearing Hold"
        case Int32(quantapDSPABOutputDual):
            return "Hearing \(vs)"
        default:
            return vs
        }
    }

    static func cardStatus(
        dspOn: Bool,
        output: Int32,
        interpLabel: String,
        peqLabel: String
    ) -> String {
        if !dspOn { return "Idle" }
        switch output {
        case Int32(quantapDSPABOutputHold):
            return "Hold"
        case Int32(quantapDSPABOutputDual):
            return "\(outlineTitle) \(interpLabel) · \(peqLabel)"
        default:
            return "On"
        }
    }

    static func cardBadge(
        output: Int32,
        interpLabel _: String,
        peqLabel _: String,
        cheapCurveOff: Bool,
        peqOn: Bool,
        toneBadge: String = "PEQ",
        toneActiveBadge: String? = nil
    ) -> String? {
        switch output {
        case Int32(quantapDSPABOutputHold), Int32(quantapDSPABOutputDual):
            nil
        default:
            if cheapCurveOff {
                "\(toneBadge) Bypass"
            } else if peqOn {
                toneActiveBadge ?? toneBadge
            } else {
                nil
            }
        }
    }
}

typealias DSPPassband = QuantapDSPPassband

extension QuantapDSPPassband: CaseIterable, Codable, DSPParameterEnum {
    public static var allCases: [QuantapDSPPassband] {
        [.brickWall, .steep, .sox, .relaxed]
    }

    static let `default`: QuantapDSPPassband = .brickWall
    static var dspDecodeContext: String {
        "DSPPassband"
    }

    static func dspParameterPresentation(_ code: Int32, _ out: UnsafeMutablePointer<QuantapDSPParameterPresentation>?) {
        quantap_dsp_passband_presentation(code, out)
    }

    static func dspParameterParse(_ raw: String) -> Int32 {
        quantap_dsp_passband_parse(raw)
    }

    var nyquistFraction: Double {
        dspParameterPresented.nyquistFraction
    }

    var designCode: Int32 {
        rawValue
    }
}

typealias DSPToneKind = QuantapDSPToneKind

extension QuantapDSPToneKind: CaseIterable, Codable, DSPParameterEnum {
    public static var allCases: [QuantapDSPToneKind] {
        [.peak, .lowShelf, .highShelf, .lowCut, .highCut, .notch, .bandPass, .bandStop]
    }

    static let `default`: QuantapDSPToneKind = .peak
    static var dspDecodeContext: String {
        "DSPToneKind"
    }

    static func dspParameterPresentation(_ code: Int32, _ out: UnsafeMutablePointer<QuantapDSPParameterPresentation>?) {
        quantap_dsp_tone_kind_presentation(code, out)
    }

    static func dspParameterParse(_ raw: String) -> Int32 {
        quantap_dsp_tone_kind_parse(raw)
    }

    var usesGain: Bool {
        dspParameterPresented.usesGain != 0
    }

    var usesTopology: Bool {
        dspParameterPresented.usesTopology != 0
    }

    var usesSlope: Bool {
        dspParameterPresented.usesSlope != 0
    }
}
