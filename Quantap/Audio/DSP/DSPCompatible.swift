import Foundation

enum DSPCompatible {
    static func snapshot(
        phase: DSPPhase,
        convolve: DSPConvolve = .polyphase,
        multiplier: Int = 1,
        soloOn: Bool = false
    ) -> QuantapDSPCompatibleSnapshot {
        var snap = QuantapDSPCompatibleSnapshot()
        quantap_dsp_compatible_snapshot(
            phase.bridgeCode,
            convolve.bridgeCode,
            pipeInt(multiplier),
            soloOn ? 1 : 0,
            &snap
        )
        return snap
    }

    static func allowedConvolves(for phase: DSPPhase) -> [DSPConvolve] {
        let snap = snapshot(phase: phase)
        let codes = [snap.allowedConvolves.0, snap.allowedConvolves.1, snap.allowedConvolves.2, snap.allowedConvolves.3]
        let count = max(0, min(Int(snap.allowedConvolveCount), codes.count))
        return codes.prefix(count).compactMap { DSPConvolve.fromBridgeCode($0) }
    }

    static func allows(_ convolve: DSPConvolve, phase: DSPPhase) -> Bool {
        snapshot(phase: phase, convolve: convolve).allowsConvolve != 0
    }

    static func clampConvolve(_ convolve: DSPConvolve, phase: DSPPhase) -> DSPConvolve {
        DSPConvolve.fromBridgeCode(snapshot(phase: phase, convolve: convolve).clampedConvolve) ?? .polyphase
    }

    static func kernelApplies(convolve: DSPConvolve, phase: DSPPhase, multiplier: Int) -> Bool {
        snapshot(phase: phase, convolve: convolve, multiplier: multiplier).kernelApplies != 0
    }

    static func passbandApplies(phase: DSPPhase, convolve: DSPConvolve, multiplier: Int) -> Bool {
        snapshot(phase: phase, convolve: convolve, multiplier: multiplier).passbandApplies != 0
    }

    static func prototypeApplies(phase: DSPPhase, convolve: DSPConvolve, multiplier: Int) -> Bool {
        snapshot(phase: phase, convolve: convolve, multiplier: multiplier).prototypeApplies != 0
    }

    static func phaseMathApplies(phase: DSPPhase, convolve: DSPConvolve, multiplier: Int) -> Bool {
        snapshot(phase: phase, convolve: convolve, multiplier: multiplier).phaseMathApplies != 0
    }

    static func splitApplies(phase: DSPPhase, convolve: DSPConvolve, multiplier: Int) -> Bool {
        snapshot(phase: phase, convolve: convolve, multiplier: multiplier).splitApplies != 0
    }

    static func clampSoloDelta(
        _ on: Bool,
        phase: DSPPhase,
        convolve: DSPConvolve,
        multiplier: Int
    ) -> Bool {
        snapshot(phase: phase, convolve: convolve, multiplier: multiplier, soloOn: on).clampedSoloDelta != 0
    }
}

enum DACWirePick: Int, FormatFollowDepthPick {
    static var followPick: DACWirePick {
        .follow
    }

    case follow = 0
    case bits16 = 16
    case bits24 = 24
    case bits32 = 32

    static func clamped(_ raw: Int) -> DACWirePick {
        Self(rawValue: raw) ?? .follow
    }

    static func clamped(_ raw: Int, advertised: [Int], packedBits: Int) -> DACWirePick {
        if DACPhysicalDepth.isFollow(raw) { return .follow }
        return clamped(DACPhysicalDepth.clamp(raw, advertised: advertised, packedBits: packedBits))
    }
}

enum DSPOutputPick: Int, FormatFollowDepthPick {
    static var followPick: DSPOutputPick {
        .follow
    }

    case follow = 0
    case bits24 = 24
    case bits32 = 32

    static func clamped(_ raw: Int) -> DSPOutputPick {
        Self(rawValue: raw) ?? .follow
    }

    static func clamped(_ raw: Int, rendererMax: Int) -> DSPOutputPick {
        clamped(DSPOutputDepth.clamp(raw, rendererMax: rendererMax))
    }
}

enum DSPOutputDepth {
    static let `default` = DACPhysicalDepth.default
    static let followSink = DSPOutputPick.follow.rawValue
    static let cardLabel = HopLaneID.dspOut.hoverTitle

    static func isFollow(_ bits: Int) -> Bool {
        quantap_dsp_is_follow(pipeInt(bits)) != 0
    }

    static func isFollow(_ pick: DSPOutputPick) -> Bool {
        pick.isFollow
    }

    static func pickerLabel(_ bits: Int, followed _: Int? = nil) -> String {
        isFollow(bits) ? "Auto" : String(StreamFormat.pcmWidth(bits))
    }

    static func sinkOffCopy(showsDAC: Bool) -> String {
        showsDAC ? "16-bit sink — DSP off" : "16-bit renderer — DSP off"
    }

    static func pickerHelp(choicesEmpty: Bool, allows32: Bool) -> String {
        if choicesEmpty {
            return "This endpoint is 16-bit only. DSP cannot emit 24 or 32 into a 16-bit pipe."
        }
        return allows32
            ? "Auto picks the highest bit depth your output supports (32-bit if supported, otherwise 24-bit). 24-bit also works cleanly over a 32-bit DAC connection."
            : "Auto is 24-bit on this 24-bit output. 32-bit is not offered."
    }

    static func allowed(rendererMax: Int) -> [Int] {
        pipeInts(2) { quantap_dsp_output_allowed(pipeInt(rendererMax), $0, $1) }
    }

    static func pickerChoices(rendererMax: Int) -> [Int] {
        pipeInts(3) { quantap_dsp_picker_choices(pipeInt(rendererMax), $0, $1) }
    }

    static func isEnabled(_ bits: Int, rendererMax: Int) -> Bool {
        quantap_dsp_is_enabled(pipeInt(bits), pipeInt(rendererMax)) != 0
    }

    static func clamp(_ pick: Int, rendererMax: Int) -> Int {
        isFollow(pick) ? followSink : following(pick, rendererMax: rendererMax)
    }

    static func following(_ bits: Int, rendererMax: Int) -> Int {
        Int(quantap_dsp_output_clamp(pipeInt(bits), pipeInt(rendererMax)))
    }

    static func following(rendererMax: Int) -> Int {
        Int(quantap_dsp_output_following(pipeInt(rendererMax)))
    }

    static func outputCeiling(rendererMax: Int, localDAC: Bool, wireFollowsInput: Bool, pinnedWireBits: Int) -> Int {
        Int(quantap_dsp_output_ceiling(
            pipeInt(rendererMax), localDAC ? 1 : 0, wireFollowsInput ? 1 : 0, pipeInt(pinnedWireBits)
        ))
    }

    static func liveEmitBits(contentBits: Int, isFloat: Bool = false) -> Int {
        Int(quantap_dsp_live_emit_bits(isFloat ? 1 : 0, pipeInt(contentBits)))
    }

    static func liveEmitBits(packed: StreamFormat) -> Int {
        liveEmitBits(contentBits: packed.bitDepth, isFloat: packed.isFloat)
    }
}

enum DACPhysicalDepth {
    static let `default` = 32
    static let followInput = DACWirePick.follow.rawValue

    static func isFollow(_ bits: Int) -> Bool {
        quantap_dac_is_follow(pipeInt(bits)) != 0
    }

    static func isFollow(_ pick: DACWirePick) -> Bool {
        pick.isFollow
    }

    static func pickerLabel(_ bits: Int, followed _: Int? = nil) -> String {
        isFollow(bits) ? "Auto" : String(StreamFormat.pcmWidth(bits))
    }

    static func deviceWidth(_ wireBits: Int) -> HopWidth {
        HopWidth.native(wireBits)
    }

    static func advertised(_ caps: RendererCapabilities) -> [Int] {
        withWidths(caps.bitDepths) { ptr, count in
            pipeInts(4) { quantap_dac_advertised(caps.isUnknown ? 1 : 0, ptr, count, $0, $1) }
        }
    }

    static func allowed(advertised: [Int], packedBits: Int) -> [Int] {
        withWidths(advertised) { ptr, count in
            pipeInts(4) { out, cap in quantap_dac_allowed(ptr, count, pipeInt(packedBits), out, cap) }
        }
    }

    static func pickerChoices(advertised: [Int], packedBits: Int) -> [Int] {
        withWidths(advertised) { ptr, count in
            pipeInts(4) { out, cap in quantap_dac_picker_choices(ptr, count, pipeInt(packedBits), out, cap) }
        }
    }

    static func isEnabled(_ bits: Int, advertised: [Int], packedBits: Int) -> Bool {
        withWidths(advertised) { quantap_dac_is_enabled(pipeInt(bits), $0, $1, pipeInt(packedBits)) != 0 }
    }

    static func inputBits(_ width: HopWidth) -> Int {
        Int(quantap_dac_input_bits(width.bridgeCode))
    }

    static func following(_ packedBits: Int, advertised: [Int]) -> Int {
        withWidths(advertised) { Int(quantap_dac_following(pipeInt(packedBits), $0, $1)) }
    }

    static func dropsDSP32To24(wireBits: Int, dspBits: Int, dspAllows24: Bool) -> Bool {
        quantap_dac_drops_dsp32_to_24(pipeInt(wireBits), pipeInt(dspBits), dspAllows24 ? 1 : 0) != 0
    }

    static func tracksDSPOutput(_ wireBits: Int) -> Bool {
        quantap_dac_tracks_dsp_output(pipeInt(wireBits)) != 0
    }

    static func clamp(_ pick: Int, advertised: [Int], packedBits: Int) -> Int {
        withWidths(advertised) { Int(quantap_dac_clamp(pipeInt(pick), $0, $1, pipeInt(packedBits))) }
    }

    static func matchPipe(packedBits: Int, deviceBits: Int) -> Bool {
        quantap_dac_match_pipe(pipeInt(packedBits), pipeInt(deviceBits)) != 0
    }

    private static func withWidths<T>(_ widths: [Int], _ body: (UnsafePointer<Int32>?, Int32) -> T) -> T {
        widths.map(pipeInt).withUnsafeBufferPointer { body($0.baseAddress, Int32($0.count)) }
    }
}

func pipeInts(_ cap: Int, _ fill: (UnsafeMutablePointer<Int32>?, Int32) -> Int32) -> [Int] {
    var out = [Int32](repeating: 0, count: cap)
    let count = out.withUnsafeMutableBufferPointer { fill($0.baseAddress, Int32($0.count)) }
    return out.prefix(max(0, min(Int(count), cap))).map { Int($0) }
}
