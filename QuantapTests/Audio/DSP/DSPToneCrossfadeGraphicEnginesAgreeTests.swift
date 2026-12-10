@testable import Quantap
import XCTest

extension DSPToneCrossfadeTests {
    func testGraphicEnginesAgreeThroughPrimingAndCrossfade() throws {
        XCTAssertEqual(DSPToneGraphicEngine.allCases, [.fft, .timeDomain])
        XCTAssertEqual(DSPToneGraphicEngine.live, .fft)
        let reference = DSPParametricEQ(sampleRate: fs, curve: graphic(), graphicEngine: .timeDomain)
        XCTAssertEqual(reference.graphicEngine, .timeDomain)
        XCTAssertEqual(reference.currentGraphicEngine, .timeDomain)
        var outputs: [DSPToneGraphicEngine: (l: [Double], r: [Double])] = [:]
        var want = (l: [Double](), r: [Double]())
        var refPos = 0
        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / block + 2
        for _ in 0..<(12 + fadeBlocks) {
            want = run(reference, sine(start: refPos, frames: block))
            refPos += block
        }
        for engine in DSPToneGraphicEngine.allCases {
            let eq = DSPParametricEQ(sampleRate: fs, graphicEngine: engine)
            XCTAssertEqual(eq.graphicEngine, engine)
            XCTAssertEqual(eq.currentGraphicEngine, engine, "bypass design reports the preference")
            var pos = 0
            for _ in 0..<12 {
                run(eq, sine(start: pos, frames: block))
                pos += block
            }
            eq.adopt(design: DSPToneDesign.make(curve: graphic(), sampleRate: fs))
            var got = (l: [Double](), r: [Double]())
            for _ in 0..<fadeBlocks {
                got = run(eq, sine(start: pos, frames: block))
                pos += block
            }
            XCTAssertFalse(eq.isCrossfading)
            XCTAssertEqual(eq.currentGraphicEngine, engine)
            XCTAssertEqual(maxAbsDelta(got.l, want.l), 0, accuracy: 1e-9, "\(engine)")
            XCTAssertEqual(maxAbsDelta(got.r, want.r), 0, accuracy: 1e-9, "\(engine)")
            XCTAssertNotEqual(maxAbsDelta(got.l, sine(start: pos - block, frames: block).l), 0, "the graphic curve did something")
            outputs[engine] = got
        }
        XCTAssertEqual(try maxAbsDelta(XCTUnwrap(outputs[.fft]?.l), XCTUnwrap(outputs[.timeDomain]?.l)), 0, accuracy: 1e-9)
        XCTAssertEqual(try maxAbsDelta(XCTUnwrap(outputs[.fft]?.r), XCTUnwrap(outputs[.timeDomain]?.r)), 0, accuracy: 1e-9)
    }

    func testHistoryRingWrapsAndStillPrimesInOrder() {
        let eq = DSPParametricEQ(sampleRate: fs)
        let reference = DSPParametricEQ(sampleRate: fs, curve: peak(200, gain: 5, q: 0.7))
        let history = Int(quantap_tone_crossfade_history_frames(fs))
        var pos = 0
        // Well past one ring length, with a block size that does not divide it.
        while pos < history * 3 + 100 {
            let n = 300
            let input = sine(start: pos, frames: n, hz: 180)
            run(eq, input)
            run(reference, input)
            pos += n
        }
        eq.adopt(design: DSPToneDesign.make(curve: peak(200, gain: 5, q: 0.7), sampleRate: fs))
        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / 300 + 2
        var got = (l: [Double](), r: [Double]())
        var want = got
        for _ in 0..<fadeBlocks {
            let input = sine(start: pos, frames: 300, hz: 180)
            got = run(eq, input)
            want = run(reference, input)
            pos += 300
        }
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(maxAbsDelta(got.l, want.l), 0, accuracy: 1e-9, "ordered history → primed state")
        XCTAssertEqual(maxAbsDelta(got.r, want.r), 0, accuracy: 1e-9)
    }

    func testBlockLongerThanTheHistoryKeepsItsTail() {
        let sr = 8_000.0
        let eq = DSPParametricEQ(sampleRate: sr)
        let reference = DSPParametricEQ(sampleRate: sr, curve: peak(gain: 4, q: 1))
        let history = Int(quantap_tone_crossfade_history_frames(sr))
        XCTAssertEqual(history, 4_096)
        let big = sine(start: 0, frames: history + 500, hz: 300, rate: sr)
        run(eq, big)
        run(reference, big)
        eq.adopt(design: DSPToneDesign.make(curve: peak(gain: 4, q: 1), sampleRate: sr))
        var pos = history + 500
        let fadeBlocks = Int(quantap_tone_crossfade_frames(sr)) / block + 2
        var got = (l: [Double](), r: [Double]())
        var want = got
        for _ in 0..<fadeBlocks {
            let input = sine(start: pos, frames: block, hz: 300, rate: sr)
            got = run(eq, input)
            want = run(reference, input)
            pos += block
        }
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(maxAbsDelta(got.l, want.l), 0, accuracy: 1e-9)
    }

    /// Oversized hop (> blockHint fade scratch) must not grow on process
    /// chunk through the pre-sized scratch and finish the ramp in-hop.
    func testOversizeBlockDuringTheFadeChunksPreSizedScratchAndFinishesInside() {
        let sr = 8_000.0
        let eq = DSPParametricEQ(sampleRate: sr)
        let reference = DSPParametricEQ(sampleRate: sr, curve: peak(gain: 4, q: 1))
        let n = DSPLive.blockFrames + 904
        let first = sine(start: 0, frames: n, hz: 300, rate: sr)
        run(eq, first)
        run(reference, first)
        eq.adopt(design: DSPToneDesign.make(curve: peak(gain: 4, q: 1), sampleRate: sr))
        let second = sine(start: n, frames: n, hz: 300, rate: sr)
        let got = run(eq, second)
        let want = run(reference, second)
        // 400-frame ramp at 8 kHz completes inside the 5000-frame block.
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(eq.crossfadeCount, 1)
        XCTAssertEqual(maxAbsDelta(Array(got.l.suffix(1_000)), Array(want.l.suffix(1_000))), 0, accuracy: 1e-9)
        XCTAssertNotEqual(maxAbsDelta(Array(got.l.prefix(100)), Array(want.l.prefix(100))), 0, "ramp start is still the outgoing stage")
    }

    func testBypassAsTheIncomingSideEndsAsIdentity() {
        let eq = DSPParametricEQ(sampleRate: fs, curve: peak())
        var pos = 0
        for _ in 0..<4 {
            run(eq, sine(start: pos, frames: block))
            pos += block
        }
        eq.adopt(design: DSPToneDesign.make(curve: .default, sampleRate: fs))
        XCTAssertEqual(eq.processKind, "bypass")
        let fadeBlocks = Int(quantap_tone_crossfade_frames(fs)) / block + 2
        var got = (l: [Double](), r: [Double]())
        var input = got
        for _ in 0..<fadeBlocks {
            input = sine(start: pos, frames: block)
            got = run(eq, input)
            pos += block
        }
        XCTAssertFalse(eq.isCrossfading)
        XCTAssertEqual(maxAbsDelta(got.l, input.l), 0, accuracy: 1e-15, "bypass stage is identity")
        XCTAssertEqual(maxAbsDelta(got.r, input.r), 0, accuracy: 1e-15)
    }

    func testABMixPolicyAndEveryBranch() {
        XCTAssertEqual(quantap_tone_crossfade_ab_seconds(), 0.02)
        XCTAssertEqual(quantap_tone_crossfade_ab_seconds() * 1_000, 20, accuracy: 1e-9, "prose: 20 ms")
        XCTAssertEqual(Int(quantap_tone_crossfade_ab_frames(StreamFormat.cdRate)), 882)
        XCTAssertEqual(Int(quantap_tone_crossfade_ab_frames(1)), 1)
        XCTAssertEqual(Int(quantap_tone_crossfade_ab_frames(.nan)), 1)

        let n = 8
        let dry = (0..<n).map { Double($0) }
        var wetL = [Double](repeating: 100, count: n)
        var wetR = [Double](repeating: 200, count: n)
        func mix(_ phase: Double, _ target: Double, _ ramp: Int, frames: Int = n) -> Double {
            wetL.withUnsafeMutableBufferPointer { l in
                wetR.withUnsafeMutableBufferPointer { r in
                    dry.withUnsafeBufferPointer { d in
                        quantap_dsp_mix_ab(
                            l.baseAddress!, r.baseAddress!,
                            d.baseAddress!, d.baseAddress!,
                            Int32(frames), phase, target, Int32(ramp)
                        )
                    }
                }
            }
        }
        XCTAssertEqual(mix(0.3, 1, 4, frames: 0), 0.3)
        XCTAssertEqual(wetL, [Double](repeating: 100, count: n))
        XCTAssertEqual(mix(0, 0, 4), 0)
        XCTAssertEqual(wetL, [Double](repeating: 100, count: n))
        XCTAssertEqual(mix(1, 1, 4), 1)
        XCTAssertEqual(wetL, dry)
        XCTAssertEqual(wetR, dry)
        wetL = [Double](repeating: 100, count: n)
        wetR = [Double](repeating: 200, count: n)
        XCTAssertEqual(mix(.nan, 0, 4), 0)
        XCTAssertEqual(wetL, [Double](repeating: 100, count: n))
        XCTAssertEqual(mix(.infinity, 1, 4), 1)
        XCTAssertEqual(wetL, dry)
        wetL = [Double](repeating: 100, count: n)
        wetR = [Double](repeating: 200, count: n)
        XCTAssertEqual(mix(0, 1, 4), 1)
        for i in 0..<4 {
            let w = quantap_tone_crossfade_weight(Double(i + 1) / 4)
            XCTAssertEqual(wetL[i], 100 + w * (dry[i] - 100), accuracy: 1e-12, "L \(i)")
            XCTAssertEqual(wetR[i], 200 + w * (dry[i] - 200), accuracy: 1e-12, "R \(i)")
        }
        XCTAssertEqual(Array(wetL[4...]), Array(dry[4...]))
        XCTAssertEqual(Array(wetR[4...]), Array(dry[4...]))
        wetL = [Double](repeating: 100, count: n)
        wetR = [Double](repeating: 200, count: n)
        XCTAssertEqual(mix(1, 0, 4), 0)
        XCTAssertEqual(wetL[0], 100 + quantap_tone_crossfade_weight(0.75) * (dry[0] - 100), accuracy: 1e-12)
        XCTAssertEqual(wetL[3], 100, accuracy: 1e-12, "weight(0) leaves wet")
        XCTAssertEqual(Array(wetL[4...]), [Double](repeating: 100, count: 4))
        wetL = [Double](repeating: 100, count: n)
        wetR = [Double](repeating: 200, count: n)
        XCTAssertEqual(mix(0, 1, 32), 0.25, accuracy: 1e-12)
        XCTAssertEqual(mix(0.25, 0, 32), 0, accuracy: 1e-12)
        wetL = [Double](repeating: 100, count: n)
        wetR = [Double](repeating: 200, count: n)
        XCTAssertEqual(mix(0, 1, 0), 1)
        XCTAssertEqual(wetL, dry)
        XCTAssertEqual(mix(0, 0.7, 2), 1)
        XCTAssertEqual(mix(1, 0.2, 2), 0)
    }

    func makePipe() -> DSPLivePipeline? {
        DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 2,
            sampleRate: fs,
            blockFrames: block,
            truePeakLimit: false
        )
    }

    func runPipe(_ pipe: DSPLivePipeline, start: Int, bypass: Bool) -> [Float] {
        var src = [Float](repeating: 0, count: block * 2)
        let omega = 2 * Double.pi * 997 / fs
        for i in 0..<block {
            let x = Float(0.4 * sin(omega * Double(start + i)))
            src[i * 2] = x
            src[i * 2 + 1] = x
        }
        let words = DSPLiveWordFixtures.words(fromFloat: src, frames: block)
        var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
        var tone = [Float](repeating: 0, count: block * 2)
        words.withUnsafeBufferPointer { s in
            packed.withUnsafeMutableBufferPointer { d in
                tone.withUnsafeMutableBufferPointer { t in
                    _ = pipe.processWords(s.baseAddress!, packed24: d.baseAddress!, toneTap: t.baseAddress!, toneABBypass: bypass)
                }
            }
        }
        return stride(from: 0, to: block * 2, by: 2).map { tone[$0] }
    }
}

extension DSPToneCrossfadeTests {
    func testPipelineABToggleFadesInsteadOfStepping() {
        guard let ab = makePipe(), let wet = makePipe(), let dry = makePipe() else {
            return XCTFail("pipeline")
        }
        ab.adoptTone(trim(-12))
        wet.adoptTone(trim(-12))
        ab.resetRuntime()
        wet.resetRuntime()
        dry.resetRuntime()
        var pos = 0
        for _ in 0..<4 {
            _ = runPipe(ab, start: pos, bypass: false)
            _ = runPipe(wet, start: pos, bypass: false)
            _ = runPipe(dry, start: pos, bypass: false)
            pos += block
        }
        var abOut = [Float]()
        var dryOut = [Float]()
        var wetOut = [Float]()
        for _ in 0..<6 {
            abOut += runPipe(ab, start: pos, bypass: true)
            dryOut += runPipe(dry, start: pos, bypass: false)
            wetOut += runPipe(wet, start: pos, bypass: false)
            pos += block
        }
        XCTAssertEqual(abOut[0], wetOut[0], accuracy: 1e-5)
        XCTAssertEqual(Array(abOut.suffix(block)), Array(dryOut.suffix(block)))
        for i in 0..<abOut.count {
            let lo = min(wetOut[i], dryOut[i]) - 1e-6
            let hi = max(wetOut[i], dryOut[i]) + 1e-6
            XCTAssertGreaterThanOrEqual(abOut[i], lo, "\(i)")
            XCTAssertLessThanOrEqual(abOut[i], hi, "\(i)")
        }
        var maxStep: Float = 0
        var maxDryStep: Float = 0
        for i in 1..<abOut.count {
            maxStep = max(maxStep, abs(abOut[i] - abOut[i - 1]))
            maxDryStep = max(maxDryStep, abs(dryOut[i] - dryOut[i - 1]))
        }
        XCTAssertLessThanOrEqual(maxStep, maxDryStep * 1.02 + 1e-6, "no step at the toggle")

        _ = runPipe(ab, start: pos, bypass: false)
        _ = runPipe(wet, start: pos, bypass: false)
        pos += block
        var backAB = [Float]()
        var backWet = [Float]()
        for _ in 0..<5 {
            backAB += runPipe(ab, start: pos, bypass: false)
            backWet += runPipe(wet, start: pos, bypass: false)
            pos += block
        }
        XCTAssertEqual(Array(backAB.suffix(block)), Array(backWet.suffix(block)))
        ab.resetRuntime()
        dry.resetRuntime()
        let snapped = runPipe(ab, start: 0, bypass: true)
        let plain = runPipe(dry, start: 0, bypass: false)
        XCTAssertEqual(snapped, plain)
    }

    func testStageWarmGuardsAndZeroState() {
        for engine in DSPToneGraphicEngine.allCases {
            stageWarmGuardsAndZeroState(engine)
        }
    }

    func toneStatus(_ eq: DSPParametricEQ) -> QuantapToneStatus {
        var st = QuantapToneStatus()
        quantap_tone_eq_status(eq.runtime, &st)
        return st
    }

    func preferenceFFT(_ engine: DSPToneGraphicEngine) -> Int32 {
        engine == .fft ? 1 : 0
    }

    func bypassCrossfade(
        input: (l: [Double], r: [Double]),
        wet: (l: [Double], r: [Double]),
        fadePos: Int,
        fadeTotal: Int
    ) -> (l: [Double], r: [Double]) {
        let total = Double(max(fadeTotal, 1))
        var l = input.l
        var r = input.r
        for i in 0..<l.count {
            let w = quantap_tone_crossfade_weight(Double(fadePos + i + 1) / total)
            l[i] += w * (wet.l[i] - l[i])
            r[i] += w * (wet.r[i] - r[i])
        }
        return (l, r)
    }

    /// Distinct right IR so stereo warm-arm tests cannot pass by copying left.
    func stereoGraphicDesign() -> DSPToneDesign {
        var design = DSPToneDesign.make(curve: graphic(), sampleRate: fs)
        design.graphicIRR = Array(design.graphicIR.reversed())
        return design
    }

    func constant(_ value: Double, count: Int) -> (l: [Double], r: [Double]) {
        let samples = [Double](repeating: value, count: count)
        return (samples, samples)
    }

    func assertWarmAdoptMatchesPrimed(
        live: DSPParametricEQ,
        primed: DSPParametricEQ,
        bare: DSPParametricEQ,
        accuracy: Double,
        label: String
    ) {
        let fadeTotal = Int(quantap_tone_crossfade_frames(fs))
        var fadePos = 0
        var maxBare = 0.0
        for i in 0..<4 {
            let input = sine(start: 20_000 + i * block, frames: block)
            let wet = run(primed, input)
            let expect = bypassCrossfade(input: input, wet: wet, fadePos: fadePos, fadeTotal: fadeTotal)
            let got = run(live, input)
            XCTAssertEqual(maxAbsDelta(got.l, expect.l), 0, accuracy: accuracy, "\(label) L \(i)")
            XCTAssertEqual(maxAbsDelta(got.r, expect.r), 0, accuracy: accuracy, "\(label) R \(i)")
            let bareWet = run(bare, input)
            let bareMix = bypassCrossfade(input: input, wet: bareWet, fadePos: fadePos, fadeTotal: fadeTotal)
            maxBare = max(maxBare, maxAbsDelta(expect.l, bareMix.l))
            fadePos += block
        }
        XCTAssertLessThan(fadePos, fadeTotal, "\(label) prime still inside the ramp")
        XCTAssertTrue(live.isCrossfading, label)
        XCTAssertGreaterThan(maxBare, 1e-8, "\(label) warm changed the ramp")
        var guardN = 0
        while live.isCrossfading, guardN < 48 {
            let input = sine(start: 40_000 + guardN * block, frames: block)
            _ = run(primed, input)
            _ = run(live, input)
            guardN += 1
        }
        XCTAssertFalse(live.isCrossfading, label)
        let tail = sine(start: 80_000, frames: block)
        let got = run(live, tail)
        let want = run(primed, tail)
        XCTAssertEqual(maxAbsDelta(got.l, want.l), 0, accuracy: accuracy, "\(label) settled L")
        XCTAssertEqual(maxAbsDelta(got.r, want.r), 0, accuracy: accuracy, "\(label) settled R")
    }

    func stageWarmGuardsAndZeroState(_ engine: DSPToneGraphicEngine) {
        let eq = DSPParametricEQ(sampleRate: fs, graphicEngine: engine)
        var st = toneStatus(eq)
        XCTAssertEqual(st.graphicFFT, preferenceFFT(engine), "no IR: reports the preference")
        XCTAssertEqual(st.crossfading, Int32(0))
        XCTAssertEqual(st.warm, Int32(0))
        XCTAssertEqual(eq.processKind, "bypass")

        var holdL = [Double](repeating: 0.25, count: 8)
        var holdR = holdL
        holdL.withUnsafeMutableBufferPointer { lp in
            holdR.withUnsafeMutableBufferPointer { rp in
                eq.process(left: lp.baseAddress!, right: rp.baseAddress!, frames: 0)
                quantap_tone_eq_process(eq.runtime, lp.baseAddress!, rp.baseAddress!, 0)
                quantap_tone_eq_process(eq.runtime, lp.baseAddress!, rp.baseAddress!, -3)
            }
        }
        XCTAssertEqual(holdL, [Double](repeating: 0.25, count: 8), "frames ≤ 0 is a no-op")
        XCTAssertEqual(holdR, holdL)
        st = toneStatus(eq)
        XCTAssertEqual(st.warm, Int32(0))
        XCTAssertEqual(st.crossfading, Int32(0))

        let history = constant(0.25, count: 16)
        let bypassed = run(eq, history)
        XCTAssertEqual(bypassed.l, history.l, "bypass process leaves the buffer")
        XCTAssertEqual(bypassed.r, history.r)
        st = toneStatus(eq)
        XCTAssertEqual(st.crossfading, Int32(0))
        XCTAssertEqual(st.warm, Int32(1))

        let peakDesign = DSPToneDesign.make(curve: peak(), sampleRate: fs)
        eq.adopt(design: peakDesign)
        XCTAssertTrue(eq.hasPendingDesign)
        let primedSOS = DSPParametricEQ(sampleRate: fs, curve: peak())
        _ = run(primedSOS, history)
        let bareSOS = DSPParametricEQ(sampleRate: fs, curve: peak())
        assertWarmAdoptMatchesPrimed(live: eq, primed: primedSOS, bare: bareSOS, accuracy: 1e-9, label: "\(engine) SOS")
        eq.reset()
        let zeros = constant(0, count: 64)
        let silent = run(eq, zeros)
        XCTAssertEqual(silent.l, zeros.l, "reset zeros SOS — silence")
        XCTAssertEqual(silent.r, zeros.r)
        var impulse = zeros.l
        impulse[0] = 1
        let fresh = DSPParametricEQ(sampleRate: fs, curve: peak())
        let resetImpulse = run(eq, (impulse, impulse))
        let coldImpulse = run(fresh, (impulse, impulse))
        XCTAssertEqual(maxAbsDelta(resetImpulse.l, coldImpulse.l), 0, accuracy: 1e-12, "\(engine) zeroed SOS")
        XCTAssertEqual(maxAbsDelta(resetImpulse.r, coldImpulse.r), 0, accuracy: 1e-12, "\(engine) zeroed SOS R")

        let graphicDesign = DSPToneDesign.make(curve: graphic(), sampleRate: fs)
        XCTAssertEqual(graphicDesign.graphicIR.count, 2_048)
        let liveGraphic = DSPParametricEQ(sampleRate: fs, graphicEngine: engine)
        _ = run(liveGraphic, history)
        liveGraphic.adopt(design: graphicDesign)
        XCTAssertEqual(toneStatus(liveGraphic).graphicFFT, preferenceFFT(engine), "\(engine) graphic")
        let primedGraphic = DSPParametricEQ(sampleRate: fs, graphicEngine: .timeDomain)
        primedGraphic.adopt(design: graphicDesign)
        _ = run(primedGraphic, history)
        let bareGraphic = DSPParametricEQ(sampleRate: fs, graphicEngine: .timeDomain)
        bareGraphic.adopt(design: graphicDesign)
        let graphicAccuracy = engine == .fft ? 1e-9 : 1e-11
        assertWarmAdoptMatchesPrimed(
            live: liveGraphic,
            primed: primedGraphic,
            bare: bareGraphic,
            accuracy: graphicAccuracy,
            label: "\(engine) short-history"
        )

        let stereo = stereoGraphicDesign()
        XCTAssertEqual(stereo.graphicIRR.count, stereo.graphicIR.count)
        XCTAssertGreaterThan(maxAbsDelta(stereo.graphicIR, stereo.graphicIRR), 1e-6)
        let liveStereo = DSPParametricEQ(sampleRate: fs, graphicEngine: engine)
        _ = run(liveStereo, history)
        liveStereo.adopt(design: stereo)
        let primedStereo = DSPParametricEQ(sampleRate: fs, graphicEngine: .timeDomain)
        primedStereo.adopt(design: stereo)
        _ = run(primedStereo, history)
        let bareStereo = DSPParametricEQ(sampleRate: fs, graphicEngine: .timeDomain)
        bareStereo.adopt(design: stereo)
        assertWarmAdoptMatchesPrimed(
            live: liveStereo,
            primed: primedStereo,
            bare: bareStereo,
            accuracy: graphicAccuracy,
            label: "\(engine) stereo short-history"
        )

        let serial = DSPParametricEQ(sampleRate: fs, graphicEngine: engine)
        serial.adopt(design: graphicDesign)
        XCTAssertEqual(toneStatus(serial).graphicFFT, preferenceFFT(engine))
        _ = run(serial, sine(start: 0, frames: block))
        serial.adopt(design: peakDesign)
        XCTAssertEqual(toneStatus(serial).graphicFFT, preferenceFFT(engine), "\(engine) preference through pending SOS")
        var guardN = 0
        repeat {
            _ = run(serial, sine(start: 3_000 + guardN * block, frames: block))
            guardN += 1
        } while (serial.hasPendingDesign || serial.isCrossfading) && guardN < 48
        XCTAssertFalse(serial.hasPendingDesign)
        XCTAssertFalse(serial.isCrossfading)
        XCTAssertEqual(toneStatus(serial).graphicFFT, preferenceFFT(engine), "\(engine) preference through SOS")
        _ = run(serial, constant(0.9, count: 64))
        var remain = Int(quantap_tone_crossfade_history_frames(fs))
        while remain > 0 {
            let n = min(block, remain)
            _ = run(serial, constant(0, count: n))
            remain -= n
        }
        var other = graphic()
        other.graphicNodes[1].db = 4
        let next = DSPToneDesign.make(curve: other, sampleRate: fs)
        XCTAssertGreaterThan(maxAbsDelta(graphicDesign.graphicIR, next.graphicIR), 1e-4)
        serial.adopt(design: next)
        XCTAssertEqual(toneStatus(serial).graphicFFT, preferenceFFT(engine), "\(engine) new graphic")
        guardN = 0
        repeat {
            _ = run(serial, constant(0, count: block))
            guardN += 1
        } while (serial.hasPendingDesign || serial.isCrossfading) && guardN < 48
        XCTAssertFalse(serial.hasPendingDesign)
        XCTAssertFalse(serial.isCrossfading, "\(engine) graphic settled from a zero tail")
        let heard = run(serial, (impulse, impulse))
        XCTAssertEqual(maxAbsDelta(heard.l, Array(next.graphicIR.prefix(64))), 0, accuracy: 1e-11, "\(engine) fresh state, new kernel")
        XCTAssertEqual(maxAbsDelta(heard.r, Array(next.graphicIR.prefix(64))), 0, accuracy: 1e-11, "\(engine) fresh state, right ear")
    }

    func testDesignMagnitudeCoversEveryShape() {
        let off = DSPToneDesign.make(curve: .default, sampleRate: fs)
        XCTAssertEqual(off.magnitudeDb(atHz: 1_000), 0)
        let g = DSPToneDesign.make(curve: graphic(), sampleRate: fs)
        XCTAssertEqual(g.magnitudeDb(atHz: 1_000), -3, accuracy: 0.01)
        var dead = g
        dead.trimGain = 0
        XCTAssertEqual(dead.magnitudeDb(atHz: 1_000), -120)
        let p = DSPToneDesign.make(curve: peak(), sampleRate: fs)
        XCTAssertEqual(p.magnitudeDb(atHz: 1_000), 6, accuracy: 0.35)
        var quiet = p
        quiet.trimGain = 1e-13
        XCTAssertEqual(quiet.magnitudeDb(atHz: 1_000), -120)
        let t = DSPToneDesign.make(curve: trim(-6), sampleRate: fs)
        XCTAssertEqual(t.magnitudeDb(atHz: 1_000), -6, accuracy: 1e-9)
    }
}
