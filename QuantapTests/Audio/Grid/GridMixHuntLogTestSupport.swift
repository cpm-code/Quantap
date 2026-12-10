import Foundation
@testable import Quantap

enum GridMixHuntLogAction: String, Equatable, Sendable, CaseIterable {
    case wait
    case play
    case step
    case held
    case none
}

struct GridMixHuntTickSnapshot: Equatable, Sendable {
    var candidateHz: Double
    var cadenceHz: Double
    var lost: Bool
    var silent: Bool
    var confirm16: Int
    var confirm24: Int
    var modified24: Bool
    var absorb: Bool
    var mayPlay: Bool
    var shouldReject: Bool
    var aliveWindows: Int
    var stepWindowBudget: Int
    var packHz: Double
    /// ms from candidate Set/arm → this tick. `nil` when stamp missing.
    var parkToMs: Int?
    var armCadenceSeq: UInt64
    var why: GridMixHuntSkipReason?
    var action: GridMixHuntLogAction
}

/// Mix-clock / tap-probe hunt lines. Session must not format ticks by hand.
enum GridMixHuntLog {
    static func hz(_ value: Double) -> String {
        String(format: "%.0f", StreamFormat.sanitizedRate(value))
    }

    /// Pack Hz is 0 when the pipe is unset — do not sanitize to 44.1.
    static func packLabel(_ value: Double) -> String {
        if value < StreamFormat.minRate { return "0" }
        return hz(value)
    }

    static func flag(_ value: Bool) -> String {
        value ? "1" : "0"
    }

    static func ageMs(_ seconds: TimeInterval) -> Int {
        Int((max(0, seconds) * 1_000).rounded())
    }

    static func parkToLabel(_ ms: Int?) -> String {
        guard let ms, ms >= 0 else { return "none" }
        return "\(ms)ms"
    }

    static func tickLine(_ snap: GridMixHuntTickSnapshot) -> String {
        let why = snap.why?.rawValue ?? "none"
        return [
            "grid-hunt tick",
            "cand=\(hz(snap.candidateHz))",
            "cad=\(hz(snap.cadenceHz))",
            "lost=\(flag(snap.lost))",
            "silent=\(flag(snap.silent))",
            "c16=\(snap.confirm16)",
            "c24=\(snap.confirm24)",
            "mod=\(flag(snap.modified24))",
            "absorb=\(flag(snap.absorb))",
            "pack=\(packLabel(snap.packHz))",
            "mayPlay=\(flag(snap.mayPlay))",
            "reject=\(flag(snap.shouldReject))",
            "alive=\(snap.aliveWindows)/\(snap.stepWindowBudget)",
            "parkTo=\(parkToLabel(snap.parkToMs))",
            "why=\(why)",
            "action=\(snap.action.rawValue)",
        ].joined(separator: " ")
    }

    static func skipPlayLine(_ snap: GridMixHuntTickSnapshot) -> String? {
        guard let reason = snap.why, !snap.mayPlay else { return nil }
        return [
            "grid-hunt skip-play",
            "\(hz(snap.candidateHz)) Hz",
            "reason=\(reason.rawValue)",
            "cad=\(hz(snap.cadenceHz))",
            "lost=\(flag(snap.lost))",
            "silent=\(flag(snap.silent))",
            "c16=\(snap.confirm16)",
            "c24=\(snap.confirm24)",
            "mod=\(flag(snap.modified24))",
            "absorb=\(flag(snap.absorb))",
            "pack=\(packLabel(snap.packHz))",
            "parkTo=\(parkToLabel(snap.parkToMs))",
        ].joined(separator: " ")
    }

    static func rejectLine(_ snap: GridMixHuntTickSnapshot) -> String {
        let why = snap.why?.rawValue ?? "off"
        return [
            "grid-hunt reject",
            "\(hz(snap.candidateHz)) Hz",
            "why=\(why)",
            "cad=\(hz(snap.cadenceHz))",
            "lost=\(flag(snap.lost))",
            "silent=\(flag(snap.silent))",
            "mod=\(flag(snap.modified24))",
            "absorb=\(flag(snap.absorb))",
            "parkTo=\(parkToLabel(snap.parkToMs))",
        ].joined(separator: " ")
    }

    static func playLine(hz value: Double, bits: Int, snap: GridMixHuntTickSnapshot) -> String {
        [
            "grid-hunt play",
            "\(hz(value)) Hz",
            "\(bits)-bit",
            "c16=\(snap.confirm16)",
            "c24=\(snap.confirm24)",
            "parkTo=\(parkToLabel(snap.parkToMs))",
            "alive=\(snap.aliveWindows)/\(snap.stepWindowBudget)",
        ].joined(separator: " ")
    }

    static func stepLine(to hzValue: Double, snap: GridMixHuntTickSnapshot) -> String {
        [
            "grid-hunt step",
            "\(hz(hzValue)) Hz",
            "why=\(snap.why?.rawValue ?? "off")",
            "cand=\(hz(snap.candidateHz))",
            "cad=\(hz(snap.cadenceHz))",
            "parkTo=\(parkToLabel(snap.parkToMs))",
            "alive=\(snap.aliveWindows)/\(snap.stepWindowBudget)",
        ].joined(separator: " ")
    }

    /// Dedicated park→lock / park→step probe (alive counter is diagnostic only).
    static func parkToLine(_ snap: GridMixHuntTickSnapshot) -> String? {
        switch snap.action {
        case .play:
            [
                "grid-hunt park-to",
                "\(hz(snap.candidateHz)) Hz",
                "outcome=play",
                "elapsed=\(parkToLabel(snap.parkToMs))",
                "alive=\(snap.aliveWindows)/\(snap.stepWindowBudget)",
                "armSeq=\(snap.armCadenceSeq)",
            ].joined(separator: " ")
        case .step:
            [
                "grid-hunt park-to",
                "\(hz(snap.candidateHz)) Hz",
                "outcome=step",
                "why=\(snap.why?.rawValue ?? "off")",
                "elapsed=\(parkToLabel(snap.parkToMs))",
                "alive=\(snap.aliveWindows)/\(snap.stepWindowBudget)",
                "armSeq=\(snap.armCadenceSeq)",
            ].joined(separator: " ")
        case .wait, .held, .none:
            nil
        }
    }

    static func keyKindLabel(_ kind: Int32) -> String {
        var buf = [CChar](repeating: 0, count: 8)
        _ = quantap_track_rate_key_kind_label(kind, &buf, Int32(buf.count))
        return QuantapCString.decode(buf)
    }

    static func identitySwitchLine(
        huntState: GridMixHuntState,
        from: Int32,
        to: Int32,
        notify: TrackRateRace.NotifyAction
    ) -> String? {
        let pair = "\(keyKindLabel(from))→\(keyKindLabel(to))"
        switch notify {
        case .ignore:
            return nil
        case .adopt:
            guard from != to else { return nil }
            return "track-rate identity adopt \(huntState) \(pair)"
        case .adoptNewTrackIdle:
            return "track-rate identity switch idle \(pair) idle"
        case .switchTrackKeepLock:
            return "track-rate identity switch \(huntState) \(pair) keep"
        case .switchTrackRepark:
            return "track-rate identity switch \(huntState) \(pair) repark"
        }
    }
}

// User-configurable mix-hunt park / start order.
// The Step leave-lock queue is canonical Hz (up → wrap, or from-top down); the Music-rate catalog and TrackRateLookup enum order stay fixed.
// Applied via `quantap_grid_hunt_set_order`; no mix HAL writes.
