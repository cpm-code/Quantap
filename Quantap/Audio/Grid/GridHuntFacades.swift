import Foundation

typealias GridHuntRate = QuantapGridHuntRate

extension QuantapGridHuntRate: CaseIterable, Equatable {
    public static var allCases: [QuantapGridHuntRate] {
        [.hz44100, .hz48000, .hz88200, .hz96000, .hz176400, .hz192000]
    }

    var hz: Double {
        quantap_grid_hunt_rate_hz(Int32(rawValue))
    }

    static func from(hz: Double) -> GridHuntRate? {
        let bit = quantap_grid_hunt_rate_mask_bit(hz)
        guard bit >= 0, let value = GridHuntRate(rawValue: QuantapGridHuntRate.RawValue(bit)) else {
            return nil
        }
        return value
    }

    static func from(raw: Int64) -> GridHuntRate? {
        let code = quantap_grid_hunt_rate_from_raw(raw)
        guard code >= 0 else { return nil }
        return GridHuntRate(rawValue: QuantapGridHuntRate.RawValue(code))
    }
}

typealias MixClockHuntGridVerdict = QuantapMixClockHuntGridVerdict

extension QuantapMixClockHuntGridVerdict: Codable, Equatable, CaseIterable {
    public static var allCases: [QuantapMixClockHuntGridVerdict] {
        [.unresolved, .perfect16, .perfect24, .modified, .silent, .dark]
    }

    init(cCode: Int32) {
        self = QuantapMixClockHuntGridVerdict(rawValue: QuantapMixClockHuntGridVerdict.RawValue(cCode))
            ?? .unresolved
    }

    var persistName: String {
        QuantapCString.fill(24) { quantap_mix_clock_hunt_grid_verdict_persist(Int32(rawValue), $0, $1) }
    }

    init?(rawValue: String) {
        let code = quantap_mix_clock_hunt_grid_verdict_parse(rawValue)
        guard code >= 0, let value = QuantapMixClockHuntGridVerdict(rawValue: QuantapMixClockHuntGridVerdict.RawValue(code))
        else { return nil }
        self = value
    }

    public init(from decoder: Decoder) throws {
        let raw = try decoder.singleValueContainer().decode(String.self)
        guard let value = Self(rawValue: raw) else {
            throw DecodingError.dataCorrupted(
                .init(codingPath: decoder.codingPath, debugDescription: "unknown MixClockHuntGridVerdict")
            )
        }
        self = value
    }

    public func encode(to encoder: Encoder) throws {
        var container = encoder.singleValueContainer()
        try container.encode(persistName)
    }
}

typealias MixClockLocalDACFact = QuantapMixClockLocalDACFact

extension QuantapMixClockLocalDACFact: Codable, Equatable, CaseIterable {
    public static var allCases: [QuantapMixClockLocalDACFact] {
        [.keep, .level, .restamp, .hold, .skip]
    }

    init(cCode: Int32) {
        self = QuantapMixClockLocalDACFact(rawValue: QuantapMixClockLocalDACFact.RawValue(cCode)) ?? .hold
    }

    init(_ action: MixSwitchPlaybackAction, skipped: Bool) {
        self.init(cCode: quantap_mix_clock_local_dac_fact(policyCode(action), skipped ? 1 : 0))
    }

    var persistName: String {
        QuantapCString.fill(16) { quantap_mix_clock_local_dac_fact_persist(Int32(rawValue), $0, $1) }
    }

    init?(rawValue: String) {
        let code = quantap_mix_clock_local_dac_fact_parse(rawValue)
        guard code >= 0, let value = QuantapMixClockLocalDACFact(rawValue: QuantapMixClockLocalDACFact.RawValue(code))
        else { return nil }
        self = value
    }

    public init(from decoder: Decoder) throws {
        let raw = try decoder.singleValueContainer().decode(String.self)
        guard let value = Self(rawValue: raw) else {
            throw DecodingError.dataCorrupted(
                .init(codingPath: decoder.codingPath, debugDescription: "unknown MixClockLocalDACFact")
            )
        }
        self = value
    }

    public func encode(to encoder: Encoder) throws {
        var container = encoder.singleValueContainer()
        try container.encode(persistName)
    }
}

typealias GridSessionEffect = QuantapGridSessionEffect

extension QuantapGridSessionEffect: Equatable, CaseIterable {
    public static var allCases: [QuantapGridSessionEffect] {
        [.park, .lock, .adoptSeed, .rehunt, .unmute, .hold, .wait, .keepLock, .repark]
    }
}

typealias GridSessionEvent = QuantapGridSessionEvent

extension QuantapGridSessionEvent: Equatable, CaseIterable {
    public static var allCases: [QuantapGridSessionEvent] {
        [
            .tapAlive, .mayPlay, .coldStep, .packLagRefuse, .handoffUnmute, .rehuntArmed,
            .provenSeedConflict, .pause, .unpause, .holdTimeout, .trackKeep, .trackRepark, .stop,
        ]
    }
}
