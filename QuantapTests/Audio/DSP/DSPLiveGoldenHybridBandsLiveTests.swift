@testable import Quantap
import XCTest

extension DSPLiveGoldenTests {
    func testHybridBandsLiveBlockHasNoDropouts() {
        guard let pipe = DSPLivePipeline(
            phase: .hybridBands,
            filterLength: liveTaps,
            multiplier: liveL,
            sampleRate: liveRate
        ) else {
            return XCTFail("live hybrid bands")
        }
        var inL = [Double](repeating: 0, count: liveBlock)
        var inR = [Double](repeating: 0, count: liveBlock)
        var outL = [Double](repeating: 0, count: pipe.outFrames)
        var outR = [Double](repeating: 0, count: pipe.outFrames)
        var stitched: [Double] = []
        var n = 0
        for _ in 0..<12 {
            for i in 0..<liveBlock {
                inL[i] = 0.4 * sin(2.0 * Double.pi * 1_000.0 * Double(n) / liveRate)
                inR[i] = inL[i]
                n += 1
            }
            render(pipe, inL, inR, &outL, &outR)
            XCTAssertTrue(outL.allSatisfy(\.isFinite))
            stitched.append(contentsOf: outL)
        }
        let warmup = min(stitched.count / 2, (liveTaps + DSPCrossover.defaultTapCount) * liveL)
        let body = Array(stitched.dropFirst(warmup))
        XCTAssertGreaterThan(body.count, liveBlock * liveL)
        let rms = sqrt(body.reduce(0) { $0 + $1 * $1 } / Double(body.count))
        XCTAssertGreaterThan(rms, 0.05, "live bands RMS \(rms)")
        var run = 0
        var maxRun = 0
        for s in body {
            if abs(s) < 1e-4 {
                run += 1
                maxRun = max(maxRun, run)
            } else {
                run = 0
            }
        }
        XCTAssertLessThan(maxRun, 32, "near-zero run \(maxRun) looks like a dropout")
    }

    func testHybridBandsSoloDeltaMatchesTransientAtLiveSize() {
        guard let bands = DSPLivePipeline(
            phase: .hybridBands,
            filterLength: liveTaps,
            multiplier: liveL,
            sampleRate: liveRate,
            soloDelta: true
        ), let trans = DSPLivePipeline(
            phase: .hybridTransient,
            filterLength: liveTaps,
            multiplier: liveL,
            sampleRate: liveRate,
            soloDelta: true
        ), let music = DSPLivePipeline(
            phase: .hybridBands,
            filterLength: liveTaps,
            multiplier: liveL,
            sampleRate: liveRate,
            soloDelta: false
        ) else {
            return XCTFail("live bands solo delta alloc")
        }
        var inL = [Double](repeating: 0, count: liveBlock)
        var inR = [Double](repeating: 0, count: liveBlock)
        var outB = [Double](repeating: 0, count: bands.outFrames)
        var outT = [Double](repeating: 0, count: trans.outFrames)
        var outM = [Double](repeating: 0, count: music.outFrames)
        var scratch = [Double](repeating: 0, count: music.outFrames)
        var n = 0
        for b in 0..<4 {
            for i in 0..<liveBlock {
                let s = 0.3 * sin(2.0 * Double.pi * 1_000.0 * Double(n) / liveRate)
                inL[i] = s
                inR[i] = s
                n += 1
            }
            render(bands, inL, inR, &outB, &scratch)
            render(trans, inL, inR, &outT, &scratch)
            render(music, inL, inR, &outM, &scratch)
            XCTAssertTrue(outB.allSatisfy(\.isFinite))
            if b < 3 { continue }
            var maxDiff = 0.0
            for i in 0..<outB.count {
                maxDiff = max(maxDiff, abs(outB[i] - outT[i]))
            }
            XCTAssertEqual(
                maxDiff,
                0,
                accuracy: 1e-9,
                "live bands solo delta must match full-signal ringing residual, maxDiff=\(maxDiff)"
            )
            let musicE = outM.reduce(0) { $0 + $1 * $1 }
            let deltaE = outB.reduce(0) { $0 + $1 * $1 }
            XCTAssertGreaterThan(musicE, 1e-6)
            XCTAssertLessThan(deltaE, musicE * 0.5, "live solo delta energy \(deltaE) looks like the music \(musicE)")
            let peakMusic = outM.map { abs($0) }.max() ?? 0
            let meanDelta = outB.reduce(0, +) / Double(outB.count)
            XCTAssertLessThan(
                abs(meanDelta),
                max(peakMusic * 0.05, 1e-4),
                "settled sine DC of live solo delta \(meanDelta) looks like the sine"
            )
        }
    }

    func testSoloDeltaOnLiveHybridIsNotTheMusic() {
        guard let music = DSPLivePipeline(
            phase: .hybridTransient,
            filterLength: liveTaps,
            multiplier: liveL,
            sampleRate: liveRate
        ), let delta = DSPLivePipeline(
            phase: .hybridTransient,
            filterLength: liveTaps,
            multiplier: liveL,
            sampleRate: liveRate,
            soloDelta: true
        ) else {
            return XCTFail("solo delta alloc")
        }
        var inL = [Double](repeating: 0, count: liveBlock)
        var inR = [Double](repeating: 0, count: liveBlock)
        var outM = [Double](repeating: 0, count: music.outFrames)
        var outD = [Double](repeating: 0, count: delta.outFrames)
        var scratch = [Double](repeating: 0, count: music.outFrames)
        for b in 0..<3 {
            for i in 0..<liveBlock {
                let n = b * liveBlock + i
                inL[i] = 0.3 * sin(2.0 * Double.pi * 440.0 * Double(n) / liveRate)
                inR[i] = inL[i]
            }
            render(music, inL, inR, &outM, &scratch)
            render(delta, inL, inR, &outD, &scratch)
        }
        let musicE = outM.reduce(0) { $0 + $1 * $1 }
        let deltaE = outD.reduce(0) { $0 + $1 * $1 }
        XCTAssertGreaterThan(musicE, 1e-8)
        XCTAssertNotEqual(musicE, deltaE, accuracy: musicE * 0.05)
    }
}

extension DSPLiveGoldenTests {
    func testTransientDetectorStaysLowOnLoudSettledSine() {
        let sr = liveRate
        let n = liveBlock
        var sine = [Double](repeating: 0, count: n)
        var mix = [Double](repeating: 0, count: n)
        let det = quantap_transient_detector_create()
        defer { quantap_transient_detector_destroy(det) }
        let warmupBlocks = Int(0.25 * sr / Double(n)) + 4
        var t = 0
        for _ in 0..<warmupBlocks {
            for i in 0..<n {
                sine[i] = 0.5 * sin(2.0 * Double.pi * 1_000.0 * Double(t) / sr)
                t += 1
            }
            sine.withUnsafeBufferPointer { p in
                mix.withUnsafeMutableBufferPointer { m in
                    quantap_transient_detector_process(det, p.baseAddress!, p.baseAddress!, Int32(n), sr, m.baseAddress!)
                }
            }
        }
        let settled = mix.reduce(0, +) / Double(mix.count)
        let peak = mix.max() ?? 0
        XCTAssertLessThan(settled, 0.05, "loud sine settled mix \(settled)")
        XCTAssertLessThan(peak, 0.15, "loud sine mix peak \(peak) — detector chatter")
    }

    func testHybridTransientLiveBlockSeamsWithMixHeldOff() {
        guard let rt = DSPHybridRuntime(
            phase: .hybridTransient,
            filterLength: liveTaps,
            blockFrames: liveBlock,
            multiplier: liveL,
            sampleRate: liveRate
        ) else {
            return XCTFail("live hybrid alloc")
        }
        var input = [Double](repeating: 0, count: liveBlock)
        var outL = [Double](repeating: 0, count: rt.outFrames)
        var outR = [Double](repeating: 0, count: rt.outFrames)
        let mixOff = [Double](repeating: 0, count: liveBlock)
        var prevTail = 0.0
        var maxSeam = 0.0
        var maxInterior = 0.0
        var n = 0
        let blocks = 8
        for b in 0..<blocks {
            for i in 0..<liveBlock {
                input[i] = 0.4 * sin(2.0 * Double.pi * 1_000.0 * Double(n) / liveRate)
                n += 1
            }
            renderHybrid(rt, input, &outL, &outR, mixTap: mixOff)
            XCTAssertTrue(outL.allSatisfy(\.isFinite))
            if b >= 3 {
                maxSeam = max(maxSeam, abs(outL[0] - prevTail))
                for i in 1..<outL.count {
                    maxInterior = max(maxInterior, abs(outL[i] - outL[i - 1]))
                }
            }
            prevTail = outL[outL.count - 1]
        }
        XCTAssertGreaterThan(maxInterior, 1e-6)
        XCTAssertLessThan(maxSeam, max(maxInterior * 3, 0.02), "block seam jump \(maxSeam) vs in-block \(maxInterior)")
    }

    /// Forced Source-rate attack ramp, live block. ZOH mix (or TAP-now mix) spikes
    /// the output relative to linear; lerp + delayed mix must not.
    func testHybridTransientMixRampHasNoZipperSpike() {
        guard let rt = DSPHybridRuntime(
            phase: .hybridTransient,
            filterLength: liveTaps,
            blockFrames: liveBlock,
            multiplier: liveL,
            sampleRate: liveRate
        ) else {
            return XCTFail("live hybrid alloc")
        }
        XCTAssertEqual(rt.blockFrames, liveBlock)
        XCTAssertEqual(rt.multiplier, liveL)
        let linPeak = rt.mixDelayLength
        XCTAssertGreaterThan(linPeak, liveL)

        var input = [Double](repeating: 0, count: liveBlock)
        var outL = [Double](repeating: 0, count: rt.outFrames)
        var outR = [Double](repeating: 0, count: rt.outFrames)
        let mixOff = [Double](repeating: 0, count: liveBlock)
        let settle = liveTaps / liveBlock + 3
        var n = 0
        for _ in 0..<settle {
            for i in 0..<liveBlock {
                input[i] = 0.4 * sin(2.0 * Double.pi * 1_000.0 * Double(n) / liveRate)
                n += 1
            }
            renderHybrid(rt, input, &outL, &outR, mixTap: mixOff)
        }

        let atk = 1.0 - exp(-1.0 / (0.002 * liveRate))
        var mixTap = [Double](repeating: 0, count: liveBlock)
        var mixState = 0.0
        var maxTapStep = 0.0
        for i in 0..<liveBlock {
            let prev = mixState
            mixState += atk * (1.0 - mixState)
            mixTap[i] = mixState
            maxTapStep = max(maxTapStep, abs(mixState - prev))
        }
        XCTAssertGreaterThan(maxTapStep, 1e-4)
        XCTAssertLessThan(maxTapStep, 0.05, "TAP attack must ramp, not jump (\(maxTapStep))")

        for i in 0..<liveBlock {
            input[i] = 0.4 * sin(2.0 * Double.pi * 1_000.0 * Double(n) / liveRate)
            n += 1
        }
        renderHybrid(rt, input, &outL, &outR, mixTap: mixTap)

        let delayN = min(linPeak, outL.count)
        let preMix = rt.mixDelayed[0..<delayN].map { abs($0) }.max() ?? 0
        XCTAssertLessThan(preMix, 0.02, "mix at TAP-now: delayed mix already \(preMix) before linear peak")

        let rampStart = delayN
        let rampEnd = min(outL.count, rampStart + Int(0.002 * liveRate) * liveL)
        XCTAssertGreaterThan(rampEnd - rampStart, liveL * 4)

        var maxHy = 0.0
        var maxLin = 0.0
        var maxMixJump = 0.0
        for i in (rampStart + 1)..<rampEnd {
            maxHy = max(maxHy, abs(outL[i] - outL[i - 1]))
            maxLin = max(maxLin, abs(rt.linOutL[i] - rt.linOutL[i - 1]))
            maxMixJump = max(maxMixJump, abs(rt.mixDelayed[i] - rt.mixDelayed[i - 1]))
        }
        let maxZOH = maxTapStep
        XCTAssertLessThan(maxMixJump, maxZOH * 0.51 + 1e-12, "mix ZOH zipper: Δmix \(maxMixJump) vs TAP step \(maxZOH)")
        XCTAssertLessThan(maxHy, max(maxLin * 2.5, 0.03), "mix-ramp output spike \(maxHy) vs linear \(maxLin)")
    }

    func testHybridTransientAlignedMinTracksLinearOnSettledSine() {
        guard let rt = DSPHybridRuntime(
            phase: .hybridTransient,
            filterLength: liveTaps,
            blockFrames: liveBlock,
            multiplier: liveL,
            sampleRate: liveRate
        ) else {
            return XCTFail("live hybrid alloc")
        }
        var input = [Double](repeating: 0, count: liveBlock)
        var outL = [Double](repeating: 0, count: rt.outFrames)
        var outR = [Double](repeating: 0, count: rt.outFrames)
        let mixOff = [Double](repeating: 0, count: liveBlock)
        var n = 0
        let settle = liveTaps / liveBlock + 3
        for _ in 0..<settle {
            for i in 0..<liveBlock {
                input[i] = 0.4 * sin(2.0 * Double.pi * 1_000.0 * Double(n) / liveRate)
                n += 1
            }
            renderHybrid(rt, input, &outL, &outR, mixTap: mixOff)
        }
        var eLin = 0.0
        var eDiff = 0.0
        var eMin = 0.0
        for i in 0..<rt.outFrames {
            eLin += rt.linOutL[i] * rt.linOutL[i]
            eMin += rt.alignedL[i] * rt.alignedL[i]
            let d = rt.linOutL[i] - rt.alignedL[i]
            eDiff += d * d
        }
        let rel = sqrt(eDiff / max(eLin, 1e-18))
        let gain = sqrt(eMin / max(eLin, 1e-18))
        var bestLag = 0
        var bestRel = rel
        let maxLag = liveL * 2
        for lag in -maxLag...maxLag {
            if lag == 0 { continue }
            var acc = 0.0
            var nAcc = 0
            for i in 0..<rt.outFrames {
                let j = i + lag
                if j < 0 || j >= rt.outFrames { continue }
                let d = rt.linOutL[i] - rt.alignedL[j]
                acc += d * d
                nAcc += 1
            }
            guard nAcc > rt.outFrames / 2 else { continue }
            let r = sqrt(acc / max(eLin * Double(nAcc) / Double(rt.outFrames), 1e-18))
            if r < bestRel {
                bestRel = r
                bestLag = lag
            }
        }
        XCTAssertEqual(gain, 1.0, accuracy: 0.05, "aligned min gain \(gain) vs linear")
        XCTAssertLessThan(
            abs(bestLag),
            liveL + 1,
            "peak alignment off by \(bestLag) HR samples (bestRel=\(bestRel), lag0=\(rel), gain=\(gain))"
        )
        XCTAssertLessThan(bestRel, 0.08, "best-lag lin vs aligned min RMS \(bestRel) lag=\(bestLag) lag0=\(rel)")
    }

    func renderHybrid(
        _ rt: DSPHybridRuntime,
        _ input: [Double],
        _ outL: inout [Double],
        _ outR: inout [Double],
        mixTap: [Double]? = nil
    ) {
        input.withUnsafeBufferPointer { l in
            input.withUnsafeBufferPointer { r in
                outL.withUnsafeMutableBufferPointer { ol in
                    outR.withUnsafeMutableBufferPointer { or in
                        if let mixTap {
                            mixTap.withUnsafeBufferPointer { m in
                                _ = rt.render(
                                    inL: l.baseAddress!,
                                    inR: r.baseAddress!,
                                    outL: ol.baseAddress!,
                                    outR: or.baseAddress!,
                                    soloDelta: false,
                                    mixTapOverride: m.baseAddress
                                )
                            }
                        } else {
                            _ = rt.render(
                                inL: l.baseAddress!,
                                inR: r.baseAddress!,
                                outL: ol.baseAddress!,
                                outR: or.baseAddress!,
                                soloDelta: false
                            )
                        }
                    }
                }
            }
        }
    }

    func render(
        _ pipe: DSPLivePipeline,
        _ inL: [Double],
        _ inR: [Double],
        _ outL: inout [Double],
        _ outR: inout [Double]
    ) {
        inL.withUnsafeBufferPointer { l in
            inR.withUnsafeBufferPointer { r in
                outL.withUnsafeMutableBufferPointer { ol in
                    outR.withUnsafeMutableBufferPointer { or in
                        _ = pipe.render(inL: l.baseAddress!, inR: r.baseAddress!, outL: ol.baseAddress!, outR: or.baseAddress!)
                    }
                }
            }
        }
    }

    func rmsDiff(_ a: [Double], _ b: [Double], _ range: Range<Int>) -> Double {
        var acc = 0.0
        var n = 0
        for i in range {
            let d = a[i] - b[i]
            acc += d * d
            n += 1
        }
        return n == 0 ? 0 : sqrt(acc / Double(n))
    }
}
