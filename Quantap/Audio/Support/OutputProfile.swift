import Foundation

enum ProfileSettingArea: String, CaseIterable, Codable, Hashable, Identifiable, Sendable {
    case outputs
    case dsp
    case library
    case engine
    case interface

    var id: String {
        rawValue
    }

    var title: String {
        switch self {
        case .outputs: loc("Outputs")
        case .dsp: loc("DSP")
        case .library: loc("Library")
        case .engine: loc("Audio Engine")
        case .interface: loc("Interface")
        }
    }

    var systemImage: String {
        switch self {
        case .outputs: "dot.radiowaves.left.and.right"
        case .dsp: "waveform.path.ecg"
        case .library: "music.note.list"
        case .engine: "cpu"
        case .interface: "macwindow"
        }
    }
}

enum ProfileSettingValue: Codable, Equatable, Hashable, Sendable {
    case bool(Bool)
    case int(Int)
    case double(Double)
    case string(String)

    var boolValue: Bool? {
        if case .bool(let value) = self { return value }
        return nil
    }

    var intValue: Int? {
        if case .int(let value) = self { return value }
        return nil
    }

    var doubleValue: Double? {
        if case .double(let value) = self { return value }
        if case .int(let value) = self { return Double(value) }
        return nil
    }

    var stringValue: String? {
        if case .string(let value) = self { return value }
        return nil
    }
}

struct OutputProfileCustomDSP: Codable, Equatable, Hashable, Sendable {
    var filterLength: Int
    var phase: DSPPhase
    var passband: DSPPassband
    var allowImaging: Bool
    var prototype: DSPPrototype
    var phaseMath: DSPPhaseMath
    var hybridSplit: DSPHybridSplit
    var convolve: DSPConvolve
    var outputBits: DSPOutputPick
}

struct OutputProfile: Codable, Equatable, Hashable, Identifiable, Sendable {
    var id: UUID
    var name: String
    /// Endpoint key ("dac:<uid>" or "renderer:<profileKey>"); nil means portable across outputs.
    var endpointKey: String?
    var dspEnabled: Bool
    var dspMultiplierMode: DSPMultiplierMode
    var dspConfigID: UUID?
    var dspOutputBits: DSPOutputPick?
    var toneConfigID: UUID?
    var toneEnabled: Bool?
    var customToneCurve: DSPToneCurve?
    var customDSPConfig: OutputProfileCustomDSP?
    var crossfeedCode: Int32
    var loudnessEnabled: Bool
    var extendedSettings: [String: ProfileSettingValue]?

    init(
        id: UUID,
        name: String,
        endpointKey: String?,
        dspEnabled: Bool,
        dspMultiplierMode: DSPMultiplierMode,
        dspConfigID: UUID?,
        dspOutputBits: DSPOutputPick? = nil,
        toneConfigID: UUID?,
        toneEnabled: Bool? = nil,
        customToneCurve: DSPToneCurve? = nil,
        customDSPConfig: OutputProfileCustomDSP? = nil,
        crossfeedCode: Int32,
        loudnessEnabled: Bool,
        extendedSettings: [String: ProfileSettingValue]? = nil
    ) {
        self.id = id
        self.name = name
        self.endpointKey = endpointKey
        self.dspEnabled = dspEnabled
        self.dspMultiplierMode = dspMultiplierMode
        self.dspConfigID = dspConfigID
        self.dspOutputBits = dspOutputBits
        self.toneConfigID = toneConfigID
        self.toneEnabled = toneEnabled
        self.customToneCurve = customToneCurve
        self.customDSPConfig = customDSPConfig
        self.crossfeedCode = crossfeedCode
        self.loudnessEnabled = loudnessEnabled
        self.extendedSettings = extendedSettings
    }

    var effectiveToneEnabled: Bool {
        toneEnabled ?? (toneConfigID != nil)
    }

    static let maxNameLength = 64

    static func dacEndpointKey(uid: String) -> String {
        "dac:\(uid)"
    }

    static func rendererEndpointKey(profileKey: String) -> String {
        "renderer:\(profileKey)"
    }

    static func normalizedName(_ raw: String) -> String {
        let trimmed = raw
            .components(separatedBy: .newlines)
            .joined(separator: " ")
            .trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.count <= maxNameLength {
            return trimmed
        }
        return String(trimmed.prefix(maxNameLength)).trimmingCharacters(in: .whitespaces)
    }

    static func suggestedName(
        outputName: String,
        dspEnabled: Bool,
        tonePresetName: String?,
        dspPresetName: String?
    ) -> String {
        let base = normalizedName(outputName)
        let label = base.isEmpty ? "Output" : base
        guard dspEnabled else {
            return normalizedName("\(label) · Bit-Perfect")
        }
        if let tone = tonePresetName.map(normalizedName), !tone.isEmpty {
            return normalizedName("\(label) · \(tone)")
        }
        if let dsp = dspPresetName.map(normalizedName), !dsp.isEmpty {
            return normalizedName("\(label) · \(dsp)")
        }
        return normalizedName("\(label) · DSP")
    }

    func matchesLive(
        dspEnabled: Bool,
        dspMultiplierMode: DSPMultiplierMode,
        matchedDSPConfigID: UUID?,
        liveDSPOutputBits: DSPOutputPick? = nil,
        matchedToneConfigID: UUID?,
        toneOn: Bool,
        toneCurve: DSPToneCurve? = nil,
        sampleRate: Double = 0,
        customDSP: OutputProfileCustomDSP? = nil,
        crossfeedCode: Int32,
        loudnessEnabled: Bool
    ) -> Bool {
        let customMatches: Bool
        if let savedCustom = customToneCurve {
            let normalized = sampleRate > 0 ? savedCustom.clamped(sampleRate: sampleRate) : savedCustom
            if extendedSettings?["dsp.peq.linearPhase"] != nil {
                customMatches = toneCurve?.matchesShape(of: normalized) ?? false
            } else {
                customMatches = toneCurve == normalized
            }
        } else {
            customMatches = true
        }
        let customDSPMatches: Bool = if let savedDSP = customDSPConfig, let liveDSP = customDSP {
            liveDSP == savedDSP
        } else {
            true
        }
        let outputBitsMatches: Bool = if let savedBits = dspOutputBits, let liveBits = liveDSPOutputBits {
            liveBits == savedBits
        } else {
            true
        }
        return self.dspEnabled == dspEnabled
            && self.dspMultiplierMode == dspMultiplierMode
            && dspConfigID == matchedDSPConfigID
            && outputBitsMatches
            && toneConfigID == matchedToneConfigID
            && effectiveToneEnabled == toneOn
            && customMatches
            && customDSPMatches
            && self.crossfeedCode == crossfeedCode
            && self.loudnessEnabled == loudnessEnabled
    }

    static func decodeList(from data: Data?) -> [OutputProfile] {
        guard let data else { return [] }
        return QuantapJSON.decode([OutputProfile].self, from: data) ?? []
    }

    static func encodeList(_ list: [OutputProfile]) -> Data? {
        try? JSONEncoder().encode(list)
    }

    static func decodeActiveMap(from data: Data?) -> [String: UUID] {
        guard let data else { return [:] }
        return QuantapJSON.decode([String: UUID].self, from: data) ?? [:]
    }

    static func encodeActiveMap(_ map: [String: UUID]) -> Data? {
        try? JSONEncoder().encode(map)
    }
}
