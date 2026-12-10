import AudioToolbox
import CoreAudio
import Foundation

struct DACIntegerLayout: Equatable, Sendable {
    var planar: Bool
    var containerBytes: Int
    var bits: Int
    var payloadBits: Int = 0
    var alignedHigh: Bool
    var channels: Int

    var bytesPerFrame: Int {
        planar ? containerBytes : containerBytes * max(channels, 1)
    }

    var clientLabel: String {
        let planarTag = planar ? " planar" : ""
        let payload = payloadBits >= 16 ? payloadBits : bits
        if bits >= 32 {
            if payload >= 32 { return "int32\(planarTag)" }
            return (payload <= 16 ? "16-in-int32" : "24-in-int32") + planarTag
        }
        if bits == 16 { return "int16\(planarTag)" }
        if bits == 24 { return "int24\(planarTag)" }
        if containerBytes == 3 { return "int24\(planarTag)" }
        return "int\(bits)\(planarTag)"
    }
}

typealias DACHALClientKind = QuantapDACHALClientKind
typealias HPTPDFDither = QuantapHPTPDFDither

extension QuantapDACHALClientKind: Equatable {
    public static func == (lhs: Self, rhs: Self) -> Bool {
        guard lhs.kindCode == rhs.kindCode else { return false }
        guard lhs.kindCode == quantapDACHALClientInteger else { return true }
        return lhs.layout.planar == rhs.layout.planar
            && lhs.layout.containerBytes == rhs.layout.containerBytes
            && lhs.layout.bits == rhs.layout.bits
            && lhs.layout.payloadBits == rhs.layout.payloadBits
            && lhs.layout.alignedHigh == rhs.layout.alignedHigh
            && lhs.layout.channels == rhs.layout.channels
    }

    static let idle = makeKind(Int32(quantapDACHALClientIdle))
    static let float32 = makeKind(Int32(quantapDACHALClientFloat32))
    static let float32Declined = makeKind(Int32(quantapDACHALClientFloat32Declined))

    private static func makeKind(_ code: Int32) -> QuantapDACHALClientKind {
        var kind = QuantapDACHALClientKind()
        kind.kindCode = code
        return kind
    }

    var isIdle: Bool {
        kindCode == Int32(quantapDACHALClientIdle)
    }

    var isFloat32Declined: Bool {
        kindCode == Int32(quantapDACHALClientFloat32Declined)
    }

    var isInteger: Bool {
        kindCode == Int32(quantapDACHALClientInteger)
    }

    static func integer(_ layout: DACIntegerLayout) -> QuantapDACHALClientKind {
        var kind = QuantapDACHALClientKind()
        kind.kindCode = Int32(quantapDACHALClientInteger)
        kind.layout.planar = layout.planar ? 1 : 0
        kind.layout.containerBytes = Int32(layout.containerBytes)
        kind.layout.bits = Int32(layout.bits)
        kind.layout.payloadBits = Int32(layout.payloadBits)
        kind.layout.alignedHigh = layout.alignedHigh ? 1 : 0
        kind.layout.channels = Int32(layout.channels)
        return kind
    }

    var integerLayout: DACIntegerLayout? {
        guard isInteger else { return nil }
        return DACIntegerLayout(
            planar: layout.planar != 0,
            containerBytes: Int(layout.containerBytes),
            bits: Int(layout.bits),
            payloadBits: Int(layout.payloadBits),
            alignedHigh: layout.alignedHigh != 0,
            channels: Int(layout.channels)
        )
    }

    var shortLabel: String {
        if isInteger, let layout = integerLayout { return layout.clientLabel }
        if isIdle { return "—" }
        if isFloat32Declined { return "float32 · integer declined" }
        return "float32"
    }
}

extension QuantapHPTPDFDither: Equatable {
    public static func == (lhs: Self, rhs: Self) -> Bool {
        lhs.state == rhs.state && lhs.prevL == rhs.prevL && lhs.prevR == rhs.prevR
    }

    init(seed: UInt32 = 0x5EED_A11D) {
        self.init()
        state = seed
        prevL = 0
        prevR = 0
    }

    mutating func withLiveDitherState<R>(
        _ body: (
            UnsafeMutablePointer<UInt32>,
            UnsafeMutablePointer<Double>,
            UnsafeMutablePointer<Double>
        ) throws -> R
    ) rethrows -> R {
        try withUnsafeMutablePointer(to: &state) { s in
            try withUnsafeMutablePointer(to: &prevL) { l in
                try withUnsafeMutablePointer(to: &prevR) { r in
                    try body(s, l, r)
                }
            }
        }
    }

    mutating func gridWord(_ x: Double, block: Int32, pipeBytes: Int32, channel: Int32) -> Int32 {
        quantap_grid_word(x, block, pipeBytes, &state, &prevL, &prevR, channel)
    }

    mutating func fillIntegerSlice(
        abl: UnsafeMutablePointer<AudioBufferList>,
        packed: UnsafePointer<UInt8>,
        frames: Int32,
        gotFrames: Int32,
        pipeBytesPerSample: Int32,
        containerBytes: Int32,
        bits: Int32,
        alignedHigh: Int32,
        gain: Float,
        gainEnd: Float
    ) -> QuantapDACFillPeaks {
        quantap_dac_fill_integer(
            abl, packed, frames, gotFrames, pipeBytesPerSample,
            containerBytes, bits, alignedHigh, gain, gainEnd,
            &state, &prevL, &prevR
        )
    }
}

enum DACIOPhaseMachine: Equatable, Sendable {
    enum Downstream: Equatable, Sendable, CaseIterable {
        case absent
        case present
    }

    enum ClockDecision: Equatable, Sendable, CaseIterable {
        case skipReadyMatched
        case skipSettlingSame
        case skipMixPendingFinal
        case program
    }

    static func ratesMatch(_ a: Double, _ b: Double) -> Bool {
        quantap_dacio_rates_match(a, b) != 0
    }

    static func alreadySettled(
        phase: DACIOPhase,
        targetHz: Double,
        wantHz: Double,
        downstream: Downstream
    ) -> Bool {
        quantap_dacio_already_settled(targetHz, wantHz, policyCode(downstream)) != 0
    }

    static func shouldParkSilentKeepAUHAL(
        phase: DACIOPhase,
        targetHz: Double,
        downstream: Downstream,
        hasUnit: Bool
    ) -> Bool {
        quantap_dacio_should_park_silent_keep_auhal(policyCode(phase), targetHz, policyCode(downstream), hasUnit ? 1 : 0) != 0
    }

    static func shouldSkipMixPendingFinal(
        wantHz: Double,
        mixHz: Double,
        finalHz: Double,
        downstream: Downstream
    ) -> Bool {
        quantap_dacio_should_skip_mix_pending_final(wantHz, mixHz, finalHz) != 0
    }

    static func clockDecision(
        phase: DACIOPhase,
        targetHz: Double,
        wantHz: Double,
        alreadyMatched: Bool,
        downstream: Downstream = .present,
        mixHz: Double = 0,
        finalHz: Double = 0
    ) -> ClockDecision {
        policyFromCode(
            quantap_dacio_clock_decision(
                policyCode(phase),
                targetHz,
                wantHz,
                alreadyMatched ? 1 : 0,
                policyCode(downstream),
                mixHz,
                finalHz
            ),
            unknown: .skipReadyMatched
        )
    }

    static func mayRestartAUHAL(
        phase: DACIOPhase,
        targetHz: Double,
        wantHz: Double,
        clientRateMatched: Bool,
        clockMatched: Bool,
        downstream: Downstream = .present,
        mixHz: Double = 0,
        finalHz: Double = 0
    ) -> Bool {
        quantap_dacio_may_restart_auhal(
            policyCode(phase),
            targetHz,
            wantHz,
            clientRateMatched ? 1 : 0,
            clockMatched ? 1 : 0,
            policyCode(downstream),
            mixHz,
            finalHz
        ) != 0
    }

    static func afterMuteStop() -> DACIOPhase {
        policyFromCode(quantap_dacio_after_mute_stop(), unknown: .reopening)
    }

    static func afterClockProgramBegan(wantHz: Double) -> (phase: DACIOPhase, targetHz: Double) {
        var phaseCode: Int32 = 0
        var target = 0.0
        quantap_dacio_after_clock_program_began(wantHz, &phaseCode, &target)
        return (policyFromCode(phaseCode, unknown: .settling), target)
    }

    static func afterSettled(at rateHz: Double) -> (phase: DACIOPhase, targetHz: Double) {
        var phaseCode: Int32 = 0
        var target = 0.0
        quantap_dacio_after_settled(rateHz, &phaseCode, &target)
        return (policyFromCode(phaseCode, unknown: .ready), target)
    }

    static func afterPhysicalSettle(
        wantHz: Double,
        physicalHz: Double?
    ) -> (phase: DACIOPhase, targetHz: Double) {
        var phaseCode: Int32 = 0
        var target = 0.0
        if let physicalHz {
            quantap_dacio_after_physical_settle(wantHz, physicalHz, 1, &phaseCode, &target)
        } else {
            quantap_dacio_after_physical_settle(wantHz, 0, 0, &phaseCode, &target)
        }
        return (policyFromCode(phaseCode, unknown: .settling), target)
    }

    static func afterDownstreamLost() -> (phase: DACIOPhase, targetHz: Double) {
        var phaseCode: Int32 = 0
        var target = 0.0
        quantap_dacio_after_downstream_lost(&phaseCode, &target)
        return (policyFromCode(phaseCode, unknown: .ready), target)
    }

    static func shouldMuteFadeOnPipeAdopt(
        rateOwned: Bool,
        digitallySilent: Bool
    ) -> Bool {
        quantap_dacio_should_mute_fade_on_pipe_adopt(rateOwned ? 1 : 0, digitallySilent ? 1 : 0) != 0
    }

    static func shouldFadeOutBeforeSilentHold(
        egressAccepting: Bool,
        gain: Float
    ) -> Bool {
        quantap_dacio_should_fade_out_before_silent_hold(egressAccepting ? 1 : 0, gain) != 0
    }

    static func mayProgramEgress(
        phase: DACIOPhase,
        targetHz: Double,
        wantHz: Double,
        clockMatched: Bool,
        clientRateMatched: Bool,
        downstream: Downstream = .present,
        mixHz: Double = 0,
        finalHz: Double = 0
    ) -> Bool {
        quantap_dacio_may_program_egress(
            policyCode(phase),
            targetHz,
            wantHz,
            clockMatched ? 1 : 0,
            clientRateMatched ? 1 : 0,
            policyCode(downstream),
            mixHz,
            finalHz
        ) != 0
    }
}
