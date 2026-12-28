import Darwin
import Foundation

// Imported C enums are public, requiring public Codable witnesses.

public extension QuantapDSPPhase {
    init(from decoder: Decoder) throws {
        try self.init(dspParameterFrom: decoder)
    }

    func encode(to encoder: Encoder) throws {
        try dspParameterEncode(to: encoder)
    }
}

public extension QuantapDSPPhaseMenuSection {
    init(from decoder: Decoder) throws {
        try self.init(dspParameterFrom: decoder)
    }

    func encode(to encoder: Encoder) throws {
        try dspParameterEncode(to: encoder)
    }
}

public extension QuantapDSPPassband {
    init(from decoder: Decoder) throws {
        try self.init(dspParameterFrom: decoder)
    }

    func encode(to encoder: Encoder) throws {
        try dspParameterEncode(to: encoder)
    }
}

public extension QuantapDSPToneKind {
    init(from decoder: Decoder) throws {
        try self.init(dspParameterFrom: decoder)
    }

    func encode(to encoder: Encoder) throws {
        try dspParameterEncode(to: encoder)
    }
}

public extension QuantapDSPPrototype {
    init(from decoder: Decoder) throws {
        try self.init(dspParameterFrom: decoder)
    }

    func encode(to encoder: Encoder) throws {
        try dspParameterEncode(to: encoder)
    }
}

public extension QuantapDSPPhaseMath {
    init(from decoder: Decoder) throws {
        try self.init(dspParameterFrom: decoder)
    }

    func encode(to encoder: Encoder) throws {
        try dspParameterEncode(to: encoder)
    }
}

public extension QuantapDSPConvolve {
    init(from decoder: Decoder) throws {
        try self.init(dspParameterFrom: decoder)
    }

    func encode(to encoder: Encoder) throws {
        try dspParameterEncode(to: encoder)
    }
}

public extension QuantapDSPDither {
    init(from decoder: Decoder) throws {
        try self.init(dspParameterFrom: decoder)
    }

    func encode(to encoder: Encoder) throws {
        try dspParameterEncode(to: encoder)
    }
}

public extension QuantapDSPHybridSplit {
    init(from decoder: Decoder) throws {
        try self.init(dspParameterFrom: decoder)
    }

    func encode(to encoder: Encoder) throws {
        try dspParameterEncode(to: encoder)
    }
}

struct RendererUserCeiling: Equatable, Codable, Hashable, Sendable {
    var maxRate: Double
    var maxDepth: Int

    static func sanitized(rate: Double, depth: Int) -> RendererUserCeiling? {
        var outRate = 0.0
        var outDepth: Int32 = 0
        guard quantap_renderer_ceiling_sanitize(rate, Int32(depth), &outRate, &outDepth) != 0 else {
            return nil
        }
        return RendererUserCeiling(maxRate: outRate, maxDepth: Int(outDepth))
    }

    var capabilities: RendererCapabilities {
        RendererCapabilities.usbGrid(maxRate: maxRate, maxDepth: maxDepth)
    }
}

typealias RendererProfile = QuantapRendererProfile

extension QuantapRendererProfile: Equatable, Codable, Hashable, Identifiable {
    public var id: String {
        key
    }

    var key: String {
        get { quantapBridgedFixedCString(keyBuf) }
        set { quantapBridgedCopyFixedCString(&keyBuf, newValue) }
    }

    var name: String {
        get { quantapBridgedFixedCString(nameBuf) }
        set { quantapBridgedCopyFixedCString(&nameBuf, newValue) }
    }

    var adapterBSDName: String {
        get { quantapBridgedFixedCString(adapterBSDNameBuf) }
        set { quantapBridgedCopyFixedCString(&adapterBSDNameBuf, newValue) }
    }

    var maxRate: Double? {
        get { hasMaxRate != 0 ? maxRateHz : nil }
        set {
            hasMaxRate = newValue == nil ? 0 : 1
            maxRateHz = newValue ?? 0
        }
    }

    var maxDepth: Int? {
        get { hasMaxDepth != 0 ? Int(maxDepthBits) : nil }
        set {
            hasMaxDepth = newValue == nil ? 0 : 1
            maxDepthBits = Int32(newValue ?? 0)
        }
    }

    var streamBody: HTTPStreamBody {
        get { streamBodyCode == Int32(quantapHTTPStreamBodyLPCM) ? .lpcm : .wav }
        set { streamBodyCode = newValue.policyCode }
    }

    var wavUnknownLength: Bool {
        get { wavUnknownLengthFlag != 0 }
        set { wavUnknownLengthFlag = newValue ? 1 : 0 }
    }

    var dspEnabled: Bool {
        get { dspEnabledFlag != 0 }
        set { dspEnabledFlag = newValue ? 1 : 0 }
    }

    var dspMultiplierMode: DSPMultiplierMode {
        get { DSPMultiplierMode.clamped(Int(dspMultiplierModeCode)) }
        set { dspMultiplierModeCode = Int32(newValue.rawValue) }
    }

    var always24BitPipe: Bool {
        get { always24BitPipeFlag != 0 }
        set { always24BitPipeFlag = newValue ? 1 : 0 }
    }

    var always32BitPipe: Bool {
        get { always32BitPipeFlag != 0 }
        set { always32BitPipeFlag = newValue ? 1 : 0 }
    }

    var dspOutputBits: Int {
        get { Int(dspOutputBitsValue) }
        set { dspOutputBitsValue = Int32(newValue) }
    }

    var dspLimitCeilingDb: Double {
        get { dspLimitCeilingDbValue }
        set { dspLimitCeilingDbValue = newValue }
    }

    var lanMonitorEnabled: Bool {
        get { lanMonitorEnabledFlag != 0 }
        set { lanMonitorEnabledFlag = newValue ? 1 : 0 }
    }

    enum CodingKeys: String, CodingKey {
        case key, name, maxRate, maxDepth, streamBody, wavUnknownLength
        case adapterBSDName, dspEnabled, dspMultiplierMode, always24BitPipe, always32BitPipe
        case dspOutputBits, dspLimitCeilingDb, lanMonitorEnabled
    }

    static let defaultMaxDepth = DACPhysicalDepth.default

    var ceiling: RendererUserCeiling? {
        guard let maxRate, let maxDepth else { return nil }
        return RendererUserCeiling.sanitized(rate: maxRate, depth: maxDepth)
    }

    var summary: String {
        let has = ceiling
        return QuantapCString.fill(192) { buf, n in
            _ = quantap_renderer_profile_summary(
                has == nil ? 0 : 1,
                has?.maxRate ?? 0,
                Int32(has?.maxDepth ?? 0),
                streamBody.policyCode,
                dspEnabled ? 1 : 0,
                dspMultiplierMode.isAuto ? 1 : 0,
                Int32(dspMultiplierMode.rawValue),
                buf,
                n
            )
        }
    }

    static func decodeMap(from data: Data?) -> [String: RendererProfile] {
        guard let decoded = QuantapJSON.decode([String: RendererProfile].self, from: data) else {
            return [:]
        }
        return Dictionary(uniqueKeysWithValues: decoded.map { key, profile in
            var next = profile
            if next.key.isEmpty { next.key = key }
            if next.name.isEmpty { next.name = key }
            return (key, next)
        })
    }

    static func encodeMap(_ profiles: [String: RendererProfile]) -> Data? {
        QuantapJSON.encode(profiles)
    }

    init(
        key: String,
        name: String,
        maxRate: Double? = nil,
        maxDepth: Int? = nil,
        streamBody: HTTPStreamBody = .wav,
        wavUnknownLength: Bool = false,
        adapterBSDName: String = "",
        dspEnabled: Bool = false,
        dspMultiplierMode: DSPMultiplierMode = .auto,
        always24BitPipe: Bool = false,
        always32BitPipe: Bool = false,
        dspOutputBits: Int = DSPOutputDepth.default,
        dspLimitCeilingDb: Double = DSPLimitCeiling.default.db,
        lanMonitorEnabled: Bool = true
    ) {
        self.init()
        self.key = key
        self.name = name
        self.maxRate = maxRate
        self.maxDepth = maxDepth
        self.streamBody = streamBody
        self.wavUnknownLength = wavUnknownLength
        self.adapterBSDName = adapterBSDName
        self.dspEnabled = dspEnabled
        self.dspMultiplierMode = dspMultiplierMode
        self.always24BitPipe = always24BitPipe
        self.always32BitPipe = always32BitPipe
        self.dspOutputBits = dspOutputBits
        self.dspLimitCeilingDb = dspLimitCeilingDb
        self.lanMonitorEnabled = lanMonitorEnabled
        quantap_renderer_profile_sanitize(&self)
    }

    public init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        let key = try c.decodeIfPresent(String.self, forKey: .key) ?? ""
        try self.init(
            key: key,
            name: c.decodeIfPresent(String.self, forKey: .name) ?? key,
            maxRate: c.decodeIfPresent(Double.self, forKey: .maxRate),
            maxDepth: c.decodeIfPresent(Int.self, forKey: .maxDepth),
            streamBody: c.decodeIfPresent(HTTPStreamBody.self, forKey: .streamBody) ?? .wav,
            wavUnknownLength: c.decodeIfPresent(Bool.self, forKey: .wavUnknownLength) ?? false,
            adapterBSDName: c.decodeIfPresent(String.self, forKey: .adapterBSDName) ?? "",
            dspEnabled: c.decodeIfPresent(Bool.self, forKey: .dspEnabled) ?? false,
            dspMultiplierMode: DSPMultiplierMode.clamped(
                c.decodeIfPresent(Int.self, forKey: .dspMultiplierMode) ?? 0
            ),
            always24BitPipe: c.decodeIfPresent(Bool.self, forKey: .always24BitPipe) ?? false,
            always32BitPipe: c.decodeIfPresent(Bool.self, forKey: .always32BitPipe) ?? false,
            dspOutputBits: c.decodeIfPresent(Int.self, forKey: .dspOutputBits) ?? DSPOutputDepth.default,
            dspLimitCeilingDb: c.decodeIfPresent(Double.self, forKey: .dspLimitCeilingDb)
                ?? DSPLimitCeiling.default.db,
            lanMonitorEnabled: c.decodeIfPresent(Bool.self, forKey: .lanMonitorEnabled) ?? true
        )
    }

    public func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(key, forKey: .key)
        try c.encode(name, forKey: .name)
        try c.encodeIfPresent(maxRate, forKey: .maxRate)
        try c.encodeIfPresent(maxDepth, forKey: .maxDepth)
        try c.encode(streamBody, forKey: .streamBody)
        try c.encode(wavUnknownLength, forKey: .wavUnknownLength)
        try c.encode(adapterBSDName, forKey: .adapterBSDName)
        try c.encode(dspEnabled, forKey: .dspEnabled)
        try c.encode(dspMultiplierMode.rawValue, forKey: .dspMultiplierMode)
        try c.encode(always24BitPipe, forKey: .always24BitPipe)
        try c.encode(always32BitPipe, forKey: .always32BitPipe)
        try c.encode(dspOutputBits, forKey: .dspOutputBits)
        try c.encode(dspLimitCeilingDb, forKey: .dspLimitCeilingDb)
        try c.encode(lanMonitorEnabled, forKey: .lanMonitorEnabled)
    }

    public static func == (lhs: QuantapRendererProfile, rhs: QuantapRendererProfile) -> Bool {
        withUnsafePointer(to: lhs) { a in withUnsafePointer(to: rhs) { quantap_renderer_profile_equal(a, $0) != 0 } }
    }

    /// Equal profiles share a key, so the key alone is a consistent hash.
    public func hash(into hasher: inout Hasher) {
        hasher.combine(key)
    }
}
