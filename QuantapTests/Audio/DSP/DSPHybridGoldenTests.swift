@testable import Quantap
import XCTest

final class DSPHybridGoldenTests: XCTestCase {
    func testCrossoverIsComplementaryOnImpulse() {
        let xo = DSPCrossover(sampleRate: StreamFormat.cdRate, frequency: 5_000, tapCount: 31)
        XCTAssertEqual(xo.delay, 15)
        XCTAssertEqual(xo.taps.reduce(0, +), 1.0, accuracy: 1e-12)
        var input = [Double](repeating: 0, count: 64)
        input[0] = 1
        var low = [Double](repeating: 0, count: 64)
        var high = [Double](repeating: 0, count: 64)
        input.withUnsafeBufferPointer { inP in
            low.withUnsafeMutableBufferPointer { lo in
                high.withUnsafeMutableBufferPointer { hi in
                    xo.split(input: inP.baseAddress!, frames: 64, low: lo.baseAddress!, high: hi.baseAddress!)
                }
            }
        }
        for i in 0..<64 {
            let delayed = i == xo.delay ? 1.0 : 0.0
            XCTAssertEqual(low[i] + high[i], delayed, accuracy: 1e-12, "complementary at \(i)")
        }
        XCTAssertEqual(low[xo.delay], xo.taps[xo.delay], accuracy: 1e-12)
    }

    func testCrossoverSendsDCToLowAndNyquistToHigh() {
        let xo = DSPCrossover(sampleRate: StreamFormat.cdRate, frequency: 5_000, tapCount: 63)
        let n = 256
        let dc = [Double](repeating: 1, count: n)
        var low = [Double](repeating: 0, count: n)
        var high = [Double](repeating: 0, count: n)
        dc.withUnsafeBufferPointer { inP in
            low.withUnsafeMutableBufferPointer { lo in
                high.withUnsafeMutableBufferPointer { hi in
                    xo.split(input: inP.baseAddress!, frames: n, low: lo.baseAddress!, high: hi.baseAddress!)
                    xo.split(input: inP.baseAddress!, frames: n, low: lo.baseAddress!, high: hi.baseAddress!)
                }
            }
        }
        let settledLow = low.suffix(n / 2).reduce(0, +) / Double(n / 2)
        let settledHigh = high.suffix(n / 2).reduce(0, +) / Double(n / 2)
        XCTAssertEqual(settledLow, 1.0, accuracy: 2e-2)
        XCTAssertEqual(settledHigh, 0.0, accuracy: 2e-2)

        let xo2 = DSPCrossover(sampleRate: StreamFormat.cdRate, frequency: 5_000, tapCount: 63)
        var nyquist = [Double](repeating: 0, count: n)
        for i in 0..<n {
            nyquist[i] = i % 2 == 0 ? 1.0 : -1.0
        }
        nyquist.withUnsafeBufferPointer { inP in
            low.withUnsafeMutableBufferPointer { lo in
                high.withUnsafeMutableBufferPointer { hi in
                    xo2.split(input: inP.baseAddress!, frames: n, low: lo.baseAddress!, high: hi.baseAddress!)
                    xo2.split(input: inP.baseAddress!, frames: n, low: lo.baseAddress!, high: hi.baseAddress!)
                }
            }
        }
        let lowE = low.suffix(n / 2).map { $0 * $0 }.reduce(0, +)
        let highE = high.suffix(n / 2).map { $0 * $0 }.reduce(0, +)
        XCTAssertGreaterThan(highE, lowE * 4)
    }

    func testIntegerDelayShiftsImpulse() {
        let delay = DSPIntegerDelay(length: 3)
        var input = [Double](repeating: 0, count: 8)
        input[0] = 0.5
        var output = [Double](repeating: 0, count: 8)
        input.withUnsafeBufferPointer { inP in
            output.withUnsafeMutableBufferPointer { outP in
                delay.process(input: inP.baseAddress!, output: outP.baseAddress!, frames: 8)
            }
        }
        XCTAssertEqual(output, [0, 0, 0, 0.5, 0, 0, 0, 0])
    }

    func testIntegerDelayZeroIsCopy() {
        let delay = DSPIntegerDelay(length: 0)
        let input = [1.0, -2.0, 3.0]
        var output = [Double](repeating: 0, count: 3)
        input.withUnsafeBufferPointer { inP in
            output.withUnsafeMutableBufferPointer { outP in
                delay.process(input: inP.baseAddress!, output: outP.baseAddress!, frames: 3)
            }
        }
        XCTAssertEqual(output, input)
    }

    func testIntegerDelayLongerThanBlockStitchesImpulse() {
        let d = 1_000
        let delay = DSPIntegerDelay(length: d)
        let block = 64
        var input = [Double](repeating: 0, count: block)
        input[0] = 1
        var output = [Double](repeating: 0, count: block)
        var all: [Double] = []
        all.reserveCapacity(20 * block)
        for b in 0..<20 {
            if b > 0 {
                for i in 0..<block {
                    input[i] = 0
                }
            }
            input.withUnsafeBufferPointer { inP in
                output.withUnsafeMutableBufferPointer { outP in
                    delay.process(input: inP.baseAddress!, output: outP.baseAddress!, frames: block)
                }
            }
            all.append(contentsOf: output)
        }
        XCTAssertEqual(all[d], 1.0, accuracy: 0)
        XCTAssertEqual(all.filter { $0 != 0 }.count, 1)
    }

    func testCrossoverComplementaryAcrossBlocks() {
        let xo = DSPCrossover(sampleRate: StreamFormat.cdRate, frequency: 5_000, tapCount: 31)
        var input = [Double](repeating: 0, count: 8)
        input[0] = 1
        var low = [Double](repeating: 0, count: 8)
        var high = [Double](repeating: 0, count: 8)
        var recon: [Double] = []
        for b in 0..<8 {
            if b > 0 {
                for i in 0..<8 {
                    input[i] = 0
                }
            }
            input.withUnsafeBufferPointer { inP in
                low.withUnsafeMutableBufferPointer { lo in
                    high.withUnsafeMutableBufferPointer { hi in
                        xo.split(input: inP.baseAddress!, frames: 8, low: lo.baseAddress!, high: hi.baseAddress!)
                    }
                }
            }
            for i in 0..<8 {
                recon.append(low[i] + high[i])
            }
        }
        XCTAssertEqual(recon[xo.delay], 1.0, accuracy: 1e-12)
        for (i, y) in recon.enumerated() where i != xo.delay {
            XCTAssertEqual(y, 0, accuracy: 1e-12, "leak at \(i)")
        }
    }

    func testMixHoldEndpointsAndMidpoint() {
        let lin = [Double](repeating: 2.0, count: 8)
        let alt = [Double](repeating: 8.0, count: 8)
        let mix0 = [0.0, 0.0, 0.0, 0.0]
        let mix1 = [1.0, 1.0, 1.0, 1.0]
        let mixH = [0.5, 0.5, 0.5, 0.5]
        var out = [Double](repeating: 0, count: 8)
        lin.withUnsafeBufferPointer { l in
            alt.withUnsafeBufferPointer { a in
                mix0.withUnsafeBufferPointer { m in
                    out.withUnsafeMutableBufferPointer { o in
                        DSPSincKernel.mixHold(
                            linear: l.baseAddress!,
                            alignedMin: a.baseAddress!,
                            mixIn: m.baseAddress!,
                            inputFrames: 4,
                            multiplier: 2,
                            out: o.baseAddress!
                        )
                    }
                }
            }
        }
        XCTAssertEqual(out, [Double](repeating: 2.0, count: 8))
        lin.withUnsafeBufferPointer { l in
            alt.withUnsafeBufferPointer { a in
                mix1.withUnsafeBufferPointer { m in
                    out.withUnsafeMutableBufferPointer { o in
                        DSPSincKernel.mixHold(
                            linear: l.baseAddress!,
                            alignedMin: a.baseAddress!,
                            mixIn: m.baseAddress!,
                            inputFrames: 4,
                            multiplier: 2,
                            out: o.baseAddress!
                        )
                    }
                }
            }
        }
        XCTAssertEqual(out, [Double](repeating: 8.0, count: 8))
        lin.withUnsafeBufferPointer { l in
            alt.withUnsafeBufferPointer { a in
                mixH.withUnsafeBufferPointer { m in
                    out.withUnsafeMutableBufferPointer { o in
                        DSPSincKernel.mixHold(
                            linear: l.baseAddress!,
                            alignedMin: a.baseAddress!,
                            mixIn: m.baseAddress!,
                            inputFrames: 4,
                            multiplier: 2,
                            out: o.baseAddress!
                        )
                    }
                }
            }
        }
        XCTAssertEqual(out, [Double](repeating: 5.0, count: 8))
    }

    func testMixPerSampleEndpoints() {
        let lin = [1.0, 2.0, 3.0, 4.0]
        let alt = [5.0, 6.0, 7.0, 8.0]
        var out = [Double](repeating: 0, count: 4)
        let mix0 = [0.0, 0.0, 0.0, 0.0]
        let mix1 = [1.0, 1.0, 1.0, 1.0]
        let mixH = [0.25, 0.5, 0.75, 1.0]
        lin.withUnsafeBufferPointer { l in
            alt.withUnsafeBufferPointer { a in
                mix0.withUnsafeBufferPointer { m in
                    out.withUnsafeMutableBufferPointer { o in
                        DSPSincKernel.mixPerSample(
                            linear: l.baseAddress!,
                            alignedMin: a.baseAddress!,
                            mix: m.baseAddress!,
                            frames: 4,
                            out: o.baseAddress!
                        )
                    }
                }
            }
        }
        XCTAssertEqual(out, lin)
        lin.withUnsafeBufferPointer { l in
            alt.withUnsafeBufferPointer { a in
                mix1.withUnsafeBufferPointer { m in
                    out.withUnsafeMutableBufferPointer { o in
                        DSPSincKernel.mixPerSample(
                            linear: l.baseAddress!,
                            alignedMin: a.baseAddress!,
                            mix: m.baseAddress!,
                            frames: 4,
                            out: o.baseAddress!
                        )
                    }
                }
            }
        }
        XCTAssertEqual(out, alt)
        lin.withUnsafeBufferPointer { l in
            alt.withUnsafeBufferPointer { a in
                mixH.withUnsafeBufferPointer { m in
                    out.withUnsafeMutableBufferPointer { o in
                        DSPSincKernel.mixPerSample(
                            linear: l.baseAddress!,
                            alignedMin: a.baseAddress!,
                            mix: m.baseAddress!,
                            frames: 4,
                            out: o.baseAddress!
                        )
                    }
                }
            }
        }
        XCTAssertEqual(out[0], 2.0, accuracy: 1e-15)
        XCTAssertEqual(out[1], 4.0, accuracy: 1e-15)
        XCTAssertEqual(out[2], 6.0, accuracy: 1e-15)
        XCTAssertEqual(out[3], 8.0, accuracy: 1e-15)
    }

    func testHoldTapToHighRate() {
        let tap = [0.0, 0.5, 1.0]
        var out = [Double](repeating: 0, count: 6)
        tap.withUnsafeBufferPointer { t in
            out.withUnsafeMutableBufferPointer { o in
                DSPSincKernel.holdTapToHighRate(tap: t.baseAddress!, tapFrames: 3, multiplier: 2, out: o.baseAddress!)
            }
        }
        XCTAssertEqual(out, [0.0, 0.0, 0.5, 0.5, 1.0, 1.0])
    }

    func testLerpTapToHighRateIsContinuousAcrossTaps() {
        let tap = [0.0, 1.0]
        var out = [Double](repeating: 0, count: 8)
        let last = tap.withUnsafeBufferPointer { t in
            out.withUnsafeMutableBufferPointer { o in
                DSPSincKernel.lerpTapToHighRate(tap: t.baseAddress!, tapFrames: 2, multiplier: 4, prevTap: 0.0, out: o.baseAddress!)
            }
        }
        XCTAssertEqual(last, 1.0)
        XCTAssertEqual(out[0], 0.0, accuracy: 1e-15)
        XCTAssertEqual(out[3], 0.0, accuracy: 1e-15)
        XCTAssertEqual(out[4], 0.25, accuracy: 1e-15)
        XCTAssertEqual(out[5], 0.50, accuracy: 1e-15)
        XCTAssertEqual(out[6], 0.75, accuracy: 1e-15)
        XCTAssertEqual(out[7], 1.00, accuracy: 1e-15)
        for i in 1..<out.count {
            XCTAssertLessThan(abs(out[i] - out[i - 1]), 0.26, "ZOH stair at \(i): \(out[i - 1]) → \(out[i])")
        }
    }

    func testIntegerDelayWrapWhenBlockExceedsLength() {
        let d = 8_191
        let frames = DSPLive.blockFrames * DSPLive.defaultMultiplier
        XCTAssertGreaterThan(frames, d)
        let delay = DSPIntegerDelay(length: d)
        var input = [Double](repeating: 0, count: frames)
        var output = [Double](repeating: 0, count: frames)
        var prevTail = 0.0
        var n = 0
        for b in 0..<6 {
            for i in 0..<frames {
                input[i] = 0.4 * sin(
                    2.0 * Double.pi * 1_000.0 * Double(n) / (DSPLive.fallbackRate * 4.0)
                )
                n += 1
            }
            input.withUnsafeBufferPointer { inP in
                output.withUnsafeMutableBufferPointer { outP in
                    delay.process(input: inP.baseAddress!, output: outP.baseAddress!, frames: frames)
                }
            }
            if b >= 2 {
                let jump = abs(output[0] - prevTail)
                let step = abs(output[1] - output[0])
                XCTAssertLessThan(jump, max(8 * step, 1e-9), "delay wrap seam")
            }
            prevTail = output[frames - 1]
        }
    }

    func testDeltaPeakAndWrite() {
        let a = [0.0, 1.0, -0.5]
        let b = [0.0, 0.25, 0.5]
        var out = [Double](repeating: 0, count: 3)
        let peak = a.withUnsafeBufferPointer { ap in
            b.withUnsafeBufferPointer { bp in
                out.withUnsafeMutableBufferPointer { op in
                    DSPSincKernel.deltaPeak(ap.baseAddress!, bp.baseAddress!, frames: 3, out: op.baseAddress!)
                }
            }
        }
        XCTAssertEqual(out, [0.0, 0.75, -1.0])
        XCTAssertEqual(peak, 1.0, accuracy: 1e-15)
    }

    // Hybrid: bands music splits at 5 kHz; Solo delta must still be
    // linear − aligned min of the *same* TAP signal, not low-linear minus high-min.
}
