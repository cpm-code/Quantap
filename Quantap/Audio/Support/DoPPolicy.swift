import Foundation

enum DoPPolicy {
    static func carrierRate(forCodec codec: String, sampleRate: Double = 0) -> Double? {
        let is48kFamily = sampleRate > 0 && Int(sampleRate.rounded()) % 48_000 == 0
        switch codec.uppercased() {
        case "DSD64": return is48kFamily ? 192_000 : 176_400
        case "DSD128": return is48kFamily ? 384_000 : 352_800
        case "DSD256": return is48kFamily ? 768_000 : 705_600
        default: return nil
        }
    }

    static func isEligible(
        usesLocalDAC: Bool,
        dspOn: Bool,
        dacDoPEnabled: Bool,
        codec: String?,
        sampleRate: Double?,
        caps: RendererCapabilities,
        fallbackMaxBitDepth: Int
    ) -> Bool {
        guard usesLocalDAC, !dspOn, dacDoPEnabled,
              let dopCarrier = codec.flatMap({ carrierRate(forCodec: $0, sampleRate: sampleRate ?? 0) }),
              !caps.rates.isEmpty,
              caps.rates.contains(where: { abs($0 - dopCarrier) < 1.0 })
        else { return false }
        if let perRate = caps.maxBitDepth(at: dopCarrier) {
            return perRate >= 24
        }
        return caps.bitDepths.isEmpty
            ? fallbackMaxBitDepth >= 24
            : caps.bitDepths.contains(where: { $0 >= 24 })
    }
}

enum DSDPCMLowPass: Int, Codable, CaseIterable, Identifiable, Sendable {
    case auto = 0
    case khz24 = 24_000
    case khz30 = 30_000
    case khz50 = 50_000
    case khz70 = 70_000

    var id: Int {
        rawValue
    }

    var displayLabel: String {
        switch self {
        case .auto: loc("Auto (32 / 45 kHz)")
        case .khz24: "24 kHz"
        case .khz30: "30 kHz"
        case .khz50: "50 kHz"
        case .khz70: "70 kHz"
        }
    }

    var shortLabel: String {
        switch self {
        case .auto: loc("Auto")
        case .khz24: "24 kHz"
        case .khz30: "30 kHz"
        case .khz50: "50 kHz"
        case .khz70: "70 kHz"
        }
    }

    static func clamped(_ raw: Int) -> DSDPCMLowPass {
        Self(rawValue: raw) ?? .auto
    }
}

enum DSDPCMGain: Int, Codable, CaseIterable, Identifiable, Sendable {
    case db0 = 0
    case db3 = 3
    case db6 = 6

    var id: Int {
        rawValue
    }

    var displayLabel: String {
        switch self {
        case .db0: "0 dB"
        case .db3: "+3 dB"
        case .db6: "+6 dB"
        }
    }

    var shortLabel: String {
        displayLabel
    }

    static func clamped(_ raw: Int) -> DSDPCMGain {
        Self(rawValue: raw) ?? .db0
    }
}

enum DSDPCMFilterPhase: Int, Codable, CaseIterable, Identifiable, Sendable {
    case linear = 0
    case minimum = 1

    var id: Int {
        rawValue
    }

    var displayLabel: String {
        switch self {
        case .linear: loc("Linear-phase")
        case .minimum: loc("Minimum-phase")
        }
    }

    var shortLabel: String {
        switch self {
        case .linear: loc("Linear")
        case .minimum: loc("Min")
        }
    }

    static func clamped(_ raw: Int) -> DSDPCMFilterPhase {
        Self(rawValue: raw) ?? .linear
    }

    /// Negative lowPassHz encodes minimum-phase across the existing C-bridge signature.
    func encodeLowPassHz(_ lowPass: DSDPCMLowPass) -> Int32 {
        switch self {
        case .linear:
            Int32(lowPass.rawValue)
        case .minimum:
            lowPass == .auto ? -1 : -Int32(lowPass.rawValue)
        }
    }
}

enum DoPStore {
    static let defaultsKey = "quantap.dacDoPEnabledByUID"

    static func load(from data: Data?) -> [String: Bool] {
        QuantapJSON.decode([String: Bool].self, from: data) ?? [:]
    }

    static func data(from map: [String: Bool]) -> Data? {
        QuantapJSON.encode(map)
    }

    static func forget(uid: String, in map: [String: Bool]) -> [String: Bool] {
        guard !uid.isEmpty else { return map }
        var next = map
        next.removeValue(forKey: uid)
        return next
    }

    static func clearAll() -> [String: Bool] {
        [:]
    }
}
