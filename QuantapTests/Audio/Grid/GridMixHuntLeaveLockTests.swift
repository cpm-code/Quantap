@testable import Quantap
import XCTest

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
    func testLeaveLockAfterProveAt44100StepsToward96() {
        assertLeaveLockAfterProve(leaveLockRows[0])
    }

    func testLeaveLockAt44100StaleFullMaskRefreshesToward96() {
        assertLeaveLockStaleMask(leaveLockRows[0])
    }

    func testLeaveLockAfterProveAt48000StepsToward88200() {
        assertLeaveLockAfterProve(leaveLockRows[1])
    }

    func testLeaveLockAt48000StaleFullMaskRefreshesToward88200() {
        assertLeaveLockStaleMask(leaveLockRows[1])
    }

    func testLeaveLockAfterProveAt88200StepsToward96000() {
        assertLeaveLockAfterProve(leaveLockRows[2])
    }

    func testLeaveLockAt88200StaleFullMaskRefreshesToward96000() {
        assertLeaveLockStaleMask(leaveLockRows[2])
    }

    func testLeaveLockAfterProveAt96000StepsToward176400() {
        assertLeaveLockAfterProve(leaveLockRows[3])
    }

    func testLeaveLockAt96000StaleFullMaskRefreshesToward176400() {
        assertLeaveLockStaleMask(leaveLockRows[3])
    }

    func testLeaveLockAfterProveAt176400StepsToward192000() {
        assertLeaveLockAfterProve(leaveLockRows[4])
    }

    func testLeaveLockAt176400StaleFullMaskRefreshesToward192000() {
        assertLeaveLockStaleMask(leaveLockRows[4])
    }

    func assertLeaveLockAfterProve(_ row: LeaveLockRateRow, file: StaticString = #filePath, line: UInt = #line) {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let decision = driveLeaveLockStepAfterProve(hunt: hunt, row: row, armWithFullMask: true)
        XCTAssertEqual(
            decision.action,
            Int32(quantapGridHuntActionStep),
            "locked Off after prove at \(row.lockHz) must leave-lock Step (not Held)",
            file: file,
            line: line
        )
        XCTAssertEqual(decision.apply, 1, file: file, line: line)
        XCTAssertEqual(decision.nextHz, row.nextHz, accuracy: 0.5, file: file, line: line)
        XCTAssertNotEqual(decision.action, Int32(quantapGridHuntActionHeld), row.stuckMessage, file: file, line: line)
    }

    func assertLeaveLockStaleMask(_ row: LeaveLockRateRow, file: StaticString = #filePath, line: UInt = #line) {
        XCTAssertNil(
            GridMixHunt.nextCandidate(after: row.lockHz, tried: GridSession.huntRates),
            "full denylist at \(row.lockHz) exhausts without refresh",
            file: file,
            line: line
        )
        XCTAssertEqual(
            GridMixHunt.nextCandidate(after: row.lockHz, tried: [row.lockHz]) ?? -1,
            row.nextHz,
            accuracy: 0.5,
            file: file,
            line: line
        )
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
        XCTAssertEqual(
            decision.action,
            Int32(quantapGridHuntActionStep),
            "locked Off@\(row.lockHz) with stale full mask must refresh and Step (not Held)",
            file: file,
            line: line
        )
        XCTAssertEqual(decision.nextHz, row.nextHz, accuracy: 0.5, file: file, line: line)
        quantap_grid_hunt_set_held(hunt)
        XCTAssertEqual(
            quantap_grid_hunt_tried_mask(hunt),
            0,
            "Held must clear triedMask so resume is not immediately exhausted",
            file: file,
            line: line
        )
    }

    /// take_apply then Swift defer must not drop leave-lock: requeue restores pending.
    func testLeaveLockStepRequeueSurvivesMixInFlightDefer() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let row = LeaveLockRateRow(
            lockHz: StreamFormat.dvdRate, nextHz: 88_200,
            proveStartNs: 48_000_088_200, staleStartNs: 0,
            stuckMessage: ""
        )
        let decision = driveLeaveLockStepAfterProve(hunt: hunt, row: row, armWithFullMask: false)
        XCTAssertEqual(decision.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(decision.apply, 1)
        XCTAssertEqual(quantap_grid_hunt_apply_pending(hunt), 1)
        let taken = quantap_grid_hunt_take_apply(hunt)
        XCTAssertEqual(taken.apply, 1)
        XCTAssertEqual(quantap_grid_hunt_apply_pending(hunt), 0, "take clears pending")
        quantap_grid_hunt_requeue_apply(hunt, taken)
        XCTAssertEqual(quantap_grid_hunt_apply_pending(hunt), 1, "requeue restores pending")
        let again = quantap_grid_hunt_take_apply(hunt)
        XCTAssertEqual(again.apply, 1)
        XCTAssertEqual(again.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(again.nextHz, taken.nextHz, accuracy: 0.5)
    }

    func testFieldMoneyWalkKeepsSteppingUntilPlayAt192() {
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
            XCTAssertEqual(quantap_grid_hunt_cadence_ready(hunt), 1, "Cadence must open at \(cand) before prove (hop \(hop))")

            if abs(cand - trueRate) < 1 {
                var sensors = QuantapGridHuntSensors.fixture(measuredHz: trueRate, packHz: trueRate, tapHz: trueRate, musicIO: 1, absorb: 1, slidingOn: 1, confirm24: 1, packBits: 24, candidateBits: 24, depthFoldedBits: 24, ioprocBudget: 32, ioprocFrames: Int32(quantapGridHuntCadenceWindowSamples), ioprocFirstOff: -1)
                quantapFillCleanLock(&sensors, hz: trueRate)
                seq += 1
                sensors.cadenceSeq = seq
                sensors.nowNs = ns + 50_000_000
                let play = quantap_grid_hunt_on_window(hunt, sensors)
                XCTAssertEqual(
                    play.action, Int32(quantapGridHuntActionPlay),
                    "BP @192 must Play — got action=\(play.action) why=\(play.why)"
                )
                XCTAssertEqual(play.apply, 1)
                XCTAssertEqual(play.mayPlay, 1)
                XCTAssertTrue(visited.contains(where: { abs($0 - StreamFormat.cdRate) < 1 }))
                XCTAssertGreaterThan(visited.count, 1, "must have Stepped off 44.1 before Play @192 (visited \(visited))")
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
                XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait), "\(cand) prove Wait \(n)/\(stepNeed)")
                XCTAssertEqual(d.apply, 0)
                XCTAssertNotEqual(d.action, Int32(quantapGridHuntActionPlay))
            }
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = ns + UInt64(stepNeed) * 40_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "\(cand) full prove non-BP must Step")
            XCTAssertEqual(d.apply, 1)
            XCTAssertGreaterThan(d.nextHz, 0)
            tried = quantap_grid_hunt_tried_mask(hunt)
            cand = d.nextHz
            ns += 1_000_000_000
        }
        XCTFail("exhausted hunt ladder without Play @192 — visited \(visited) last=\(cand)")
    }
}
