@testable import Quantap
import XCTest

final class DSPToneCrossfadeTests: XCTestCase {
    let fs = StreamFormat.cdRate
    let block = 256

    func peak(_ hz: Double = 1_000, gain: Double = 6, q: Double = 2) -> DSPToneCurve {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: hz, gainDb: gain, q: q)
        return curve
    }

    func trim(_ db: Double) -> DSPToneCurve {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = db
        return curve
    }

    func graphic() -> DSPToneCurve {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.graphicNodes = [
            DSPToneGraphicNode(hz: 100, db: 2),
            DSPToneGraphicNode(hz: 1_000, db: -3),
            DSPToneGraphicNode(hz: 8_000, db: 1.5),
        ]
        return curve
    }

    func sine(start: Int, frames: Int, hz: Double = 997, rate: Double? = nil) -> (l: [Double], r: [Double]) {
        let sr = rate ?? fs
        let omega = 2 * Double.pi * hz / sr
        var l = [Double](repeating: 0, count: frames)
        var r = [Double](repeating: 0, count: frames)
        for i in 0..<frames {
            let x = 0.5 * sin(omega * Double(start + i))
            l[i] = x
            r[i] = 0.5 * x
        }
        return (l, r)
    }

    @discardableResult
    func run(_ eq: DSPParametricEQ, _ input: (l: [Double], r: [Double])) -> (l: [Double], r: [Double]) {
        var l = input.l
        var r = input.r
        l.withUnsafeMutableBufferPointer { lp in
            r.withUnsafeMutableBufferPointer { rp in
                eq.process(left: lp.baseAddress!, right: rp.baseAddress!, frames: lp.count)
            }
        }
        return (l, r)
    }

    func maxAbsDelta(_ a: [Double], _ b: [Double]) -> Double {
        zip(a, b).reduce(0) { max($0, abs($1.0 - $1.1)) }
    }

    func testCrossfadePolicyTable() {
        XCTAssertEqual(quantap_tone_crossfade_seconds(), 0.05)
        XCTAssertEqual(quantap_tone_crossfade_history_seconds(), 0.25)
        XCTAssertEqual(quantap_tone_crossfade_seconds() * 1_000, 50, accuracy: 1e-9, "prose: 50 ms")
        XCTAssertEqual(quantap_tone_crossfade_history_seconds() * 1_000, 250, accuracy: 1e-9, "prose: 250 ms")
        XCTAssertEqual(Int(quantap_tone_crossfade_min_history_frames()), 4_096)
        XCTAssertEqual(Int(quantap_tone_crossfade_frames(StreamFormat.cdRate)), 2_205)
        XCTAssertEqual(Int(quantap_tone_crossfade_frames(96_000)), 4_800)
        XCTAssertEqual(Int(quantap_tone_crossfade_frames(1)), 1, "never a zero-length ramp")
        XCTAssertEqual(Int(quantap_tone_crossfade_frames(-5)), 1)
        XCTAssertEqual(Int(quantap_tone_crossfade_history_frames(StreamFormat.cdRate)), 11_025)
        XCTAssertEqual(Int(quantap_tone_crossfade_history_frames(192_000)), StreamFormat.dvdRateHz)
        XCTAssertEqual(Int(quantap_tone_crossfade_history_frames(8_000)), 4_096, "floor covers a 2048-tap graphic IR")
        XCTAssertEqual(quantap_tone_crossfade_weight(0), 0, accuracy: 1e-15)
        XCTAssertEqual(quantap_tone_crossfade_weight(1), 1, accuracy: 1e-15)
        XCTAssertEqual(quantap_tone_crossfade_weight(0.5), 0.5, accuracy: 1e-15)
        XCTAssertEqual(quantap_tone_crossfade_weight(-1), 0, "clamped below")
        XCTAssertEqual(quantap_tone_crossfade_weight(2), 1, "clamped above")
        var previous = -1.0
        for i in 0...100 {
            let t = Double(i) / 100
            let w = quantap_tone_crossfade_weight(t)
            XCTAssertGreaterThanOrEqual(w, previous, "monotone")
            XCTAssertEqual(w + quantap_tone_crossfade_weight(1 - t), 1, accuracy: 1e-15, "complementary")
            previous = w
        }
        // C¹ at both ends: slope → 0.
        XCTAssertLessThan(quantap_tone_crossfade_weight(0.001) / 0.001, 0.01)
        XCTAssertLessThan((1 - quantap_tone_crossfade_weight(0.999)) / 0.001, 0.01)
    }

    func testColdAdoptIsImmediateAndGolden() {
        let eq = DSPParametricEQ(sampleRate: fs)
        let design = DSPToneDesign.make(curve: peak(), sampleRate: fs)
        eq.adopt(design: design)
        XCTAssertFalse(eq.hasPendingDesign)
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.processKind, "sos 1")
        XCTAssertEqual(eq.crossfadeCount, 0)
        let reference = DSPParametricEQ(sampleRate: fs, curve: peak())
        let input = sine(start: 0, frames: block)
        let got = run(eq, input)
        let want = run(reference, input)
        XCTAssertEqual(maxAbsDelta(got.l, want.l), 0, accuracy: 1e-15)
        XCTAssertEqual(maxAbsDelta(got.r, want.r), 0, accuracy: 1e-15)
        XCTAssertNotEqual(maxAbsDelta(got.l, input.l), 0, "the peak did something")
    }

    func testWarmAdoptIsPendingThenCrossfadesAndSettlesOnTheReference() {
        let eq = DSPParametricEQ(sampleRate: fs)
        let reference = DSPParametricEQ(sampleRate: fs, curve: peak())
        var pos = 0
        for _ in 0..<50 {
            let input = sine(start: pos, frames: block)
            run(eq, input)
            run(reference, input)
            pos += block
        }
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: fs))
        XCTAssertTrue(eq.hasPendingDesign, "running audio: the design waits for the DSP thread")
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.processKind, "sos 1", "label reports the target")
        XCTAssertEqual(eq.curve, peak().clamped(sampleRate: fs))
        XCTAssertEqual(eq.magnitudeDb(atHz: 1_000), 6, accuracy: 0.35, "sketch reports the target")

        let first = sine(start: pos, frames: block)
        let gotFirst = run(eq, first)
        let wantFirst = run(reference, first)
        pos += block
        XCTAssertFalse(eq.hasPendingDesign)
        XCTAssertTrue(eq.isCrossfading, "2205-frame ramp outlives a 256-frame block")
        XCTAssertEqual(eq.crossfadeCount, 1)
        // Start of the ramp is the outgoing (dry) stage: first sample ≈ input.
        XCTAssertEqual(gotFirst.l[0], first.l[0], accuracy: 1e-6)
        XCTAssertNotEqual(maxAbsDelta(gotFirst.l, wantFirst.l), 0)

        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / block + 1
        var got = gotFirst
        var want = wantFirst
        for _ in 0..<fadeBlocks {
            let input = sine(start: pos, frames: block)
            got = run(eq, input)
            want = run(reference, input)
            pos += block
        }
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.processKind, "sos 1")
        // Primed from history: after the ramp the output is the reference EQ
        // that ran the peak from the start — not a zero-state restart.
        XCTAssertEqual(maxAbsDelta(got.l, want.l), 0, accuracy: 1e-9)
        XCTAssertEqual(maxAbsDelta(got.r, want.r), 0, accuracy: 1e-9)
    }

    func testCrossfadeHasNoStepWhereAHardSwapWouldHaveOne() throws {
        let eq = DSPParametricEQ(sampleRate: fs)
        var pos = 0
        for _ in 0..<8 {
            run(eq, sine(start: pos, frames: block))
            pos += block
        }
        eq.adopt(design: DSPToneDesign.make(curve: trim(-12), sampleRate: fs))
        var output = [Double]()
        var input = [Double]()
        let blocks = Int(quantap_tone_crossfade_frames(fs)) / block + 2
        for _ in 0..<blocks {
            let x = sine(start: pos, frames: block)
            output += run(eq, x).l
            input += x.l
            pos += block
        }
        // A hard −12 dB swap steps by up to 0.375 at the switch; the input's
        // own slope bounds the crossfaded output's slope.
        var maxOutStep = 0.0
        var maxInStep = 0.0
        for i in 1..<output.count {
            maxOutStep = max(maxOutStep, abs(output[i] - output[i - 1]))
            maxInStep = max(maxInStep, abs(input[i] - input[i - 1]))
        }
        XCTAssertLessThanOrEqual(maxOutStep, maxInStep * 1.02 + 1e-9)
        // And it did arrive at −12 dB.
        let tail = Array(output.suffix(block))
        let tailIn = Array(input.suffix(block))
        let ratio = try XCTUnwrap(tail.map(abs).max()) / XCTUnwrap(tailIn.map(abs).max())
        XCTAssertEqual(ratio, pow(10, -12.0 / 20), accuracy: 1e-6)
        XCTAssertFalse(eq.isCrossfading)
    }

    func testSameCurveWhileWarmDoesNotStartACrossfade() {
        let eq = DSPParametricEQ(sampleRate: fs, curve: peak())
        run(eq, sine(start: 0, frames: block))
        let before = eq.adoptedDesignCount
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: fs))
        XCTAssertEqual(eq.adoptedDesignCount, before + 1, "still counted as adopted")
        XCTAssertFalse(eq.hasPendingDesign, "identical curve: nothing to fade to")
        run(eq, sine(start: block, frames: block))
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.crossfadeCount, 0)
    }

    func testLatestDesignWinsWhileAFadeIsRunning() {
        let eq = DSPParametricEQ(sampleRate: fs)
        var pos = 0
        run(eq, sine(start: pos, frames: block))
        pos += block
        eq.adopt(design: DSPToneDesign.make(curve: peak(gain: 3), sampleRate: fs))
        run(eq, sine(start: pos, frames: block))
        pos += block
        XCTAssertTrue(eq.isCrossfading)
        // A second and third design arrive mid-fade: only the last survives.
        eq.adopt(design: DSPToneDesign.make(curve: peak(gain: 4), sampleRate: fs))
        eq.adopt(design: DSPToneDesign.make(curve: trim(-6), sampleRate: fs))
        XCTAssertTrue(eq.hasPendingDesign)
        XCTAssertEqual(eq.processKind, "trim", "target is the latest")
        run(eq, sine(start: pos, frames: block))
        pos += block
        XCTAssertTrue(eq.isCrossfading, "the running fade is not interrupted")
        XCTAssertEqual(eq.crossfadeCount, 1)
        XCTAssertTrue(eq.hasPendingDesign)
        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / block + 1
        for _ in 0..<fadeBlocks {
            run(eq, sine(start: pos, frames: block))
            pos += block
        }
        // Fade 1 finished on one of those blocks and fade 2 began on the next.
        XCTAssertEqual(eq.crossfadeCount, 2)
        XCTAssertFalse(eq.hasPendingDesign)
        for _ in 0..<fadeBlocks {
            run(eq, sine(start: pos, frames: block))
            pos += block
        }
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.processKind, "trim")
        XCTAssertEqual(eq.magnitudeDb(atHz: 1_000), -6, accuracy: 1e-9)
    }

    func testResetLandsThePendingDesignAndGoesCold() {
        let eq = DSPParametricEQ(sampleRate: fs)
        run(eq, sine(start: 0, frames: block))
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: fs))
        XCTAssertTrue(eq.hasPendingDesign)
        eq.reset()
        XCTAssertFalse(eq.hasPendingDesign)
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.processKind, "sos 1")
        let reference = DSPParametricEQ(sampleRate: fs, curve: peak())
        let input = sine(start: 0, frames: block)
        XCTAssertEqual(maxAbsDelta(run(eq, input).l, run(reference, input).l), 0, accuracy: 1e-15, "both zero-state")
        XCTAssertEqual(eq.crossfadeCount, 0)
        // Cold again: the next adopt is immediate.
        eq.reset()
        eq.adopt(design: DSPToneDesign.make(curve: trim(-3), sampleRate: fs))
        XCTAssertFalse(eq.hasPendingDesign)
        XCTAssertEqual(eq.processKind, "trim")
    }

    func testResetMidFadeFinishesTheFade() {
        let eq = DSPParametricEQ(sampleRate: fs)
        run(eq, sine(start: 0, frames: block))
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: fs))
        run(eq, sine(start: block, frames: block))
        XCTAssertTrue(eq.isCrossfading)
        eq.reset()
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.processKind, "sos 1")
        XCTAssertEqual(eq.magnitudeDb(atHz: 1_000), 6, accuracy: 0.35)
        // Another adopt after reset is immediate and the spare is not aliased
        // to current: a further warm adopt still fades cleanly.
        eq.adopt(design: DSPToneDesign.make(curve: trim(-6), sampleRate: fs))
        XCTAssertFalse(eq.hasPendingDesign)
        run(eq, sine(start: 0, frames: block))
        eq.adopt(design: DSPToneDesign.make(curve: peak(gain: 2), sampleRate: fs))
        run(eq, sine(start: block, frames: block))
        XCTAssertTrue(eq.isCrossfading)
        XCTAssertEqual(eq.processKind, "sos 1")
        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / block + 1
        var pos = 2 * block
        for _ in 0..<fadeBlocks {
            run(eq, sine(start: pos, frames: block))
            pos += block
        }
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.magnitudeDb(atHz: 1_000), 2, accuracy: 0.35)
    }

    func testRateMoveRedesignsTheTargetWithoutACrossfade() {
        let eq = DSPParametricEQ(sampleRate: fs)
        run(eq, sine(start: 0, frames: block))
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: fs))
        XCTAssertTrue(eq.hasPendingDesign)
        eq.adoptSampleRate(96_000)
        XCTAssertEqual(eq.designSampleRate, 96_000)
        XCTAssertFalse(eq.hasPendingDesign)
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.processKind, "sos 1", "pending curve moved with the rate")
        XCTAssertEqual(eq.magnitudeDb(atHz: 1_000), 6, accuracy: 0.35)
        eq.adopt(design: DSPToneDesign.make(curve: trim(-3), sampleRate: 96_000))
        XCTAssertFalse(eq.hasPendingDesign)
        run(eq, sine(start: 0, frames: block, rate: 96_000))
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: StreamFormat.cdRate))
        XCTAssertTrue(eq.hasPendingDesign)
        XCTAssertEqual(eq.curve, peak().clamped(sampleRate: 96_000))
        eq.adopt(curve: peak(gain: 1), sampleRate: StreamFormat.dvdRate)
        XCTAssertEqual(eq.designSampleRate, StreamFormat.dvdRate)
        XCTAssertFalse(eq.hasPendingDesign)
        XCTAssertEqual(eq.magnitudeDb(atHz: 1_000), 1, accuracy: 0.35)
    }

    func testGraphicIncomingIsPrimedFromTheLastTapsMinusOneInputs() {
        let eq = DSPParametricEQ(sampleRate: fs)
        let reference = DSPParametricEQ(sampleRate: fs, curve: graphic())
        var pos = 0
        for _ in 0..<12 {
            let input = sine(start: pos, frames: block)
            run(eq, input)
            run(reference, input)
            pos += block
        }
        eq.adopt(design: DSPToneDesign.make(curve: graphic(), sampleRate: fs))
        XCTAssertEqual(eq.processKind, "graphic 2048")
        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / block + 2
        var got = (l: [Double](), r: [Double]())
        var want = got
        for _ in 0..<fadeBlocks {
            let input = sine(start: pos, frames: block)
            got = run(eq, input)
            want = run(reference, input)
            pos += block
        }
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.crossfadeCount, 1)
        // Primed EQ convolved taps-1 inputs as one FFT chunk vs blocked reference (~1e-13 delta).
        XCTAssertEqual(maxAbsDelta(got.l, want.l), 0, accuracy: 1e-11)
        XCTAssertEqual(maxAbsDelta(got.r, want.r), 0, accuracy: 1e-11)
        XCTAssertEqual(eq.currentGraphicEngine, .fft, "live graphic path is the FFT engine")
    }
}
