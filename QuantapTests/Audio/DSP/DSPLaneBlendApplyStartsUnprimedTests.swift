@testable import Quantap
import XCTest

extension DSPLaneBlendTests {
    func testApplyStartsUnprimedAndSnapsOnce() {
        for bits in [Int32(24), Int32(32)] {
            let live = ramp(frames: 8, base: 1, step: 1)
            let cmp = ramp(frames: 8, base: 1_000, step: 1)
            let hold = ramp(frames: 8, base: -1_000, step: 1)
            var lane = Int32(quantapDSPLaneLive)
            var primed: Int32 = 0
            var dither = freshDither(quantap_dsp_lane_dither_seed())
            var (action, out) = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneLive),
                live: live, compare: cmp, hold: hold, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneSnap), "first block snaps even onto live")
            XCTAssertEqual(out, live)
            XCTAssertEqual(lane, Int32(quantapDSPLaneLive))
            XCTAssertEqual(primed, Int32(1))
            (action, out) = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneLive),
                live: live, compare: cmp, hold: hold, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneNone))
            XCTAssertEqual(out, live)

            var lane2: Int32 = 0
            var primed2: Int32 = 0
            var d2 = freshDither(UInt32(1))
            (action, out) = apply(
                lane: &lane2, primed: &primed2, dither: &d2, want: Int32(quantapDSPLaneCompare),
                live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneSnap))
            XCTAssertEqual(out, cmp, "unprimed incoming copy, bits=\(bits)")
            XCTAssertEqual(lane2, Int32(quantapDSPLaneCompare))

            var lane3: Int32 = 0
            var primed3: Int32 = 0
            var d3 = freshDither(UInt32(1))
            (action, out) = apply(
                lane: &lane3, primed: &primed3, dither: &d3, want: Int32(quantapDSPLaneHold),
                live: live, compare: nil, hold: hold, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneSnap))
            XCTAssertEqual(out, hold)
            XCTAssertEqual(lane3, Int32(quantapDSPLaneHold))
        }
    }

    func testApplySteadyLanesCopyTheSelectedLaneVerbatim() {
        for bits in [Int32(24), Int32(32)] {
            let live = ramp(frames: 8, base: 1, step: 1)
            let cmp = ramp(frames: 8, base: 1_000, step: 1)
            let hold = ramp(frames: 8, base: -1_000, step: 1)
            var lane: Int32 = 0
            var primed: Int32 = 0
            var dither = freshDither(UInt32(1))
            _ = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneCompare),
                live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            let (actionC, outC) = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneCompare),
                live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(actionC, Int32(quantapDSPLaneNone))
            XCTAssertEqual(outC, cmp, "bits=\(bits)")

            var laneH: Int32 = 0
            var primedH: Int32 = 0
            var dH = freshDither(UInt32(1))
            _ = apply(
                lane: &laneH, primed: &primedH, dither: &dH, want: Int32(quantapDSPLaneHold),
                live: live, compare: nil, hold: hold, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            let (actionH, outH) = apply(
                lane: &laneH, primed: &primedH, dither: &dH, want: Int32(quantapDSPLaneHold),
                live: live, compare: nil, hold: hold, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(actionH, Int32(quantapDSPLaneNone))
            XCTAssertEqual(outH, hold)
        }
    }

    func testApplyEveryLaneChangeFadesWhenBothCopiesExist() throws {
        let lanes = [Int32(quantapDSPLaneLive), Int32(quantapDSPLaneCompare), Int32(quantapDSPLaneHold)]
        for bits in [Int32(24), Int32(32)] {
            let frames = 40
            let fade = 16
            let live = ramp(frames: frames, base: 10, step: 3)
            let cmp = ramp(frames: frames, base: 300_000, step: -7)
            let hold = ramp(frames: frames, base: -500_000, step: 11)
            let copy: [Int32: [Int32]] = [
                Int32(quantapDSPLaneLive): live,
                Int32(quantapDSPLaneCompare): cmp,
                Int32(quantapDSPLaneHold): hold,
            ]
            for from in lanes {
                for to in lanes where to != from {
                    var lane: Int32 = 0
                    var primed: Int32 = 0
                    var dither = freshDither(UInt32(1))
                    _ = apply(
                        lane: &lane, primed: &primed, dither: &dither, want: from,
                        live: live, compare: cmp, hold: hold, frames: Int32(frames), fadeFrames: Int32(fade), bits: bits
                    )
                    XCTAssertEqual(lane, from)
                    let (action, out) = apply(
                        lane: &lane, primed: &primed, dither: &dither, want: to,
                        live: live, compare: cmp, hold: hold, frames: Int32(frames), fadeFrames: Int32(fade), bits: bits
                    )
                    XCTAssertEqual(action, Int32(quantapDSPLaneFade), "\(from)→\(to) bits=\(bits)")
                    XCTAssertEqual(lane, to)
                    let incoming = try XCTUnwrap(copy[to])
                    let outgoing = try XCTUnwrap(copy[from])
                    XCTAssertEqual(Array(out[(fade * 2)...]), Array(incoming[(fade * 2)...]), "\(from)→\(to) tail")
                    XCTAssertNotEqual(Array(out[..<(fade * 2)]), Array(incoming[..<(fade * 2)]), "\(from)→\(to) head is blended")
                    for i in 0..<fade {
                        let w = quantap_dsp_lane_incoming_weight(Int32(i), Int32(fade))
                        for ch in 0..<2 {
                            let a = Double(outgoing[i * 2 + ch])
                            let b = Double(incoming[i * 2 + ch])
                            XCTAssertEqual(Double(out[i * 2 + ch]), a + w * (b - a), accuracy: 1.5, "\(from)→\(to) i=\(i) ch=\(ch)")
                        }
                    }
                    let (again, outAgain) = apply(
                        lane: &lane, primed: &primed, dither: &dither, want: to,
                        live: live, compare: cmp, hold: hold, frames: Int32(frames), fadeFrames: Int32(fade), bits: bits
                    )
                    XCTAssertEqual(again, Int32(quantapDSPLaneNone))
                    XCTAssertEqual(outAgain, incoming)
                }
            }
        }
    }

    func testApplyMissingIncomingCopyLeavesTheInterpolatorOnThePipe() {
        for bits in [Int32(24), Int32(32)] {
            let live = ramp(frames: 8, base: 1, step: 1)
            let hold = ramp(frames: 8, base: -1_000, step: 1)
            var lane: Int32 = 0
            var primed: Int32 = 0
            var dither = freshDither(UInt32(1))
            _ = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneLive),
                live: live, compare: nil, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            var (action, out) = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneCompare),
                live: live, compare: nil, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneNone), "live stays live")
            XCTAssertEqual(out, live)
            XCTAssertEqual(lane, Int32(quantapDSPLaneLive))

            var laneH: Int32 = 0
            var primedH: Int32 = 0
            var dH = freshDither(UInt32(1))
            _ = apply(
                lane: &laneH, primed: &primedH, dither: &dH, want: Int32(quantapDSPLaneHold),
                live: live, compare: nil, hold: hold, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            (action, out) = apply(
                lane: &laneH, primed: &primedH, dither: &dH, want: Int32(quantapDSPLaneCompare),
                live: live, compare: nil, hold: hold, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneSnap))
            XCTAssertEqual(out, live)
            XCTAssertEqual(laneH, Int32(quantapDSPLaneLive))

            var laneU: Int32 = 0
            var primedU: Int32 = 0
            var dU = freshDither(UInt32(1))
            (action, out) = apply(
                lane: &laneU, primed: &primedU, dither: &dU, want: Int32(quantapDSPLaneHold),
                live: live, compare: nil, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneSnap))
            XCTAssertEqual(out, live)
            XCTAssertEqual(laneU, Int32(quantapDSPLaneLive))
            XCTAssertEqual(primedU, Int32(1))
        }
    }

    func testApplyMissingOutgoingCopySnaps() {
        for bits in [Int32(24), Int32(32)] {
            let live = ramp(frames: 8, base: 1, step: 1)
            let cmp = ramp(frames: 8, base: 1_000, step: 1)
            let hold = ramp(frames: 8, base: -1_000, step: 1)
            var lane: Int32 = 0
            var primed: Int32 = 0
            var dither = freshDither(UInt32(1))
            _ = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneCompare),
                live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            var (action, out) = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneLive),
                live: live, compare: nil, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneSnap), "no outgoing copy to fade from")
            XCTAssertEqual(out, live)
            XCTAssertEqual(lane, Int32(quantapDSPLaneLive))

            var laneH: Int32 = 0
            var primedH: Int32 = 0
            var dH = freshDither(UInt32(1))
            _ = apply(
                lane: &laneH, primed: &primedH, dither: &dH, want: Int32(quantapDSPLaneHold),
                live: live, compare: nil, hold: hold, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            (action, out) = apply(
                lane: &laneH, primed: &primedH, dither: &dH, want: Int32(quantapDSPLaneCompare),
                live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneSnap), "hold not packed: hard onto compare")
            XCTAssertEqual(out, cmp)
            XCTAssertEqual(laneH, Int32(quantapDSPLaneCompare))
        }
    }

    func testApplyNonPositiveFadeOrFrames() {
        for bits in [Int32(24), Int32(32)] {
            let live = ramp(frames: 8, base: 1, step: 1)
            let cmp = ramp(frames: 8, base: 1_000, step: 1)
            var lane: Int32 = 0
            var primed: Int32 = 0
            var dither = freshDither(UInt32(1))
            _ = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneLive),
                live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            var (action, out) = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneCompare),
                live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(0), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneSnap))
            XCTAssertEqual(out, cmp)

            (action, out) = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneLive),
                live: live, compare: cmp, hold: nil, frames: Int32(0), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneFade), "frames 0 still enters the blend, which writes nothing")
            XCTAssertEqual(out, live)
            XCTAssertEqual(lane, Int32(quantapDSPLaneLive))

            (action, out) = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneCompare),
                live: live, compare: cmp, hold: nil, frames: Int32(-1), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneFade))
            XCTAssertEqual(out, live, "negative frames do not memcpy")
            XCTAssertEqual(lane, Int32(quantapDSPLaneCompare))
        }
    }

    func testClearReturnsToLiveAndTheNextBlockSnaps() {
        for bits in [Int32(24), Int32(32)] {
            let live = ramp(frames: 8, base: 1, step: 1)
            let cmp = ramp(frames: 8, base: 1_000, step: 1)
            var lane: Int32 = 0
            var primed: Int32 = 0
            var dither = freshDither(quantap_dsp_lane_dither_seed())
            _ = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneCompare),
                live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(primed, Int32(1))
            let before = dither
            quantap_dsp_lane_clear(&lane, &primed)
            XCTAssertEqual(lane, Int32(quantapDSPLaneLive))
            XCTAssertEqual(primed, Int32(0))
            XCTAssertTrue(sameDither(dither, before), "clear keeps the dither")
            var (action, out) = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneCompare),
                live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneSnap), "unprimed same-lane request snaps")
            XCTAssertEqual(out, cmp)
            quantap_dsp_lane_clear(&lane, &primed)
            (action, out) = apply(
                lane: &lane, primed: &primed, dither: &dither, want: Int32(quantapDSPLaneLive),
                live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(4), bits: bits
            )
            XCTAssertEqual(action, Int32(quantapDSPLaneSnap), "unprimed lane change snaps")
            XCTAssertEqual(out, live)
            XCTAssertEqual(lane, Int32(quantapDSPLaneLive))
        }
    }

    func testAFadeAdvancesDitherAndTheSameSequenceMatches() {
        let live = ramp(frames: 8, base: 0, step: 0)
        let cmp = ramp(frames: 8, base: 1, step: 0)
        var laneA: Int32 = 0
        var primedA: Int32 = 0
        var dA = freshDither(quantap_dsp_lane_dither_seed())
        var laneB: Int32 = 0
        var primedB: Int32 = 0
        var dB = freshDither(quantap_dsp_lane_dither_seed())
        _ = apply(
            lane: &laneA, primed: &primedA, dither: &dA, want: Int32(quantapDSPLaneLive),
            live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(8), bits: Int32(24)
        )
        _ = apply(
            lane: &laneB, primed: &primedB, dither: &dB, want: Int32(quantapDSPLaneLive),
            live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(8), bits: Int32(24)
        )
        XCTAssertTrue(sameDither(dA, dB), "snap draws nothing")
        _ = apply(
            lane: &laneA, primed: &primedA, dither: &dA, want: Int32(quantapDSPLaneCompare),
            live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(8), bits: Int32(24)
        )
        XCTAssertFalse(sameDither(dA, dB), "0→1 fade is off-grid")
        _ = apply(
            lane: &laneB, primed: &primedB, dither: &dB, want: Int32(quantapDSPLaneCompare),
            live: live, compare: cmp, hold: nil, frames: Int32(8), fadeFrames: Int32(8), bits: Int32(24)
        )
        XCTAssertTrue(sameDither(dA, dB), "same sequence, same dither")
        XCTAssertEqual(laneA, laneB)
        XCTAssertEqual(primedA, primedB)
    }
}
