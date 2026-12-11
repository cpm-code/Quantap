@testable import Quantap
import Testing

struct PCMRateConverterTests {
    @Test func designConstantsAndSupport() {
        #expect(SRCDesign.stopbandDB == 180)
        #expect(SRCDesign.passbandFraction == 0.95)
        #expect(SRCDesign.phasesPerLobe == 256)
        #expect(SRCDesign.minPhases == 16)
        #expect(SRCDesign.maxPhases == 512)
        #expect(SRCDesign.maxHalfWidth == 16_384)
        #expect(SRCDesign.minRate == StreamFormat.cdRate)
        #expect(SRCDesign.minRate == StreamFormat.minRate)
        #expect(SRCDesign.maxInputFrames == SpectrumSampleRing.maxWriteFrames)
        #expect(SRCDesign.maxOutputFrames == 65_536, "convertStorage (512 KiB) / 8 bytes per stereo int32 frame")
        #expect(SRCDesign.maxOutputFrames * 2 * 4 == 512 * 1_024)
        #expect(abs((SRCDesign.beta) - (0.1102 * (180 - 8.7))) <= 1e-12)
        #expect(abs((SRCDesign.beta) - 18.87726) <= 1e-5)

        #expect(!(SRCDesign.supports(inRate: 8_000, outRate: 8_000)))
        #expect(!(SRCDesign.supports(inRate: 8_000, outRate: StreamFormat.dvdRate)))
        #expect(!(SRCDesign.supports(inRate: 11_025, outRate: StreamFormat.cdRate)))
        #expect(!(SRCDesign.supports(inRate: 16_000, outRate: StreamFormat.dvdRate)))
        #expect(!(SRCDesign.supports(inRate: 22_050, outRate: StreamFormat.cdRate)))
        #expect(!(SRCDesign.supports(inRate: 32_000, outRate: StreamFormat.dvdRate)))
        #expect(!(SRCDesign.supports(inRate: 44_099, outRate: StreamFormat.dvdRate)))
        #expect(SRCDesign.supports(inRate: StreamFormat.cdRate, outRate: StreamFormat.cdRate))
        #expect(SRCDesign.supports(inRate: StreamFormat.cdRate, outRate: 192_000))
        #expect(!(SRCDesign.supports(inRate: 7_999, outRate: StreamFormat.cdRate)))
        #expect(!(SRCDesign.supports(inRate: StreamFormat.cdRate, outRate: 0)))
        #expect(!(SRCDesign.supports(inRate: .nan, outRate: StreamFormat.cdRate)))
        #expect(!(SRCDesign.supports(inRate: StreamFormat.cdRate, outRate: .infinity)))
        #expect(!(SRCDesign.supports(inRate: -StreamFormat.cdRate, outRate: StreamFormat.cdRate)))

        #expect(SRCDesign.sameRate(StreamFormat.cdRate, 44_100.4))
        #expect(!(SRCDesign.sameRate(StreamFormat.cdRate, 44_100.5)))
        #expect(!(SRCDesign.sameRate(StreamFormat.cdRate, StreamFormat.dvdRate)))
    }

    @Test func bandEdgesFollowTheLowerNyquist() {
        #expect(SRCDesign.lowerNyquist(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate) == 0.5)
        #expect(abs((SRCDesign.cutoff(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)) - 0.4875) <= 1e-15)
        #expect(abs((SRCDesign.transition(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)) - 0.025) <= 1e-15)
        #expect(abs((SRCDesign.lowerNyquist(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)) - (22_050 / StreamFormat.dvdRate)) <= 1e-15)
        #expect(abs((SRCDesign.cutoff(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)) - 0.447890625) <= 1e-12)
        #expect(abs((SRCDesign.cutoff(inRate: 96_000, outRate: StreamFormat.cdRate)) - 0.2239453125) <= 1e-12)
        #expect(abs((SRCDesign.cutoff(inRate: 768_000, outRate: StreamFormat.cdRate)) - 0.0279931640625) <= 1e-12)
        #expect(!(SRCDesign.supports(inRate: 192_000, outRate: 8_000)))
        let passHz = (SRCDesign.cutoff(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
            - SRCDesign.transition(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) / 2) * StreamFormat.dvdRate
        #expect(abs(passHz - 20_947.5) <= 1e-9)
        let stopHz = (SRCDesign.cutoff(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
            + SRCDesign.transition(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) / 2) * StreamFormat.dvdRate
        #expect(abs(stopHz - 22_050) <= 1e-9, "stopband starts at the output Nyquist: no aliasing into the band")
    }

    @Test func halfWidthIsKaisersLengthEstimate() {
        #expect(SRCDesign.halfWidth(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate) == 240)
        #expect(SRCDesign.halfWidth(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate) == 261)
        #expect(SRCDesign.halfWidth(inRate: 96_000, outRate: StreamFormat.cdRate) == 522)
        #expect(SRCDesign.halfWidth(inRate: 192_000, outRate: StreamFormat.cdRate) == 1_044)
        #expect(SRCDesign.halfWidth(inRate: 768_000, outRate: StreamFormat.cdRate) == 4_173)
        #expect(SRCDesign.halfWidth(inRate: StreamFormat.cdRate, outRate: 768_000) == 240, "upsampling length is set by the input Nyquist")
        #expect(SRCDesign.halfWidth(inRate: StreamFormat.cdRate, outRate: StreamFormat.cdRate) == 240)
        #expect(SRCDesign.halfWidth(inRate: 1e9, outRate: StreamFormat.cdRate) == SRCDesign.maxHalfWidth, "clamped")
        #expect(SRCDesign.halfWidth(inRate: .infinity, outRate: StreamFormat.cdRate) == SRCDesign.maxHalfWidth, "non-finite transition clamps")
        #expect(SRCDesign.halfWidth(inRate: .nan, outRate: StreamFormat.cdRate) == SRCDesign.maxHalfWidth)
    }

    @Test func phasesTrackTheCutoff() {
        #expect(SRCDesign.phases(cutoff: 0.4875) == 250)
        #expect(SRCDesign.phases(cutoff: 0.447890625) == 230)
        #expect(SRCDesign.phases(cutoff: 0.2239453125) == 115)
        #expect(SRCDesign.phases(cutoff: 0.11197265625) == 58)
        #expect(SRCDesign.phases(cutoff: 0.0203125) == SRCDesign.minPhases, "floor")
        #expect(SRCDesign.phases(cutoff: 0.5) == 256)
        #expect(SRCDesign.phases(cutoff: 2) == SRCDesign.maxPhases, "ceiling")
        #expect(SRCDesign.phases(cutoff: .nan) == SRCDesign.minPhases)
        #expect(SRCDesign.phases(cutoff: .infinity) == SRCDesign.minPhases)
        #expect(SRCDesign.phases(cutoff: -1) == SRCDesign.minPhases)
    }

    @Test func lagrangeWeightsSumToOneAndReproduceCubics() {
        var rng = SystemRandomNumberGenerator()
        for _ in 0..<64 {
            let u = Double.random(in: 0..<1, using: &rng)
            let w = SRCLagrange.weights(u)
            #expect(abs((w.0 + w.1 + w.2 + w.3) - 1) <= 1e-14)
            func f(_ x: Double) -> Double {
                0.3 - 1.7 * x + 0.25 * x * x + 0.9 * x * x * x
            }
            let interpolated = w.0 * f(-1) + w.1 * f(0) + w.2 * f(1) + w.3 * f(2)
            #expect(abs(interpolated - f(u)) <= 1e-13)
        }
        let atNode = SRCLagrange.weights(0)
        #expect(atNode.0 == 0)
        #expect(atNode.1 == 1)
        #expect(atNode.2 == 0)
        #expect(atNode.3 == 0)
    }

    @Test func besselI0IsTheExactSeries() {
        #expect(SRCKernelTable.besselI0(0) == 1)
        #expect(abs((SRCKernelTable.besselI0(1)) - 1.2660658777520082) <= 1e-15)
        #expect(abs((SRCKernelTable.besselI0(5)) - 27.239871823604442) <= 1e-13)
        #expect(abs((SRCKernelTable.besselI0(10)) - 2_815.716628466254) <= 1e-11)
        #expect(abs((SRCKernelTable.besselI0(19)) - 16_446_190.440611707) <= 1e-7)
        #expect(abs((SRCKernelTable.besselI0(25)) - 5_774_560_606.4663105) <= 1e-4)
        #expect(SRCKernelTable.besselI0(-10) == SRCKernelTable.besselI0(10), "even")
        #expect(abs(prototypeBesselI0(19) - 16_446_190.440611707) <= 1e-7)
        #expect(abs(prototypeBesselI0(SRCDesign.beta) - (SRCKernelTable.besselI0(SRCDesign.beta))) <= 1e-7)
    }

    @Test func continuousKernelIsEvenBandlimitedAndWindowed() {
        let fc = SRCDesign.cutoff(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)
        let h = SRCDesign.halfWidth(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)
        let beta = SRCDesign.beta
        func k(_ t: Double) -> Double {
            SRCKernelTable.continuous(t, cutoff: fc, halfWidth: h, beta: beta)
        }
        #expect(abs(k(0) - (2 * fc)) <= 1e-15, "peak is 2fc: unity passband gain")
        for t in [0.3, 1.7, 12.25, 100.5, 239.9] {
            #expect(abs(k(t) - k(-t)) <= 1e-18, "even")
        }
        #expect(k(Double(h) + 0.5 + 1e-9) == 0, "zero past the window")
        #expect(k(1_000) == 0)
        #expect(abs(k(Double(h) + 0.5)) < 1e-9, "Kaiser window edge is ≈ 1 / I0(β)")
        let crossing = 1 / (2 * fc)
        #expect(abs(k(crossing)) < 1e-15)
        #expect(abs(k(7 * crossing)) < 1e-15)
        let bare = 2 * fc * sin(Double.pi * 2 * fc * 200.5) / (Double.pi * 2 * fc * 200.5)
        #expect(abs(k(200.5)) < abs(bare) * 1e-3)
    }

    @Test func tableRowsAreTheContinuousKernelIncludingMirroredRows() {
        let table = SRCKernelTable(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
        #expect(table.halfWidth == 261)
        #expect(table.taps == 524)
        #expect(table.phases == 230)
        #expect(table.rows == 233)
        #expect(table.table.count == 233 * 524)
        #expect(table.bytes == 233 * 524 * 8)
        #expect(table.bytes < 1_100_000, "about a megabyte for every ratio")
        #expect(abs((table.step) - (StreamFormat.dvdRate / StreamFormat.cdRate)) <= 1e-15)
        #expect(table.matches(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate))
        #expect(table.matches(inRate: 48_000.4, outRate: 44_099.6))
        #expect(!(table.matches(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)))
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
                #expect(abs((table.entry(phase: phase, tap: j)) - expected) <= 1e-12, "phase \(phase) tap \(j)")
            }
        }
        for phase in [0, 1, p / 2, p - 1] {
            var sum = 0.0
            for j in 0..<table.taps {
                sum += table.entry(phase: phase, tap: j)
            }
            #expect(abs(sum - 1) <= 1e-8, "phase \(phase)")
        }
    }

    @Test func phaseReadoutErrorIsBelowMinus190dB() {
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
            #expect(worst / peak < 3e-10, "\(inRate)→\(outRate): \(20 * log10(worst / peak)) dB")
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

    @Test func streamStartsPrimedAndFirstOutputIsInputTimeZero() {
        let table = SRCKernelTable(inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate)
        let stream = SRCStream(table: table)
        #expect(stream.held == table.halfWidth)
        #expect(stream.position == Double(table.halfWidth))
        #expect(stream.capacity == table.taps + SRCDesign.maxInputFrames + 1)
        #expect(stream.producedTotal == 0)
        #expect(stream.skippedOutputFrames == 0)

        var impulse = [Float](repeating: 0, count: 4_000)
        impulse[0] = 1
        let (l, r, s) = run(table, makeInterleaved(impulse, impulse.map { -$0 }), blocks: [4_000])
        #expect(l.count == s.producedTotal)
        #expect(l.count > 3_000)
        var peakIndex = 0
        for i in 0..<l.count where abs(l[i]) > abs(l[peakIndex]) {
            peakIndex = i
        }
        #expect(peakIndex == 0)
        #expect(abs(l[0] - (2 * table.cutoff)) <= 1e-12)
        #expect(abs(r[0] - -l[0]) <= 1e-15, "channels are independent, same kernel")
        #expect(s.held <= 2 * table.halfWidth + 1)
        #expect(s.position >= Double(table.halfWidth))
    }

    @Test func dCPassesAtUnityAndZeroInputIsExactlyZero() {
        let table = SRCKernelTable(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)
        let ones = [Float](repeating: 1, count: 6_000)
        let (l, _, _) = run(table, makeInterleaved(ones, ones), blocks: [6_000])
        let settle = 2 * table.halfWidth + 8
        #expect(l.count > settle + 1_000)
        for v in l[settle..<(l.count - settle)] {
            #expect(abs(v - 1) <= 1e-9)
        }
        let zeros = [Float](repeating: 0, count: 3_000)
        let (zl, zr, _) = run(table, makeInterleaved(zeros, zeros), blocks: [3_000])
        #expect(zl.allSatisfy { $0 == 0 })
        #expect(zr.allSatisfy { $0 == 0 })
    }

    @Test func passbandToneKeepsAmplitudeAndTimeline() {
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
        #expect(worst < 2e-6, "Float32 input rounding (~6e-8 rms) is the floor here, not the kernel")
        let start = settle
        var re = 0.0
        var im = 0.0
        for k in 0..<4_410 {
            let ph = 2 * Double.pi * 1_000 * Double(k) / outRate
            re += l[start + k] * cos(ph)
            im += l[start + k] * sin(ph)
        }
        let amplitude = 2 * (re * re + im * im).squareRoot() / 4_410
        #expect(abs(amplitude - 1) <= 1e-6)
    }

    @Test func upperPassbandToneIsFlatWhereLinearInterpolationDrooped() {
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
        #expect(worst < 2e-6, "passband flat and image gone to the Float32 floor")
    }

    @Test func toneAboveOutputNyquistVanishes() {
        let inRate = StreamFormat.dvdRate
        let outRate = StreamFormat.cdRate
        let table = SRCKernelTable(inRate: inRate, outRate: outRate)
        let n = 20_000
        let tone = (0..<n).map { Float(sin(2 * Double.pi * 23_900 * Double($0) / inRate)) }
        let (l, _, _) = run(table, makeInterleaved(tone, tone), blocks: [n])
        let settle = 2 * table.halfWidth + 8
        let residual = rms(l[settle..<(l.count - settle)])
        #expect(residual < 1e-6, "\(20 * log10(residual)) dBFS; Float32 input noise above 22.05 kHz is what remains")
        #expect(l[settle..<(l.count - settle)].map { abs($0) }.max() ?? 1 < 1e-5)
    }

    @Test func halfOutputNyquistToneAtHighRatioIsRemoved() {
        let table = SRCKernelTable(inRate: 96_000, outRate: StreamFormat.cdRate)
        let n = 40_000
        let tone = (0..<n).map { Float(sin(2 * Double.pi * 40_000 * Double($0) / 96_000)) }
        let (l, _, _) = run(table, makeInterleaved(tone, tone), blocks: [4_096, 4_096, 4_096, 4_096, 4_096, 4_096, 4_096, 4_096, 4_096, 4_096])
        let settle = table.halfWidth + 8
        #expect(rms(l[settle..<(l.count - settle)]) < 1e-6)
    }

    @Test func streamingIsIndependentOfBlockSize() {
        let table = SRCKernelTable(inRate: StreamFormat.cdRate, outRate: StreamFormat.dvdRate)
        let n = 12_000
        var rng = SystemRandomNumberGenerator()
        let noiseL = (0..<n).map { _ in Float.random(in: -0.5...0.5, using: &rng) }
        let noiseR = (0..<n).map { _ in Float.random(in: -0.5...0.5, using: &rng) }
        let interleaved = makeInterleaved(noiseL, noiseR)
        let (oneL, oneR, _) = run(table, interleaved, blocks: [n])
        let (manyL, manyR, s) = run(table, interleaved, blocks: [1, 7, 512, 3, 4_096, 1_000, 2_000, 100, 50, 900, 3_331])
        #expect(manyL.count == oneL.count)
        for i in 0..<min(oneL.count, manyL.count) {
            // Only the float64 position accumulator differs (compacted vs. one long run).
            #expect(abs(manyL[i] - oneL[i]) <= 1e-7)
            #expect(abs(manyR[i] - oneR[i]) <= 1e-7)
        }
        #expect(s.held <= 2 * table.halfWidth + 1, "compaction keeps at most 2H + 1")
        #expect(s.skippedOutputFrames == 0)
    }
}

private func prototypeBesselI0(_ x: Double) -> Double {
    quantap_src_bessel_i0(x)
}
