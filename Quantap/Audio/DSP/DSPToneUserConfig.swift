import Foundation

struct DSPToneUserConfig: QuantapNamedPreset, Hashable, Sendable {
    var id: UUID
    var name: String
    var curve: DSPToneCurve
    var author: String?
    var sourceID: String?
    var sourceKind: String?

    enum CodingKeys: String, CodingKey {
        case id, name, curve, author, sourceKind
        case sourceID = "sourceId"
    }

    var displayLabelWithKind: String {
        let badge = curve.shortBadge
        if name.hasSuffix("· \(badge)") || name.hasSuffix("(\(badge))") {
            return name
        }
        return "\(name) · \(badge)"
    }

    var menuDisplayLabel: String {
        Self.isFactoryName(name) ? name : displayLabelWithKind
    }

    static let maxCount = 40
    static func sanitizeName(_ raw: String) -> String {
        DSPPresetNaming.sanitize(raw)
    }

    static let factory: [DSPToneUserConfig] = [
        shipped(1, name: "Flat", curve: {
            var c = DSPToneCurve.default
            c.on = true
            return DSPToneCurve.cookbookBands(c)
        }()),
        shipped(2, name: "Headphones", curve: .shippedHeadphones()),
        shipped(3, name: "Small room", curve: .shippedSmallRoom()),
        shipped(4, name: "Tilt", curve: .shippedTilt()),
    ]

    static func isFactoryName(_ raw: String) -> Bool {
        DSPPresetNaming.isFactory(raw, factoryNames: factory.map(\.name))
    }

    private static func shipped(_ index: UInt8, name: String, curve: DSPToneCurve) -> DSPToneUserConfig {
        let hex = String(format: "A1EA0020-0001-4000-8000-0000000000%02X", index)
        return DSPToneUserConfig(id: UUID(uuidString: hex)!, name: name, curve: curve)
    }

    static func decodeList(from data: Data?) -> [DSPToneUserConfig] {
        guard let list = QuantapJSON.decode([DSPToneUserConfig].self, from: data) else { return [] }
        return list.map { config in
            var next = config
            next.curve = config.curve.clamped(sampleRate: StreamFormat.cdRate)
            return next
        }
    }

    static func encodeList(_ configs: [DSPToneUserConfig]) -> Data? {
        QuantapJSON.encode(configs)
    }

    static func decodeCurve(from data: Data?) -> DSPToneCurve {
        let curve = QuantapJSON.decode(DSPToneCurve.self, from: data) ?? .default
        return curve.clamped(sampleRate: StreamFormat.cdRate)
    }

    static func encodeCurve(_ curve: DSPToneCurve) -> Data? {
        QuantapJSON.encode(curve)
    }
}

typealias DSPToneBand = QuantapDSPToneBand

extension QuantapDSPToneBand: Equatable, Hashable, Codable {
    static var minHz: Double {
        quantap_dsp_tone_band_min_hz()
    }

    static var minQ: Double {
        quantap_dsp_tone_q_min()
    }

    static var maxQ: Double {
        quantap_dsp_tone_q_max()
    }

    static var minGainDb: Double {
        quantap_dsp_tone_band_gain_min_db()
    }

    static var maxGainDb: Double {
        quantap_dsp_tone_band_gain_max_db()
    }

    enum CodingKeys: String, CodingKey {
        case enabled, kind, frequency, gainDb, q, topology, slope
    }

    init(
        enabled: Bool,
        kind: DSPToneKind,
        frequency: Double,
        gainDb: Double,
        q: Double,
        topology: DSPToneTopology = .analogMatched,
        slope: Int? = nil
    ) {
        self.init()
        enabledCode = enabled ? 1 : 0
        kindCode = Int32(kind.rawValue)
        topologyCode = topology == .analogMatched ? 1 : 0
        slopeCode = slope.map { Int32(clamping: max($0, 0)) } ?? -1
        self.frequency = frequency
        self.gainDb = gainDb
        self.q = q
    }

    var enabled: Bool {
        get { enabledCode != 0 }
        set { enabledCode = newValue ? 1 : 0 }
    }

    var kind: DSPToneKind {
        get { DSPToneKind.knownCase(Int(kindCode)) ?? .peak }
        set { kindCode = Int32(newValue.rawValue) }
    }

    var topology: DSPToneTopology {
        get { topologyCode == 1 ? .analogMatched : .cookbook }
        set { topologyCode = newValue == .analogMatched ? 1 : 0 }
    }

    var slope: Int? {
        get { slopeCode >= 0 ? Int(slopeCode) : nil }
        set { slopeCode = newValue.map { Int32(clamping: max($0, 0)) } ?? -1 }
    }

    public init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        try self.init(
            enabled: c.decode(Bool.self, forKey: .enabled),
            kind: c.decode(DSPToneKind.self, forKey: .kind),
            frequency: c.decode(Double.self, forKey: .frequency),
            gainDb: c.decode(Double.self, forKey: .gainDb),
            q: c.decode(Double.self, forKey: .q),
            topology: c.decodeIfPresent(DSPToneTopology.self, forKey: .topology) ?? .cookbook,
            slope: c.decodeIfPresent(Int.self, forKey: .slope)
        )
    }

    public func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(enabled, forKey: .enabled)
        try c.encode(kind, forKey: .kind)
        try c.encode(frequency, forKey: .frequency)
        try c.encode(gainDb, forKey: .gainDb)
        try c.encode(q, forKey: .q)
        try c.encode(topology, forKey: .topology)
        if let slope { try c.encode(slope, forKey: .slope) }
    }

    public static func == (lhs: QuantapDSPToneBand, rhs: QuantapDSPToneBand) -> Bool {
        lhs.enabledCode == rhs.enabledCode
            && lhs.kindCode == rhs.kindCode
            && lhs.topologyCode == rhs.topologyCode
            && lhs.slopeCode == rhs.slopeCode
            && lhs.frequency == rhs.frequency
            && lhs.gainDb == rhs.gainDb
            && lhs.q == rhs.q
    }

    public func hash(into hasher: inout Hasher) {
        hasher.combine(enabledCode)
        hasher.combine(kindCode)
        hasher.combine(topologyCode)
        hasher.combine(slopeCode)
        hasher.combine(frequency)
        hasher.combine(gainDb)
        hasher.combine(q)
    }

    func clamped(nyquist: Double) -> DSPToneBand {
        var out = QuantapDSPToneBand()
        quantap_dsp_tone_band_clamp(self, nyquist, kind.usesSlope ? 1 : 0, kind.usesTopology ? 1 : 0, &out)
        return out
    }

    var shapes: Bool {
        quantap_dsp_tone_band_shapes(enabledCode, kind.usesGain ? 1 : 0, gainDb) != 0
    }
}
