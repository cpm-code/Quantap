import AudioToolbox
import CoreAudio
import Foundation

enum DSPPresetNaming {
    static let maxNameLength = 60

    static func sanitize(_ raw: String) -> String {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return "" }
        return String(trimmed.prefix(maxNameLength))
    }

    static func isFactory(_ raw: String, factoryNames: [String]) -> Bool {
        let name = sanitize(raw)
        guard !name.isEmpty else { return false }
        return factoryNames.contains {
            $0.compare(name, options: [.caseInsensitive, .diacriticInsensitive]) == .orderedSame
        }
    }
}

protocol QuantapNamedPreset: Identifiable, Codable, Equatable where ID == UUID {
    var id: UUID { get set }
    var name: String { get }
    static var maxCount: Int { get }
    static func sanitizeName(_ raw: String) -> String
    static func isFactoryName(_ name: String) -> Bool
    static func encodeList(_ list: [Self]) -> Data?
}

struct DSPUserConfig: QuantapNamedPreset, Hashable {
    var id: UUID
    var name: String
    var isUpsamplingEnabled: Bool
    var upsampleMultiplierMode: DSPMultiplierMode
    var taps: Int
    var phase: DSPPhase
    var passband: DSPPassband
    var allowImaging: Bool
    var prototype: DSPPrototype
    var phaseMath: DSPPhaseMath
    var hybridSplit: DSPHybridSplit
    var convolve: DSPConvolve
    static let maxNameLength = DSPPresetNaming.maxNameLength
    static let maxCount = 40

    enum CodingKeys: String, CodingKey {
        case id, name, isUpsamplingEnabled, upsampleMultiplierMode, taps, phase, passband, allowImaging
        case prototype, phaseMath, hybridSplit, convolve
    }

    init(
        id: UUID,
        name: String,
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
    ) {
        self.id = id
        self.name = name
        self.isUpsamplingEnabled = isUpsamplingEnabled
        self.upsampleMultiplierMode = DSPMultiplierMode.clamped(upsampleMultiplierMode)
        self.taps = taps
        self.phase = phase
        self.passband = passband
        self.allowImaging = allowImaging
        self.prototype = prototype
        self.phaseMath = phaseMath
        self.hybridSplit = hybridSplit
        self.convolve = convolve
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        id = try c.decode(UUID.self, forKey: .id)
        name = try c.decode(String.self, forKey: .name)
        isUpsamplingEnabled = try c.decode(Bool.self, forKey: .isUpsamplingEnabled)
        upsampleMultiplierMode = try DSPMultiplierMode.clamped(
            c.decode(Int.self, forKey: .upsampleMultiplierMode)
        )
        taps = try c.decode(Int.self, forKey: .taps)
        phase = try c.decode(DSPPhase.self, forKey: .phase)
        passband = try c.decode(DSPPassband.self, forKey: .passband)
        allowImaging = try c.decode(Bool.self, forKey: .allowImaging)
        prototype = try c.decodeIfPresent(DSPPrototype.self, forKey: .prototype) ?? .hann
        phaseMath = try c.decodeIfPresent(DSPPhaseMath.self, forKey: .phaseMath) ?? .soxLerp
        hybridSplit = try c.decodeIfPresent(DSPHybridSplit.self, forKey: .hybridSplit) ?? .complementary
        convolve = try c.decodeIfPresent(DSPConvolve.self, forKey: .convolve) ?? .polyphase
    }

    func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(id, forKey: .id)
        try c.encode(name, forKey: .name)
        try c.encode(isUpsamplingEnabled, forKey: .isUpsamplingEnabled)
        try c.encode(upsampleMultiplierMode.rawValue, forKey: .upsampleMultiplierMode)
        try c.encode(taps, forKey: .taps)
        try c.encode(phase, forKey: .phase)
        try c.encode(passband, forKey: .passband)
        try c.encode(allowImaging, forKey: .allowImaging)
        try c.encode(prototype, forKey: .prototype)
        try c.encode(phaseMath, forKey: .phaseMath)
        try c.encode(hybridSplit, forKey: .hybridSplit)
        try c.encode(convolve, forKey: .convolve)
    }

    static func sanitizeName(_ raw: String) -> String {
        DSPPresetNaming.sanitize(raw)
    }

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

    static func decodeList(from data: Data?) -> [DSPUserConfig] {
        QuantapJSON.decode([DSPUserConfig].self, from: data) ?? []
    }

    static func encodeList(_ configs: [DSPUserConfig]) -> Data? {
        QuantapJSON.encode(configs)
    }

    static let factory: [DSPUserConfig] = [
        shipped(6, name: "MQT", phase: .hybridTransient, prototype: .kaiser, hybridSplit: .hpss, convolve: .spectralMix),
        shipped(1, name: "Tracks Music", phase: .minimum),
        shipped(2, name: "Transient bandwidth", phase: .minimum, convolve: .bandwidthMix),
        shipped(3, name: "Linear-phase", phase: .linear),
        shipped(4, name: "90% min-phase", phase: .minimum, passband: .relaxed),
        shipped(5, name: "Gaussian", phase: .gaussian),
    ]

    static var defaultPreset: DSPUserConfig {
        factory[0]
    }

    static func isFactoryName(_ raw: String) -> Bool {
        DSPPresetNaming.isFactory(raw, factoryNames: factory.map(\.name))
    }

    static func droppingFactoryNames(_ configs: [DSPUserConfig]) -> [DSPUserConfig] {
        configs.filter { !isFactoryName($0.name) }
    }

    private static func shipped(
        _ index: UInt8,
        name: String,
        phase: DSPPhase,
        passband: DSPPassband = .brickWall,
        prototype: DSPPrototype = .hann,
        phaseMath: DSPPhaseMath = .soxLerp,
        hybridSplit: DSPHybridSplit = .complementary,
        convolve: DSPConvolve = .polyphase
    ) -> DSPUserConfig {
        let hex = String(format: "A1EA0010-0001-4000-8000-0000000000%02X", index)
        return DSPUserConfig(
            id: UUID(uuidString: hex)!,
            name: name,
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: .auto,
            taps: DSPSincKernel.TapLength.default,
            phase: phase,
            passband: passband,
            allowImaging: false,
            prototype: prototype,
            phaseMath: phaseMath,
            hybridSplit: hybridSplit,
            convolve: convolve
        )
    }
}

typealias DSPPrototype = QuantapDSPPrototype

extension QuantapDSPPrototype: CaseIterable, Codable, DSPKnobEnum {
    public static var allCases: [QuantapDSPPrototype] {
        [.hann, .kaiser, .remez]
    }

    static let `default`: QuantapDSPPrototype = .hann
    static var dspDecodeContext: String {
        "DSPPrototype"
    }

    static func dspKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapDSPKnobPaint>?) {
        quantap_dsp_prototype_paint(code, out)
    }

    static func dspKnobParse(_ raw: String) -> Int32 {
        quantap_dsp_prototype_parse(raw)
    }

    var designCode: Int32 {
        rawValue
    }
}

typealias DSPPhaseMath = QuantapDSPPhaseMath

extension QuantapDSPPhaseMath: CaseIterable, Codable, DSPKnobEnum {
    public static var allCases: [QuantapDSPPhaseMath] {
        [.soxLerp, .cepstral]
    }

    static let `default`: QuantapDSPPhaseMath = .soxLerp
    static var dspDecodeContext: String {
        "DSPPhaseMath"
    }

    static func dspKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapDSPKnobPaint>?) {
        quantap_dsp_phase_math_paint(code, out)
    }

    static func dspKnobParse(_ raw: String) -> Int32 {
        quantap_dsp_phase_math_parse(raw)
    }
}
