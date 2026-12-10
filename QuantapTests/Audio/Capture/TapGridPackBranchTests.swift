import AVFoundation
@testable import Quantap
import XCTest

extension TapGridPackTests {
    func words(_ out: [UInt8], outBPS: Int) -> [Int32] {
        switch outBPS {
        case 2:
            out.withUnsafeBytes { raw in
                raw.bindMemory(to: Int16.self).map { Int32($0) }
            }
        case 3:
            stride(from: 0, to: out.count, by: 3).map { i in
                let u = Int32(out[i]) | Int32(out[i + 1]) << 8 | Int32(out[i + 2]) << 16
                return u & 0x80_0000 != 0 ? u | ~0x00FF_FFFF : u
            }
        default:
            out.withUnsafeBytes { Array($0.bindMemory(to: Int32.self)) }
        }
    }

    func testGenericSampleSourceBitsAndExactReads() {
        func reader(isFloat: Bool, planar: Bool, container: Int, bits: Int, alignedHigh: Bool = false, channels: Int = 2) -> TapGenericSample {
            TapGenericSample(isFloat: isFloat, isNonInterleaved: planar, containerBytes: container, bitsPerChannel: bits, alignedHigh: alignedHigh, channels: channels)
        }
        XCTAssertEqual(reader(isFloat: true, planar: false, container: 4, bits: 32).sourceBits, 0)
        XCTAssertEqual(reader(isFloat: false, planar: false, container: 2, bits: 16).sourceBits, 16)
        XCTAssertEqual(reader(isFloat: false, planar: false, container: 3, bits: 24).sourceBits, 24)
        XCTAssertEqual(reader(isFloat: false, planar: false, container: 4, bits: 24).sourceBits, 24)
        XCTAssertEqual(reader(isFloat: false, planar: false, container: 4, bits: 32).sourceBits, 32)
        XCTAssertEqual(reader(isFloat: false, planar: false, container: 1, bits: 8).sourceBits, 0)

        let i16: [Int16] = [1_000, -2_000, 3_000, -4_000]
        i16.withUnsafeBytes { raw in
            let r = reader(isFloat: false, planar: false, container: 2, bits: 16)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 0, channel: 0), 1_000.0 / 32_768)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 1, channel: 1), -4_000.0 / 32_768)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 1, channel: 5), -4_000.0 / 32_768)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: nil, frame: 0, channel: 0), 0, "nil source is silence")
        }
        let i24: [UInt8] = [0x01, 0x00, 0x00, 0xFF, 0xFF, 0xFF]
        i24.withUnsafeBytes { raw in
            let r = reader(isFloat: false, planar: false, container: 3, bits: 24)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 0, channel: 0), 1.0 / 8_388_608)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 0, channel: 1), -1.0 / 8_388_608)
        }
        let i32: [Int32] = [1, Int32.min, 0x1234_5678, -0x1234_5678]
        i32.withUnsafeBytes { raw in
            let r = reader(isFloat: false, planar: false, container: 4, bits: 32)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 0, channel: 0), 1.0 / 2_147_483_648)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 0, channel: 1), -1)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 1, channel: 0), Double(0x1234_5678) / 2_147_483_648)
            let high = reader(isFloat: false, planar: false, container: 4, bits: 24, alignedHigh: true)
            XCTAssertEqual(high.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 1, channel: 0), Double(0x12_3456) / 8_388_608)
            let low = reader(isFloat: false, planar: false, container: 4, bits: 24, alignedHigh: false)
            XCTAssertEqual(low.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 1, channel: 0), Double(0x34_5678) / 8_388_608)
            XCTAssertEqual(low.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 0, channel: 1), 0, "Int32.min low 24 bits are zero")
        }
        let planarL: [Int16] = [500, 600]
        planarL.withUnsafeBytes { raw in
            let r = reader(isFloat: false, planar: true, container: 2, bits: 16)
            XCTAssertEqual(r.read(left: raw.baseAddress, right: nil, interleaved: nil, frame: 1, channel: 1), 600.0 / 32_768)
            XCTAssertEqual(r.read(left: raw.baseAddress, right: nil, interleaved: nil, frame: 0, channel: 0), 500.0 / 32_768)
        }
        let f: [Float] = [0.25, -0.5]
        f.withUnsafeBytes { raw in
            let r = reader(isFloat: true, planar: false, container: 4, bits: 32)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 0, channel: 1), -0.5)
        }
        let d: [Double] = [0.125, 1.0 / 3.0]
        d.withUnsafeBytes { raw in
            let r = reader(isFloat: true, planar: false, container: 8, bits: 64)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 0, channel: 1), 1.0 / 3.0)
        }
        i16.withUnsafeBytes { raw in
            let r = reader(isFloat: false, planar: false, container: 1, bits: 8)
            XCTAssertEqual(r.read(left: nil, right: nil, interleaved: raw.baseAddress, frame: 0, channel: 0), 0)
        }
    }

    func testCGridWordAndFloatPackCoverEveryGridPipeNaNAndRails() {
        let pipes = [2, 3, 4]
        let blocks = [0, 1, 2, 3]
        let x16 = Double(f16(12_345))
        let x24 = Double(f24(0x12_3457))
        let x32 = Double(f32(0x20_0001))
        let samples = [x16, x24, x32, 1.0, -1.0, 1.2, -1.2, Double.nan, Double(offUnitDyadicSample)]
        for block in blocks {
            for pipe in pipes {
                for sample in samples {
                    var state: UInt32 = 0x5EED_A11D
                    var prevL = 0.0
                    var prevR = 0.0
                    let before = state
                    let word = quantap_grid_word(sample, Int32(block), Int32(pipe), &state, &prevL, &prevR, 0)
                    let pipeBits = pipe * 8
                    let blockBits = block == 0 ? 16 : block == 1 ? 24 : block == 2 ? 32 : Int.max
                    if blockBits <= pipeBits, sample.isFinite, abs(sample) <= 1 {
                        XCTAssertEqual(state, before, "exact block \(block) pipe \(pipe) does not draw")
                    }
                    if !sample.isFinite {
                        XCTAssertLessThanOrEqual(abs(word), 1, "NaN block \(block) pipe \(pipe) stays inside one LSB of silence")
                    }
                    if sample > 1 {
                        let rail: Int32 = pipe == 2 ? 32_767 : pipe == 3 ? 8_388_607 : (block == 3 ? Int32(8_388_607) << 8 : Int32.max)
                        XCTAssertEqual(word, rail, "+\(sample) block \(block) pipe \(pipe)")
                    }
                    if sample < -1 {
                        let rail: Int32 = pipe == 2 ? -32_768 : pipe == 3 ? -8_388_608 : Int32.min
                        XCTAssertEqual(word, rail, "\(sample) block \(block) pipe \(pipe)")
                    }
                }
            }
        }
        var state: UInt32 = 0x5EED_A11D
        var prevL = 0.0
        var prevR = 0.0
        let drawn = quantap_grid_word(x24, 1, 2, &state, &prevL, &prevR, 0)
        let expect = UInt32(0x5EED_A11D) &* UInt32(1_664_525) &+ UInt32(1_013_904_223)
        XCTAssertEqual(state, expect)
        XCTAssertLessThanOrEqual(abs(Double(drawn) - x24 * 32_768), 1.5)
        let again = quantap_grid_word(x24, 1, 2, &state, &prevL, &prevR, 1)
        XCTAssertNotEqual(prevR, 0)
        XCTAssertLessThanOrEqual(abs(Double(again) - x24 * 32_768), 1.5)

        let left = [f16(1), f16(-2), f24(0x12_3457), f24(-3)]
        let right = [f16(-1), f16(2), f24(-0x12_3457), f24(3)]
        for outBPS in pipes {
            var out = [UInt8](repeating: 0xAB, count: left.count * outBPS * 2)
            var packState: UInt32 = 0x5EED_A11D
            var packL = 0.0
            var packR = 0.0
            let scratch = UnsafeMutablePointer<Float>.allocate(capacity: left.count)
            let i16L = UnsafeMutablePointer<Int16>.allocate(capacity: left.count)
            let i16R = UnsafeMutablePointer<Int16>.allocate(capacity: left.count)
            let i32L = UnsafeMutablePointer<Int32>.allocate(capacity: left.count)
            let i32R = UnsafeMutablePointer<Int32>.allocate(capacity: left.count)
            defer {
                scratch.deallocate()
                i16L.deallocate()
                i16R.deallocate()
                i32L.deallocate()
                i32R.deallocate()
            }
            left.withUnsafeBufferPointer { lp in
                right.withUnsafeBufferPointer { rp in
                    out.withUnsafeMutableBufferPointer { op in
                        quantap_tap_pack_float(
                            lp.baseAddress, 1, rp.baseAddress, 1, Int32(left.count), Int32(outBPS),
                            scratch, i16L, i16R, i32L, i32R,
                            &packState, &packL, &packR, op.baseAddress
                        )
                    }
                }
            }
            let got = words(out, outBPS: outBPS)
            if outBPS >= 3 {
                let shift: Int32 = outBPS == 4 ? 8 : 0
                XCTAssertEqual(got[4], 0x12_3457 << shift, "pipe \(outBPS) keeps the 24-bit word")
                XCTAssertEqual(got[0], outBPS == 3 ? 1 << 8 : 1 << 16)
                XCTAssertEqual(packState, 0x5EED_A11D, "exact 24 into \(outBPS) does not draw")
            } else {
                XCTAssertNotEqual(packState, 0x5EED_A11D, "24-bit block into 16 draws")
                XCTAssertLessThanOrEqual(abs(Double(got[4]) - Double(0x12_3457) / 256.0), 1.5)
            }
        }
    }

    func testSIMDBodyMatchesThePerSampleJoinForEveryWideningOrder() {
        func scalarJoin(_ v: [Float]) -> TapBlockGrid {
            var block = TapBlockGrid.int16
            for x in v {
                block = TapBlockGrid.join(block, TapBlockGrid.ofSourceFloat(x))
                if block == .offUnitDyadic { return .offUnitDyadic }
            }
            return block
        }
        let samples16 = (0..<8).map { f16($0 * 4_001 - 16_000) }
        let samples24 = (0..<8).map { f24(Int32($0) * 0x10001 + 1) }
        let samples32 = (0..<8).map { f32(Int32($0) * 0x201 + 1) }
        let off = [Float](repeating: offUnitDyadicSample, count: 8)
        let special: [[Float]] = [
            [Float](repeating: .nan, count: 8),
            [Float](repeating: .infinity, count: 8),
            [Float](repeating: -.infinity, count: 8),
            [Float](repeating: 1.0000001, count: 8),
            [Float](repeating: -1.0000001, count: 8),
            [Float](repeating: 1, count: 8),
            [Float](repeating: -1, count: 8),
        ]
        let chunks: [[Float]] = [samples16, samples24, samples32, off] + special
        for a in chunks {
            for b in chunks {
                XCTAssertEqual(classify(a + b), scalarJoin(a + b), "\(a[0]) then \(b[0])")
                for c in chunks {
                    let block = a + b + c
                    XCTAssertEqual(classify(block), scalarJoin(block), "\(a[0]), \(b[0]), \(c[0])")
                    let tailed = block + Array(c.prefix(3))
                    XCTAssertEqual(classify(tailed), scalarJoin(tailed), "tail after \(a[0]), \(b[0]), \(c[0])")
                }
            }
        }
        for lane in 0..<8 {
            var v = samples16 + samples16
            v[8 + lane] = samples24[lane]
            XCTAssertEqual(classify(v), .int24, "24 stray in lane \(lane)")
            v[lane] = samples32[lane]
            XCTAssertEqual(classify(v), .offUnitDyadic, "float below 24 in lane \(lane) is off unit-dyadic")
            v[8 + lane] = offUnitDyadicSample
            XCTAssertEqual(classify(v), .offUnitDyadic, "off stray in lane \(lane)")
        }
        XCTAssertEqual(classify(samples24 + samples24 + samples24), .int24)
        XCTAssertEqual(classify(samples24 + samples32 + samples16), .offUnitDyadic)
        XCTAssertEqual(classify(samples32 + samples16 + samples24), .offUnitDyadic)
    }

    func testStridedBlockUsesTheScalarPath() {
        var v = [Float](repeating: .nan, count: 40)
        for i in stride(from: 0, to: 40, by: 2) {
            v[i] = f16(i * 100)
        }
        XCTAssertEqual(classify(v, stride: 2), .int16)
        v[10] = f24(0x40_0001)
        XCTAssertEqual(classify(v, stride: 2), .int24)
        v[38] = f32(5)
        XCTAssertEqual(classify(v, stride: 2), .offUnitDyadic)
        v[0] = offUnitDyadicSample
        XCTAssertEqual(classify(v, stride: 2), .offUnitDyadic)
    }

    func testStereoClassifyMergesChannelsAndTakesTheContiguousInterleavedPass() {
        let frames = 21
        let l16 = (0..<frames).map { f16($0 * 500) }
        var r24 = (0..<frames).map { f16(-$0 * 700) }
        r24[20] = f24(0x00_0001)
        l16.withUnsafeBufferPointer { lp in
            r24.withUnsafeBufferPointer { rp in
                XCTAssertEqual(
                    TapBlockGrid.classify(left: lp.baseAddress!, leftStride: 1, right: lp.baseAddress!, rightStride: 1, frames: frames),
                    .int16
                )
                XCTAssertEqual(
                    TapBlockGrid.classify(left: lp.baseAddress!, leftStride: 1, right: rp.baseAddress!, rightStride: 1, frames: frames),
                    .int24
                )
                XCTAssertEqual(
                    TapBlockGrid.classify(left: rp.baseAddress!, leftStride: 1, right: lp.baseAddress!, rightStride: 1, frames: frames),
                    .int24
                )
            }
        }
        let off = [Float](repeating: offUnitDyadicSample, count: frames)
        off.withUnsafeBufferPointer { op in
            l16.withUnsafeBufferPointer { lp in
                XCTAssertEqual(
                    TapBlockGrid.classify(left: op.baseAddress!, leftStride: 1, right: lp.baseAddress!, rightStride: 1, frames: frames),
                    .offUnitDyadic
                )
                XCTAssertEqual(
                    TapBlockGrid.classify(left: lp.baseAddress!, leftStride: 1, right: op.baseAddress!, rightStride: 1, frames: frames),
                    .offUnitDyadic
                )
            }
        }
        var inter = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            inter[i * 2] = l16[i]
            inter[i * 2 + 1] = f16(-i * 700)
        }
        inter.withUnsafeBufferPointer { ip in
            let base = ip.baseAddress!
            XCTAssertEqual(
                TapBlockGrid.classify(left: base, leftStride: 2, right: base.advanced(by: 1), rightStride: 2, frames: frames),
                .int16
            )
        }
        inter[frames * 2 - 1] = f32(7)
        inter.withUnsafeBufferPointer { ip in
            let base = ip.baseAddress!
            XCTAssertEqual(
                TapBlockGrid.classify(left: base, leftStride: 2, right: base.advanced(by: 1), rightStride: 2, frames: frames),
                .offUnitDyadic,
                "a float below 24 on the last right sample is off unit-dyadic"
            )
        }
    }

    func testWordIsExactWhenTheBlockFitsThePipeAndDrawsOnlyWhenItDoesNot() {
        let p16 = SRCPack.Grid.of(outBPS: 2)
        let p24 = SRCPack.Grid.of(outBPS: 3)
        let p32 = SRCPack.Grid.of(outBPS: 4)
        XCTAssertEqual(p16.bits, 16)
        XCTAssertEqual(p24.bits, 24)
        XCTAssertEqual(p32.bits, 32)
        var d = HPTPDFDither()
        let fresh = HPTPDFDither()

        let x16 = Double(f16(12_345))
        var cState: UInt32 = 0x5EED_A11D
        var cPrevL = 0.0
        var cPrevR = 0.0
        XCTAssertEqual(quantap_grid_word(x16, 0, 2, &cState, &cPrevL, &cPrevR, 0), 12_345)
        XCTAssertEqual(cState, 0x5EED_A11D, "exact C word does not draw")
        XCTAssertEqual(TapGridPack.word(x16, block: .int16, pipe: p16, dither: &d, channel: 0), 12_345)
        XCTAssertEqual(TapGridPack.word(x16, block: .int16, pipe: p24, dither: &d, channel: 1), 12_345 << 8)
        XCTAssertEqual(TapGridPack.word(x16, block: .int16, pipe: p32, dither: &d, channel: 0), 12_345 << 16)
        XCTAssertEqual(TapGridPack.word(Double(f16(-32_768)), block: .int16, pipe: p16, dither: &d, channel: 0), -32_768)
        XCTAssertEqual(TapGridPack.word(1, block: .int16, pipe: p16, dither: &d, channel: 0), 32_767)
        XCTAssertEqual(TapGridPack.word(1, block: .int16, pipe: p24, dither: &d, channel: 0), 8_388_607)
        XCTAssertEqual(TapGridPack.word(1, block: .int16, pipe: p32, dither: &d, channel: 0), Int32.max)
        XCTAssertEqual(TapGridPack.word(-1, block: .int16, pipe: p32, dither: &d, channel: 0), Int32.min)
        let x24 = Double(f24(0x12_3457))
        XCTAssertEqual(TapGridPack.word(x24, block: .int24, pipe: p24, dither: &d, channel: 0), 0x12_3457)
        XCTAssertEqual(TapGridPack.word(x24, block: .int24, pipe: p32, dither: &d, channel: 1), 0x12_3457 << 8)
        XCTAssertEqual(TapGridPack.word(Double(f24(-0x80_0000)), block: .int24, pipe: p24, dither: &d, channel: 0), -0x80_0000)
        XCTAssertEqual(TapGridPack.word(Double(f32(0x20_0001)), block: .int32, pipe: p32, dither: &d, channel: 0), 0x20_0001)
        XCTAssertEqual(TapGridPack.word(Double(f32(-3)), block: .int32, pipe: p32, dither: &d, channel: 1), -3)
        XCTAssertEqual(d, fresh, "exact placements never advance the dither sequence")

        func drawn(_ x: Double, _ block: TapBlockGrid, _ pipe: SRCPack.Grid, ideal: Double) {
            let before = d
            let w = TapGridPack.word(x, block: block, pipe: pipe, dither: &d, channel: 0)
            XCTAssertNotEqual(d, before, "\(block) into \(pipe.bits) draws")
            XCTAssertLessThanOrEqual(abs(Double(w) - ideal), 1.5, "\(block) into \(pipe.bits)")
        }
        drawn(x24, .int24, p16, ideal: x24 * 32_768)
        drawn(Double(f32(0x20_0001)), .int32, p16, ideal: Double(0x20_0001) / 65_536)
        drawn(Double(f32(0x20_0001)), .int32, p24, ideal: Double(0x20_0001) / 256)
        drawn(Double(offUnitDyadicSample), .offUnitDyadic, p16, ideal: Double(offUnitDyadicSample) * 32_768)
        drawn(Double(offUnitDyadicSample), .offUnitDyadic, p24, ideal: Double(offUnitDyadicSample) * 8_388_608)
        drawn(Double(offUnitDyadicSample), .offUnitDyadic, p32, ideal: Double(offUnitDyadicSample) * 2_147_483_648)
        let nan = TapGridPack.word(.nan, block: .offUnitDyadic, pipe: p24, dither: &d, channel: 0)
        XCTAssertLessThanOrEqual(abs(nan), 1)
        XCTAssertEqual(TapGridPack.word(1.2, block: .offUnitDyadic, pipe: p16, dither: &d, channel: 0), 32_767)
        XCTAssertEqual(TapGridPack.word(-1.2, block: .offUnitDyadic, pipe: p24, dither: &d, channel: 1), -8_388_608)
    }
}
