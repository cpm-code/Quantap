import Foundation
@testable import Quantap

extension GridMixHunt {
    static func shouldLogDecision(
        previous: QuantapGridHuntLogFingerprint?,
        current: QuantapGridHuntDecision,
        nowNs: UInt64,
        lastLogNs: UInt64
    ) -> Bool {
        var cur = current
        if var prev = previous {
            return quantap_grid_hunt_should_log_decision(&prev, &cur, nowNs, lastLogNs) != 0
        }
        return quantap_grid_hunt_should_log_decision(nil, &cur, nowNs, lastLogNs) != 0
    }

    /// Build a wait decision for probe-gate tests (apply=0 unless asked).
    static func probeDecision(
        action: Int32 = Int32(quantapGridHuntActionWait),
        state: Int32 = Int32(quantapGridHuntStateHunting),
        candidateHz: Double = StreamFormat.cdRate,
        cadenceHz: Double = StreamFormat.cdRate,
        lost: Bool = false,
        silent: Bool = false,
        confirm16: Int = 0,
        confirm24: Int = 0,
        modified24: Bool = false,
        absorb: Bool = true,
        mayPlay: Bool = false,
        shouldReject: Bool = false,
        packHz: Double = StreamFormat.cdRate,
        why: Int32 = Int32(quantapGridHuntWhyGridOff),
        musicIO: Bool = true,
        seenCadenceGap: Bool = false,
        apply: Bool = false,
        bits: Int = 0,
        nextHz: Double = 0
    ) -> QuantapGridHuntDecision {
        var d = QuantapGridHuntDecision()
        d.action = action
        d.state = state
        d.candidateHz = candidateHz
        d.nextHz = nextHz
        d.bits = Int32(bits)
        d.mayPlay = mayPlay ? 1 : 0
        d.shouldReject = shouldReject ? 1 : 0
        d.confirm16 = Int32(confirm16)
        d.confirm24 = Int32(confirm24)
        d.modified24 = modified24 ? 1 : 0
        d.musicIO = musicIO ? 1 : 0
        d.absorb = absorb ? 1 : 0
        d.silent = silent ? 1 : 0
        d.lost = lost ? 1 : 0
        d.cadenceHz = cadenceHz
        d.packHz = packHz
        d.why = why
        d.seenCadenceGap = seenCadenceGap ? 1 : 0
        d.parkToMs = -1
        d.apply = apply ? 1 : 0
        return d
    }

    /// Test replica of C++ vote fields for probe/log snapshots.
    /// Production apply never calls this — `on_window` is the live vote.
    static func tickSnap(
        _ hz: Double,
        measured: Double? = nil,
        lost: Bool = false,
        silent: Bool = false,
        c16: Int = 0,
        c24: Int = 0,
        mod24: Bool = false,
        absorb: Bool = true,
        alive: Int = 0,
        budget: Int = 0,
        action: GridMixHuntLogAction = .wait,
        packHz: Double = 0,
        parkToMs: Int? = nil,
        armSeq: UInt64 = 0,
        musicIO: Bool = true,
        slidingOn: Bool = false,
        offGrid: Bool = false
    ) -> GridMixHuntTickSnapshot {
        tickSnapshot(
            candidateHz: hz,
            cadence: TapCadenceSnapshot(measuredHz: measured ?? hz, lost: lost),
            silent: silent,
            confirm16: c16,
            confirm24: c24,
            modified24: mod24,
            absorb: absorb,
            aliveWindows: alive,
            stepWindowBudget: budget,
            action: action,
            packHz: packHz,
            parkToMs: parkToMs,
            armCadenceSeq: armSeq,
            musicIO: musicIO,
            slidingOn: slidingOn,
            offGrid: offGrid
        )
    }

    static func tickSnapshot(
        candidateHz: Double,
        cadence: TapCadenceSnapshot,
        silent: Bool,
        confirm16: Int,
        confirm24: Int,
        modified24: Bool,
        absorb: Bool,
        aliveWindows: Int,
        stepWindowBudget: Int,
        action: GridMixHuntLogAction,
        packHz: Double = 0,
        parkToMs: Int? = nil,
        armCadenceSeq: UInt64 = 0,
        musicIO: Bool = true,
        slidingOn: Bool = false,
        offGrid: Bool = false
    ) -> GridMixHuntTickSnapshot {
        let cand = StreamFormat.sanitizedRate(candidateHz)
        let pack = packHz >= StreamFormat.minRate ? StreamFormat.sanitizedRate(packHz) : 0
        let lockNeed = Int(quantap_grid_hunt_lock_confirm_needed(
            cand
        ))
        let gridPerfect16 = lockNeed > 0 && confirm16 >= lockNeed
        let gridPerfect24 = lockNeed > 0 && confirm24 >= lockNeed && !gridPerfect16
        let foldedDepth = gridPerfect16 ? 16 : (gridPerfect24 ? 24 : 0)
        let lock = mayPlay(
            candidateHz: cand,
            cadence: cadence,
            slidingOn: slidingOn,
            silent: silent,
            gridMayAbsorb: absorb,
            depthFoldedBits: foldedDepth
        )
        let reject = quantap_grid_hunt_should_reject_after_alive(
            cadence.measuredHz,
            cadence.lost ? 1 : 0,
            cand,
            silent ? 1 : 0,
            absorb ? 1 : 0
        ) != 0
        return GridMixHuntTickSnapshot(
            candidateHz: cand,
            cadenceHz: cadence.measuredHz,
            lost: cadence.lost,
            silent: silent,
            confirm16: confirm16,
            confirm24: confirm24,
            modified24: modified24,
            absorb: absorb,
            mayPlay: lock,
            shouldReject: reject,
            aliveWindows: aliveWindows,
            stepWindowBudget: stepWindowBudget,
            packHz: pack,
            parkToMs: parkToMs,
            armCadenceSeq: armCadenceSeq,
            why: lock
                ? nil
                : skipPlayReason(
                    cadence: cadence,
                    silent: silent,
                    candidateHz: cand,
                    gridMayAbsorb: absorb,
                    musicIO: musicIO,
                    offGrid: offGrid
                ),
            action: action
        )
    }

    /// Park-to elapsed — always nil/-1; live windows decide the park.
    static func parkToMs(candidateStartNs _: UInt64, nowNs _: UInt64) -> Int? {
        let ms = quantap_grid_hunt_park_to_ms()
        return ms < 0 ? nil : Int(ms)
    }
}
