@testable import Quantap
import XCTest

/// Goldens against the live DSP block: 4096 TAP frames, picker tap lengths,
/// default 4×, 44.1 kHz. Formula-level 31-tap tests stay in the other files.
final class DSPLiveGoldenTests: XCTestCase {
    let liveTaps = DSPSincKernel.TapLength.allowed[0]
    let liveBlock = DSPLive.blockFrames
    let liveL = DSPLive.defaultMultiplier
    let liveRate = DSPLive.fallbackRate

    func testLiveConstantsAreTheProductionKnobs() {
        XCTAssertEqual(DSPLive.blockFrames, 4_096)
        XCTAssertEqual(DSPLive.defaultMultiplier, 4)
        XCTAssertEqual(DSPLive.allowedMultipliers, [2, 4, 8, 16])
        XCTAssertEqual(DSPLive.fallbackRate, StreamFormat.cdRate)
        XCTAssertEqual(DSPLive.quantizerSeed, 0x1234_5678)
        XCTAssertEqual(DSPLive.budgetTapRate(StreamFormat.minRate), StreamFormat.minRate)
        XCTAssertEqual(DSPLive.budgetTapRate(7_999), DSPLive.fallbackRate)
        XCTAssertEqual(DSPLive.budgetTapRate(0), DSPLive.fallbackRate)
        XCTAssertEqual(DSPLive.budgetTapRate(-1), DSPLive.fallbackRate)
        XCTAssertEqual(DSPLive.budgetTapRate(StreamFormat.cdRate), StreamFormat.cdRate)
        XCTAssertEqual(DSPLive.budgetTapRate(.infinity), .infinity)
        XCTAssertEqual(DSPLive.budgetTapRate(-.infinity), DSPLive.fallbackRate)
        XCTAssertEqual(DSPLive.budgetTapRate(.nan), DSPLive.fallbackRate)
        XCTAssertEqual(
            DSPLive.blockBudgetNs(tapRate: StreamFormat.minRate),
            Double(DSPLive.blockFrames) / StreamFormat.minRate * 1_000_000_000,
            accuracy: 1
        )
        XCTAssertEqual(DSPSincKernel.TapLength.allowed, [16_384, 32_768, 65_536, 131_072, 262_144, 1_048_576])
        XCTAssertEqual(DSPSincKernel.TapLength.default, 1_048_576)
        XCTAssertEqual(DSPPhase.default, .minimum)
        let budget176 = DSPLive.blockBudgetNs(tapRate: 176_400)
        XCTAssertEqual(budget176, Double(DSPLive.blockFrames) / 176_400 * 1_000_000_000, accuracy: 1)
        XCTAssertEqual(budget176 / 1_000_000, 23.22, accuracy: 0.05)
    }

    func testEveryKernelProcessesALiveBlock() {
        for phase in DSPPhase.allCases {
            guard let pipe = DSPLivePipeline(
                phase: phase,
                filterLength: liveTaps,
                multiplier: liveL,
                sampleRate: liveRate
            ) else {
                return XCTFail("live pipeline alloc \(phase)")
            }
            XCTAssertEqual(pipe.blockFrames, liveBlock, "\(phase)")
            XCTAssertEqual(pipe.filterLength, liveTaps, "\(phase)")
            XCTAssertEqual(pipe.multiplier, liveL, "\(phase)")
            XCTAssertEqual(pipe.outFrames, liveBlock * liveL, "\(phase)")
            XCTAssertEqual(pipe.packedBytes, liveBlock * liveL * 6, "\(phase)")

            var interleaved = [Float](repeating: 0, count: liveBlock * 2)
            var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
            for i in 0..<liveBlock {
                let s = Float(0.2 * sin(2.0 * Double.pi * 440.0 * Double(i) / liveRate))
                interleaved[i * 2] = s
                interleaved[i * 2 + 1] = s
            }
            let words = DSPLiveWordFixtures.words(fromFloat: interleaved, frames: liveBlock)
            let peaks = words.withUnsafeBufferPointer { src in
                packed.withUnsafeMutableBufferPointer { dest in
                    pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!)
                }
            }
            XCTAssertTrue(packed.contains { $0 != 0 }, "\(phase) packed silence")
            XCTAssertTrue(peaks.peakL.isFinite && peaks.peakR.isFinite, "\(phase) peak")
            if phase == .minimum {
                var nanos = DSPBlockNanos()
                _ = words.withUnsafeBufferPointer { src in
                    packed.withUnsafeMutableBufferPointer { dest in
                        pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!, nanos: &nanos)
                    }
                }
                XCTAssertGreaterThan(nanos.render, 0)
                XCTAssertGreaterThan(nanos.limit, 0)
                XCTAssertGreaterThan(nanos.pack, 0)
            }
        }
    }

    func testDefaultMinPhaseAtEveryAllowedTapLength() {
        for taps in DSPSincKernel.TapLength.allowed {
            guard let pipe = DSPLivePipeline(
                phase: .minimum,
                filterLength: taps,
                multiplier: liveL,
                sampleRate: liveRate
            ) else {
                return XCTFail("default kernel alloc \(taps)")
            }
            XCTAssertEqual(pipe.filterLength, taps)
            XCTAssertEqual(pipe.blockFrames, liveBlock)
            var inL = [Double](repeating: 0, count: liveBlock)
            var inR = [Double](repeating: 0, count: liveBlock)
            var outL = [Double](repeating: 0, count: pipe.outFrames)
            var outR = [Double](repeating: 0, count: pipe.outFrames)
            var energy = 0.0
            for b in 0..<4 {
                for i in 0..<liveBlock {
                    let n = b * liveBlock + i
                    let s = 0.25 * sin(2.0 * Double.pi * 1_000.0 * Double(n) / liveRate)
                    inL[i] = s
                    inR[i] = s
                }
                render(pipe, inL, inR, &outL, &outR)
                XCTAssertTrue(outL.allSatisfy(\.isFinite), "NaN at \(taps) taps")
                energy += outL.reduce(0) { $0 + $1 * $1 }
            }
            XCTAssertGreaterThan(energy, 1e-6, "no energy at \(taps) taps")
        }
    }

    func testLiveMinPhaseSineIsContinuousAcrossBlocks() {
        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: liveTaps,
            multiplier: liveL,
            sampleRate: liveRate
        ) else {
            return XCTFail("live min-phase alloc")
        }
        var inL = [Double](repeating: 0, count: liveBlock)
        var inR = [Double](repeating: 0, count: liveBlock)
        var outL = [Double](repeating: 0, count: pipe.outFrames)
        var outR = [Double](repeating: 0, count: pipe.outFrames)
        var prevTail = 0.0
        var checked = false
        for b in 0..<8 {
            for i in 0..<liveBlock {
                let n = b * liveBlock + i
                inL[i] = 0.3 * sin(2.0 * Double.pi * 440.0 * Double(n) / liveRate)
                inR[i] = inL[i]
            }
            render(pipe, inL, inR, &outL, &outR)
            XCTAssertTrue(outL.allSatisfy(\.isFinite))
            if b >= 2 {
                let jump = abs(outL[0] - prevTail)
                let step = abs(outL[1] - outL[0])
                XCTAssertLessThan(jump, max(8 * step, 0.08), "live block boundary")
                checked = true
            }
            prevTail = outL[outL.count - 1]
        }
        XCTAssertTrue(checked)
    }

    func testLiveDefaultMultiplierAndTwoTimesPackInt24() {
        for L in [2, DSPLive.defaultMultiplier] {
            guard let pipe = DSPLivePipeline(
                phase: .minimum,
                filterLength: liveTaps,
                multiplier: L,
                sampleRate: liveRate
            ) else {
                return XCTFail("pack alloc \(L)x")
            }
            let interleaved = [Float](repeating: 0.1, count: liveBlock * 2)
            let words = DSPLiveWordFixtures.words(fromFloat: interleaved, frames: liveBlock)
            var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
            _ = words.withUnsafeBufferPointer { src in
                packed.withUnsafeMutableBufferPointer { dest in
                    pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!)
                }
            }
            XCTAssertEqual(packed.count, liveBlock * L * 6)
            XCTAssertTrue(packed.contains { $0 != 0 })
        }
    }

    func testLiveAdvancedKnobBranchesProcessABlock() {
        let branches: [(DSPPhase, DSPAdvancedKnobs)] = [
            (
                .minimum,
                DSPAdvancedKnobs(prototype: .kaiser, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .polyphase)
            ),
            (
                .intermediate,
                DSPAdvancedKnobs(prototype: .hann, phaseMath: .cepstral, hybridSplit: .complementary, convolve: .polyphase)
            ),
            (
                .minimum,
                DSPAdvancedKnobs(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .halfband)
            ),
            (
                .linear,
                DSPAdvancedKnobs(prototype: .kaiser, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .halfband)
            ),
            (
                .gaussian,
                DSPAdvancedKnobs(prototype: .kaiser, phaseMath: .cepstral, hybridSplit: .hpss, convolve: .halfband)
            ),
            (
                .hybridBands,
                DSPAdvancedKnobs(prototype: .kaiser, phaseMath: .soxLerp, hybridSplit: .hpss, convolve: .polyphase)
            ),
            (
                .hybridTransient,
                DSPAdvancedKnobs(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .hpss, convolve: .spectralMix)
            ),
            (
                .hybridBands,
                DSPAdvancedKnobs(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .spectralMix)
            ),
            (
                .hybridTransient,
                DSPAdvancedKnobs(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .halfband)
            ),
            (
                .minimum,
                DSPAdvancedKnobs(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .bandwidthMix)
            ),
            (
                .gaussian,
                DSPAdvancedKnobs(prototype: .kaiser, phaseMath: .soxLerp, hybridSplit: .hpss, convolve: .bandwidthMix)
            ),
            (
                .hybridTransient,
                DSPAdvancedKnobs(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .bandwidthMix)
            ),
        ]
        var interleaved = [Float](repeating: 0, count: liveBlock * 2)
        for i in 0..<liveBlock {
            let s = Float(0.2 * sin(2.0 * Double.pi * 440.0 * Double(i) / liveRate))
            interleaved[i * 2] = s
            interleaved[i * 2 + 1] = s
        }
        interleaved[8] = 0.9
        for (phase, knobs) in branches {
            guard let pipe = DSPLivePipeline(
                phase: phase,
                filterLength: liveTaps,
                multiplier: liveL,
                sampleRate: liveRate,
                knobs: knobs
            ) else {
                return XCTFail("live \(phase) \(knobs)")
            }
            XCTAssertEqual(pipe.knobs, knobs, "\(phase)")
            XCTAssertEqual(pipe.outFrames, liveBlock * liveL, "\(phase)")
            var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
            let words = DSPLiveWordFixtures.words(fromFloat: interleaved, frames: liveBlock)
            let peaks = words.withUnsafeBufferPointer { src in
                packed.withUnsafeMutableBufferPointer { dest in
                    pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!)
                }
            }
            XCTAssertTrue(packed.contains { $0 != 0 }, "\(phase) \(knobs.convolve) silence")
            XCTAssertTrue(peaks.peakL.isFinite && peaks.peakR.isFinite, "\(phase)")
        }
    }

    /// Same relationship as 1M live: hold (40 ms) << linear group delay.
    func testHybridTransientMixAtLiveBlockAndRate() {
        let taps = liveTaps
        let L = 2
        guard let pipe = DSPLivePipeline(
            phase: .hybridTransient,
            filterLength: taps,
            multiplier: L,
            sampleRate: liveRate
        ) else {
            return XCTFail("live hybrid transient")
        }
        let linK = DSPSincKernel.make(length: taps, multiplier: L)
        let linPeak = DSPSincKernel.peakIndex(linK)
        let holdTap = max(1, Int(0.040 * liveRate))
        let holdHR = holdTap * L
        XCTAssertGreaterThan(linPeak, holdHR, "live fixture must keep D > hold (\(linPeak) vs \(holdHR))")
        XCTAssertEqual(pipe.blockFrames, liveBlock)

        guard let linDSP = quantap_interpolator_create(taps, liveBlock, L) else {
            return XCTFail("linear reference")
        }
        defer { quantap_interpolator_destroy(linDSP) }
        quantap_interpolator_load_kernel(linDSP, linK, taps)

        let warmupBlocks = Int(0.25 * liveRate / Double(liveBlock)) + 2
        let settleBlocks = taps / liveBlock + 2
        let afterBlocks = (linPeak + holdHR) / (liveBlock * L) + 4
        let totalBlocks = warmupBlocks + settleBlocks + 1 + afterBlocks
        let clickBlock = warmupBlocks + settleBlocks

        var input = [Double](repeating: 0, count: liveBlock)
        var hyL = [Double](repeating: 0, count: liveBlock * L)
        var hyR = [Double](repeating: 0, count: liveBlock * L)
        var linOut = [Double](repeating: 0, count: liveBlock * L)
        var hybrid: [Double] = []
        var linear: [Double] = []
        hybrid.reserveCapacity(totalBlocks * liveBlock * L)
        linear.reserveCapacity(totalBlocks * liveBlock * L)

        var n = 0
        for b in 0..<totalBlocks {
            for i in 0..<liveBlock {
                input[i] = 0.2 * sin(2.0 * Double.pi * 440.0 * Double(n) / liveRate)
                n += 1
            }
            if b == clickBlock {
                input[0] = 4.0
            }
            render(pipe, input, input, &hyL, &hyR)
            quantap_interpolator_process(linDSP, input, &linOut)
            XCTAssertTrue(hyL.allSatisfy(\.isFinite))
            hybrid.append(contentsOf: hyL)
            linear.append(contentsOf: linOut)
        }

        let clickHR = clickBlock * liveBlock * L
        XCTAssertGreaterThan(clickHR, holdHR)
        let windowPre = (clickHR - holdHR)..<clickHR
        let windowA = clickHR..<(clickHR + holdHR)
        let windowB = (clickHR + linPeak)..<(clickHR + linPeak + min(holdHR / 2, 256))
        XCTAssertLessThan(windowA.upperBound, windowB.lowerBound)
        XCTAssertLessThan(windowB.upperBound, hybrid.count)

        let errPre = rmsDiff(hybrid, linear, windowPre)
        let errA = rmsDiff(hybrid, linear, windowA)
        let errB = rmsDiff(hybrid, linear, windowB)
        XCTAssertEqual(errA, errPre, accuracy: max(errPre * 0.5, 1e-5), "TAP-now mix: errA=\(errA) vs pre \(errPre)")
        XCTAssertGreaterThan(errB, max(errPre, 1e-6) * 20, "mix missed aligned hit: errB=\(errB) pre=\(errPre)")
    }
}
