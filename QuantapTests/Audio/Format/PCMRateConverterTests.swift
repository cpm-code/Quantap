@testable import Quantap
import XCTest

final class PCMRateConverterTests: XCTestCase {
    func testDesignConstantsAndSupport() {
        XCTAssertEqual(SRCDesign.stopbandDB, 180)
        XCTAssertEqual(SRCDesign.passbandFraction, 0.95)
        XCTAssertEqual(SRCDesign.phasesPerLobe, 256)
        XCTAssertEqual(SRCDesign.minPhases, 16)
        XCTAssertEqual(SRCDesign.maxPhases, 512)
        XCTAssertEqual(SRCDesign.maxHalfWidth, 16_384)
        XCTAssertEqual(SRCDesign.minRate, StreamFormat.cdRate)
        XCTAssertEqual(SRCDesign.minRate, StreamFormat.minRate)
        XCTAssertEqual(SRCDesign.maxInputFrames, SpectrumSampleRing.maxWriteFrames)
        XCTAssertEqual(SRCDesign.maxOutputFrames, 65_536, "convertStorage (512 KiB) / 8 bytes per stereo int32 frame")
        XCTAssertEqual(SRCDesign.maxOutputFrames * 2 * 4, 512 * 1_024)
        XCTAssertEqual(SRCDesign.beta, 0.1102 * (180 - 8.7), accuracy: 1e-12)
        XCTAssertEqual(SRCDesign.beta, 18.87726, accuracy: 1e-5)

        XCTAssertFalse(SRCDesign.supports(inRate: 8_000, outRate: 8_000))
        XCTAssertFalse(SRCDesign.supports(inRate: 8_000, outRate: StreamFormat.dvdRate))
        XCTAssertFalse(SRCDesign.supports(inRate: 11_025, outRate: StreamFormat.cdRate))
        XCTAssertFalse(SRCDesign.supports(inRate: 16_000, outRate: StreamFormat.dvdRate))
        XCTAssertFalse(SRCDesign.supports(inRate: 22_050, outRate: StreamFormat.cdRate))
        XCTAssertFalse(SRCDesign.supports(inRate: 32_000, outRate: StreamFormat.dvdRate))
        XCTAssertFalse(SRCDesign.supports(inRate: 44_099, outRate: StreamFormat.dvdRate))
        XCTAssertTrue(SRCDesign.supports(inRate: StreamFormat.cdRate, outRate: StreamFormat.cdRate))
        XCTAssertTrue(SRCDesign.supports(inRate: StreamFormat.cdRate, outRate: 192_000))
        XCTAssertFalse(SRCDesign.supports(inRate: 7_999, outRate: StreamFormat.cdRate))
        XCTAssertFalse(SRCDesign.supports(inRate: StreamFormat.cdRate, outRate: 0))
        XCTAssertFalse(SRCDesign.supports(inRate: .nan, outRate: StreamFormat.cdRate))
        XCTAssertFalse(SRCDesign.supports(inRate: StreamFormat.cdRate, outRate: .infinity))
        XCTAssertFalse(SRCDesign.supports(inRate: -StreamFormat.cdRate, outRate: StreamFormat.cdRate))

        XCTAssertTrue(SRCDesign.sameRate(StreamFormat.cdRate, 44_100.4))
        XCTAssertFalse(SRCDesign.sameRate(StreamFormat.cdRate, 44_100.5))
        XCTAssertFalse(SRCDesign.sameRate(StreamFormat.cdRate, StreamFormat.dvdRate))
    }

    func testBandEdgesFollowTheLowerNyquist() {
        XCTAssertEqual(SRCDesign.lowerNyquist(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate), 0.5)
        XCTAssertEqual(SRCDesign.cutoff(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate), 0.4875, accuracy: 1e-15)
        XCTAssertEqual(SRCDesign.transition(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate), 0.025, accuracy: 1e-15)
        XCTAssertEqual(SRCDesign.lowerNyquist(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate), 22_050 / StreamFormat.dvdRate, accuracy: 1e-15)
        XCTAssertEqual(SRCDesign.cutoff(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate), 0.447890625, accuracy: 1e-12)
        XCTAssertEqual(SRCDesign.cutoff(inRate: 96_000, outRate: StreamFormat.cdRate), 0.2239453125, accuracy: 1e-12)
        XCTAssertEqual(SRCDesign.cutoff(inRate: 768_000, outRate: StreamFormat.cdRate), 0.0279931640625, accuracy: 1e-12)
        XCTAssertFalse(SRCDesign.supports(inRate: 192_000, outRate: 8_000))
        let passHz = (SRCDesign.cutoff(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
            - SRCDesign.transition(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) / 2) * StreamFormat.dvdRate
        XCTAssertEqual(passHz, 20_947.5, accuracy: 1e-9)
        let stopHz = (SRCDesign.cutoff(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
            + SRCDesign.transition(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) / 2) * StreamFormat.dvdRate
        XCTAssertEqual(stopHz, 22_050, accuracy: 1e-9, "stopband starts at the output Nyquist: no aliasing into the band")
    }

    func testHalfWidthIsKaisersLengthEstimate() {
        XCTAssertEqual(SRCDesign.halfWidth(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate), 240)
        XCTAssertEqual(SRCDesign.halfWidth(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate), 261)
        XCTAssertEqual(SRCDesign.halfWidth(inRate: 96_000, outRate: StreamFormat.cdRate), 522)
        XCTAssertEqual(SRCDesign.halfWidth(inRate: 192_000, outRate: StreamFormat.cdRate), 1_044)
        XCTAssertEqual(SRCDesign.halfWidth(inRate: 768_000, outRate: StreamFormat.cdRate), 4_173)
        XCTAssertEqual(SRCDesign.halfWidth(inRate: StreamFormat.cdRate, outRate: 768_000), 240, "upsampling length is set by the input Nyquist")
        XCTAssertEqual(SRCDesign.halfWidth(inRate: StreamFormat.cdRate, outRate: StreamFormat.cdRate), 240)
        XCTAssertEqual(SRCDesign.halfWidth(inRate: 1e9, outRate: StreamFormat.cdRate), SRCDesign.maxHalfWidth, "clamped")
        XCTAssertEqual(SRCDesign.halfWidth(inRate: .infinity, outRate: StreamFormat.cdRate), SRCDesign.maxHalfWidth, "non-finite transition clamps")
        XCTAssertEqual(SRCDesign.halfWidth(inRate: .nan, outRate: StreamFormat.cdRate), SRCDesign.maxHalfWidth)
    }

    func testPhasesTrackTheCutoff() {
        XCTAssertEqual(SRCDesign.phases(cutoff: 0.4875), 250)
        XCTAssertEqual(SRCDesign.phases(cutoff: 0.447890625), 230)
        XCTAssertEqual(SRCDesign.phases(cutoff: 0.2239453125), 115)
        XCTAssertEqual(SRCDesign.phases(cutoff: 0.11197265625), 58)
        XCTAssertEqual(SRCDesign.phases(cutoff: 0.0203125), SRCDesign.minPhases, "floor")
        XCTAssertEqual(SRCDesign.phases(cutoff: 0.5), 256)
        XCTAssertEqual(SRCDesign.phases(cutoff: 2), SRCDesign.maxPhases, "ceiling")
        XCTAssertEqual(SRCDesign.phases(cutoff: .nan), SRCDesign.minPhases)
        XCTAssertEqual(SRCDesign.phases(cutoff: .infinity), SRCDesign.minPhases)
        XCTAssertEqual(SRCDesign.phases(cutoff: -1), SRCDesign.minPhases)
    }

    func testLagrangeWeightsSumToOneAndReproduceCubics() {
        var rng = SystemRandomNumberGenerator()
        for _ in 0..<64 {
            let u = Double.random(in: 0..<1, using: &rng)
            let w = SRCLagrange.weights(u)
            XCTAssertEqual(w.0 + w.1 + w.2 + w.3, 1, accuracy: 1e-14)
            func f(_ x: Double) -> Double {
                0.3 - 1.7 * x + 0.25 * x * x + 0.9 * x * x * x
            }
            let interpolated = w.0 * f(-1) + w.1 * f(0) + w.2 * f(1) + w.3 * f(2)
            XCTAssertEqual(interpolated, f(u), accuracy: 1e-13)
        }
        let atNode = SRCLagrange.weights(0)
        XCTAssertEqual(atNode.0, 0)
        XCTAssertEqual(atNode.1, 1)
        XCTAssertEqual(atNode.2, 0)
        XCTAssertEqual(atNode.3, 0)
    }

    func testBesselI0IsTheExactSeries() {
        XCTAssertEqual(SRCKernelTable.besselI0(0), 1)
        XCTAssertEqual(SRCKernelTable.besselI0(1), 1.2660658777520082, accuracy: 1e-15)
        XCTAssertEqual(SRCKernelTable.besselI0(5), 27.239871823604442, accuracy: 1e-13)
        XCTAssertEqual(SRCKernelTable.besselI0(10), 2_815.716628466254, accuracy: 1e-11)
        XCTAssertEqual(SRCKernelTable.besselI0(19), 16_446_190.440611707, accuracy: 1e-7)
        XCTAssertEqual(SRCKernelTable.besselI0(25), 5_774_560_606.4663105, accuracy: 1e-4)
        XCTAssertEqual(SRCKernelTable.besselI0(-10), SRCKernelTable.besselI0(10), "even")
        XCTAssertEqual(prototypeBesselI0(19), 16_446_190.440611707, accuracy: 1e-7)
        XCTAssertEqual(prototypeBesselI0(SRCDesign.beta), SRCKernelTable.besselI0(SRCDesign.beta), accuracy: 1e-7)
    }

    func testContinuousKernelIsEvenBandlimitedAndWindowed() {
        let fc = SRCDesign.cutoff(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)
        let h = SRCDesign.halfWidth(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)
        let beta = SRCDesign.beta
        func k(_ t: Double) -> Double {
            SRCKernelTable.continuous(t, cutoff: fc, halfWidth: h, beta: beta)
        }
        XCTAssertEqual(k(0), 2 * fc, accuracy: 1e-15, "peak is 2fc: unity passband gain")
        for t in [0.3, 1.7, 12.25, 100.5, 239.9] {
            XCTAssertEqual(k(t), k(-t), accuracy: 1e-18, "even")
        }
        XCTAssertEqual(k(Double(h) + 0.5 + 1e-9), 0, "zero past the window")
        XCTAssertEqual(k(1_000), 0)
        XCTAssertLessThan(abs(k(Double(h) + 0.5)), 1e-9, "Kaiser window edge is ≈ 1 / I0(β)")
        let crossing = 1 / (2 * fc)
        XCTAssertLessThan(abs(k(crossing)), 1e-15)
        XCTAssertLessThan(abs(k(7 * crossing)), 1e-15)
        let bare = 2 * fc * sin(Double.pi * 2 * fc * 200.5) / (Double.pi * 2 * fc * 200.5)
        XCTAssertLessThan(abs(k(200.5)), abs(bare) * 1e-3)
    }

    func testTableRowsAreTheContinuousKernelIncludingMirroredRows() {
        let table = SRCKernelTable(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
        XCTAssertEqual(table.halfWidth, 261)
        XCTAssertEqual(table.taps, 524)
        XCTAssertEqual(table.phases, 230)
        XCTAssertEqual(table.rows, 233)
        XCTAssertEqual(table.table.count, 233 * 524)
        XCTAssertEqual(table.bytes, 233 * 524 * 8)
        XCTAssertLessThan(table.bytes, 1_100_000, "about a megabyte for every ratio")
        XCTAssertEqual(table.step, StreamFormat.dvdRate / StreamFormat.cdRate, accuracy: 1e-15)
        XCTAssertTrue(table.matches(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate))
        XCTAssertTrue(table.matches(inRate: 48_000.4, outRate: 44_099.6))
        XCTAssertFalse(table.matches(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate))
        let p = table.phases
        let hd = Double(table.halfWidth)
        for phase in [-1, 0, 1, p / 3, p / 2, p / 2 + 1, p - 1, p, p + 1] {
            let phi = Double(phase) / Double(p)
            for j in stride(from: 0, to: table.taps, by: 7) {
                let expected = SRCKernelTable.continuous(
                    phi + hd - Double(j),
                    cutoff: table.cutoff,
                    halfWidth: table.halfWidth,
                    beta: table.beta
                )
                // Mirrored rows evaluate `h` at `-t` from `(P - p) / P`, 1 ulp off.
                XCTAssertEqual(table.entry(phase: phase, tap: j), expected, accuracy: 1e-12, "phase \(phase) tap \(j)")
            }
        }
        for phase in [0, 1, p / 2, p - 1] {
            var sum = 0.0
            for j in 0..<table.taps {
                sum += table.entry(phase: phase, tap: j)
            }
            XCTAssertEqual(sum, 1, accuracy: 1e-8, "phase \(phase)")
        }
    }

    func testPhaseReadoutErrorIsBelowMinus190dB() {
        for (inRate, outRate) in [(StreamFormat.cdRate, StreamFormat.dvdRate), (96_000.0, StreamFormat.cdRate), (768_000.0, StreamFormat.cdRate)] {
            let table = SRCKernelTable(inRate: inRate, outRate: outRate)
            let m = table.taps
            let p = table.phases
            let hd = Double(table.halfWidth)
            let peak = 2 * table.cutoff
            var worst = 0.0
            var rng = SystemRandomNumberGenerator()
            for _ in 0..<40 {
                let phi = Double.random(in: 0..<1, using: &rng)
                let q = phi * Double(p)
                let pi = min(p - 1, Int(q.rounded(.down)))
                let w = SRCLagrange.weights(q - Double(pi))
                for j in stride(from: 0, to: m, by: 3) {
                    let read = w.0 * table.entry(phase: pi - 1, tap: j)
                        + w.1 * table.entry(phase: pi, tap: j)
                        + w.2 * table.entry(phase: pi + 1, tap: j)
                        + w.3 * table.entry(phase: pi + 2, tap: j)
                    let exact = SRCKernelTable.continuous(phi + hd - Double(j), cutoff: table.cutoff, halfWidth: table.halfWidth, beta: table.beta)
                    worst = max(worst, abs(read - exact))
                }
            }
            XCTAssertLessThan(worst / peak, 3e-10, "\(inRate)→\(outRate): \(20 * log10(worst / peak)) dB")
        }
    }

    func makeInterleaved(_ l: [Float], _ r: [Float]) -> [Float] {
        var out = [Float](repeating: 0, count: l.count * 2)
        for i in 0..<l.count {
            out[2 * i] = l[i]
            out[2 * i + 1] = r[i]
        }
        return out
    }

    func run(_ table: SRCKernelTable, _ interleaved: [Float], blocks: [Int]) -> ([Double], [Double], SRCStream) {
        let stream = SRCStream(table: table)
        var l: [Double] = []
        var r: [Double] = []
        var out = [Double](repeating: 0, count: SRCDesign.maxOutputFrames * 2)
        var i = 0
        for b in blocks {
            let n = min(b, interleaved.count / 2 - i)
            if n <= 0 { break }
            let produced = interleaved.withUnsafeBufferPointer { src in
                out.withUnsafeMutableBufferPointer { dst in
                    stream.process(interleaved: src.baseAddress!.advanced(by: 2 * i), frames: n, out: dst.baseAddress!, maxOut: SRCDesign.maxOutputFrames)
                }
            }
            for k in 0..<produced {
                l.append(out[2 * k])
                r.append(out[2 * k + 1])
            }
            i += n
        }
        return (l, r, stream)
    }

    func rms(_ x: ArraySlice<Double>) -> Double {
        guard !x.isEmpty else { return 0 }
        return (x.reduce(0) { $0 + $1 * $1 } / Double(x.count)).squareRoot()
    }

    func testStreamStartsPrimedAndFirstOutputIsInputTimeZero() {
        let table = SRCKernelTable(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
        let stream = SRCStream(table: table)
        XCTAssertEqual(stream.held, table.halfWidth)
        XCTAssertEqual(stream.position, Double(table.halfWidth))
        XCTAssertEqual(stream.capacity, table.taps + SRCDesign.maxInputFrames + 1)
        XCTAssertEqual(stream.producedTotal, 0)
        XCTAssertEqual(stream.skippedOutputFrames, 0)

        var impulse = [Float](repeating: 0, count: 4_000)
        impulse[0] = 1
        let (l, r, s) = run(table, makeInterleaved(impulse, impulse.map { -$0 }), blocks: [4_000])
        XCTAssertEqual(l.count, s.producedTotal)
        XCTAssertGreaterThan(l.count, 3_000)
        var peakIndex = 0
        for i in 0..<l.count where abs(l[i]) > abs(l[peakIndex]) {
            peakIndex = i
        }
        XCTAssertEqual(peakIndex, 0)
        XCTAssertEqual(l[0], 2 * table.cutoff, accuracy: 1e-12)
        XCTAssertEqual(r[0], -l[0], accuracy: 1e-15, "channels are independent, same kernel")
        XCTAssertLessThanOrEqual(s.held, 2 * table.halfWidth + 1)
        XCTAssertGreaterThanOrEqual(s.position, Double(table.halfWidth))
    }

    func testDCPassesAtUnityAndZeroInputIsExactlyZero() {
        let table = SRCKernelTable(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)
        let ones = [Float](repeating: 1, count: 6_000)
        let (l, _, _) = run(table, makeInterleaved(ones, ones), blocks: [6_000])
        let settle = 2 * table.halfWidth + 8
        XCTAssertGreaterThan(l.count, settle + 1_000)
        for v in l[settle..<(l.count - settle)] {
            XCTAssertEqual(v, 1, accuracy: 1e-9)
        }
        let zeros = [Float](repeating: 0, count: 3_000)
        let (zl, zr, _) = run(table, makeInterleaved(zeros, zeros), blocks: [3_000])
        XCTAssertTrue(zl.allSatisfy { $0 == 0 })
        XCTAssertTrue(zr.allSatisfy { $0 == 0 })
    }

    func testPassbandToneKeepsAmplitudeAndTimeline() {
        let inRate = StreamFormat.dvdRate
        let outRate = StreamFormat.cdRate
        let table = SRCKernelTable(inRate: inRate, outRate: outRate)
        let n = 20_000
        let tone = (0..<n).map { Float(sin(2 * Double.pi * 1_000 * Double($0) / inRate)) }
        let (l, _, _) = run(table, makeInterleaved(tone, tone), blocks: [n])
        let settle = 2 * table.halfWidth + 8
        var worst = 0.0
        for i in settle..<(l.count - settle) {
            let ideal = sin(2 * Double.pi * 1_000 * Double(i) / outRate)
            worst = max(worst, abs(l[i] - ideal))
        }
        XCTAssertLessThan(worst, 2e-6, "Float32 input rounding (~6e-8 rms) is the floor here, not the kernel")
        let start = settle
        var re = 0.0
        var im = 0.0
        for k in 0..<4_410 {
            let ph = 2 * Double.pi * 1_000 * Double(k) / outRate
            re += l[start + k] * cos(ph)
            im += l[start + k] * sin(ph)
        }
        let amplitude = 2 * (re * re + im * im).squareRoot() / 4_410
        XCTAssertEqual(amplitude, 1, accuracy: 1e-6)
    }

    func testUpperPassbandToneIsFlatWhereLinearInterpolationDrooped() {
        let inRate = StreamFormat.cdRate
        let outRate = 96_000.0
        let table = SRCKernelTable(inRate: inRate, outRate: outRate)
        let n = 16_000
        let f = 20_000.0
        let tone = (0..<n).map { Float(sin(2 * Double.pi * f * Double($0) / inRate)) }
        let (l, _, _) = run(table, makeInterleaved(tone, tone), blocks: [n])
        let settle = Int(Double(2 * table.halfWidth + 8) * outRate / inRate)
        var worst = 0.0
        for i in settle..<(l.count - settle) {
            let ideal = sin(2 * Double.pi * f * Double(i) / outRate)
            worst = max(worst, abs(l[i] - ideal))
        }
        XCTAssertLessThan(worst, 2e-6, "passband flat and image gone to the Float32 floor")
    }

    func testToneAboveOutputNyquistVanishes() {
        let inRate = StreamFormat.dvdRate
        let outRate = StreamFormat.cdRate
        let table = SRCKernelTable(inRate: inRate, outRate: outRate)
        let n = 20_000
        let tone = (0..<n).map { Float(sin(2 * Double.pi * 23_900 * Double($0) / inRate)) }
        let (l, _, _) = run(table, makeInterleaved(tone, tone), blocks: [n])
        let settle = 2 * table.halfWidth + 8
        let residual = rms(l[settle..<(l.count - settle)])
        XCTAssertLessThan(residual, 1e-6, "\(20 * log10(residual)) dBFS; Float32 input noise above 22.05 kHz is what remains")
        XCTAssertLessThan(l[settle..<(l.count - settle)].map { abs($0) }.max() ?? 1, 1e-5)
    }

    func testHalfOutputNyquistToneAtHighRatioIsRemoved() {
        let table = SRCKernelTable(inRate: 96_000, outRate: StreamFormat.cdRate)
        let n = 40_000
        let tone = (0..<n).map { Float(sin(2 * Double.pi * 40_000 * Double($0) / 96_000)) }
        let (l, _, _) = run(table, makeInterleaved(tone, tone), blocks: [4_096, 4_096, 4_096, 4_096, 4_096, 4_096, 4_096, 4_096, 4_096, 4_096])
        let settle = table.halfWidth + 8
        XCTAssertLessThan(rms(l[settle..<(l.count - settle)]), 1e-6)
    }

    func testStreamingIsIndependentOfBlockSize() {
        let table = SRCKernelTable(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)
        let n = 12_000
        var rng = SystemRandomNumberGenerator()
        let noiseL = (0..<n).map { _ in Float.random(in: -0.5...0.5, using: &rng) }
        let noiseR = (0..<n).map { _ in Float.random(in: -0.5...0.5, using: &rng) }
        let interleaved = makeInterleaved(noiseL, noiseR)
        let (oneL, oneR, _) = run(table, interleaved, blocks: [n])
        let (manyL, manyR, s) = run(table, interleaved, blocks: [1, 7, 512, 3, 4_096, 1_000, 2_000, 100, 50, 900, 3_331])
        XCTAssertEqual(manyL.count, oneL.count)
        for i in 0..<min(oneL.count, manyL.count) {
            // Only the float64 position accumulator differs (compacted vs. one long run).
            XCTAssertEqual(manyL[i], oneL[i], accuracy: 1e-7)
            XCTAssertEqual(manyR[i], oneR[i], accuracy: 1e-7)
        }
        XCTAssertLessThanOrEqual(s.held, 2 * table.halfWidth + 1, "compaction keeps at most 2H + 1")
        XCTAssertEqual(s.skippedOutputFrames, 0)
    }
}

private func prototypeBesselI0(_ x: Double) -> Double {
    quantap_src_bessel_i0(x)
}
