@testable import Quantap
import Testing

/// Goldens against the live DSP block: 4096 TAP frames, picker tap lengths,
/// default 4×, 44.1 kHz. Formula-level 31-tap tests stay in the other files.
struct DSPLiveGoldenTests {
    let liveTaps = DSPSincKernel.TapLength.allowed[0]
    let liveBlock = DSPLive.blockFrames
    let liveL = DSPLive.defaultMultiplier
    let liveRate = DSPLive.fallbackRate

    @Test func liveConstantsAreTheProductionParameters() {
        #expect(DSPLive.blockFrames == 4_096)
        #expect(DSPLive.defaultMultiplier == 4)
        #expect(DSPLive.allowedMultipliers == [2, 4, 8, 16])
        #expect(DSPLive.fallbackRate == StreamFormat.cdRate)
        #expect(DSPLive.quantizerSeed == 0x1234_5678)
        #expect(DSPLive.budgetTapRate(StreamFormat.minRate) == StreamFormat.minRate)
        #expect(DSPLive.budgetTapRate(7_999) == DSPLive.fallbackRate)
        #expect(DSPLive.budgetTapRate(0) == DSPLive.fallbackRate)
        #expect(DSPLive.budgetTapRate(-1) == DSPLive.fallbackRate)
        #expect(DSPLive.budgetTapRate(StreamFormat.cdRate) == StreamFormat.cdRate)
        #expect(DSPLive.budgetTapRate(.infinity) == .infinity)
        #expect(DSPLive.budgetTapRate(-.infinity) == DSPLive.fallbackRate)
        #expect(DSPLive.budgetTapRate(.nan) == DSPLive.fallbackRate)
        #expect(abs((DSPLive.blockBudgetNs(tapRate: StreamFormat.minRate)) - (Double(DSPLive.blockFrames) / StreamFormat.minRate * 1_000_000_000)) <= 1)
        #expect(DSPSincKernel.TapLength.allowed == [16_384, 32_768, 65_536, 131_072, 262_144, 1_048_576])
        #expect(DSPSincKernel.TapLength.default == 1_048_576)
        #expect(DSPPhase.default == .minimum)
        let budget176 = DSPLive.blockBudgetNs(tapRate: 176_400)
        #expect(abs(budget176 - (Double(DSPLive.blockFrames) / 176_400 * 1_000_000_000)) <= 1)
        #expect(abs((budget176 / 1_000_000) - 23.22) <= 0.05)
    }

    @Test func everyKernelProcessesALiveBlock() {
        for phase in DSPPhase.allCases {
            guard let pipe = DSPLivePipeline(
                phase: phase,
                filterLength: liveTaps,
                multiplier: liveL,
                sampleRate: liveRate
            ) else {
                Issue.record("live pipeline alloc \(phase)")
                return
            }
            #expect(pipe.blockFrames == liveBlock, "\(phase)")
            #expect(pipe.filterLength == liveTaps, "\(phase)")
            #expect(pipe.multiplier == liveL, "\(phase)")
            #expect(pipe.outFrames == liveBlock * liveL, "\(phase)")
            #expect(pipe.packedBytes == liveBlock * liveL * 6, "\(phase)")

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
            #expect(packed.contains { $0 != 0 }, "\(phase) packed silence")
            #expect(peaks.peakL.isFinite && peaks.peakR.isFinite, "\(phase) peak")
            if phase == .minimum {
                var nanos = DSPBlockNanos()
                _ = words.withUnsafeBufferPointer { src in
                    packed.withUnsafeMutableBufferPointer { dest in
                        pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!, nanos: &nanos)
                    }
                }
                #expect(nanos.render > 0)
                #expect(nanos.limit > 0)
                #expect(nanos.pack > 0)
            }
        }
    }

    @Test func defaultMinPhaseAtEveryAllowedTapLength() {
        for taps in DSPSincKernel.TapLength.allowed {
            guard let pipe = DSPLivePipeline(
                phase: .minimum,
                filterLength: taps,
                multiplier: liveL,
                sampleRate: liveRate
            ) else {
                Issue.record("default kernel alloc \(taps)")
                return
            }
            #expect(pipe.filterLength == taps)
            #expect(pipe.blockFrames == liveBlock)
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
                let allSatisfyKeyPath1 = outL.allSatisfy(\.isFinite)
                #expect(allSatisfyKeyPath1, "NaN at \(taps) taps")
                energy += outL.reduce(0) { $0 + $1 * $1 }
            }
            #expect(energy > 1e-6, "no energy at \(taps) taps")
        }
    }

    @Test func liveMinPhaseSineIsContinuousAcrossBlocks() {
        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: liveTaps,
            multiplier: liveL,
            sampleRate: liveRate
        ) else {
            Issue.record("live min-phase alloc")
            return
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
            let allSatisfyKeyPath3 = outL.allSatisfy(\.isFinite)
            #expect(allSatisfyKeyPath3)
            if b >= 2 {
                let jump = abs(outL[0] - prevTail)
                let step = abs(outL[1] - outL[0])
                #expect(jump < max(8 * step, 0.08), "live block boundary")
                checked = true
            }
            prevTail = outL[outL.count - 1]
        }
        #expect(checked)
    }

    @Test func liveDefaultMultiplierAndTwoTimesPackInt24() {
        for L in [2, DSPLive.defaultMultiplier] {
            guard let pipe = DSPLivePipeline(
                phase: .minimum,
                filterLength: liveTaps,
                multiplier: L,
                sampleRate: liveRate
            ) else {
                Issue.record("pack alloc \(L)x")
                return
            }
            let interleaved = [Float](repeating: 0.1, count: liveBlock * 2)
            let words = DSPLiveWordFixtures.words(fromFloat: interleaved, frames: liveBlock)
            var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
            _ = words.withUnsafeBufferPointer { src in
                packed.withUnsafeMutableBufferPointer { dest in
                    pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!)
                }
            }
            #expect(packed.count == liveBlock * L * 6)
            #expect(packed.contains { $0 != 0 })
        }
    }

    @Test func liveAdvancedParameterBranchesProcessABlock() {
        let branches: [(DSPPhase, DSPAdvancedParameters)] = [
            (
                .minimum,
                DSPAdvancedParameters(prototype: .kaiser, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .polyphase)
            ),
            (
                .intermediate,
                DSPAdvancedParameters(prototype: .hann, phaseMath: .cepstral, hybridSplit: .complementary, convolve: .polyphase)
            ),
            (
                .minimum,
                DSPAdvancedParameters(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .halfband)
            ),
            (
                .linear,
                DSPAdvancedParameters(prototype: .kaiser, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .halfband)
            ),
            (
                .gaussian,
                DSPAdvancedParameters(prototype: .kaiser, phaseMath: .cepstral, hybridSplit: .hpss, convolve: .halfband)
            ),
            (
                .hybridBands,
                DSPAdvancedParameters(prototype: .kaiser, phaseMath: .soxLerp, hybridSplit: .hpss, convolve: .polyphase)
            ),
            (
                .hybridTransient,
                DSPAdvancedParameters(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .hpss, convolve: .spectralMix)
            ),
            (
                .hybridBands,
                DSPAdvancedParameters(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .spectralMix)
            ),
            (
                .hybridTransient,
                DSPAdvancedParameters(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .halfband)
            ),
            (
                .minimum,
                DSPAdvancedParameters(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .bandwidthMix)
            ),
            (
                .gaussian,
                DSPAdvancedParameters(prototype: .kaiser, phaseMath: .soxLerp, hybridSplit: .hpss, convolve: .bandwidthMix)
            ),
            (
                .hybridTransient,
                DSPAdvancedParameters(prototype: .hann, phaseMath: .soxLerp, hybridSplit: .complementary, convolve: .bandwidthMix)
            ),
        ]
        var interleaved = [Float](repeating: 0, count: liveBlock * 2)
        for i in 0..<liveBlock {
            let s = Float(0.2 * sin(2.0 * Double.pi * 440.0 * Double(i) / liveRate))
            interleaved[i * 2] = s
            interleaved[i * 2 + 1] = s
        }
        interleaved[8] = 0.9
        for (phase, parameters) in branches {
            guard let pipe = DSPLivePipeline(
                phase: phase,
                filterLength: liveTaps,
                multiplier: liveL,
                sampleRate: liveRate,
                parameters: parameters
            ) else {
                Issue.record("live \(phase) \(parameters)")
                return
            }
            #expect(pipe.parameters == parameters, "\(phase)")
            #expect(pipe.outFrames == liveBlock * liveL, "\(phase)")
            var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
            let words = DSPLiveWordFixtures.words(fromFloat: interleaved, frames: liveBlock)
            let peaks = words.withUnsafeBufferPointer { src in
                packed.withUnsafeMutableBufferPointer { dest in
                    pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!)
                }
            }
            #expect(packed.contains { $0 != 0 }, "\(phase) \(parameters.convolve) silence")
            #expect(peaks.peakL.isFinite && peaks.peakR.isFinite, "\(phase)")
        }
    }

    /// Same relationship as 1M live: hold (40 ms) << linear group delay.
    @Test func hybridTransientMixAtLiveBlockAndRate() {
        let taps = liveTaps
        let L = 2
        guard let pipe = DSPLivePipeline(
            phase: .hybridTransient,
            filterLength: taps,
            multiplier: L,
            sampleRate: liveRate
        ) else {
            Issue.record("live hybrid transient")
            return
        }
        let linK = DSPSincKernel.make(length: taps, multiplier: L)
        let linPeak = DSPSincKernel.peakIndex(linK)
        let holdTap = max(1, Int(0.040 * liveRate))
        let holdHR = holdTap * L
        #expect(linPeak > holdHR, "live fixture must keep D > hold (\(linPeak) vs \(holdHR))")
        #expect(pipe.blockFrames == liveBlock)

        guard let linDSP = quantap_interpolator_create(taps, liveBlock, L) else {
            Issue.record("linear reference")
            return
        }
        defer { quantap_interpolator_destroy(linDSP) }
        #expect(quantap_interpolator_load_kernel(linDSP, linK, taps) != 0)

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
            let allSatisfyKeyPath5 = hyL.allSatisfy(\.isFinite)
            #expect(allSatisfyKeyPath5)
            hybrid.append(contentsOf: hyL)
            linear.append(contentsOf: linOut)
        }

        let clickHR = clickBlock * liveBlock * L
        #expect(clickHR > holdHR)
        let windowPre = (clickHR - holdHR)..<clickHR
        let windowA = clickHR..<(clickHR + holdHR)
        let windowB = (clickHR + linPeak)..<(clickHR + linPeak + min(holdHR / 2, 256))
        #expect(windowA.upperBound < windowB.lowerBound)
        #expect(windowB.upperBound < hybrid.count)

        let errPre = AudioTestHelpers.rmsDiff(hybrid, linear, windowPre)
        let errA = AudioTestHelpers.rmsDiff(hybrid, linear, windowA)
        let errB = AudioTestHelpers.rmsDiff(hybrid, linear, windowB)
        #expect(abs(errA - errPre) <= max(errPre * 0.5, 1e-5), "TAP-now mix: errA=\(errA) vs pre \(errPre)")
        #expect(errB > max(errPre, 1e-6) * 20, "mix missed aligned hit: errB=\(errB) pre=\(errPre)")
    }
}
