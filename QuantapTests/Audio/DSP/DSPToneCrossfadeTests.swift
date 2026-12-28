@testable import Quantap
import Testing

struct DSPToneCrossfadeTests {
    let fs = StreamFormat.cdRate
    let block = 256

    func peak(_ hz: Double = 1_000, gain: Double = 6, q: Double = 2) -> DSPToneCurve {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.linearPhase = false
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
        curve.linearPhase = false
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

    @Test func crossfadePolicyTable() {
        #expect(quantap_tone_crossfade_seconds() == 0.05)
        #expect(quantap_tone_crossfade_history_seconds() == 0.25)
        #expect(abs((quantap_tone_crossfade_seconds() * 1_000) - 50) <= 1e-9, "prose: 50 ms")
        #expect(abs((quantap_tone_crossfade_history_seconds() * 1_000) - 250) <= 1e-9, "prose: 250 ms")
        #expect(Int(quantap_tone_crossfade_min_history_frames()) == 4_096)
        #expect(Int(quantap_tone_crossfade_frames(StreamFormat.cdRate)) == 2_205)
        #expect(Int(quantap_tone_crossfade_frames(96_000)) == 4_800)
        #expect(Int(quantap_tone_crossfade_frames(1)) == 1, "never a zero-length ramp")
        #expect(Int(quantap_tone_crossfade_frames(-5)) == 1)
        #expect(Int(quantap_tone_crossfade_history_frames(StreamFormat.cdRate)) == 11_025)
        #expect(Int(quantap_tone_crossfade_history_frames(192_000)) == StreamFormat.dvdRateHz)
        #expect(Int(quantap_tone_crossfade_history_frames(8_000)) == 4_096, "floor covers a 2048-tap graphic IR")
        #expect(abs(quantap_tone_crossfade_weight(0) - 0) <= 1e-15)
        #expect(abs(quantap_tone_crossfade_weight(1) - 1) <= 1e-15)
        #expect(abs(quantap_tone_crossfade_weight(0.5) - 0.5) <= 1e-15)
        #expect(quantap_tone_crossfade_weight(-1) == 0, "clamped below")
        #expect(quantap_tone_crossfade_weight(2) == 1, "clamped above")
        var previous = -1.0
        for i in 0...100 {
            let t = Double(i) / 100
            let w = quantap_tone_crossfade_weight(t)
            #expect(w >= previous, "monotone")
            #expect(abs((w + quantap_tone_crossfade_weight(1 - t)) - 1) <= 1e-15, "complementary")
            previous = w
        }
        // C¹ at both ends: slope → 0.
        #expect(quantap_tone_crossfade_weight(0.001) / 0.001 < 0.01)
        #expect((1 - quantap_tone_crossfade_weight(0.999)) / 0.001 < 0.01)
    }

    @Test func coldAdoptIsImmediateAndGolden() {
        let eq = DSPParametricEQ(sampleRate: fs)
        let design = DSPToneDesign.make(curve: peak(), sampleRate: fs)
        eq.adopt(design: design)
        #expect(!(eq.hasPendingDesign))
        #expect(!(eq.isCrossfading))
        #expect(eq.processKind == "sos 1")
        #expect(eq.crossfadeCount == 0)
        let reference = DSPParametricEQ(sampleRate: fs, curve: peak())
        let input = sine(start: 0, frames: block)
        let got = run(eq, input)
        let want = run(reference, input)
        #expect(abs(maxAbsDelta(got.l, want.l) - 0) <= 1e-15)
        #expect(abs(maxAbsDelta(got.r, want.r) - 0) <= 1e-15)
        #expect(maxAbsDelta(got.l, input.l) != 0, "the peak did something")
    }

    @Test func warmAdoptIsPendingThenCrossfadesAndSettlesOnTheReference() {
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
        #expect(eq.hasPendingDesign, "running audio: the design waits for the DSP thread")
        #expect(!(eq.isCrossfading))
        #expect(eq.processKind == "sos 1", "label reports the target")
        #expect(eq.curve == peak().clamped(sampleRate: fs))
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - 6) <= 0.35, "sketch reports the target")

        let first = sine(start: pos, frames: block)
        let gotFirst = run(eq, first)
        let wantFirst = run(reference, first)
        pos += block
        #expect(!(eq.hasPendingDesign))
        #expect(eq.isCrossfading, "2205-frame ramp outlives a 256-frame block")
        #expect(eq.crossfadeCount == 1)
        // Start of the ramp is the outgoing (dry) stage: first sample ≈ input.
        #expect(abs((gotFirst.l[0]) - (first.l[0])) <= 1e-6)
        #expect(maxAbsDelta(gotFirst.l, wantFirst.l) != 0)

        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / block + 1
        var got = gotFirst
        var want = wantFirst
        for _ in 0..<fadeBlocks {
            let input = sine(start: pos, frames: block)
            got = run(eq, input)
            want = run(reference, input)
            pos += block
        }
        #expect(!(eq.isCrossfading))
        #expect(eq.processKind == "sos 1")
        // Primed from history: after the ramp the output is the reference EQ
        // that ran the peak from the start — not a zero-state restart.
        #expect(abs(maxAbsDelta(got.l, want.l) - 0) <= 1e-9)
        #expect(abs(maxAbsDelta(got.r, want.r) - 0) <= 1e-9)
    }

    @Test func crossfadeHasNoStepWhereAHardSwapWouldHaveOne() throws {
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
        #expect(maxOutStep <= maxInStep * 1.02 + 1e-9)
        // And it did arrive at −12 dB.
        let tail = Array(output.suffix(block))
        let tailIn = Array(input.suffix(block))
        let ratio = try #require(tail.map(abs).max()) / #require(tailIn.map(abs).max())
        #expect(abs(ratio - pow(10, -12.0 / 20)) <= 1e-6)
        #expect(!(eq.isCrossfading))
    }

    @Test func sameCurveWhileWarmDoesNotStartACrossfade() {
        let eq = DSPParametricEQ(sampleRate: fs, curve: peak())
        run(eq, sine(start: 0, frames: block))
        let before = eq.adoptedDesignCount
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: fs))
        #expect(eq.adoptedDesignCount == before + 1, "still counted as adopted")
        #expect(!(eq.hasPendingDesign), "identical curve: nothing to fade to")
        run(eq, sine(start: block, frames: block))
        #expect(!(eq.isCrossfading))
        #expect(eq.crossfadeCount == 0)
    }

    @Test func latestDesignWinsWhileAFadeIsRunning() {
        let eq = DSPParametricEQ(sampleRate: fs)
        var pos = 0
        run(eq, sine(start: pos, frames: block))
        pos += block
        eq.adopt(design: DSPToneDesign.make(curve: peak(gain: 3), sampleRate: fs))
        run(eq, sine(start: pos, frames: block))
        pos += block
        #expect(eq.isCrossfading)
        // A second and third design arrive mid-fade: only the last survives.
        eq.adopt(design: DSPToneDesign.make(curve: peak(gain: 4), sampleRate: fs))
        eq.adopt(design: DSPToneDesign.make(curve: trim(-6), sampleRate: fs))
        #expect(eq.hasPendingDesign)
        #expect(eq.processKind == "trim", "target is the latest")
        run(eq, sine(start: pos, frames: block))
        pos += block
        #expect(eq.isCrossfading, "the running fade is not interrupted")
        #expect(eq.crossfadeCount == 1)
        #expect(eq.hasPendingDesign)
        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / block + 1
        for _ in 0..<fadeBlocks {
            run(eq, sine(start: pos, frames: block))
            pos += block
        }
        // Fade 1 finished on one of those blocks and fade 2 began on the next.
        #expect(eq.crossfadeCount == 2)
        #expect(!(eq.hasPendingDesign))
        for _ in 0..<fadeBlocks {
            run(eq, sine(start: pos, frames: block))
            pos += block
        }
        #expect(!(eq.isCrossfading))
        #expect(eq.processKind == "trim")
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - -6) <= 1e-9)
    }

    @Test func resetLandsThePendingDesignAndGoesCold() {
        let eq = DSPParametricEQ(sampleRate: fs)
        run(eq, sine(start: 0, frames: block))
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: fs))
        #expect(eq.hasPendingDesign)
        eq.reset()
        #expect(!(eq.hasPendingDesign))
        #expect(!(eq.isCrossfading))
        #expect(eq.processKind == "sos 1")
        let reference = DSPParametricEQ(sampleRate: fs, curve: peak())
        let input = sine(start: 0, frames: block)
        #expect(abs(maxAbsDelta(run(eq, input).l, run(reference, input).l) - 0) <= 1e-15, "both zero-state")
        #expect(eq.crossfadeCount == 0)
        // Cold again: the next adopt is immediate.
        eq.reset()
        eq.adopt(design: DSPToneDesign.make(curve: trim(-3), sampleRate: fs))
        #expect(!(eq.hasPendingDesign))
        #expect(eq.processKind == "trim")
    }

    @Test func resetMidFadeFinishesTheFade() {
        let eq = DSPParametricEQ(sampleRate: fs)
        run(eq, sine(start: 0, frames: block))
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: fs))
        run(eq, sine(start: block, frames: block))
        #expect(eq.isCrossfading)
        eq.reset()
        #expect(!(eq.isCrossfading))
        #expect(eq.processKind == "sos 1")
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - 6) <= 0.35)
        // Another adopt after reset is immediate and the spare is not aliased
        // to current: a further warm adopt still fades cleanly.
        eq.adopt(design: DSPToneDesign.make(curve: trim(-6), sampleRate: fs))
        #expect(!(eq.hasPendingDesign))
        run(eq, sine(start: 0, frames: block))
        eq.adopt(design: DSPToneDesign.make(curve: peak(gain: 2), sampleRate: fs))
        run(eq, sine(start: block, frames: block))
        #expect(eq.isCrossfading)
        #expect(eq.processKind == "sos 1")
        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / block + 1
        var pos = 2 * block
        for _ in 0..<fadeBlocks {
            run(eq, sine(start: pos, frames: block))
            pos += block
        }
        #expect(!(eq.isCrossfading))
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - 2) <= 0.35)
    }

    @Test func rateMoveRedesignsTheTargetWithoutACrossfade() {
        let eq = DSPParametricEQ(sampleRate: fs)
        run(eq, sine(start: 0, frames: block))
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: fs))
        #expect(eq.hasPendingDesign)
        eq.adoptSampleRate(96_000)
        #expect(eq.designSampleRate == 96_000)
        #expect(!(eq.hasPendingDesign))
        #expect(!(eq.isCrossfading))
        #expect(eq.processKind == "sos 1", "pending curve moved with the rate")
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - 6) <= 0.35)
        eq.adopt(design: DSPToneDesign.make(curve: trim(-3), sampleRate: 96_000))
        #expect(!(eq.hasPendingDesign))
        run(eq, sine(start: 0, frames: block, rate: 96_000))
        eq.adopt(design: DSPToneDesign.make(curve: peak(), sampleRate: StreamFormat.cdRate))
        #expect(eq.hasPendingDesign)
        #expect(eq.curve == peak().clamped(sampleRate: 96_000))
        eq.adopt(curve: peak(gain: 1), sampleRate: StreamFormat.dvdRate)
        #expect(eq.designSampleRate == StreamFormat.dvdRate)
        #expect(!(eq.hasPendingDesign))
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - 1) <= 0.35)
    }

    @Test func graphicIncomingIsPrimedFromTheLastTapsMinusOneInputs() {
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
        #expect(eq.processKind == "graphic 2048")
        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / block + 2
        var got = (l: [Double](), r: [Double]())
        var want = got
        for _ in 0..<fadeBlocks {
            let input = sine(start: pos, frames: block)
            got = run(eq, input)
            want = run(reference, input)
            pos += block
        }
        #expect(!(eq.isCrossfading))
        #expect(eq.crossfadeCount == 1)
        // Primed EQ convolved taps-1 inputs as one FFT chunk vs blocked reference (~1e-13 delta).
        #expect(abs(maxAbsDelta(got.l, want.l) - 0) <= 1e-11)
        #expect(abs(maxAbsDelta(got.r, want.r) - 0) <= 1e-11)
        #expect(eq.currentGraphicEngine == .fft, "live graphic path is the FFT engine")
    }
}
