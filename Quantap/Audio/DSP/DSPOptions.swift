import Foundation

enum DSPPolicyKnobs {
    typealias PaintFn = (Int32, UnsafeMutablePointer<QuantapDSPKnobPaint>?) -> Void

    static func decodeField<T>(_ field: T) -> String {
        quantapBridgedFixedCString(field)
    }

    static func painted(code: Int32, _ paint: PaintFn) -> QuantapDSPKnobPaint {
        var out = QuantapDSPKnobPaint()
        paint(code, &out)
        return out
    }
}

protocol BridgedParseableEnum: RawRepresentable, CaseIterable where RawValue: BinaryInteger {
    static var `default`: Self { get }
    static func bridgedParse(_ raw: String) -> Int32
}

extension BridgedParseableEnum {
    var doorCode: Int32 {
        Int32(rawValue)
    }

    init?(rawValue: String) {
        let code = Self.bridgedParse(rawValue)
        guard code >= 0, let value = Self(rawValue: RawValue(code)) else { return nil }
        self = value
    }

    static func clamped(_ raw: String) -> Self {
        Self(rawValue: raw) ?? `default`
    }
}

protocol DSPKnobEnum: BridgedParseableEnum, Codable where RawValue == Int32 {
    static func dspKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapDSPKnobPaint>?)
    static func dspKnobParse(_ raw: String) -> Int32
    static var dspDecodeContext: String { get }
}

extension DSPKnobEnum {
    static func bridgedParse(_ raw: String) -> Int32 {
        dspKnobParse(raw)
    }

    static func fromDoorCode(_ code: Int32) -> Self? {
        Self(rawValue: code)
    }

    var dspKnobPainted: QuantapDSPKnobPaint {
        DSPPolicyKnobs.painted(code: Int32(rawValue), Self.dspKnobPaint)
    }

    var persistName: String {
        DSPPolicyKnobs.decodeField(dspKnobPainted.persistBuf)
    }

    var shortLabel: String {
        DSPPolicyKnobs.decodeField(dspKnobPainted.shortLabelBuf)
    }

    var pickerLabel: String {
        DSPPolicyKnobs.decodeField(dspKnobPainted.pickerLabelBuf)
    }

    var hearingPickerLabel: String {
        DSPPolicyKnobs.decodeField(dspKnobPainted.hearingPickerLabelBuf)
    }

    var whatItIs: String {
        DSPPolicyKnobs.decodeField(dspKnobPainted.whatItIsBuf)
    }

    var hearingShort: String {
        DSPPolicyKnobs.decodeField(dspKnobPainted.hearingShortBuf)
    }

    var hearingCaption: String {
        DSPPolicyKnobs.decodeField(dspKnobPainted.hearingCaptionBuf)
    }

    var hearingLabel: String {
        hearingShort.isEmpty ? hearingPickerLabel : hearingShort
    }

    init(dspKnobFrom decoder: Decoder) throws {
        let raw = try decoder.singleValueContainer().decode(String.self)
        guard let value = Self(rawValue: raw) else {
            throw DecodingError.dataCorrupted(
                .init(codingPath: decoder.codingPath, debugDescription: "unknown \(Self.dspDecodeContext)")
            )
        }
        self = value
    }

    func dspKnobEncode(to encoder: Encoder) throws {
        var container = encoder.singleValueContainer()
        try container.encode(persistName)
    }
}

struct DSPComboSnapshot: Equatable {
    var enabled: Bool
    var multiplierMode: DSPMultiplierMode
    var multiplier: Int
    var taps: Int
    var phase: DSPPhase
    var passband: DSPPassband
    var allowImaging: Bool
    var prototype: DSPPrototype
    var phaseMath: DSPPhaseMath
    var hybridSplit: DSPHybridSplit
    var convolve: DSPConvolve
    var soloDelta: Bool
    var outputRateLabel: String
    var outputBits: Int = DSPOutputDepth.default
    var limitCeilingDb: Double = DSPLimitCeiling.default.db
    var delaySeconds: Double
    var delayRemainingSeconds: Double
    var toneOn: Bool = false
    var toneShaping: Bool = false
    var toneABBypass: Bool = false
    var toneTrimDb: Double = 0
    var crossfeedCode: Int32 = 0

    var limitCeiling: DSPLimitCeiling {
        DSPLimitCeiling.clamped(limitCeilingDb)
    }

    func withLiveDelay(remaining: Double) -> DSPComboSnapshot {
        var copy = self
        copy.delayRemainingSeconds = remaining
        return copy
    }

    static func effectiveMultiplier(
        enabled: Bool,
        mode: DSPMultiplierMode,
        applied: Int,
        allowed: [Int]
    ) -> Int {
        if enabled { return max(applied, 1) }
        return mode.resolved(onGrid: allowed)
    }

    static func effectiveMultiplier(
        enabled: Bool,
        mode: Int,
        applied: Int,
        allowed: [Int]
    ) -> Int {
        effectiveMultiplier(enabled: enabled, mode: DSPMultiplierMode.clamped(mode), applied: applied, allowed: allowed)
    }

    var setupLive: DSPSetupLive {
        DSPSetupLive.evaluate(enabled: enabled, phase: phase, convolve: convolve, multiplier: max(multiplier, 1))
    }

    func hearingFacts(mode: Int32 = Int32(quantapDSPHearingStoryMake)) -> QuantapDSPHearingFacts {
        var facts = QuantapDSPHearingFacts()
        facts.mode = mode
        facts.enabled = enabled ? 1 : 0
        facts.autoMode = multiplierMode.isAuto ? 1 : 0
        facts.multiplier = Int32(multiplier)
        facts.taps = Int32(taps)
        facts.phase = phase.doorCode
        facts.convolve = convolve.doorCode
        facts.prototype = prototype.designCode
        facts.passband = passband.designCode
        facts.allowImaging = allowImaging ? 1 : 0
        facts.phaseMath = phaseMath.doorCode
        facts.hybridSplit = hybridSplit.doorCode
        facts.soloDelta = soloDelta ? 1 : 0
        facts.toneShaping = toneShaping ? 1 : 0
        facts.toneABBypass = toneABBypass ? 1 : 0
        facts.crossfeedCode = crossfeedCode
        facts.outputBits = Int32(outputBits)
        facts.delaySeconds = delaySeconds
        facts.delayRemainingSeconds = delayRemainingSeconds
        facts.trimDb = toneTrimDb
        facts.limitCeilingDb = limitCeilingDb
        quantapBridgedCopyFixedCString(&facts.outputRateLabel, outputRateLabel)
        let L = max(multiplier, 1)
        quantapBridgedCopyFixedCString(&facts.lastStageChrome, DSPLastStage.chromeLabel(multiplier: L))
        quantapBridgedCopyFixedCString(
            &facts.lastStagePath,
            DSPLastStage.pathSentence(multiplier: L, bits: outputBits, ceiling: limitCeiling.pickerLabel)
        )
        return facts
    }
}

struct DSPComboCopy: Equatable {
    var headline: String
    var paragraphs: [String]

    var joined: String {
        ([headline] + paragraphs).joined(separator: "\n")
    }

    static func make(_ snap: DSPComboSnapshot) -> DSPComboCopy {
        var facts = snap.hearingFacts()
        var paint = QuantapDSPComboCopyPaint()
        quantap_dsp_combo_copy_paint(&facts, &paint)
        return DSPComboCopy(
            headline: quantapBridgedFixedCString(paint.headlineBuf),
            paragraphs: QuantapCString.decodeRows(paint.paragraphs, count: Int(paint.paragraphCount), stride: 512)
        )
    }
}

typealias DSPConvolve = QuantapDSPConvolve

extension QuantapDSPConvolve: CaseIterable, Codable, DSPKnobEnum {
    public static var allCases: [QuantapDSPConvolve] {
        [.polyphase, .spectralMix, .halfband, .bandwidthMix]
    }

    static let `default`: QuantapDSPConvolve = .polyphase
    static var dspDecodeContext: String {
        "DSPConvolve"
    }

    static func dspKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapDSPKnobPaint>?) {
        quantap_dsp_convolve_paint(code, out)
    }

    static func dspKnobParse(_ raw: String) -> Int32 {
        quantap_dsp_convolve_parse(raw)
    }

    var designCode: Int32 {
        rawValue
    }

    func appliesSpectralMix(phase: DSPPhase) -> Bool {
        quantap_dsp_applies_spectral_mix(doorCode, phase.doorCode) != 0
    }

    func appliesHalfband(phase: DSPPhase, multiplier: Int) -> Bool {
        quantap_dsp_applies_halfband(doorCode, phase.doorCode, pipeInt(multiplier)) != 0
    }

    func appliesBandwidthMix(phase: DSPPhase, multiplier: Int) -> Bool {
        quantap_dsp_applies_bandwidth_mix(doorCode, phase.doorCode, pipeInt(multiplier)) != 0
    }

    func showsSoloDelta(phase: DSPPhase, multiplier: Int) -> Bool {
        quantap_dsp_shows_solo_delta(doorCode, phase.doorCode, pipeInt(multiplier)) != 0
    }
}

typealias DSPDither = QuantapDSPDither

extension QuantapDSPDither: CaseIterable, Codable, DSPKnobEnum {
    public static var allCases: [QuantapDSPDither] {
        [.hpTPDFShaped, .psychoacoustic, .hpTPDF, .tpdf, .rpdf, .truncate]
    }

    static let `default`: QuantapDSPDither = .hpTPDFShaped
    static var dspDecodeContext: String {
        "DSPDither"
    }

    static func dspKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapDSPKnobPaint>?) {
        quantap_dsp_dither_paint(code, out)
    }

    static func dspKnobParse(_ raw: String) -> Int32 {
        quantap_dsp_dither_parse(raw)
    }

    var cMode: Int32 {
        rawValue
    }
}

typealias DSPHybridSplit = QuantapDSPHybridSplit

extension QuantapDSPHybridSplit: CaseIterable, Codable, DSPKnobEnum {
    public static var allCases: [QuantapDSPHybridSplit] {
        [.complementary, .hpss]
    }

    static let `default`: QuantapDSPHybridSplit = .complementary
    static var dspDecodeContext: String {
        "DSPHybridSplit"
    }

    static func dspKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapDSPKnobPaint>?) {
        quantap_dsp_hybrid_split_paint(code, out)
    }

    static func dspKnobParse(_ raw: String) -> Int32 {
        quantap_dsp_hybrid_split_parse(raw)
    }
}

typealias DSPPhase = QuantapDSPPhase

extension QuantapDSPPhase: CaseIterable, Codable, DSPKnobEnum {
    public static var allCases: [QuantapDSPPhase] {
        [.linear, .passbandLinear, .intermediate, .minimum, .maximum, .apodizing, .mainLobe, .gaussian, .hybridBands, .hybridTransient]
    }

    static let `default`: QuantapDSPPhase = .minimum
    static var dspDecodeContext: String {
        "DSPPhase"
    }

    static func dspKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapDSPKnobPaint>?) {
        quantap_dsp_phase_paint(code, out)
    }

    static func dspKnobParse(_ raw: String) -> Int32 {
        quantap_dsp_phase_parse(raw)
    }

    var menuSection: DSPPhaseMenuSection {
        DSPPhaseMenuSection(rawValue: QuantapDSPPhaseMenuSection.RawValue(dspKnobPainted.menuSection)) ?? .phase
    }

    static func cases(in section: DSPPhaseMenuSection) -> [DSPPhase] {
        allCases.filter { $0.menuSection == section }
    }

    var usesDualInterpolators: Bool {
        quantap_dsp_uses_dual_interpolators(doorCode) != 0
    }

    var usesPassband: Bool {
        quantap_dsp_uses_passband(doorCode) != 0
    }

    static var singleKernelCases: [DSPPhase] {
        allCases.filter { !$0.usesDualInterpolators }
    }
}

typealias DSPPhaseMenuSection = QuantapDSPPhaseMenuSection

extension QuantapDSPPhaseMenuSection: CaseIterable, Codable, DSPKnobEnum {
    public static var allCases: [QuantapDSPPhaseMenuSection] {
        [.phase, .ringing, .hybrid]
    }

    static let `default`: QuantapDSPPhaseMenuSection = .phase
    static var dspDecodeContext: String {
        "DSPPhaseMenuSection"
    }

    static func dspKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapDSPKnobPaint>?) {
        quantap_dsp_phase_menu_section_paint(code, out)
    }

    static func dspKnobParse(_ raw: String) -> Int32 {
        quantap_dsp_phase_menu_section_parse(raw)
    }

    var hearingLabel: String {
        hearingShort
    }
}
