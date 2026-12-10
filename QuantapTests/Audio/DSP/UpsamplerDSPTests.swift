@testable import Quantap
import XCTest

/// Golden locks for overlap-save convolution on the live interpolator, unity gain, and the shared sinc / zero-stuffer.
final class UpsamplerDSPTests: XCTestCase {
    func testDiracPassThroughIsUnityGain() {
        let filterLength = 32
        let blockSize = 64
        guard let dsp = quantap_interpolator_create(filterLength, blockSize, 1) else {
            return XCTFail("Failed to allocate interpolator")
        }
        defer { quantap_interpolator_destroy(dsp) }

        var dirac = [Double](repeating: 0.0, count: filterLength)
        dirac[0] = 1.0
        quantap_interpolator_load_kernel(dsp, dirac, filterLength)

        var input = [Double](repeating: 0.0, count: blockSize)
        input[0] = 0.75
        input[17] = -0.5
        input[blockSize - 1] = 0.25

        var output = [Double](repeating: 0.0, count: blockSize)
        quantap_interpolator_process(dsp, input, &output)

        XCTAssertEqual(output[0], 0.75, accuracy: 1e-12)
        XCTAssertEqual(output[17], -0.5, accuracy: 1e-12)
        XCTAssertEqual(output[blockSize - 1], 0.25, accuracy: 1e-12)
        XCTAssertEqual(output[1], 0.0, accuracy: 1e-12)
        XCTAssertEqual(output[8], 0.0, accuracy: 1e-12)
    }

    func testDelayedDiracShiftsByOneSample() {
        let filterLength = 8
        let blockSize = 16
        guard let dsp = quantap_interpolator_create(filterLength, blockSize, 1) else {
            return XCTFail("Failed to allocate interpolator")
        }
        defer { quantap_interpolator_destroy(dsp) }

        var delay = [Double](repeating: 0.0, count: filterLength)
        delay[1] = 1.0
        quantap_interpolator_load_kernel(dsp, delay, filterLength)

        var input = [Double](repeating: 0.0, count: blockSize)
        input[4] = 0.8
        var output = [Double](repeating: 0.0, count: blockSize)
        quantap_interpolator_process(dsp, input, &output)

        XCTAssertEqual(output[5], 0.8, accuracy: 1e-12)
        XCTAssertEqual(output[4], 0.0, accuracy: 1e-12)
    }

    func testOverlapSaveMatchesNaiveFIRAcrossBlocks() {
        let filterLength = 8
        let blockSize = 16
        let taps: [Double] = [0.1, 0.2, 0.3, 0.4, 0.3, 0.2, 0.1, 0.05]
        guard let dsp = quantap_interpolator_create(filterLength, blockSize, 1) else {
            return XCTFail("Failed to allocate interpolator")
        }
        defer { quantap_interpolator_destroy(dsp) }
        quantap_interpolator_load_kernel(dsp, taps, filterLength)

        var stream = [Double](repeating: 0, count: blockSize * 3)
        for i in stream.indices {
            stream[i] = sin(Double(i) * 0.37) * 0.6
        }

        var got = [Double]()
        for block in 0..<3 {
            let slice = Array(stream[(block * blockSize)..<((block + 1) * blockSize)])
            var output = [Double](repeating: 0, count: blockSize)
            quantap_interpolator_process(dsp, slice, &output)
            got.append(contentsOf: output)
        }

        let want = naiveFIR(taps: taps, input: stream)
        XCTAssertEqual(got.count, want.count)
        for i in got.indices {
            XCTAssertEqual(got[i], want[i], accuracy: 1e-10, "FIR mismatch at \(i)")
        }
    }

    func testContinuousDiracBlocksStayIsolated() {
        let filterLength = 16
        let blockSize = 32
        guard let dsp = quantap_interpolator_create(filterLength, blockSize, 1) else {
            return XCTFail("Failed to allocate interpolator")
        }
        defer { quantap_interpolator_destroy(dsp) }
        var dirac = [Double](repeating: 0.0, count: filterLength)
        dirac[0] = 1.0
        quantap_interpolator_load_kernel(dsp, dirac, filterLength)

        for i in 0..<5 {
            var input = [Double](repeating: 0.0, count: blockSize)
            input[10] = Double(i + 1)
            var output = [Double](repeating: 0.0, count: blockSize)
            quantap_interpolator_process(dsp, input, &output)
            XCTAssertEqual(output[10], Double(i + 1), accuracy: 1e-12, "block \(i)")
            XCTAssertEqual(output[0], 0.0, accuracy: 1e-12)
            XCTAssertEqual(output[20], 0.0, accuracy: 1e-12)
        }
    }

    func testSincKernelOddLengthCenterTapIsUnity() {
        let kernel = DSPSincKernel.make(length: 5, multiplier: 2)
        XCTAssertEqual(kernel.count, 5)
        XCTAssertEqual(kernel[2], 1.0, accuracy: 1e-15)
        XCTAssertEqual(kernel[0], 0.0, accuracy: 1e-15)
        XCTAssertEqual(kernel[4], 0.0, accuracy: 1e-15)
        // i=1: sinc = 1/π, Hann = 1/2, * multiplier 2 → 1/π
        XCTAssertEqual(kernel[1], 1.0 / Double.pi, accuracy: 1e-15)
        XCTAssertEqual(kernel[3], 1.0 / Double.pi, accuracy: 1e-15)
    }

    func testSincKernelEvenLengthHasNoExactCenter() {
        let kernel = DSPSincKernel.make(length: 4, multiplier: 2)
        let expected1 = 1.5 * sqrt(2.0) / Double.pi
        XCTAssertEqual(kernel[1], expected1, accuracy: 1e-15)
        XCTAssertEqual(kernel[2], expected1, accuracy: 1e-15)
        XCTAssertEqual(kernel[0], 0.0, accuracy: 1e-15)
        XCTAssertEqual(kernel[3], 0.0, accuracy: 1e-15)
    }

    func testZeroStuffPlacesSamplesOnMultiplierGrid() {
        let interleaved: [Float] = [0.5, -0.25, 1.0, 0.0]
        var left = [Double](repeating: -1, count: 6)
        var right = [Double](repeating: -1, count: 6)
        interleaved.withUnsafeBufferPointer { buf in
            DSPSincKernel.zeroStuff(interleaved: buf.baseAddress!, frames: 2, channels: 2, multiplier: 3, left: &left, right: &right)
        }
        XCTAssertEqual(left, [0.5, 0, 0, 1.0, 0, 0])
        XCTAssertEqual(right, [-0.25, 0, 0, 0.0, 0, 0])
    }

    func testTwoTimesSincReconstructsDCAfterSettling() {
        let filterLength = 31
        let multiplier = 2
        let inFrames = 32
        let outFrames = inFrames * multiplier
        guard let dsp = quantap_interpolator_create(filterLength, outFrames, 1) else {
            return XCTFail("Failed to allocate interpolator")
        }
        defer { quantap_interpolator_destroy(dsp) }
        let kernel = DSPSincKernel.make(length: filterLength, multiplier: multiplier)
        quantap_interpolator_load_kernel(dsp, kernel, filterLength)

        let interleaved = [Float](repeating: 1.0, count: inFrames * 2)
        var stuffedL = [Double](repeating: 0, count: outFrames)
        var stuffedR = [Double](repeating: 0, count: outFrames)
        interleaved.withUnsafeBufferPointer { buf in
            DSPSincKernel.zeroStuff(
                interleaved: buf.baseAddress!,
                frames: inFrames,
                channels: 2,
                multiplier: multiplier,
                left: &stuffedL,
                right: &stuffedR
            )
        }

        var out1 = [Double](repeating: 0, count: outFrames)
        var out2 = [Double](repeating: 0, count: outFrames)
        quantap_interpolator_process(dsp, stuffedL, &out1)
        quantap_interpolator_process(dsp, stuffedL, &out2)

        let settled = out2.suffix(outFrames / 2)
        let mean = settled.reduce(0, +) / Double(settled.count)
        XCTAssertEqual(mean, 1.0, accuracy: 2e-2, "2x Hann-sinc DC should settle near unity")
        for v in settled {
            XCTAssertEqual(v, 1.0, accuracy: 5e-2)
        }
    }

    func testMinimumPhaseMovesPeakToStart() {
        let linear = DSPSincKernel.make(length: 31, multiplier: 2)
        let live = DSPSincKernel.makeLive(length: 31, multiplier: 2)
        XCTAssertEqual(DSPSincKernel.peakIndex(linear), 15)
        XCTAssertLessThan(DSPSincKernel.peakIndex(live), 5, "min-phase peak should sit at the start, not N/2")
        XCTAssertLessThan(DSPSincKernel.peakIndex(live) * 3, DSPSincKernel.peakIndex(linear))
        XCTAssertEqual(live.reduce(0, +), linear.reduce(0, +), accuracy: 1e-9)
    }

    func testPeakIndexIsDeterministicOnEmptyTiesNaNAndInf() {
        XCTAssertEqual(DSPSincKernel.peakIndex([]), 0)
        XCTAssertEqual(DSPSincKernel.peakIndex([0, 0, 0]), 0, "all-zero kernel aligns at 0")
        XCTAssertEqual(DSPSincKernel.peakIndex([0.5, -0.5, 0.5]), 0, "first index wins a tie")
        XCTAssertEqual(DSPSincKernel.peakIndex([0.1, -0.9, 0.3]), 1, "sign does not matter")
        XCTAssertEqual(DSPSincKernel.peakIndex([.nan, 0.2, 0.1]), 1, "NaN never wins")
        XCTAssertEqual(DSPSincKernel.peakIndex([.nan, .nan]), 0, "all-NaN is still index 0")
        XCTAssertEqual(DSPSincKernel.peakIndex([0.2, -.infinity, 0.9]), 1, "non-finite magnitude beats finite")
        XCTAssertEqual(DSPSincKernel.peakIndex([0.2, .nan, .infinity, .infinity]), 2, "first inf wins")
    }

    func testDSPPhaseDefaultIsMinimum() {
        XCTAssertEqual(DSPPhase.default, .minimum)
    }

    func testDSPPhaseFactorySelectsMakeVsMakeLive() {
        let n = 31
        let m = 2
        let linear = DSPSincKernel.make(length: n, multiplier: m, phase: .linear)
        let live = DSPSincKernel.make(length: n, multiplier: m, phase: .minimum)
        let pbl = DSPSincKernel.make(length: n, multiplier: m, phase: .passbandLinear)
        XCTAssertEqual(DSPSincKernel.peakIndex(linear), 15, "linear-phase peak should sit at center")
        XCTAssertLessThan(DSPSincKernel.peakIndex(live), 5, "min-phase peak should sit at the start, not N/2")
        XCTAssertEqual(DSPSincKernel.peakIndex(linear), DSPSincKernel.peakIndex(DSPSincKernel.make(length: n, multiplier: m)))
        XCTAssertEqual(DSPSincKernel.peakIndex(live), DSPSincKernel.peakIndex(DSPSincKernel.makeLive(length: n, multiplier: m)))
        XCTAssertEqual(DSPSincKernel.peakIndex(pbl), DSPSincKernel.peakIndex(DSPSincKernel.makePassbandLinear(length: n, multiplier: m)))
        XCTAssertLessThan(DSPSincKernel.peakIndex(pbl), DSPSincKernel.peakIndex(linear), "passband-linear delay should be below N/2")
        XCTAssertGreaterThan(DSPSincKernel.peakIndex(pbl), DSPSincKernel.peakIndex(live), "passband-linear peak should sit after min-phase")
        XCTAssertEqual(pbl.reduce(0, +), linear.reduce(0, +), accuracy: 1e-9)
        let mid = DSPSincKernel.make(length: n, multiplier: m, phase: .intermediate)
        XCTAssertLessThan(DSPSincKernel.peakIndex(mid), DSPSincKernel.peakIndex(linear))
        XCTAssertGreaterThan(DSPSincKernel.peakIndex(mid), DSPSincKernel.peakIndex(live))
    }

    func testPassbandLinearKeepsDCAndSitsBetweenMinAndLinearDelay() {
        let n = 255
        let m = 4
        let linear = DSPSincKernel.make(length: n, multiplier: m)
        let minp = DSPSincKernel.makeLive(length: n, multiplier: m)
        let pbl = DSPSincKernel.makePassbandLinear(length: n, multiplier: m)
        XCTAssertEqual(pbl.reduce(0, +), linear.reduce(0, +), accuracy: 1e-9)
        let pLin = DSPSincKernel.peakIndex(linear)
        let pMin = DSPSincKernel.peakIndex(minp)
        let pBl = DSPSincKernel.peakIndex(pbl)
        XCTAssertEqual(pLin, (n - 1) / 2)
        XCTAssertLessThan(pBl, pLin)
        XCTAssertGreaterThan(pBl, pMin)
        XCTAssertLessThan(passbandPhaseError(pbl, multiplier: m), passbandPhaseError(minp, multiplier: m))
    }

    func testMinimumPhaseKeepsTwoTimesDC() {
        let filterLength = 31
        let multiplier = 2
        let inFrames = 32
        let outFrames = inFrames * multiplier
        guard let dsp = quantap_interpolator_create(filterLength, outFrames, 1) else {
            return XCTFail("Failed to allocate interpolator")
        }
        defer { quantap_interpolator_destroy(dsp) }
        let kernel = DSPSincKernel.makeLive(length: filterLength, multiplier: multiplier)
        quantap_interpolator_load_kernel(dsp, kernel, filterLength)

        let interleaved = [Float](repeating: 1.0, count: inFrames * 2)
        var stuffedL = [Double](repeating: 0, count: outFrames)
        var stuffedR = [Double](repeating: 0, count: outFrames)
        interleaved.withUnsafeBufferPointer { buf in
            DSPSincKernel.zeroStuff(
                interleaved: buf.baseAddress!,
                frames: inFrames,
                channels: 2,
                multiplier: multiplier,
                left: &stuffedL,
                right: &stuffedR
            )
        }
        var out1 = [Double](repeating: 0, count: outFrames)
        var out2 = [Double](repeating: 0, count: outFrames)
        quantap_interpolator_process(dsp, stuffedL, &out1)
        quantap_interpolator_process(dsp, stuffedL, &out2)
        let settled = out2.suffix(outFrames / 2)
        let mean = settled.reduce(0, +) / Double(settled.count)
        XCTAssertEqual(mean, 1.0, accuracy: 5e-2)
    }

    func testPolyphaseMatchesZeroStuffFIR() {
        assertPolyphaseMatchesZeroStuffFIR(taps: [0.5, 0.25, 0.125, 0.0625], multiplier: 2, blockFrames: 16, blocks: 1)
    }

    /// Live 1M-tap path has overlap ≫ DSP block; history must shift, not replace.
    func testPolyphaseMatchesZeroStuffFIRAcrossBlocks() {
        assertPolyphaseMatchesZeroStuffFIR(
            taps: [0.5, 0.25, 0.125, 0.0625, 0.03, 0.015, 0.007, 0.003],
            multiplier: 2,
            blockFrames: 2,
            blocks: 5
        )
        // Tap count not divisible by L → phaseLen = ceil(taps/L).
        assertPolyphaseMatchesZeroStuffFIR(taps: [0.4, 0.2, 0.1, 0.05, 0.025], multiplier: 3, blockFrames: 2, blocks: 4)
    }

    /// Live 65k/1M: phaseLen > DSP block, so process() uses partitioned OLA.
    /// Same linear convolution as zero-stuff FIR; 1e-8 is still inside 24-bit.
    func testPartitionedPolyphaseMatchesZeroStuffFIR() {
        var taps = [Double](repeating: 0, count: 300)
        for i in taps.indices {
            taps[i] = 0.15 * exp(-Double(i) / 40.0) * cos(Double(i) * 0.2)
        }
        assertPolyphaseMatchesZeroStuffFIR(taps: taps, multiplier: 2, blockFrames: 128, blocks: 6, accuracy: 1e-8)
    }

    /// Partitioned OLA streams the FDL once per block into one accumulator per
    /// phase (later partitions a fused complex multiply-add). Every live L, with
    /// a ragged last partition and more blocks than partitions, so the FDL head
    /// wraps and each (phase, partition) product must land in its own phase's sum.
    func testPartitionedPolyphaseMatchesZeroStuffFIRAtEveryLiveMultiplierAcrossFDLWrap() {
        let block = 64
        for L in DSPLive.allowedMultipliers {
            // phaseLen = 4·block + 1 → five partitions, the last one tap wide.
            let count = block * L * 4 + 1
            var taps = [Double](repeating: 0, count: count)
            for i in taps.indices {
                taps[i] = 0.15 * exp(-Double(i) / Double(count / 6)) * cos(Double(i) * 0.2)
            }
            XCTAssertGreaterThan((count + L - 1) / L, block, "L=\(L) must take the partitioned path")
            assertPolyphaseMatchesZeroStuffFIR(taps: taps, multiplier: L, blockFrames: block, blocks: 8, accuracy: 1e-9)
        }
    }

    /// Skip / pause must not smear the previous track through FDL / OLS history.
    func testResetRuntimeMatchesFreshInterpolator() {
        var taps = [Double](repeating: 0, count: 300)
        for i in taps.indices {
            taps[i] = 0.15 * exp(-Double(i) / 40.0) * cos(Double(i) * 0.2)
        }
        // OLS (block < 64) and partitioned (B=128, phaseLen > B).
        assertResetMatchesFresh(taps: taps, multiplier: 2, blockFrames: 16, warmupBlocks: 4)
        assertResetMatchesFresh(taps: taps, multiplier: 2, blockFrames: 128, warmupBlocks: 6)
    }
}
