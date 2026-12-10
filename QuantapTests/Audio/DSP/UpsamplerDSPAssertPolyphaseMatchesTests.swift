import Accelerate
@testable import Quantap
import XCTest

extension UpsamplerDSPTests {
    func assertPolyphaseMatchesZeroStuffFIR(
        taps: [Double],
        multiplier: Int,
        blockFrames: Int,
        blocks: Int,
        accuracy: Double = 1e-9,
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        guard let interp = quantap_interpolator_create(taps.count, blockFrames, multiplier) else {
            return XCTFail("polyphase alloc", file: file, line: line)
        }
        defer { quantap_interpolator_destroy(interp) }
        quantap_interpolator_load_kernel(interp, taps, taps.count)

        let totalIn = blockFrames * blocks
        var input = [Double](repeating: 0, count: totalIn)
        for i in 0..<totalIn {
            input[i] = sin(Double(i) * 0.4) * 0.7
        }

        var poly = [Double](repeating: 0, count: totalIn * multiplier)
        for block in 0..<blocks {
            let start = block * blockFrames
            input.withUnsafeBufferPointer { inBuf in
                poly.withUnsafeMutableBufferPointer { outBuf in
                    guard let ip = inBuf.baseAddress, let op = outBuf.baseAddress else { return }
                    quantap_interpolator_process(interp, ip.advanced(by: start), op.advanced(by: start * multiplier))
                }
            }
        }

        var stuffed = [Double](repeating: 0, count: totalIn * multiplier)
        for i in 0..<totalIn {
            stuffed[i * multiplier] = input[i]
        }
        let want = naiveFIR(taps: taps, input: stuffed)
        XCTAssertEqual(poly.count, want.count, file: file, line: line)
        for i in poly.indices {
            XCTAssertEqual(poly[i], want[i], accuracy: accuracy, "polyphase mismatch at \(i)", file: file, line: line)
        }
    }

    func assertResetMatchesFresh(
        taps: [Double],
        multiplier: Int,
        blockFrames: Int,
        warmupBlocks: Int,
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        guard
            let dirty = quantap_interpolator_create(taps.count, blockFrames, multiplier),
            let fresh = quantap_interpolator_create(taps.count, blockFrames, multiplier)
        else {
            return XCTFail("reset alloc", file: file, line: line)
        }
        defer { quantap_interpolator_destroy(dirty) }
        defer { quantap_interpolator_destroy(fresh) }
        quantap_interpolator_load_kernel(dirty, taps, taps.count)
        quantap_interpolator_load_kernel(fresh, taps, taps.count)

        var warmup = [Double](repeating: 0.3, count: blockFrames)
        var scratch = [Double](repeating: 0, count: blockFrames * multiplier)
        for i in warmup.indices {
            warmup[i] = sin(Double(i) * 0.7)
        }
        for _ in 0..<warmupBlocks {
            warmup.withUnsafeBufferPointer { inBuf in
                scratch.withUnsafeMutableBufferPointer { outBuf in
                    guard let ip = inBuf.baseAddress, let op = outBuf.baseAddress else { return }
                    quantap_interpolator_process(dirty, ip, op)
                }
            }
        }
        quantap_interpolator_reset(dirty)

        var impulse = [Double](repeating: 0, count: blockFrames)
        impulse[0] = 1
        var fromDirty = [Double](repeating: 0, count: blockFrames * multiplier)
        var fromFresh = [Double](repeating: 0, count: blockFrames * multiplier)
        impulse.withUnsafeBufferPointer { inBuf in
            fromDirty.withUnsafeMutableBufferPointer { d in
                fromFresh.withUnsafeMutableBufferPointer { f in
                    guard let ip = inBuf.baseAddress, let dp = d.baseAddress, let fp = f.baseAddress else { return }
                    quantap_interpolator_process(dirty, ip, dp)
                    quantap_interpolator_process(fresh, ip, fp)
                }
            }
        }
        for i in fromDirty.indices {
            XCTAssertEqual(
                fromDirty[i],
                fromFresh[i],
                accuracy: 1e-12,
                "resetRuntime leftover at \(i) (B=\(blockFrames))",
                file: file,
                line: line
            )
        }
    }

    func passbandPhaseError(_ taps: [Double], multiplier: Int) -> Double {
        let fftN = 2_048
        let fc = 0.5 / Double(max(multiplier, 1))
        let maxBin = max(3, Int(0.75 * fc * Double(fftN)))
        var omegaPhi = 0.0
        var omega2 = 0.0
        var phases = [Double](repeating: 0, count: maxBin + 1)
        for k in 1...maxBin {
            var re = 0.0
            var im = 0.0
            for i in taps.indices {
                let a = -2.0 * Double.pi * Double(k) * Double(i) / Double(fftN)
                re += taps[i] * cos(a)
                im += taps[i] * sin(a)
            }
            var ph = atan2(im, re)
            if k > 1 {
                var d = ph - phases[k - 1]
                while d > Double.pi {
                    d -= 2 * Double.pi
                }
                while d < -Double.pi {
                    d += 2 * Double.pi
                }
                ph = phases[k - 1] + d
            }
            phases[k] = ph
            let w = 2.0 * Double.pi * Double(k) / Double(fftN)
            omegaPhi += w * ph
            omega2 += w * w
        }
        let tau = omega2 > 0 ? -omegaPhi / omega2 : 0
        var err2 = 0.0
        for k in 1...maxBin {
            let w = 2.0 * Double.pi * Double(k) / Double(fftN)
            let e = phases[k] + w * tau
            err2 += e * e
        }
        return sqrt(err2 / Double(maxBin))
    }

    func naiveFIR(taps: [Double], input: [Double]) -> [Double] {
        guard !input.isEmpty, !taps.isEmpty else { return [Double](repeating: 0, count: input.count) }
        var padded = [Double](repeating: 0, count: taps.count - 1 + input.count)
        padded.replaceSubrange((taps.count - 1)..<padded.count, with: input)
        var y = [Double](repeating: 0, count: input.count)
        padded.withUnsafeBufferPointer { pBuf in
            taps.withUnsafeBufferPointer { tBuf in
                y.withUnsafeMutableBufferPointer { yBuf in
                    vDSP_convD(
                        pBuf.baseAddress!,
                        1,
                        tBuf.baseAddress! + (taps.count - 1),
                        -1,
                        yBuf.baseAddress!,
                        1,
                        vDSP_Length(input.count),
                        vDSP_Length(taps.count)
                    )
                }
            }
        }
        return y
    }
}
