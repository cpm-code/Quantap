@testable import Quantap
import XCTest

extension AudioFormatAnalyzerLSBTests {
    func testCollectWorstMissesLocksInsertion() {
        let residual: [Float] = [0.01, 0.90, 0.20, 0.50, 0.05, 0.70]
        let fixed: [Int32] = [1, 2, 3, 4, 5, 6]
        let floats: [Float] = [0.1, 0.2, 0.3, 0.4, 0.5, 0.6]
        var bestE = [Double](repeating: -1, count: 3)
        var bestF = [Float](repeating: 0, count: 3)
        var bestW = [Int32](repeating: 0, count: 3)
        var bestFr = [Int](repeating: -1, count: 3)
        var bestCh = [Int](repeating: -1, count: 3)
        residual.withUnsafeBufferPointer { r in
            fixed.withUnsafeBufferPointer { f in
                floats.withUnsafeBufferPointer { p in
                    AudioFormatAnalyzer.collectWorstMisses(
                        residual: r.baseAddress!,
                        fixed: f.baseAddress!,
                        floats: p.baseAddress!,
                        stride: 1,
                        count: residual.count,
                        planar: false,
                        channel: 4,
                        channels: 2,
                        bestF: &bestF,
                        bestW: &bestW,
                        bestE: &bestE,
                        bestFr: &bestFr,
                        bestCh: &bestCh
                    )
                }
            }
        }
        XCTAssertEqual(bestE, [Double(Float(0.50)), Double(Float(0.90)), Double(Float(0.70))])
        XCTAssertEqual(bestW, [4, 2, 6])
        XCTAssertEqual(bestF, [0.4, 0.2, 0.6])
        XCTAssertEqual(bestFr, [1, 0, 2])
        XCTAssertEqual(bestCh, [1, 1, 1])

        bestE = [Double](repeating: -1, count: 3)
        residual.withUnsafeBufferPointer { r in
            fixed.withUnsafeBufferPointer { f in
                floats.withUnsafeBufferPointer { p in
                    AudioFormatAnalyzer.collectWorstMisses(
                        residual: r.baseAddress!,
                        fixed: f.baseAddress!,
                        floats: p.baseAddress!,
                        stride: 1,
                        count: residual.count,
                        planar: true,
                        channel: 3,
                        channels: 2,
                        bestF: &bestF,
                        bestW: &bestW,
                        bestE: &bestE,
                        bestFr: &bestFr,
                        bestCh: &bestCh
                    )
                }
            }
        }
        XCTAssertEqual(bestFr, [3, 1, 5])
        XCTAssertEqual(bestCh, [3, 3, 3])

        // A tie does not replace. A zero residual does not enter.
        let tieResidual: [Float] = [0, 0.4, 0.4]
        let tieFixed: [Int32] = [7, 10, 11]
        var tieE = [Double](repeating: -1, count: 1)
        var tieW = [Int32](repeating: 0, count: 1)
        var tieF = [Float](repeating: 0, count: 1)
        var tieFr = [Int](repeating: -1, count: 1)
        var tieCh = [Int](repeating: -1, count: 1)
        tieResidual.withUnsafeBufferPointer { r in
            tieFixed.withUnsafeBufferPointer { f in
                floats.withUnsafeBufferPointer { p in
                    AudioFormatAnalyzer.collectWorstMisses(
                        residual: r.baseAddress!,
                        fixed: f.baseAddress!,
                        floats: p.baseAddress!,
                        stride: 1,
                        count: tieResidual.count,
                        planar: true,
                        channel: 0,
                        channels: 1,
                        bestF: &tieF,
                        bestW: &tieW,
                        bestE: &tieE,
                        bestFr: &tieFr,
                        bestCh: &tieCh
                    )
                    AudioFormatAnalyzer.collectWorstMisses(
                        residual: r.baseAddress!,
                        fixed: f.baseAddress!,
                        floats: p.baseAddress!,
                        stride: 1,
                        count: 0,
                        planar: true,
                        channel: 0,
                        channels: 1,
                        bestF: &tieF,
                        bestW: &tieW,
                        bestE: &tieE,
                        bestFr: &tieFr,
                        bestCh: &tieCh
                    )
                }
            }
        }
        XCTAssertEqual(tieE, [Double(Float(0.4))])
        XCTAssertEqual(tieW, [10])
        XCTAssertEqual(tieFr, [1])
    }

    func testCollectWorstMaterialLSBLocksInsertion() {
        let fixed: [Int32] = [
            (1_000 << 8) | 0x10,
            (1_000 << 8) | 0x7F,
            (1_000 << 8) | 0x01,
            (1_000 << 8) | 0x00,
            (1_000 << 8) | 0x40,
            (1_000 << 8) | 0x20,
            40,
            (1_000 << 8) | 0xFD,
        ]
        let floats = fixed.map { floatFromI24($0) }
        var bestLSB = [Int](repeating: 0, count: 3)
        var bestF = [Float](repeating: 0, count: 3)
        var bestW = [Int32](repeating: 0, count: 3)
        var bestE = [Double](repeating: -1, count: 3)
        var bestFr = [Int](repeating: -1, count: 3)
        var bestCh = [Int](repeating: -1, count: 3)
        fixed.withUnsafeBufferPointer { f in
            floats.withUnsafeBufferPointer { p in
                AudioFormatAnalyzer.collectWorstMaterialLSB(
                    fixed: f.baseAddress!,
                    floats: p.baseAddress!,
                    stride: 1,
                    count: fixed.count,
                    planar: true,
                    channel: 0,
                    channels: 1,
                    bestF: &bestF,
                    bestW: &bestW,
                    bestE: &bestE,
                    bestFr: &bestFr,
                    bestCh: &bestCh,
                    bestLSB: &bestLSB
                )
            }
        }
        XCTAssertEqual(bestLSB, [0xFD, 127, 64])
        XCTAssertEqual(bestW, [fixed[7], fixed[1], fixed[4]])
        XCTAssertEqual(bestFr, [7, 1, 4])
        XCTAssertEqual(bestCh, [0, 0, 0])
        for i in 0..<3 {
            XCTAssertEqual(bestE[i], Double(quantap_tap_float_residual(bestF[i], AudioFormatAnalyzer.scale24)))
        }

        bestLSB = [Int](repeating: 0, count: 3)
        fixed.withUnsafeBufferPointer { f in
            floats.withUnsafeBufferPointer { p in
                AudioFormatAnalyzer.collectWorstMaterialLSB(
                    fixed: f.baseAddress!,
                    floats: p.baseAddress!,
                    stride: 1,
                    count: fixed.count,
                    planar: false,
                    channel: 0,
                    channels: 2,
                    bestF: &bestF,
                    bestW: &bestW,
                    bestE: &bestE,
                    bestFr: &bestFr,
                    bestCh: &bestCh,
                    bestLSB: &bestLSB
                )
            }
        }
        XCTAssertEqual(bestFr, [3, 0, 2])
        XCTAssertEqual(bestCh, [1, 1, 0])
    }

    func testKnownPeakMatchesFreshMaxMagnitude() {
        let buf: [Float] = [-12_345, 1, 256, 20_000].map { floatFromI16($0) }
        let host = AudioFormatAnalyzer(maxSamples: buf.count)
        let a = buf.withUnsafeBufferPointer { host.probe(buffer: $0.baseAddress!, count: buf.count) }
        let peak = buf.map { abs($0) }.max() ?? 0
        let b = buf.withUnsafeBufferPointer {
            host.probe(buffer: $0.baseAddress!, count: buf.count, knownPeak: peak)
        }
        XCTAssertEqual(a.verdict, .onGrid)
        XCTAssertEqual(a.verdict, b.verdict)
        XCTAssertEqual(a.tapBitDepth, b.tapBitDepth)
        XCTAssertEqual(a.tapBitDepth, 16)
    }

    func testTapDumpDataSetSlotFillsFixedSlots() {
        var data = TapDumpData.empty
        let sample = TapProbeSample(frame: 9, channel: 1, float: 0.25, int24: 42, err: 0.001, lsb: 42)
        data.setSlot(0, sample)
        data.setSlot(4, sample)
        data.count = 5
        XCTAssertEqual(data.s0.frame, 9)
        XCTAssertEqual(data.s4.lsb, 42)
        XCTAssertEqual(data.array.count, 5)
        data.setSlot(99, sample)
        XCTAssertEqual(data.s1.frame, 0)
    }

    func probe(_ buffer: [Float], maxSamples: Int? = nil) -> TapGridProbe {
        let host = AudioFormatAnalyzer(maxSamples: maxSamples ?? max(buffer.count, 64))
        return TapProbeFixtures.probe(buffer, analyzer: host)
    }

    func floatFromI24(_ i24: Int32) -> Float {
        TapProbeFixtures.floatFromI24(i24)
    }

    func floatFromI16(_ i16: Int16) -> Float {
        TapProbeFixtures.floatFromI16(i16)
    }
}
