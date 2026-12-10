import Accelerate
import Darwin
@testable import Quantap
import XCTest

/// Source-rate widen into the live pipeline: on-grid recover matches DSP-off pack;
/// off-grid / faded 16-bit keeps CATap float.
final class DSPTapGridTests: XCTestCase {
    let frames = 64
    let taps = DSPSincKernel.TapLength.allowed[0]

    func testIdentifiedHoldsInt24RecoverAcross16And24Votes() {
        let confirms = [Int.min, -1, 0, 1, 5, 6, 7, Int.max]
        let flags = [false, true]
        var seenGrid: Set<DSPTapGrid> = []
        var seenHandoff: Set<String> = []
        for silent in flags {
            for modified in flags {
                for gridConfirm in confirms {
                    for isInt16 in flags {
                        for isInt24 in flags {
                            let grid = DSPTapGrid.fromTapVote(modified24: modified, isInt16: isInt16, isInt24: isInt24)
                            let handoff = TapHandoff.identified(modified: modified, isInt16: isInt16, isInt24: isInt24)
                            let integer = isInt16 || isInt24 || modified
                            let wantGrid: DSPTapGrid = integer ? .int24 : .float
                            let wantIngest: HopWidth = if modified {
                                .float32
                            } else if isInt16 {
                                .int16
                            } else if isInt24 {
                                .int24
                            } else {
                                .float32
                            }
                            XCTAssertEqual(
                                grid,
                                wantGrid,
                                "silent=\(silent) mod=\(modified) gridConfirm=\(gridConfirm) 16=\(isInt16) 24=\(isInt24)"
                            )
                            XCTAssertEqual(handoff.grid, wantGrid)
                            XCTAssertEqual(handoff.ingest, wantIngest)
                            seenGrid.insert(wantGrid)
                            seenHandoff.insert("\(handoff.ingest)-\(handoff.grid)")
                        }
                    }
                }
            }
        }
        XCTAssertEqual(seenGrid, [.float, .int24])
        XCTAssertEqual(
            TapHandoff.identified(
                modified: false, isInt16: true, isInt24: false
            ),
            TapHandoff(ingestCode: Int32(quantapHopWidthInt16), gridCode: Int32(DSPTapGrid.int24.rawValue)),
            "INT16 chrome, INT24 DSP recover — 16→24 must not snap grid"
        )
        XCTAssertEqual(TapHandoff.identified(modified: false, isInt16: false, isInt24: true), .int24)
        XCTAssertEqual(
            TapHandoff.identified(
                modified: false, isInt16: true, isInt24: false
            ).grid,
            .int24,
            "track-gap zeros keep INT24 recover"
        )
        XCTAssertEqual(
            TapHandoff.identified(
                modified: true, isInt16: false, isInt24: true
            ),
            TapHandoff(ingestCode: Int32(quantapHopWidthFloat32), gridCode: Int32(DSPTapGrid.int24.rawValue)),
            "join mess is float chrome, leftover INT24 recover"
        )
        XCTAssertEqual(TapHandoff.identified(modified: true, isInt16: true, isInt24: true).grid, .int24)
        XCTAssertEqual(
            TapHandoff.identified(
                modified: true, isInt16: false, isInt24: false
            ),
            TapHandoff(ingestCode: Int32(quantapHopWidthFloat32), gridCode: Int32(DSPTapGrid.int24.rawValue)),
            "join mess without leftover 16/24 flags still holds INT24 recover"
        )
        XCTAssertEqual(
            TapHandoff.identified(
                modified: false, isInt16: false, isInt24: false
            ),
            .catap,
            "unknown before the first on-grid window stays float"
        )
        XCTAssertEqual(DSPTapGrid.float.hopWidth, .float32)
        XCTAssertEqual(DSPTapGrid.int16.hopWidth, .int16)
        XCTAssertEqual(DSPTapGrid.int24.hopWidth, .int24)
        XCTAssertEqual(
            HopWidth.tapIdentified(modified: false, nativeBits: 16),
            TapHandoff.identified(
                modified: false, isInt16: true, isInt24: false
            ).ingest
        )
        XCTAssertFalse(seenHandoff.isEmpty)
        XCTAssertEqual(DSPTapGrid.allCases.count, 3)
        XCTAssertEqual(Set(DSPTapGrid.allCases), [.float, .int16, .int24])
    }

    func testFloatGridPackedMatchesDefaultWiden() {
        guard let pipe = makePipe() else { return XCTFail("pipeline") }
        var src = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            let s = Float(0.2 * sin(2.0 * Double.pi * Double(i) / Double(frames)))
            src[i * 2] = s
            src[i * 2 + 1] = s
        }
        var a = [UInt8](repeating: 0, count: pipe.packedBytes)
        var b = [UInt8](repeating: 0, count: pipe.packedBytes)
        src.withUnsafeBufferPointer { p in
            a.withUnsafeMutableBufferPointer { da in
                _ = pipe.processInterleavedFloat32(p.baseAddress!, packed24: da.baseAddress!)
            }
        }
        guard let pipeB = makePipe() else { return XCTFail("pipeline B") }
        src.withUnsafeBufferPointer { p in
            b.withUnsafeMutableBufferPointer { db in
                _ = pipeB.processInterleavedFloat32(p.baseAddress!, packed24: db.baseAddress!, grid: .float)
            }
        }
        XCTAssertEqual(a, b)
    }

    func testInt16SnapRemovesNoiseAndIdentityToneTapMatchesGrid() {
        guard let pipe = makePipe() else { return XCTFail("pipeline") }
        let word: Int16 = 12_345
        let clean = TapProbeFixtures.floatFromI16(word)
        var src = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            src[i * 2] = clean + 1e-8
            src[i * 2 + 1] = clean - 1e-8
        }
        var left = [Double](repeating: 0, count: frames)
        var right = [Double](repeating: 0, count: frames)
        widen(src, frames: frames, grid: .int16, left: &left, right: &right)
        let want = Double(word) / Double(AudioFormatAnalyzer.scale16)
        for i in 0..<frames {
            XCTAssertEqual(left[i].bitPattern, want.bitPattern, "L[\(i)]")
            XCTAssertEqual(right[i].bitPattern, want.bitPattern, "R[\(i)]")
        }

        var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
        var tone = [Float](repeating: 0, count: frames * 2)
        src.withUnsafeBufferPointer { p in
            packed.withUnsafeMutableBufferPointer { d in
                tone.withUnsafeMutableBufferPointer { t in
                    _ = pipe.processInterleavedFloat32(p.baseAddress!, packed24: d.baseAddress!, toneTap: t.baseAddress!, grid: .int16)
                }
            }
        }
        let toneWant = Float(want)
        for i in 0..<frames {
            XCTAssertEqual(tone[i * 2], toneWant, accuracy: 1e-7)
            XCTAssertEqual(tone[i * 2 + 1], toneWant, accuracy: 1e-7)
        }
    }

    func testInt24SnapMatchesDSPOffConvertAndClearsHalfULP() {
        let word: Int32 = 0x0050_0000
        let clean = TapProbeFixtures.floatFromI24(word)
        let halfUlp: Float = 1.0 / 16_777_216.0
        var src = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            src[i * 2] = clean + halfUlp
            src[i * 2 + 1] = clean
        }
        let recovered = TapProbeFixtures.liveConvertInt24(src, offset: 0, stride: 2, count: frames)
        XCTAssertEqual(recovered, [Int32](repeating: word, count: frames))

        var left = [Double](repeating: 0, count: frames)
        var right = [Double](repeating: 0, count: frames)
        widen(src, frames: frames, grid: .int24, left: &left, right: &right)
        let want = Double(word) / Double(AudioFormatAnalyzer.scale24)
        let dirtyFloat = Double(clean + halfUlp)
        XCTAssertNotEqual(dirtyFloat, want, accuracy: 0)
        for i in 0..<frames {
            XCTAssertEqual(left[i], want, accuracy: 0, "L[\(i)] must be TAP word, not float32")
            XCTAssertEqual(right[i], want, accuracy: 0, "R[\(i)]")
        }
    }

    func testFloatGridKeepsFaded16Bit() {
        let word: Int16 = 12_345
        let faded = TapProbeFixtures.floatFromI16(word) * 0.87
        var src = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            src[i * 2] = faded
            src[i * 2 + 1] = faded
        }
        var left = [Double](repeating: 0, count: frames)
        var right = [Double](repeating: 0, count: frames)
        widen(src, frames: frames, grid: .float, left: &left, right: &right)
        let grid16 = Double(word) / Double(AudioFormatAnalyzer.scale16)
        XCTAssertGreaterThan(abs(left[0] - grid16), 1e-4)
        let scaled = left[0] * Double(AudioFormatAnalyzer.scale16)
        XCTAssertGreaterThan(abs(scaled - scaled.rounded()), 1e-3)

        var snapped = [Double](repeating: 0, count: frames)
        widen(src, frames: frames, grid: .int16, left: &snapped, right: &right)
        XCTAssertNotEqual(snapped[0], left[0], accuracy: 1e-9)
    }

    func testInt16OnGridThroughInt24MatchesInt16Grid() {
        let word: Int16 = 12_345
        let clean = TapProbeFixtures.floatFromI16(word)
        var src = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            src[i * 2] = clean
            src[i * 2 + 1] = clean
        }
        var as16 = [Double](repeating: 0, count: frames)
        var as24 = [Double](repeating: 0, count: frames)
        var right = [Double](repeating: 0, count: frames)
        widen(src, frames: frames, grid: .int16, left: &as16, right: &right)
        widen(src, frames: frames, grid: .int24, left: &as24, right: &right)
        let want = Double(word) / Double(AudioFormatAnalyzer.scale16)
        for i in 0..<frames {
            XCTAssertEqual(as16[i], want, accuracy: 0, "int16[\(i)]")
            XCTAssertEqual(as24[i], want, accuracy: 0, "int24[\(i)] must match 16-bit on-grid")
        }
    }

    /// `vflt16D` then ÷ 32768 matches the float32 detour and `Double(word) / 32768`.
    func widen(
        _ src: [Float],
        frames: Int,
        grid: DSPTapGrid,
        left: inout [Double],
        right: inout [Double]
    ) {
        var scratch = [Float](repeating: 0, count: frames)
        var i16 = [Int16](repeating: 0, count: frames)
        var i32 = [Int32](repeating: 0, count: frames)
        src.withUnsafeBufferPointer { s in
            left.withUnsafeMutableBufferPointer { l in
                right.withUnsafeMutableBufferPointer { r in
                    scratch.withUnsafeMutableBufferPointer { sc in
                        i16.withUnsafeMutableBufferPointer { a in
                            i32.withUnsafeMutableBufferPointer { b in
                                quantap_dsp_widen(
                                    s.baseAddress!,
                                    l.baseAddress!,
                                    r.baseAddress!,
                                    Int32(frames),
                                    Int32(grid.rawValue),
                                    sc.baseAddress!,
                                    a.baseAddress!,
                                    b.baseAddress!
                                )
                            }
                        }
                    }
                }
            }
        }
    }

    func makePipe() -> DSPLivePipeline? {
        DSPLivePipeline(phase: .minimum, filterLength: taps, multiplier: 2, sampleRate: StreamFormat.cdRate, blockFrames: frames)
    }
}

extension DSPTapGridTests {
    func testInt16GridScaleMatchesFloat32DetourToTheBit() {
        let n = 65_536
        var words = [Int16](repeating: 0, count: n)
        for i in 0..<n {
            words[i] = Int16(bitPattern: UInt16(truncatingIfNeeded: i))
        }
        var direct = [Double](repeating: 1, count: n)
        var viaFloat = [Double](repeating: 1, count: n)
        var floats = [Float](repeating: 1, count: n)
        words.withUnsafeBufferPointer { w in
            direct.withUnsafeMutableBufferPointer { d in
                viaFloat.withUnsafeMutableBufferPointer { o in
                    floats.withUnsafeMutableBufferPointer { f in
                        vDSP_vflt16D(w.baseAddress!, 1, d.baseAddress!, 1, vDSP_Length(n))
                        vDSP_vflt16(w.baseAddress!, 1, f.baseAddress!, 1, vDSP_Length(n))
                        vDSP_vspdp(f.baseAddress!, 1, o.baseAddress!, 1, vDSP_Length(n))
                    }
                }
            }
        }
        var inv = 1.0 / Double(AudioFormatAnalyzer.scale16)
        direct.withUnsafeMutableBufferPointer { p in
            vDSP_vsmulD(p.baseAddress!, 1, &inv, p.baseAddress!, 1, vDSP_Length(n))
        }
        viaFloat.withUnsafeMutableBufferPointer { p in
            vDSP_vsmulD(p.baseAddress!, 1, &inv, p.baseAddress!, 1, vDSP_Length(n))
        }
        for i in 0..<n {
            let word = Int16(bitPattern: UInt16(truncatingIfNeeded: i))
            let exact = Double(word) / Double(AudioFormatAnalyzer.scale16)
            XCTAssertEqual(direct[i].bitPattern, viaFloat[i].bitPattern, "detour \(word)")
            XCTAssertEqual(direct[i].bitPattern, exact.bitPattern, "exact \(word)")
        }
    }

    /// `vDSP_vsmaD` is one IEEE fma — the contraction -O3 applies to
    /// `acc[i] += ht * lag[i]` in the DSP C++ files. A split multiply then
    /// add is a different rounding (1 ulp). Clip is a select.
    func testVDSPFusedMultiplyAddAndClipMatchScalarBits() {
        let n = 256
        var acc = [Double](repeating: 0, count: n)
        var lag = [Double](repeating: 0, count: n)
        var ht = 0.37
        for i in 0..<n {
            acc[i] = Double(i - 128) / 128.0
            lag[i] = Double((i * 17) % 64 - 32) / 32.0
        }
        acc[0] = 0
        acc[1] = -0.0
        lag[0] = 0
        var scalar = acc
        for i in 0..<n {
            scalar[i] = fma(ht, lag[i], scalar[i])
        }
        acc.withUnsafeMutableBufferPointer { a in
            lag.withUnsafeBufferPointer { l in
                vDSP_vsmaD(l.baseAddress!, 1, &ht, a.baseAddress!, 1, a.baseAddress!, 1, vDSP_Length(n))
            }
        }
        for i in 0..<n {
            XCTAssertEqual(acc[i].bitPattern, scalar[i].bitPattern, "vsma \(i)")
        }
        // 0.1 × 0.1 + −0.01 splits: the fused result is not the rounded product added on.
        var splitAcc = [-0.01]
        let splitLag = [0.1]
        var splitHt = 0.1
        let split = -0.01 + 0.1 * 0.1
        splitAcc.withUnsafeMutableBufferPointer { a in
            splitLag.withUnsafeBufferPointer { l in
                vDSP_vsmaD(l.baseAddress!, 1, &splitHt, a.baseAddress!, 1, a.baseAddress!, 1, 1)
            }
        }
        XCTAssertEqual(splitAcc[0].bitPattern, fma(0.1, 0.1, -0.01).bitPattern)
        XCTAssertNotEqual(splitAcc[0].bitPattern, split.bitPattern)

        var samples = (0..<n).map { Double($0) / Double(n) * 3 - 1.5 }
        samples[0] = 0.9
        samples[1] = -0.9
        samples[2] = 0
        samples[3] = -0.0
        let lo = -0.9
        let hi = 0.9
        let clipped = samples.map { min(hi, max(lo, $0)) }
        var loVar = lo
        var hiVar = hi
        samples.withUnsafeMutableBufferPointer { p in
            vDSP_vclipD(p.baseAddress!, 1, &loVar, &hiVar, p.baseAddress!, 1, vDSP_Length(n))
        }
        for i in 0..<n {
            XCTAssertEqual(samples[i].bitPattern, clipped[i].bitPattern, "clip \(i)")
        }
    }
}
