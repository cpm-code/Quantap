@testable import Quantap
import XCTest

/// Live `quantap_tap_convert_int16` / `quantap_tap_convert_int24`. Dest is contiguous.
/// Zip is `quantap_tap_pack_float`. 24-in-32 place is `quantap_tap_pack_int32_shift`.
final class AudioFormatAnalyzerPackTests: XCTestCase {
    func testConvertInt16RecoversExact16Codes() {
        let codes: [Int16] = [
            -32_767, -12_345, -256, -1, 0, 1, 2, 128, 256, 1_000, 12_345, 32_767,
        ]
        let floats = codes.map { TapProbeFixtures.floatFromI16($0) }
        XCTAssertEqual(TapProbeFixtures.liveConvertInt16(floats), codes)
    }

    func testConvertWritesContiguousAndPackZipsInt16() {
        let frames = 8
        let leftCodes = (0..<frames).map { Int16(100 + $0) }
        let rightCodes = (0..<frames).map { Int16(200 + $0) }
        let left = leftCodes.map { TapProbeFixtures.floatFromI16($0) }
        let right = rightCodes.map { TapProbeFixtures.floatFromI16($0) }
        XCTAssertEqual(TapProbeFixtures.liveConvertInt16(left), leftCodes)
        XCTAssertEqual(TapProbeFixtures.liveConvertInt16(right), rightCodes)

        var interleaved = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            interleaved[i * 2] = left[i]
            interleaved[i * 2 + 1] = right[i]
        }
        XCTAssertEqual(TapProbeFixtures.liveConvertInt16(interleaved, offset: 0, stride: 2, count: frames), leftCodes)
        XCTAssertEqual(TapProbeFixtures.liveConvertInt16(interleaved, offset: 1, stride: 2, count: frames), rightCodes)

        var packed = [UInt8](repeating: 0, count: frames * 4)
        var scratch = [Float](repeating: 0, count: frames)
        var i16L = [Int16](repeating: 0, count: frames)
        var i16R = [Int16](repeating: 0, count: frames)
        var i32L = [Int32](repeating: 0, count: frames)
        var i32R = [Int32](repeating: 0, count: frames)
        var state: UInt32 = 0x5EED_A11D
        var prevL = 0.0
        var prevR = 0.0
        interleaved.withUnsafeBufferPointer { src in
            scratch.withUnsafeMutableBufferPointer { sc in
                i16L.withUnsafeMutableBufferPointer { a in
                    i16R.withUnsafeMutableBufferPointer { b in
                        i32L.withUnsafeMutableBufferPointer { c in
                            i32R.withUnsafeMutableBufferPointer { d in
                                packed.withUnsafeMutableBufferPointer { out in
                                    guard let scratch = sc.baseAddress,
                                          let p16L = a.baseAddress,
                                          let p16R = b.baseAddress,
                                          let p32L = c.baseAddress,
                                          let p32R = d.baseAddress else {
                                        return XCTFail("pack planes")
                                    }
                                    quantap_tap_pack_float(
                                        src.baseAddress, 2,
                                        src.baseAddress! + 1, 2,
                                        Int32(frames), 2,
                                        scratch, p16L, p16R, p32L, p32R,
                                        &state, &prevL, &prevR, out.baseAddress
                                    )
                                }
                            }
                        }
                    }
                }
            }
        }
        var codes = [Int32]()
        codes.reserveCapacity(frames * 2)
        for i in 0..<frames {
            codes.append(Int32(leftCodes[i]))
            codes.append(Int32(rightCodes[i]))
        }
        XCTAssertEqual(packed, TapProbeFixtures.storePacked(codes, bits: 16))
        XCTAssertEqual(state, 0x5EED_A11D, "exact 16 does not draw")
        XCTAssertEqual(i16L, leftCodes)
        XCTAssertEqual(i16R, rightCodes)
    }

    func testExactInt16ConvertMatchesInt24WithClearLowByte() {
        let codes: [Int16] = [
            -32_768, -32_767, -12_345, -256, -1, 0, 1, 128, 256, 1_000, 12_345, 32_767,
        ]
        let floats = codes.map { TapProbeFixtures.floatFromI16($0) }
        let i16 = TapProbeFixtures.liveConvertInt16(floats)
        let i24 = TapProbeFixtures.liveConvertInt24(floats)
        for i in codes.indices {
            XCTAssertEqual(i16[i], codes[i], "quantap_tap_convert_int16 \(codes[i])")
            XCTAssertEqual(i24[i], Int32(codes[i]) << 8, "code \(codes[i]) i24=\(i24[i])")
        }
    }

    func testConvertClampsFullScale() {
        var pos: Float = 1
        var neg: Float = -1
        var scratch: Float = 0
        var outP: Int16 = 0
        var outN: Int16 = 0
        quantap_tap_convert_int16(&pos, 1, 1, &scratch, &outP)
        quantap_tap_convert_int16(&neg, 1, 1, &scratch, &outN)
        XCTAssertEqual(outP, 32_767)
        XCTAssertEqual(outN, -32_768)
        var out24P: Int32 = 0
        var out24N: Int32 = 0
        quantap_tap_convert_int24(&pos, 1, 1, &scratch, &out24P)
        quantap_tap_convert_int24(&neg, 1, 1, &scratch, &out24N)
        XCTAssertEqual(out24P, 8_388_607)
        XCTAssertEqual(out24N, -8_388_608)
    }

    func testConvertRejectsEmptyStrideAndNull() {
        var src: Float = 0.25
        var scratch: Float = 3
        var dest16: Int16 = 9
        var dest24: Int32 = 9
        quantap_tap_convert_int16(&src, 0, 4, &scratch, &dest16)
        quantap_tap_convert_int16(&src, 1, 0, &scratch, &dest16)
        quantap_tap_convert_int16(&src, 1, -1, &scratch, &dest16)
        quantap_tap_convert_int16(nil, 1, 1, &scratch, &dest16)
        quantap_tap_convert_int16(&src, 1, 1, nil, &dest16)
        quantap_tap_convert_int16(&src, 1, 1, &scratch, nil)
        XCTAssertEqual(dest16, 9)
        quantap_tap_convert_int24(&src, 0, 4, &scratch, &dest24)
        quantap_tap_convert_int24(&src, 1, 0, &scratch, &dest24)
        quantap_tap_convert_int24(nil, 1, 1, &scratch, &dest24)
        quantap_tap_convert_int24(&src, 1, 1, nil, &dest24)
        quantap_tap_convert_int24(&src, 1, 1, &scratch, nil)
        XCTAssertEqual(dest24, 9)
        var shift = [UInt8](repeating: 0xAA, count: 8)
        shift.withUnsafeMutableBufferPointer { buf in
            quantap_tap_pack_int32_shift(nil, nil, 1, 0, buf.baseAddress)
            quantap_tap_pack_int32_shift(nil, nil, 0, 1, buf.baseAddress)
        }
        XCTAssertEqual(shift, [UInt8](repeating: 0xAA, count: 8))
        quantap_tap_convert_int16(&src, 1, 1, &scratch, &dest16)
        XCTAssertNotEqual(dest16, 9)
    }

    /// Floats whose 24-bit low byte is 00, 01, 02, FE, or FF are within two
    /// steps of a 16-bit code. The live convert recovers that code.
    func testULPResidualsRoundBackToTheOriginalInt16() {
        let codes: [Int16] = [
            -32_767, -12_345, -256, -2, -1, 0, 1, 2, 256, 1_000, 12_345, 32_767,
        ]
        let deltas: [Int32] = [0, 1, 2, -1, -2]
        var floats: [Float] = []
        var expect: [Int16] = []
        for code in codes {
            for delta in deltas {
                let word = (Int32(code) << 8) + delta
                let lsb = Int(word & 0xFF)
                XCTAssertTrue(
                    lsb == 0 || lsb == 1 || lsb == 2 || lsb == 0xFE || lsb == 0xFF,
                    "code \(code) delta \(delta) low byte \(lsb)"
                )
                let f = TapProbeFixtures.floatFromI24(word)
                XCTAssertEqual(AudioFormatAnalyzer.recoveredInt24(f), word, "float keeps the residual, code \(code) delta \(delta)")
                floats.append(f)
                expect.append(code)
            }
        }
        XCTAssertEqual(TapProbeFixtures.liveConvertInt16(floats), expect)
    }
}

final class SRCKernelTable {
    struct Storage { let count: Int }
    /// Incomplete C struct. Swift imports the pointer as `OpaquePointer`.
    let ptr: OpaquePointer

    init(inRate: Double, outRate: Double) {
        ptr = quantap_src_kernel_table_create(inRate, outRate)!
    }

    deinit { quantap_src_table_kernel_table_destroy(ptr) }

    var inRate: Double {
        quantap_src_table_kernel_in_rate(ptr)
    }

    var outRate: Double {
        quantap_src_table_kernel_out_rate(ptr)
    }

    var halfWidth: Int {
        Int(quantap_src_table_kernel_half_width(ptr))
    }

    var taps: Int {
        Int(quantap_src_table_kernel_taps(ptr))
    }

    var phases: Int {
        Int(quantap_src_table_kernel_phases(ptr))
    }

    var rows: Int {
        Int(quantap_src_table_kernel_rows(ptr))
    }

    var bytes: Int {
        Int(quantap_src_table_kernel_bytes(ptr))
    }

    var step: Double {
        quantap_src_table_kernel_step(ptr)
    }

    var cutoff: Double {
        quantap_src_table_kernel_cutoff(ptr)
    }

    var beta: Double {
        quantap_src_table_kernel_beta(ptr)
    }

    var table: Storage {
        Storage(count: Int(quantap_src_table_kernel_count(ptr)))
    }

    func matches(inRate: Double, outRate: Double) -> Bool {
        quantap_src_table_kernel_matches(ptr, inRate, outRate) != 0
    }

    func entry(phase: Int, tap: Int) -> Double {
        quantap_src_table_kernel_entry(ptr, Int32(phase), Int32(tap))
    }

    static func besselI0(_ x: Double) -> Double {
        quantap_src_bessel_i0(x)
    }

    static func continuous(_ t: Double, cutoff: Double, halfWidth: Int, beta: Double) -> Double {
        quantap_src_kernel_continuous(t, cutoff, Int32(halfWidth), beta)
    }
}
