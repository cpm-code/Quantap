@testable import Quantap
import XCTest

/// Live packed-pipe A/B hand-off. Goldens call `quantap_dsp_lane_*` /
/// `applyDSPLane` — the functions the DSP run calls. C `int` / `int32_t`
/// are `Int32`, `uint64_t` is `UInt64`, and the anonymous lane enums are `Int`.
final class DSPLaneBlendTests: XCTestCase {
    func freshDither(_ seed: UInt32) -> QuantapDSPLaneDither {
        var dither = QuantapDSPLaneDither(state: UInt32(0), prevL: 0.0, prevR: 0.0)
        quantap_dsp_lane_dither_init(&dither, seed)
        return dither
    }

    func sameDither(_ a: QuantapDSPLaneDither, _ b: QuantapDSPLaneDither) -> Bool {
        a.state == b.state && a.prevL == b.prevL && a.prevR == b.prevR
    }

    func pack(_ words: [Int32], bits: Int32) -> [UInt8] {
        let bps = Int(quantap_dsp_lane_stride(bits)) / 2
        var out = [UInt8](repeating: 0, count: words.count * bps)
        for (i, w) in words.enumerated() {
            let o = i * bps
            let u = UInt32(bitPattern: w)
            out[o] = UInt8(truncatingIfNeeded: u)
            out[o + 1] = UInt8(truncatingIfNeeded: u >> 8)
            out[o + 2] = UInt8(truncatingIfNeeded: u >> 16)
            if bits >= 32 {
                out[o + 3] = UInt8(truncatingIfNeeded: u >> 24)
            }
        }
        return out
    }

    func unpack(_ bytes: [UInt8], bits: Int32) -> [Int32] {
        let stride = Int(quantap_dsp_lane_stride(bits))
        guard stride > 0 else { return [] }
        return bytes.withUnsafeBufferPointer { buf in
            guard let base = buf.baseAddress else { return [] }
            let frames = buf.count / stride
            var out: [Int32] = []
            out.reserveCapacity(frames * 2)
            for frame in 0..<frames {
                for ch in 0..<2 {
                    out.append(quantap_dsp_lane_read_word(base, Int32(frame), Int32(ch), bits))
                }
            }
            return out
        }
    }

    /// Interleaved stereo: L = base + i·step, R = −L.
    func ramp(frames: Int, base: Int32, step: Int32) -> [Int32] {
        (0..<frames).flatMap { i -> [Int32] in
            let l = base &+ Int32(i) &* step
            return [l, 0 &- l]
        }
    }

    func blend(
        outgoing: [Int32],
        incoming: [Int32],
        frames: Int32,
        fadeFrames: Int32,
        bits: Int32,
        seed: UInt32 = 1
    ) -> ([Int32], QuantapDSPLaneDither) {
        let a = pack(outgoing, bits: bits)
        let b = pack(incoming, bits: bits)
        let bytes = max(a.count, Int(quantap_dsp_lane_stride(bits)))
        var out = [UInt8](repeating: 0xEE, count: bytes)
        var dither = freshDither(seed)
        a.withUnsafeBufferPointer { pa in
            b.withUnsafeBufferPointer { pb in
                out.withUnsafeMutableBufferPointer { po in
                    quantap_dsp_lane_blend(pa.baseAddress, pb.baseAddress, frames, fadeFrames, bits, &dither, po.baseAddress)
                }
            }
        }
        return (unpack(out, bits: bits), dither)
    }

    func apply(
        lane: inout Int32,
        primed: inout Int32,
        dither: inout QuantapDSPLaneDither,
        want: Int32,
        live: [Int32],
        compare: [Int32]?,
        hold: [Int32]?,
        frames: Int32,
        fadeFrames: Int32,
        bits: Int32
    ) -> (Int32, [Int32]) {
        var liveBytes = pack(live, bits: bits)
        if liveBytes.isEmpty {
            liveBytes = [UInt8](repeating: 0, count: Int(quantap_dsp_lane_stride(bits)))
        }
        let cmp = compare.map { pack($0, bits: bits) }
        let hld = hold.map { pack($0, bits: bits) }
        var action: Int32 = -1
        liveBytes.withUnsafeMutableBufferPointer { pl in
            func run(_ c: UnsafePointer<UInt8>?, _ h: UnsafePointer<UInt8>?) {
                _ = quantap_dsp_lane_apply(&lane, &primed, &dither, want, pl.baseAddress, c, h, frames, fadeFrames, bits, &action)
            }
            switch (cmp, hld) {
            case (let c?, let h?):
                c.withUnsafeBufferPointer { pc in
                    h.withUnsafeBufferPointer { ph in run(pc.baseAddress, ph.baseAddress) }
                }
            case (let c?, nil):
                c.withUnsafeBufferPointer { pc in run(pc.baseAddress, nil) }
            case (nil, let h?):
                h.withUnsafeBufferPointer { ph in run(nil, ph.baseAddress) }
            case (nil, nil):
                run(nil, nil)
            }
        }
        return (action, unpack(liveBytes, bits: bits))
    }

    func testLaneConstantsAndRunCallsTheLockedFunctions() {
        XCTAssertEqual(Int32(quantapDSPLaneLive), Int32(0))
        XCTAssertEqual(Int32(quantapDSPLaneCompare), Int32(1))
        XCTAssertEqual(Int32(quantapDSPLaneHold), Int32(2))
        XCTAssertEqual(Int32(quantapDSPLaneNone), Int32(0))
        XCTAssertEqual(Int32(quantapDSPLaneFade), Int32(1))
        XCTAssertEqual(Int32(quantapDSPLaneSnap), Int32(2))
        XCTAssertEqual(quantap_dsp_lane_dither_seed(), UInt32(0xAB1A_4E5D))
    }

    func testWantHoldWinsAndCompareReadyIsTheFillGate() {
        for hold in [Int32(0), Int32(1)] {
            for ready in [Int32(0), Int32(1)] {
                let want = quantap_dsp_lane_want(hold, ready)
                let expect: Int32 = hold != 0 ? Int32(quantapDSPLaneHold) : (ready != 0 ? Int32(quantapDSPLaneCompare) : Int32(quantapDSPLaneLive))
                XCTAssertEqual(want, expect, "hold=\(hold) ready=\(ready)")
            }
        }
        XCTAssertEqual(quantap_dsp_lane_compare_ready(Int32(0), Int32(1), UInt64(100), Int32(0)), Int32(0), "no compare block")
        XCTAssertEqual(quantap_dsp_lane_compare_ready(Int32(1), Int32(0), UInt64(100), Int32(0)), Int32(0), "not hearing B")
        XCTAssertEqual(quantap_dsp_lane_compare_ready(Int32(1), Int32(1), UInt64(9), Int32(10)), Int32(0), "fill short")
        XCTAssertEqual(quantap_dsp_lane_compare_ready(Int32(1), Int32(1), UInt64(10), Int32(10)), Int32(1), "fill exact")
        XCTAssertEqual(quantap_dsp_lane_compare_ready(Int32(1), Int32(1), UInt64(11), Int32(10)), Int32(1))
        XCTAssertEqual(quantap_dsp_lane_compare_ready(Int32(1), Int32(1), UInt64(0), Int32(0)), Int32(1), "need 0 is ready at once")
        XCTAssertEqual(quantap_dsp_lane_compare_ready(Int32(1), Int32(1), UInt64(0), Int32(-4)), Int32(1), "negative need is 0")
        XCTAssertEqual(quantap_dsp_lane_compare_ready(Int32(1), Int32(2), UInt64(1), Int32(1)), Int32(1), "any non-zero hear counts")
        XCTAssertEqual(
            quantap_dsp_lane_want(Int32(1), quantap_dsp_lane_compare_ready(Int32(1), Int32(1), UInt64(10), Int32(10))),
            Int32(quantapDSPLaneHold),
            "hold still wins when compare is ready"
        )
        XCTAssertEqual(
            quantap_dsp_lane_want(Int32(0), quantap_dsp_lane_compare_ready(Int32(1), Int32(1), UInt64(3), Int32(4))),
            Int32(quantapDSPLaneLive),
            "short fill stays on live"
        )
    }

    func testFadeFramesIsTwentyMillisecondsCappedAtTheBlock() {
        XCTAssertEqual(quantap_tone_crossfade_ab_seconds(), 0.02, accuracy: 0)
        XCTAssertEqual(quantap_dsp_lane_fade_frames(176_400, Int32(16_384)), Int32(3_528))
        XCTAssertEqual(quantap_dsp_lane_fade_frames(705_600, Int32(32_768)), Int32(14_112))
        XCTAssertEqual(quantap_dsp_lane_fade_frames(176_400, Int32(1_024)), Int32(1_024), "capped at the block")
        XCTAssertEqual(quantap_dsp_lane_fade_frames(176_400, Int32(0)), Int32(0))
        XCTAssertEqual(quantap_dsp_lane_fade_frames(176_400, Int32(-8)), Int32(-8))
        // Non-finite / non-positive clocks take the 1 Hz floor, so the fade is one frame.
        for rate in [Double.nan, Double.infinity, 0, -StreamFormat.cdRate] {
            XCTAssertEqual(quantap_dsp_lane_fade_frames(rate, Int32(512)), Int32(1), "rate=\(rate)")
        }
        XCTAssertEqual(quantap_dsp_lane_fade_frames(1.0, Int32(512)), Int32(1), "20 ms at 1 Hz rounds below 1 and floors")
    }

    func testStridePacksSixteenAsTwentyFour() {
        XCTAssertEqual(quantap_dsp_lane_stride(Int32(16)), Int32(6))
        XCTAssertEqual(quantap_dsp_lane_stride(Int32(24)), Int32(6))
        XCTAssertEqual(quantap_dsp_lane_stride(Int32(32)), Int32(8))
        XCTAssertEqual(quantap_dsp_lane_stride(Int32(64)), Int32(8))
        let word: Int32 = -2
        for bits in [Int32(24), Int32(32)] {
            let packed = pack([word, Int32(7)], bits: bits)
            let back = unpack(packed, bits: bits)
            XCTAssertEqual(back, [word, Int32(7)], "bits=\(bits)")
        }
        let wide = pack([word], bits: Int32(16))
        XCTAssertEqual(wide.count, 3)
        XCTAssertEqual(unpack(wide + [0, 0, 0], bits: Int32(16)).first, Int32?(word), "16-bit lane sign-extends the 24-bit store")
    }

    func testIncomingWeightIsTheRaisedCosineNeverZeroAndOneOnTheLastFadeFrame() {
        XCTAssertEqual(quantap_dsp_lane_incoming_weight(Int32(0), Int32(0)), 1, accuracy: 0)
        XCTAssertEqual(quantap_dsp_lane_incoming_weight(Int32(0), Int32(-3)), 1, accuracy: 0)
        XCTAssertEqual(quantap_dsp_lane_incoming_weight(Int32(0), Int32(1)), 1, accuracy: 0)
        for fade in [Int32(2), Int32(3), Int32(8), Int32(64), Int32(3_528)] {
            var prev = 0.0
            for i in Int32(0)..<fade {
                let w = quantap_dsp_lane_incoming_weight(i, fade)
                XCTAssertGreaterThan(w, 0.0, "fade=\(fade) i=\(i)")
                XCTAssertGreaterThanOrEqual(w, prev, "monotone fade=\(fade) i=\(i)")
                let spec = 0.5 - 0.5 * cos(Double.pi * (Double(i) + 1) / Double(fade))
                XCTAssertEqual(w, spec, accuracy: 0, "fade=\(fade) i=\(i)")
                prev = w
            }
            XCTAssertEqual(quantap_dsp_lane_incoming_weight(fade - Int32(1), fade), 1, accuracy: 0)
            XCTAssertEqual(quantap_dsp_lane_incoming_weight(fade, fade), 1, accuracy: 0, "past the fade")
            XCTAssertEqual(quantap_dsp_lane_incoming_weight(fade + Int32(100), fade), 1, accuracy: 0)
        }
        XCTAssertEqual(quantap_dsp_lane_incoming_weight(Int32(1), Int32(4)), 0.5, accuracy: 1e-15, "midpoint")
    }

    func testBlendWordExactBranchesDrawNoDither() {
        for bits in [Int32(24), Int32(32)] {
            let fresh = freshDither(UInt32(7))
            var dither = fresh
            XCTAssertEqual(quantap_dsp_lane_blend_word(Int32(1_234), Int32(1_234), 0.5, bits, &dither, Int32(0)), Int32(1_234))
            XCTAssertTrue(sameDither(dither, fresh), "equal words: no draw")
            XCTAssertEqual(quantap_dsp_lane_blend_word(Int32(-5), Int32(900), 1.0, bits, &dither, Int32(0)), Int32(900))
            XCTAssertEqual(quantap_dsp_lane_blend_word(Int32(-5), Int32(900), 1.7, bits, &dither, Int32(1)), Int32(900), "w clamps to 1")
            XCTAssertEqual(quantap_dsp_lane_blend_word(Int32(-5), Int32(900), .nan, bits, &dither, Int32(1)), Int32(900), "NaN weight is fully in")
            XCTAssertEqual(quantap_dsp_lane_blend_word(Int32(-5), Int32(900), .infinity, bits, &dither, Int32(1)), Int32(900))
            XCTAssertEqual(quantap_dsp_lane_blend_word(Int32(-5), Int32(900), 0.0, bits, &dither, Int32(0)), Int32(-5))
            XCTAssertEqual(quantap_dsp_lane_blend_word(Int32(-5), Int32(900), -0.3, bits, &dither, Int32(0)), Int32(-5), "w clamps to 0")
            XCTAssertEqual(quantap_dsp_lane_blend_word(Int32(-5), Int32(900), -.infinity, bits, &dither, Int32(0)), Int32(-5))
            XCTAssertEqual(quantap_dsp_lane_blend_word(Int32(0), Int32(4), 0.5, bits, &dither, Int32(0)), Int32(2), "on-grid blend is exact")
            XCTAssertEqual(quantap_dsp_lane_blend_word(Int32(100), Int32(-100), 0.25, bits, &dither, Int32(1)), Int32(50))
            XCTAssertTrue(sameDither(dither, fresh), "no exact branch draws dither, bits=\(bits)")
        }
    }

    func testBlendWordOffGridIsOneDitheredRoundingUnbiasedAndClamped() {
        for bits in [Int32(24), Int32(32)] {
            var dither = freshDither(UInt32(99))
            let before = dither
            var sum = 0.0
            let n = 20_000
            for _ in 0..<n {
                let w = quantap_dsp_lane_blend_word(Int32(0), Int32(1), 0.5, bits, &dither, Int32(0))
                XCTAssertGreaterThanOrEqual(w, Int32(-1))
                XCTAssertLessThanOrEqual(w, Int32(2))
                sum += Double(w)
            }
            XCTAssertFalse(sameDither(dither, before), "off-grid blend draws")
            XCTAssertEqual(sum / Double(n), 0.5, accuracy: 0.02, "unbiased, bits=\(bits)")

            var left = freshDither(UInt32(5))
            var right = freshDither(UInt32(5))
            _ = quantap_dsp_lane_blend_word(Int32(0), Int32(1), 0.5, bits, &left, Int32(0))
            _ = quantap_dsp_lane_blend_word(Int32(0), Int32(1), 0.5, bits, &right, Int32(1))
            XCTAssertFalse(sameDither(left, right), "L and R advance their own HP state")

            let hi: Int32 = bits >= Int32(32) ? Int32.max : Int32(8_388_607)
            let lo: Int32 = bits >= Int32(32) ? Int32.min : Int32(-8_388_608)
            var seen = Set<Int32>()
            for _ in 0..<2_000 {
                let top = quantap_dsp_lane_blend_word(hi, hi - Int32(1), 0.5, bits, &dither, Int32(0))
                XCTAssertLessThanOrEqual(top, hi, "bits=\(bits)")
                XCTAssertGreaterThanOrEqual(top, hi - Int32(2))
                let bottom = quantap_dsp_lane_blend_word(lo, lo + Int32(1), 0.5, bits, &dither, Int32(1))
                XCTAssertGreaterThanOrEqual(bottom, lo, "bits=\(bits)")
                XCTAssertLessThanOrEqual(bottom, lo + Int32(2))
                seen.insert(top)
            }
            XCTAssertTrue(seen.contains(hi), "top rail reached, bits=\(bits)")
        }
    }

    func testBlendEmptyAndNonPositiveFade() {
        for bits in [Int32(24), Int32(32)] {
            let a = ramp(frames: 8, base: 0, step: 100)
            let b = ramp(frames: 8, base: 5_000, step: -100)
            let (none, d0) = blend(outgoing: a, incoming: b, frames: Int32(0), fadeFrames: Int32(4), bits: bits)
            let fill = unpack([UInt8](repeating: 0xEE, count: Int(quantap_dsp_lane_stride(bits))), bits: bits)[0]
            XCTAssertEqual(none.count, 16)
            XCTAssertTrue(none.allSatisfy { $0 == fill }, "frames=0 writes nothing, bits=\(bits)")
            XCTAssertTrue(sameDither(d0, freshDither(UInt32(1))))
            let (neg, _) = blend(outgoing: a, incoming: b, frames: Int32(-3), fadeFrames: Int32(4), bits: bits)
            XCTAssertEqual(neg, none)
            let (copy, d1) = blend(outgoing: a, incoming: b, frames: Int32(8), fadeFrames: Int32(0), bits: bits)
            XCTAssertEqual(copy, b, "fade 0 is the incoming copy, bits=\(bits)")
            XCTAssertTrue(sameDither(d1, freshDither(UInt32(1))), "copy draws nothing")
            let (copyNeg, _) = blend(outgoing: a, incoming: b, frames: Int32(8), fadeFrames: Int32(-1), bits: bits)
            XCTAssertEqual(copyNeg, b)
        }
    }

    func testBlendIdenticalLanesIsExactWithoutADraw() {
        for bits in [Int32(24), Int32(32)] {
            let a = ramp(frames: 64, base: -1_000_000, step: 31_337)
            let (out, dither) = blend(outgoing: a, incoming: a, frames: Int32(64), fadeFrames: Int32(64), bits: bits)
            XCTAssertEqual(out, a, "bits=\(bits)")
            XCTAssertTrue(sameDither(dither, freshDither(UInt32(1))))
        }
    }

    func testBlendTailIsIncomingAndLastFadeFrameIsAlreadyIncoming() {
        for bits in [Int32(24), Int32(32)] {
            let frames = 32
            let fade = 12
            let a = ramp(frames: frames, base: 0, step: 777)
            let b = ramp(frames: frames, base: 200_000, step: -333)
            let (out, _) = blend(outgoing: a, incoming: b, frames: Int32(frames), fadeFrames: Int32(fade), bits: bits)
            XCTAssertEqual(Array(out[(fade * 2)...]), Array(b[(fade * 2)...]), "tail verbatim, bits=\(bits)")
            XCTAssertEqual(out[(fade - 1) * 2], b[(fade - 1) * 2], "last fade frame L is incoming")
            XCTAssertEqual(out[(fade - 1) * 2 + 1], b[(fade - 1) * 2 + 1], "last fade frame R is incoming")
            let w0 = quantap_dsp_lane_incoming_weight(Int32(0), Int32(fade))
            let ideal0 = Double(a[0]) + w0 * (Double(b[0]) - Double(a[0]))
            XCTAssertEqual(Double(out[0]), ideal0, accuracy: 1.5, "frame 0 within one dithered LSB")
            XCTAssertLessThan(abs(Double(out[0]) - Double(a[0])), abs(Double(out[0]) - Double(b[0])))
        }
    }

    func testBlendFollowsTheRaisedCosineWithinOneDitheredLSB() {
        for bits in [Int32(24), Int32(32)] {
            let frames = 256
            let fade = 200
            let a = ramp(frames: frames, base: 40_000, step: 0)
            let b = ramp(frames: frames, base: -1_000_000, step: 0)
            let (out, _) = blend(outgoing: a, incoming: b, frames: Int32(frames), fadeFrames: Int32(fade), bits: bits)
            for i in 0..<frames {
                let w = quantap_dsp_lane_incoming_weight(Int32(i), Int32(fade))
                for ch in 0..<2 {
                    let ideal = Double(a[ch]) + w * (Double(b[ch]) - Double(a[ch]))
                    XCTAssertEqual(Double(out[i * 2 + ch]), ideal, accuracy: 1.5, "bits=\(bits) i=\(i) ch=\(ch)")
                }
            }
        }
    }

    func testBlendTurnsTheStepIntoASlopeBoundedByTheCosine() {
        for bits in [Int32(24), Int32(32)] {
            let frames = 512
            let fade = 400
            let stepSize: Int32 = 2_000_000
            let a = ramp(frames: frames, base: 0, step: 0)
            let b = ramp(frames: frames, base: stepSize, step: 0)
            let (out, _) = blend(outgoing: a, incoming: b, frames: Int32(frames), fadeFrames: Int32(fade), bits: bits)
            var maxJump: Int64 = 0
            for i in 1..<frames {
                maxJump = max(maxJump, abs(Int64(out[i * 2]) - Int64(out[(i - 1) * 2])))
            }
            let bound = Double.pi / 2 * Double(stepSize) / Double(fade) + 3
            XCTAssertLessThanOrEqual(Double(maxJump), bound, "bits=\(bits)")
            XCTAssertLessThan(Double(maxJump), Double(stepSize) / 50)
        }
    }
}
