@testable import Quantap
import XCTest

extension DSPHybridGoldenTests {
    func testHybridBandsSoloDeltaMatchesFullSignalNotCrossover() {
        let taps = 255
        let block = DSPLive.blockFrames
        let l = 2
        let sr = DSPLive.fallbackRate
        guard let bands = DSPHybridRuntime(
            phase: .hybridBands,
            filterLength: taps,
            blockFrames: block,
            multiplier: l,
            sampleRate: sr
        ), let trans = DSPHybridRuntime(
            phase: .hybridTransient,
            filterLength: taps,
            blockFrames: block,
            multiplier: l,
            sampleRate: sr
        ), let music = DSPHybridRuntime(
            phase: .hybridBands,
            filterLength: taps,
            blockFrames: block,
            multiplier: l,
            sampleRate: sr
        ) else {
            return XCTFail("hybrid alloc")
        }

        let linK = DSPSincKernel.make(length: taps, multiplier: l)
        let minK = DSPSincKernel.makeLive(length: taps, multiplier: l)
        guard let splitLin = quantap_interpolator_create(taps, block, l), let splitMin = quantap_interpolator_create(taps, block, l) else {
            return XCTFail("split-path alloc")
        }
        defer { quantap_interpolator_destroy(splitLin) }
        defer { quantap_interpolator_destroy(splitMin) }
        quantap_interpolator_load_kernel(splitLin, linK, taps)
        minK.withUnsafeBufferPointer { buf in
            guard let base = buf.baseAddress else { return }
            quantap_interpolator_load_kernel(splitMin, base, taps)
        }
        let xo = DSPCrossover(sampleRate: sr)
        xo.reserve(frames: block)
        let splitDelay = DSPIntegerDelay(length: max(0, DSPSincKernel.peakIndex(linK) - DSPSincKernel.peakIndex(minK)))

        let outN = block * l
        var input = [Double](repeating: 0, count: block)
        var bandsD = [Double](repeating: 0, count: outN)
        var transD = [Double](repeating: 0, count: outN)
        var musicO = [Double](repeating: 0, count: outN)
        var scratch = [Double](repeating: 0, count: outN)
        var low = [Double](repeating: 0, count: block)
        var high = [Double](repeating: 0, count: block)
        var splitLinOut = [Double](repeating: 0, count: outN)
        var splitMinOut = [Double](repeating: 0, count: outN)
        var splitAligned = [Double](repeating: 0, count: outN)
        var splitDelta = [Double](repeating: 0, count: outN)

        let warmup = 3
        var n = 0
        for b in 0..<(warmup + 1) {
            for i in 0..<block {
                input[i] = 0.35 * sin(2.0 * Double.pi * 1_000.0 * Double(n) / sr)
                n += 1
            }
            renderHybrid(bands, input, &bandsD, &scratch, soloDelta: true)
            renderHybrid(trans, input, &transD, &scratch, soloDelta: true)
            renderHybrid(music, input, &musicO, &scratch, soloDelta: false)
            input.withUnsafeBufferPointer { inP in
                low.withUnsafeMutableBufferPointer { lo in
                    high.withUnsafeMutableBufferPointer { hi in
                        xo.split(input: inP.baseAddress!, frames: block, low: lo.baseAddress!, high: hi.baseAddress!)
                    }
                }
            }
            quantap_interpolator_process(splitLin, low, &splitLinOut)
            quantap_interpolator_process(splitMin, high, &splitMinOut)
            splitMinOut.withUnsafeBufferPointer { src in
                splitAligned.withUnsafeMutableBufferPointer { dst in
                    splitDelay.process(input: src.baseAddress!, output: dst.baseAddress!, frames: outN)
                }
            }
            for i in 0..<outN {
                splitDelta[i] = splitLinOut[i] - splitAligned[i]
            }
            XCTAssertTrue(bandsD.allSatisfy(\.isFinite))
            if b < warmup { continue }

            var matchTrans = 0.0
            var matchSplit = 0.0
            for i in 0..<outN {
                matchTrans = max(matchTrans, abs(bandsD[i] - transD[i]))
                matchSplit = max(matchSplit, abs(bandsD[i] - splitDelta[i]))
            }
            XCTAssertEqual(
                matchTrans,
                0,
                accuracy: 1e-9,
                "bands solo delta must match full-signal ringing residual (vs transients), maxDiff=\(matchTrans)"
            )
            XCTAssertGreaterThan(matchSplit, 1e-3, "bands-with-split delta should not equal full-signal delta (maxDiff=\(matchSplit))")

            let musicE = musicO.reduce(0) { $0 + $1 * $1 }
            let deltaE = bandsD.reduce(0) { $0 + $1 * $1 }
            XCTAssertGreaterThan(musicE, 1e-6)
            XCTAssertLessThan(deltaE, musicE * 0.5, "solo delta energy \(deltaE) looks like complementary music \(musicE)")
            let peakMusic = musicO.map { abs($0) }.max() ?? 0
            let meanDelta = bandsD.reduce(0, +) / Double(outN)
            XCTAssertLessThan(
                abs(meanDelta),
                max(peakMusic * 0.05, 1e-4),
                "settled sine DC of solo delta \(meanDelta) looks like the sine"
            )
        }
    }

    /// Live Hybrid: transients glitched because mix followed TAP-now while the
    /// interpolators still held N/2 of previous audio. Hold is 40 ms; at 1M taps
    /// that is long gone before the aligned impulse arrives. Tiny 31-tap goldens
    /// have hold >> delay, so they stay green. This fixture flips it: hold << D.
    func testHybridTransientMixWaitsForLinearGroupDelay() {
        let taps = 2_047
        let block = 64
        let l = 2
        let sr = 8_000.0
        let linK = DSPSincKernel.make(length: taps, multiplier: l)
        let linPeak = DSPSincKernel.peakIndex(linK)
        let holdTap = max(1, Int(0.040 * sr))
        let holdHR = holdTap * l
        XCTAssertGreaterThan(linPeak, holdHR, "fixture must have D > hold so TAP-now mix would miss the impulse")

        guard let rt = DSPHybridRuntime(
            phase: .hybridTransient,
            filterLength: taps,
            blockFrames: block,
            multiplier: l,
            sampleRate: sr
        ) else {
            return XCTFail("hybrid alloc")
        }
        XCTAssertEqual(rt.mixDelayLength, linPeak)
        guard let linDSP = quantap_interpolator_create(taps, block, l) else {
            return XCTFail("linear alloc")
        }
        defer { quantap_interpolator_destroy(linDSP) }
        quantap_interpolator_load_kernel(linDSP, linK, taps)

        let warmupBlocks = Int(0.25 * sr / Double(block)) + 2
        let settleBlocks = taps / block + 2
        let afterBlocks = (linPeak + holdHR) / (block * l) + 6
        let totalBlocks = warmupBlocks + settleBlocks + 1 + afterBlocks
        let clickBlock = warmupBlocks + settleBlocks

        var input = [Double](repeating: 0, count: block)
        var hyL = [Double](repeating: 0, count: block * l)
        var hyR = [Double](repeating: 0, count: block * l)
        var linOut = [Double](repeating: 0, count: block * l)
        var hybrid: [Double] = []
        var linear: [Double] = []
        hybrid.reserveCapacity(totalBlocks * block * l)
        linear.reserveCapacity(totalBlocks * block * l)

        var n = 0
        for b in 0..<totalBlocks {
            for i in 0..<block {
                input[i] = 0.2 * sin(2.0 * Double.pi * 440.0 * Double(n) / sr)
                n += 1
            }
            if b == clickBlock {
                input[0] = 4.0
            }
            renderHybrid(rt, input, &hyL, &hyR)
            quantap_interpolator_process(linDSP, input, &linOut)
            XCTAssertTrue(hyL.allSatisfy(\.isFinite))
            hybrid.append(contentsOf: hyL)
            linear.append(contentsOf: linOut)
        }

        let clickHR = clickBlock * block * l
        XCTAssertGreaterThan(clickHR, holdHR)
        let windowPre = (clickHR - holdHR)..<clickHR
        let windowA = clickHR..<(clickHR + holdHR)
        let windowBStart = clickHR + linPeak
        let windowB = windowBStart..<(windowBStart + min(holdHR / 2, 256))
        XCTAssertLessThan(windowA.upperBound, windowB.lowerBound)
        XCTAssertLessThan(windowB.upperBound, hybrid.count)

        let errPre = rmsDiff(hybrid, linear, windowPre)
        let errA = rmsDiff(hybrid, linear, windowA)
        let errB = rmsDiff(hybrid, linear, windowB)
        XCTAssertEqual(
            errA,
            errPre,
            accuracy: max(errPre * 0.5, 1e-5),
            "mix applied at TAP-now: hybrid left linear right after the click (errA=\(errA) vs pre \(errPre))"
        )
        XCTAssertGreaterThan(
            errB,
            max(errPre, 1e-6) * 20,
            "mix never reached the aligned impulse: hybrid stayed linear at D (errB=\(errB), pre \(errPre))"
        )
    }

    func testHybridClickSketchStaysLinearInWait() {
        let n = 129
        let lin = DSPSincKernel.make(length: n, multiplier: 4, phase: .linear)
        let minp = DSPSincKernel.make(length: n, multiplier: 4, phase: .minimum)
        let peak = DSPSincKernel.peakIndex(lin)
        let shift = peak - DSPSincKernel.peakIndex(minp)
        let aligned: [Double]
        if shift >= 0 {
            let pad = min(shift, minp.count)
            aligned = Array(repeating: 0, count: pad) + Array(minp.dropLast(pad))
        } else {
            let drop = min(-shift, minp.count)
            aligned = Array(minp.dropFirst(drop)) + Array(repeating: 0, count: drop)
        }
        let mix = DSPSincKernel.delayedClickMix(length: n, peakIndex: peak)
        let combined = DSPSincKernel.clickCombined(linear: lin, alignedMin: aligned)
        XCTAssertEqual(mix.count, n)
        XCTAssertEqual(combined.count, n)
        XCTAssertTrue(mix.allSatisfy(\.isFinite))
        XCTAssertTrue(combined.allSatisfy(\.isFinite))

        let waitEnd = max(peak / 2, 1)
        let waitMix = mix[0..<waitEnd].max() ?? 1
        XCTAssertLessThan(waitMix, 0.2, "pre-echo mix should stay linear")
        XCTAssertGreaterThan(mix[peak], 0.5, "click mix should be high at the peak")

        let wait = 0..<waitEnd
        let hit = peak..<min(peak + 8, n)
        let waitLin = rmsDiff(combined, lin, wait)
        let waitMin = rmsDiff(combined, aligned, wait)
        XCTAssertLessThan(waitLin, waitMin, "wait should follow linear, not min-phase")
        let hitMin = rmsDiff(combined, aligned, hit)
        let hitLin = rmsDiff(combined, lin, hit)
        XCTAssertLessThan(hitMin, hitLin, "hit should lean min-phase, not linear")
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

    func renderHybrid(
        _ rt: DSPHybridRuntime,
        _ input: [Double],
        _ outL: inout [Double],
        _ outR: inout [Double],
        soloDelta: Bool = false,
        mixTapOverride: [Double]? = nil
    ) {
        input.withUnsafeBufferPointer { l in
            input.withUnsafeBufferPointer { r in
                outL.withUnsafeMutableBufferPointer { ol in
                    outR.withUnsafeMutableBufferPointer { or in
                        if let mixTapOverride {
                            mixTapOverride.withUnsafeBufferPointer { m in
                                _ = rt.render(
                                    inL: l.baseAddress!,
                                    inR: r.baseAddress!,
                                    outL: ol.baseAddress!,
                                    outR: or.baseAddress!,
                                    soloDelta: soloDelta,
                                    mixTapOverride: m.baseAddress
                                )
                            }
                        } else {
                            _ = rt.render(
                                inL: l.baseAddress!,
                                inR: r.baseAddress!,
                                outL: ol.baseAddress!,
                                outR: or.baseAddress!,
                                soloDelta: soloDelta
                            )
                        }
                    }
                }
            }
        }
    }
}

extension DSPHybridGoldenTests {
    func testTransientDetectorStaysLowOnSineAndRisesOnImpulse() {
        let sr = StreamFormat.cdRate
        let n = 2_048
        var sine = [Double](repeating: 0, count: n)
        for i in 0..<n {
            sine[i] = 0.2 * sin(2.0 * Double.pi * 440.0 * Double(i) / sr)
        }
        let det = quantap_transient_detector_create()
        defer { quantap_transient_detector_destroy(det) }
        var mix = [Double](repeating: 0, count: n)
        let warmupBlocks = Int(0.25 * sr / Double(n)) + 2
        for _ in 0..<warmupBlocks {
            sine.withUnsafeBufferPointer { p in
                mix.withUnsafeMutableBufferPointer { m in
                    quantap_transient_detector_process(det, p.baseAddress!, p.baseAddress!, Int32(n), sr, m.baseAddress!)
                }
            }
        }
        let settled = mix.suffix(256).reduce(0, +) / 256.0
        XCTAssertLessThan(settled, 0.25, "settled mix \(settled)")

        var click = sine
        let clickIndex = 100
        click[clickIndex] = 4.0
        click.withUnsafeBufferPointer { p in
            mix.withUnsafeMutableBufferPointer { m in
                quantap_transient_detector_process(det, p.baseAddress!, p.baseAddress!, Int32(n), sr, m.baseAddress!)
            }
        }
        let peakMix = mix[clickIndex..<(clickIndex + 200)].max() ?? 0
        XCTAssertGreaterThan(peakMix, 0.5, "peakMix \(peakMix)")
        XCTAssertLessThan(mix[clickIndex], 0.15, "mix jumped 0→\(mix[clickIndex]) in one TAP sample (attack missing before upsample)")
        XCTAssertGreaterThan(mix[clickIndex], 0.001)
    }

    func testHybridRuntimeAlignsMinPhasePeakToLinear() {
        let n = 31
        let m = 2
        let lin = DSPSincKernel.make(length: n, multiplier: m)
        let minp = DSPSincKernel.makeLive(length: n, multiplier: m)
        let d = DSPSincKernel.peakIndex(lin) - DSPSincKernel.peakIndex(minp)
        XCTAssertGreaterThan(d, 0)
        XCTAssertEqual(DSPSincKernel.peakIndex(lin), (n - 1) / 2)
        XCTAssertLessThan(DSPSincKernel.peakIndex(minp), 8)
    }

    func testHybridRuntimeProducesAudioAndDelta() {
        guard let rt = DSPHybridRuntime(
            phase: .hybridTransient,
            filterLength: 31,
            blockFrames: 16,
            multiplier: 2,
            sampleRate: StreamFormat.cdRate
        ) else {
            return XCTFail("hybrid alloc")
        }
        var input = [Double](repeating: 0, count: 16)
        for i in 0..<16 {
            input[i] = sin(Double(i) * 0.4) * 0.5
        }
        input[4] = 1.0
        var outL = [Double](repeating: 0, count: 32)
        var outR = [Double](repeating: 0, count: 32)
        let peak = input.withUnsafeBufferPointer { l in
            input.withUnsafeBufferPointer { r in
                outL.withUnsafeMutableBufferPointer { ol in
                    outR.withUnsafeMutableBufferPointer { or in
                        rt.render(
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
        XCTAssertTrue(outL.contains { abs($0) > 1e-6 })
        XCTAssertGreaterThanOrEqual(peak, 0)

        let deltaPeak = input.withUnsafeBufferPointer { l in
            input.withUnsafeBufferPointer { r in
                outL.withUnsafeMutableBufferPointer { ol in
                    outR.withUnsafeMutableBufferPointer { or in
                        rt.render(
                            inL: l.baseAddress!,
                            inR: r.baseAddress!,
                            outL: ol.baseAddress!,
                            outR: or.baseAddress!,
                            soloDelta: true
                        )
                    }
                }
            }
        }
        XCTAssertGreaterThan(deltaPeak, 0)
    }

    func testHybridBandsRuntimeSumsWithoutNaN() {
        guard let rt = DSPHybridRuntime(
            phase: .hybridBands,
            filterLength: 31,
            blockFrames: 16,
            multiplier: 2,
            sampleRate: StreamFormat.cdRate
        ) else {
            return XCTFail("hybrid alloc")
        }
        let input = [Double](repeating: 0.25, count: 16)
        var outL = [Double](repeating: 0, count: 32)
        var outR = [Double](repeating: 0, count: 32)
        _ = input.withUnsafeBufferPointer { l in
            input.withUnsafeBufferPointer { r in
                outL.withUnsafeMutableBufferPointer { ol in
                    outR.withUnsafeMutableBufferPointer { or in
                        rt.render(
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
        XCTAssertTrue(outL.allSatisfy(\.isFinite))
        XCTAssertTrue(outR.allSatisfy(\.isFinite))
    }

    func testDualInterpolatorPhasesAreNotSingleKernel() {
        XCTAssertTrue(DSPPhase.hybridBands.usesDualInterpolators)
        XCTAssertTrue(DSPPhase.hybridTransient.usesDualInterpolators)
        XCTAssertFalse(DSPPhase.minimum.usesDualInterpolators)
        XCTAssertEqual(DSPPhase.singleKernelCases.count, 8)
        XCTAssertEqual(DSPPhase.allCases.count, 10)
    }

    func testAlignmentDelayIsHighRatePeakDifference() {
        let n = 255
        let m = 2
        guard let rt = DSPHybridRuntime(
            phase: .hybridBands,
            filterLength: n,
            blockFrames: 64,
            multiplier: m,
            sampleRate: StreamFormat.cdRate
        ) else {
            return XCTFail("hybrid alloc")
        }
        let lin = DSPSincKernel.make(length: n, multiplier: m)
        let minp = DSPSincKernel.makeLive(length: n, multiplier: m)
        let want = max(0, DSPSincKernel.peakIndex(lin) - DSPSincKernel.peakIndex(minp))
        XCTAssertEqual(rt.alignmentDelay, want)
        XCTAssertEqual(rt.mixDelayLength, DSPSincKernel.peakIndex(lin))
        XCTAssertGreaterThan(rt.alignmentDelay, 40)
        XCTAssertEqual(DSPSincKernel.peakIndex(lin), (n - 1) / 2)
    }

    func testHybridBandsMultiBlockSineHasNoDropouts() {
        let taps = 255
        let block = 64
        let l = 2
        guard let rt = DSPHybridRuntime(
            phase: .hybridBands,
            filterLength: taps,
            blockFrames: block,
            multiplier: l,
            sampleRate: StreamFormat.cdRate
        ) else {
            return XCTFail("hybrid alloc")
        }
        let blocks = 24
        var input = [Double](repeating: 0, count: block)
        var outL = [Double](repeating: 0, count: block * l)
        var outR = [Double](repeating: 0, count: block * l)
        var stitched: [Double] = []
        stitched.reserveCapacity(blocks * block * l)
        var n = 0
        for _ in 0..<blocks {
            for i in 0..<block {
                input[i] = 0.5 * sin(2.0 * Double.pi * 1_000.0 * Double(n) / StreamFormat.cdRate)
                n += 1
            }
            renderHybrid(rt, input, &outL, &outR)
            XCTAssertTrue(outL.allSatisfy(\.isFinite), "NaN/Inf in hybrid bands")
            stitched.append(contentsOf: outL)
        }
        let warmup = min(stitched.count / 2, (taps + DSPCrossover.defaultTapCount) * l)
        let body = Array(stitched.dropFirst(warmup))
        XCTAssertGreaterThan(body.count, block * l)
        let rms = sqrt(body.reduce(0) { $0 + $1 * $1 } / Double(body.count))
        XCTAssertGreaterThan(rms, 0.05, "settled RMS \(rms)")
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
        XCTAssertLessThan(maxRun, 12, "near-zero run \(maxRun) looks like a dropout")
        let hop = block * l
        var rmses: [Double] = []
        var idx = warmup
        while idx + hop <= stitched.count {
            let slice = stitched[idx..<(idx + hop)]
            rmses.append(sqrt(slice.reduce(0) { $0 + $1 * $1 } / Double(hop)))
            idx += hop
        }
        XCTAssertGreaterThan(rmses.count, 3)
        let mean = rmses.reduce(0, +) / Double(rmses.count)
        for r in rmses {
            XCTAssertEqual(r, mean, accuracy: max(mean * 0.25, 1e-3), "block RMS jumped \(r) vs \(mean)")
        }
    }

    func testHybridBandsImpulseHasSingleAlignedArrival() throws {
        let taps = 255
        let block = 64
        let l = 2
        guard let rt = DSPHybridRuntime(
            phase: .hybridBands,
            filterLength: taps,
            blockFrames: block,
            multiplier: l,
            sampleRate: StreamFormat.cdRate
        ) else {
            return XCTFail("hybrid alloc")
        }
        var input = [Double](repeating: 0, count: block)
        input[0] = 1
        var outL = [Double](repeating: 0, count: block * l)
        var outR = [Double](repeating: 0, count: block * l)
        var all: [Double] = []
        for b in 0..<16 {
            if b > 0 {
                input = [Double](repeating: 0, count: block)
            }
            renderHybrid(rt, input, &outL, &outR)
            XCTAssertTrue(outL.allSatisfy(\.isFinite))
            all.append(contentsOf: outL)
        }
        let peak = all.enumerated().max(by: { abs($0.element) < abs($1.element) })
        XCTAssertNotNil(peak)
        XCTAssertGreaterThan(try abs(XCTUnwrap(peak?.element)), 0.08)
        let thresh = try max(0.12, abs(XCTUnwrap(peak?.element)) * 0.35)
        var peaks: [Int] = []
        for i in 1..<(all.count - 1) {
            let a = abs(all[i])
            if a >= thresh, a >= abs(all[i - 1]), a >= abs(all[i + 1]) {
                peaks.append(i)
            }
        }
        XCTAssertFalse(peaks.isEmpty, "no aligned arrival")
        let span = try XCTUnwrap(peaks.max()) - XCTUnwrap(peaks.min())
        XCTAssertLessThan(
            span,
            max(rt.alignmentDelay / 2, 16),
            "low/high arrivals split by \(span) (D=\(rt.alignmentDelay)) — delay domain wrong or hole"
        )
    }

    func testHybridTransientMultiBlockSineIsContinuous() {
        guard let rt = DSPHybridRuntime(
            phase: .hybridTransient,
            filterLength: 255,
            blockFrames: 64,
            multiplier: 2,
            sampleRate: StreamFormat.cdRate
        ) else {
            return XCTFail("hybrid alloc")
        }
        var input = [Double](repeating: 0, count: 64)
        var outL = [Double](repeating: 0, count: 128)
        var outR = [Double](repeating: 0, count: 128)
        var prevTail = 0.0
        var checked = false
        for b in 0..<12 {
            for i in 0..<64 {
                input[i] = 0.4 * sin(2.0 * Double.pi * 440.0 * Double(b * 64 + i) / StreamFormat.cdRate)
            }
            renderHybrid(rt, input, &outL, &outR)
            XCTAssertTrue(outL.allSatisfy(\.isFinite))
            if b >= 4 {
                let jump = abs(outL[0] - prevTail)
                let step = abs(outL[1] - outL[0])
                XCTAssertLessThan(jump, max(8 * step, 0.05), "block boundary discontinuity")
                checked = true
            }
            prevTail = outL[outL.count - 1]
        }
        XCTAssertTrue(checked)
    }
}
