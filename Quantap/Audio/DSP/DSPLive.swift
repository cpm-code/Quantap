import Foundation

enum DSPLive {
    static let blockFrames = Int(quantapDSPSourceBlockFrames)
    static let quantizerSeed: UInt32 = 0x1234_5678
    static let fallbackRate = StreamFormat.cdRate
    static let defaultMultiplier = 4
    static var allowedMultipliers: [Int] {
        DSPMultiplierMode.upsamplingCases.map { Int($0.rawValue) }
    }

    static func budgetTapRate(_ tapHz: Double) -> Double {
        quantap_live_pipeline_budget_tap_rate(tapHz)
    }

    static func blockBudgetNs(tapRate: Double, blockFrames: Int = blockFrames) -> Double {
        quantap_live_pipeline_block_budget_ns(tapRate, Int32(blockFrames))
    }

    static func adoptTapRateSkip(current: Double, proposed: Double) -> Bool {
        quantap_live_pipeline_adopt_tap_rate_skip(current, proposed) != 0
    }

    static func packHoldBits(_ outputBits: Int) -> Int {
        Int(quantap_live_pipeline_pack_hold_bits(Int32(outputBits)))
    }
}

typealias DSPMultiplierMode = QuantapDSPMultiplierMode

extension QuantapDSPMultiplierMode: CaseIterable, Equatable, Hashable, Codable, Identifiable {
    public static var allCases: [QuantapDSPMultiplierMode] {
        [.auto, .times1, .times2, .times4, .times8, .times16]
    }

    public var id: Int {
        Int(rawValue)
    }

    static var upsamplingCases: [DSPMultiplierMode] {
        [.times2, .times4, .times8, .times16]
    }

    static var manualCases: [DSPMultiplierMode] {
        [.times1, .times2, .times4, .times8, .times16]
    }

    static var manualFactors: [Int] {
        manualCases.map { Int($0.rawValue) }
    }

    var factor: Int? {
        self == .auto ? nil : Int(rawValue)
    }

    var isAuto: Bool {
        self == .auto
    }

    var designMultiplier: Int {
        factor ?? DSPLive.defaultMultiplier
    }

    var pickerLabel: String {
        QuantapCString.fill(32) { quantap_dsp_multiplier_mode_picker_label(Int32(rawValue), $0, $1) }
    }

    var storedInt: Int {
        Int(rawValue)
    }

    var menuTag: String {
        String(Int(rawValue))
    }

    static func clamped(_ raw: Int) -> DSPMultiplierMode {
        knownCase(raw) ?? .auto
    }

    static func clamped(_ mode: DSPMultiplierMode) -> DSPMultiplierMode {
        knownCase(Int(mode.rawValue)) ?? .auto
    }

    func resolved(onGrid legal: [Int]) -> Int {
        let raw = legal.map { pipeInt($0) }
        return raw.withUnsafeBufferPointer { buf in
            Int(quantap_multiplier_resolved(
                Int32(factor ?? 0),
                buf.baseAddress,
                Int32(buf.count),
                Int32(DSPEnableGate.minLiveMultiplier)
            ))
        }
    }

    public init(from decoder: Decoder) throws {
        let container = try decoder.singleValueContainer()
        let raw = try container.decode(Int.self)
        self = Self.clamped(raw)
    }

    public func encode(to encoder: Encoder) throws {
        var container = encoder.singleValueContainer()
        try container.encode(Int(rawValue))
    }
}

typealias DSPMultiplierPickerRow = QuantapDSPMultiplierPickerRow

extension QuantapDSPMultiplierPickerRow: Hashable, Identifiable {
    public static func == (lhs: QuantapDSPMultiplierPickerRow, rhs: QuantapDSPMultiplierPickerRow) -> Bool {
        lhs.modeCode == rhs.modeCode && lhs.landsOnCode == rhs.landsOnCode
    }

    public func hash(into hasher: inout Hasher) {
        hasher.combine(modeCode)
        hasher.combine(landsOnCode)
    }

    var mode: DSPMultiplierMode {
        DSPMultiplierMode.clamped(Int(modeCode))
    }

    var landsOn: Int? {
        landsOnCode < 0 ? nil : Int(landsOnCode)
    }

    public var id: Int {
        Int(modeCode)
    }

    var isLegal: Bool {
        landsOn == nil
    }

    var label: String {
        QuantapCString.fill(48) { quantap_dsp_multiplier_picker_row_label(modeCode, landsOnCode, $0, $1) }
    }

    static func rows(
        current: DSPMultiplierMode,
        allowed: [DSPMultiplierMode],
        resolved: Int
    ) -> [DSPMultiplierPickerRow] {
        let raw = allowed.map { Int32($0.rawValue) }
        var out = [QuantapDSPMultiplierPickerRow](
            repeating: QuantapDSPMultiplierPickerRow(modeCode: 0, landsOnCode: -1),
            count: max(raw.count + 1, 1)
        )
        let n = raw.withUnsafeBufferPointer { buf in
            out.withUnsafeMutableBufferPointer { dst in
                Int(quantap_dsp_multiplier_picker_rows(
                    Int32(current.rawValue),
                    buf.baseAddress,
                    Int32(buf.count),
                    Int32(resolved),
                    dst.baseAddress,
                    Int32(dst.count)
                ))
            }
        }
        return Array(out.prefix(n))
    }
}

typealias DSPRemoteRendererMenuSelection = QuantapDSPRemoteRendererMenu

extension QuantapDSPRemoteRendererMenu: Equatable, Hashable {
    public static func == (lhs: QuantapDSPRemoteRendererMenu, rhs: QuantapDSPRemoteRendererMenu) -> Bool {
        lhs.isOff == rhs.isOff && lhs.modeCode == rhs.modeCode
    }

    public func hash(into hasher: inout Hasher) {
        hasher.combine(isOff)
        hasher.combine(modeCode)
    }

    static let off = QuantapDSPRemoteRendererMenu(isOff: 1, modeCode: 0)

    static func mode(_ mode: DSPMultiplierMode) -> QuantapDSPRemoteRendererMenu {
        QuantapDSPRemoteRendererMenu(isOff: 0, modeCode: Int32(mode.rawValue))
    }

    var tag: String {
        QuantapCString.fill(16) { quantap_dsp_remote_renderer_menu_tag(isOff, modeCode, $0, $1) }
    }

    static func parse(_ tag: String) -> DSPRemoteRendererMenuSelection? {
        var out = QuantapDSPRemoteRendererMenu()
        guard quantap_dsp_remote_renderer_menu_parse(tag, &out) != 0 else { return nil }
        return out
    }
}

enum DSPLoopAttach {
    enum Wait: Equatable, Hashable, Sendable, CaseIterable {
        case live
        case abandoned
        case timeout

        static func fromDoor(_ code: Int32) -> Wait? {
            switch code {
            case Int32(quantapLoopAttachLive): .live
            case Int32(quantapLoopAttachAbandoned): .abandoned
            case Int32(quantapLoopAttachTimeout): .timeout
            default: nil
            }
        }
    }

    static var designJoinSeconds: TimeInterval {
        quantap_dsp_loop_attach_design_join_seconds()
    }

    static var designJoinPollNs: UInt64 {
        quantap_dsp_loop_attach_design_join_poll_ns()
    }

    static var joinRetainsPipelineUntilAfterRunJoin: Bool {
        quantap_dsp_loop_attach_join_retains_pipeline() != 0
    }

    static func waitPoll(
        kernelsMatch: Bool,
        threadActive: Bool,
        designInFlight: Bool
    ) -> Wait? {
        Wait.fromDoor(quantap_dsp_loop_attach_wait_poll(kernelsMatch ? 1 : 0, threadActive ? 1 : 0, designInFlight ? 1 : 0))
    }

    static func waitAtDeadline() -> Wait {
        Wait.fromDoor(quantap_dsp_loop_attach_wait_deadline()) ?? .timeout
    }

    static func mayReuse(threadActive: Bool, designInFlight: Bool) -> Bool {
        quantap_dsp_loop_attach_may_reuse(threadActive ? 1 : 0, designInFlight ? 1 : 0) != 0
    }

    static func liveSatisfies(threadActive: Bool, kernelsMatch: Bool) -> Bool {
        quantap_dsp_loop_attach_live_satisfies(threadActive ? 1 : 0, kernelsMatch ? 1 : 0) != 0
    }

    static func mustBuildAfterWait(
        threadActive: Bool,
        dspEnabled: Bool,
        kernelsMatch: Bool = true
    ) -> Bool {
        quantap_dsp_loop_attach_must_build_after_wait(threadActive ? 1 : 0, dspEnabled ? 1 : 0, kernelsMatch ? 1 : 0) != 0
    }

    static func mustAdoptTapClock(
        dspEnabled: Bool,
        tapHz: Double,
        ringHz: Double,
        liveMultiplier: Int,
        wantMultiplier: Int
    ) -> Bool {
        quantap_dsp_loop_attach_must_adopt_tap_clock(dspEnabled ? 1 : 0, tapHz, ringHz, Int32(liveMultiplier), Int32(wantMultiplier)) != 0
    }
}

struct DSPSetupLive: Equatable, Sendable {
    var kernel: Bool
    var passband: Bool
    var prototype: Bool
    var phaseMath: Bool
    var split: Bool
    var convolves: [DSPConvolve]

    var showStructure: Bool {
        convolves.count > 1
    }

    var showFilter: Bool {
        passband || prototype
    }

    var showHybrid: Bool {
        split || showStructure
    }

    static func evaluate(
        enabled: Bool,
        phase: DSPPhase,
        convolve: DSPConvolve,
        multiplier: Int
    ) -> DSPSetupLive {
        guard enabled else {
            return DSPSetupLive(kernel: false, passband: false, prototype: false, phaseMath: false, split: false, convolves: [])
        }
        let conv = DSPCompatible.clampConvolve(convolve, phase: phase)
        return DSPSetupLive(
            kernel: DSPCompatible.kernelApplies(convolve: conv, phase: phase, multiplier: multiplier),
            passband: DSPCompatible.passbandApplies(phase: phase, convolve: conv, multiplier: multiplier),
            prototype: DSPCompatible.prototypeApplies(phase: phase, convolve: conv, multiplier: multiplier),
            phaseMath: DSPCompatible.phaseMathApplies(phase: phase, convolve: conv, multiplier: multiplier),
            split: DSPCompatible.splitApplies(phase: phase, convolve: conv, multiplier: multiplier),
            convolves: DSPCompatible.allowedConvolves(for: phase)
        )
    }
}

struct DSPAdvancedKnobs: Equatable, Codable, Hashable, Sendable {
    var prototype: DSPPrototype
    var phaseMath: DSPPhaseMath
    var hybridSplit: DSPHybridSplit
    var convolve: DSPConvolve

    static let `default` = DSPAdvancedKnobs(
        prototype: .default,
        phaseMath: .default,
        hybridSplit: .default,
        convolve: .default
    )
}

extension RawRepresentable where Self: CaseIterable, RawValue: FixedWidthInteger {
    /// Imported C enums accept arbitrary raw values in init(rawValue:), so match against allCases.
    static func knownCase(_ raw: Int) -> Self? {
        allCases.first { Int($0.rawValue) == raw }
    }
}
