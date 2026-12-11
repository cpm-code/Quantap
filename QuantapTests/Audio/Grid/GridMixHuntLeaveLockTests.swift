@testable import Quantap
import Testing

private let leaveLockRows: [LeaveLockRateRow] = [
    LeaveLockRateRow(
        lockHz: StreamFormat.cdRate, nextHz: StreamFormat.dvdRate,
        proveStartNs: 44_100_960_000, staleStartNs: 44_100_960_002,
        stuckMessage: "must not Held with Mix stuck at 44.1 while 96k plays"
    ),
    LeaveLockRateRow(
        lockHz: StreamFormat.dvdRate, nextHz: 88_200,
        proveStartNs: 48_000_096_000, staleStartNs: 48_000_096_002,
        stuckMessage: "must not Held with Mix stuck at 48"
    ),
    LeaveLockRateRow(
        lockHz: 88_200, nextHz: 96_000,
        proveStartNs: 88_200_096_000, staleStartNs: 88_200_096_002,
        stuckMessage: "must not Held with Mix stuck at 88.2"
    ),
    LeaveLockRateRow(
        lockHz: 96_000, nextHz: 176_400,
        proveStartNs: 96_000_176_400_000, staleStartNs: 96_000_176_400_002,
        stuckMessage: "must not Held with Mix stuck at 96"
    ),
    LeaveLockRateRow(
        lockHz: 176_400, nextHz: 192_000,
        proveStartNs: 176_400_192_000, staleStartNs: 176_400_192_002,
        stuckMessage: "must not Held with Mix stuck at 176.4"
    ),
]

extension GridMixHuntTests {
    @Test func leaveLockAfterProveAt44100StepsToward96() {
        assertLeaveLockAfterProve(leaveLockRows[0])
    }

    @Test func leaveLockAt44100StaleFullMaskRefreshesToward96() {
        assertLeaveLockStaleMask(leaveLockRows[0])
    }

    @Test func leaveLockAfterProveAt48000StepsToward88200() {
        assertLeaveLockAfterProve(leaveLockRows[1])
    }

    @Test func leaveLockAt48000StaleFullMaskRefreshesToward88200() {
        assertLeaveLockStaleMask(leaveLockRows[1])
    }

    @Test func leaveLockAfterProveAt88200StepsToward96000() {
        assertLeaveLockAfterProve(leaveLockRows[2])
    }

    @Test func leaveLockAt88200StaleFullMaskRefreshesToward96000() {
        assertLeaveLockStaleMask(leaveLockRows[2])
    }

    @Test func leaveLockAfterProveAt96000StepsToward176400() {
        assertLeaveLockAfterProve(leaveLockRows[3])
    }

    @Test func leaveLockAt96000StaleFullMaskRefreshesToward176400() {
        assertLeaveLockStaleMask(leaveLockRows[3])
    }

    @Test func leaveLockAfterProveAt176400StepsToward192000() {
        assertLeaveLockAfterProve(leaveLockRows[4])
    }

    @Test func leaveLockAt176400StaleFullMaskRefreshesToward192000() {
        assertLeaveLockStaleMask(leaveLockRows[4])
    }

    func assertLeaveLockAfterProve(_ row: LeaveLockRateRow, sourceLocation: SourceLocation = #_sourceLocation) {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let decision = driveLeaveLockStepAfterProve(hunt: hunt, row: row, armWithFullMask: true)
        #expect(decision.action == Int32(quantapGridHuntActionStep), "locked Off after prove at \(row.lockHz) must leave-lock Step (not Held)", sourceLocation: sourceLocation)
        #expect(decision.apply == 1, sourceLocation: sourceLocation)
        #expect(abs((decision.nextHz) - (row.nextHz)) <= 0.5, sourceLocation: sourceLocation)
        #expect(decision.action != Int32(quantapGridHuntActionHeld), "\(row.stuckMessage)", sourceLocation: sourceLocation)
    }

    func assertLeaveLockStaleMask(_ row: LeaveLockRateRow, sourceLocation: SourceLocation = #_sourceLocation) {
        #expect(GridMixHunt.nextCandidate(after: row.lockHz, tried: GridSession.huntRates) == nil, "full denylist at \(row.lockHz) exhausts without refresh", sourceLocation: sourceLocation)
        #expect(abs((GridMixHunt.nextCandidate(after: row.lockHz, tried: [row.lockHz]) ?? -1) - (row.nextHz)) <= 0.5, sourceLocation: sourceLocation)
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let staleRow = LeaveLockRateRow(
            lockHz: row.lockHz,
            nextHz: row.nextHz,
            proveStartNs: row.staleStartNs,
            staleStartNs: row.staleStartNs,
            stuckMessage: row.stuckMessage
        )
        let decision = driveLeaveLockStepAfterProve(hunt: hunt, row: staleRow, armWithFullMask: false)
        #expect(decision.action == Int32(quantapGridHuntActionStep), "locked Off@\(row.lockHz) with stale full mask must refresh and Step (not Held)", sourceLocation: sourceLocation)
        #expect(abs((decision.nextHz) - (row.nextHz)) <= 0.5, sourceLocation: sourceLocation)
        quantap_grid_hunt_set_held(hunt)
        #expect(quantap_grid_hunt_tried_mask(hunt) == 0, "Held must clear triedMask so resume is not immediately exhausted", sourceLocation: sourceLocation)
    }

    /// take_apply then Swift defer must not drop leave-lock: requeue restores pending.
    @Test func leaveLockStepRequeueSurvivesMixInFlightDefer() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let row = LeaveLockRateRow(
            lockHz: StreamFormat.dvdRate, nextHz: 88_200,
            proveStartNs: 48_000_088_200, staleStartNs: 0,
            stuckMessage: ""
        )
        let decision = driveLeaveLockStepAfterProve(hunt: hunt, row: row, armWithFullMask: false)
        #expect(decision.action == Int32(quantapGridHuntActionStep))
        #expect(decision.apply == 1)
        #expect(quantap_grid_hunt_apply_pending(hunt) == 1)
        let taken = quantap_grid_hunt_take_apply(hunt)
        #expect(taken.apply == 1)
        #expect(quantap_grid_hunt_apply_pending(hunt) == 0, "take clears pending")
        quantap_grid_hunt_requeue_apply(hunt, taken)
        #expect(quantap_grid_hunt_apply_pending(hunt) == 1, "requeue restores pending")
        let again = quantap_grid_hunt_take_apply(hunt)
        #expect(again.apply == 1)
        #expect(again.action == Int32(quantapGridHuntActionStep))
        #expect(abs((again.nextHz) - (taken.nextHz)) <= 0.5)
    }

    @Test func fieldMoneyWalkKeepsSteppingUntilPlayAt192() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let trueRate = 192_000.0
        let startNs: UInt64 = 900_000_000_000
        var cand = StreamFormat.cdRate
        var tried: UInt32 = 0
        var seq: UInt64 = 1
        var ns = startNs
        var visited: [Double] = []
        for hop in 0..<8 {
            visited.append(cand)
            fx.arm(candidateHz: cand, triedMask: tried, startNs: ns, candidateBits: 24)
            seq = quantapArmHuntSettled(hunt, candidateHz: cand, startNs: ns, startSeq: seq)
            #expect(quantap_grid_hunt_cadence_ready(hunt) == 1, "Cadence must open at \(cand) before prove (hop \(hop))")

            if abs(cand - trueRate) < 1 {
                var sensors = QuantapGridHuntSensors.fixture(measuredHz: trueRate, packHz: trueRate, tapHz: trueRate, musicIO: 1, absorb: 1, slidingOn: 1, confirm24: 1, packBits: 24, candidateBits: 24, depthFoldedBits: 24, ioprocBudget: 32, ioprocFrames: Int32(quantapGridHuntCadenceWindowSamples), ioprocFirstOff: -1)
                quantapFillCleanLock(&sensors, hz: trueRate)
                seq += 1
                sensors.cadenceSeq = seq
                sensors.nowNs = ns + 50_000_000
                let play = quantap_grid_hunt_on_window(hunt, sensors)
                #expect(play.action == Int32(quantapGridHuntActionPlay), "BP @192 must Play — got action=\(play.action) why=\(play.why)")
                #expect(play.apply == 1)
                #expect(play.mayPlay == 1)
                #expect(visited.contains(where: { abs($0 - StreamFormat.cdRate) < 1 }))
                #expect(visited.count > 1, "must have Stepped off 44.1 before Play @192 (visited \(visited))")
                return
            }

            let stepNeed = Int(quantap_grid_ioproc_count(cand, Int32(quantapIOProcDialHuntWait)))
            var sensors = QuantapGridHuntSensors()
            sensors.measuredHz = cand
            sensors.modified24 = 1
            sensors.messyRate = 0.28
            sensors.meanBest = 0.25
            sensors.musicIO = 1
            sensors.absorb = 1
            sensors.packHz = cand
            sensors.packBits = 24
            sensors.candidateBits = 24
            sensors.tapHz = cand
            sensors.slidingOff = 1
            quantapFillOffPin(&sensors)
            sensors.nowNs = ns
            var d = QuantapGridHuntDecision()
            for n in 1..<stepNeed {
                seq += 1
                sensors.cadenceSeq = seq
                sensors.nowNs = ns + UInt64(n) * 40_000_000
                d = quantap_grid_hunt_on_window(hunt, sensors)
                #expect(d.action == Int32(quantapGridHuntActionWait), "\(cand) prove Wait \(n)/\(stepNeed)")
                #expect(d.apply == 0)
                #expect(d.action != Int32(quantapGridHuntActionPlay))
            }
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = ns + UInt64(stepNeed) * 40_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            #expect(d.action == Int32(quantapGridHuntActionStep), "\(cand) full prove non-BP must Step")
            #expect(d.apply == 1)
            #expect(d.nextHz > 0)
            tried = quantap_grid_hunt_tried_mask(hunt)
            cand = d.nextHz
            ns += 1_000_000_000
        }
        Issue.record("exhausted hunt ladder without Play @192 — visited \(visited) last=\(cand)")
    }
}
