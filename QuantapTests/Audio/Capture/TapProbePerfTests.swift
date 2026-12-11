@testable import Quantap
import simd
import Testing

/// Local kernel timings for TAP ingest at 24-bit / 44.1 kHz.
/// Does not change verdicts: each A/B pair asserts bit-identical output first.
///
/// One HAL buffer ≈ 512 frames. 86 callbacks ≈ 1 s of audio.
struct TapProbePerfTests {
    let frames = 512
    let callbacks = 86

    @Test func lSBDictionaryVsBinPointerIsIdenticalThenFaster() {
        try? FileManager.default.removeItem(atPath: "/tmp/tap-probe-perf.txt")
        let count = frames * 2
        let fixed = materialFixed(count: count)
        let dict = lsbViaDictionary(fixed)
        let bins = lsbViaBins(fixed)
        #expect(dict.zeros == bins.zeros)
        #expect(dict.material == bins.material)
        #expect(dict.considered == bins.considered)
        #expect(dict.hist == bins.hist)

        let dictNs = time(repeat: callbacks) { _ = lsbViaDictionary(fixed) }
        let binsNs = time(repeat: callbacks) { _ = lsbViaBins(fixed) }
        report(
            "LSB 1024-sample (1s of 512-frame stereo)",
            names: ["Dictionary + for-in", "256-bin + pointer"],
            nanos: [dictNs, binsNs]
        )
        #if DEBUG
        #expect(binsNs < dictNs)
        #endif
    }

    @Test func packByteStoreVsWiderStoresIsIdentical() {
        let count = frames
        var left = [Int32](repeating: 0, count: count)
        var right = [Int32](repeating: 0, count: count)
        for i in 0..<count {
            // Include negatives + full 24-bit range so sign/mask paths match.
            left[i] = Int32((i % 2 == 0 ? 1 : -1) * (1_000 &+ i)) << 8 | Int32(0x40 &+ (i & 0x3F))
            right[i] = Int32((i % 3 == 0 ? -1 : 1) * (2_000 &+ i)) << 8 | Int32(0x41 &+ (i & 0x3F))
        }
        var a = [UInt8](repeating: 0, count: count * 6)
        var b = [UInt8](repeating: 0, count: count * 6)
        var c = [UInt8](repeating: 0, count: count * 6)
        packBytes(left: left, right: right, frames: count, out: &a)
        packUInt64(left: left, right: right, frames: count, out: &b)
        packU32U16(left: left, right: right, frames: count, out: &c)
        #expect(a == b)
        #expect(a == c)

        let byteNs = time(repeat: callbacks) {
            packBytes(left: left, right: right, frames: count, out: &a)
        }
        let u64Ns = time(repeat: callbacks) {
            packUInt64(left: left, right: right, frames: count, out: &b)
        }
        let u32Ns = time(repeat: callbacks) {
            packU32U16(left: left, right: right, frames: count, out: &c)
        }
        report(
            "packStereoInt24 512 frames (1s)",
            names: ["6 byte stores", "UInt64 memcpy 6", "UInt32+UInt16"],
            nanos: [byteNs, u64Ns, u32Ns]
        )
    }

    @Test func zipStereoInt16ScalarVsSIMD8IsIdentical() {
        let count = frames
        var left = [Int16](repeating: 0, count: count)
        var right = [Int16](repeating: 0, count: count)
        for i in 0..<count {
            left[i] = Int16(truncatingIfNeeded: -1_000 &+ i)
            right[i] = Int16(truncatingIfNeeded: 2_000 &+ i)
        }
        var a = [UInt8](repeating: 0, count: count * 4)
        var b = [UInt8](repeating: 0, count: count * 4)
        zipScalar(left: left, right: right, frames: count, out: &a)
        zipSIMD8(left: left, right: right, frames: count, out: &b)
        #expect(a == b)

        let scalarNs = time(repeat: callbacks) {
            zipScalar(left: left, right: right, frames: count, out: &a)
        }
        let simdNs = time(repeat: callbacks) {
            zipSIMD8(left: left, right: right, frames: count, out: &b)
        }
        report("zipStereoInt16 512 frames (1s)", names: ["scalar UInt32", "SIMD8"], nanos: [scalarNs, simdNs])
    }

    @Test func pack16in32ScalarVsSIMD8IsIdentical() {
        let count = frames
        var left = [Int16](repeating: 0, count: count)
        var right = [Int16](repeating: 0, count: count)
        for i in 0..<count {
            left[i] = Int16(truncatingIfNeeded: -1_000 &+ i)
            right[i] = Int16(truncatingIfNeeded: 2_000 &+ i)
        }
        var a = [UInt8](repeating: 0, count: count * 8)
        var b = [UInt8](repeating: 0, count: count * 8)
        pack16in32Scalar(left: left, right: right, frames: count, out: &a)
        pack16in32SIMD8(left: left, right: right, frames: count, out: &b)
        #expect(a == b)

        let scalarNs = time(repeat: callbacks) {
            pack16in32Scalar(left: left, right: right, frames: count, out: &a)
        }
        let simdNs = time(repeat: callbacks) {
            pack16in32SIMD8(left: left, right: right, frames: count, out: &b)
        }
        report("pack16in32 512 frames (1s)", names: ["scalar <<16", "SIMD8"], nanos: [scalarNs, simdNs])
    }

    /// Exact-16 → int24 place: SIMD8 widen+<<8 must match scalar 6-byte layout.
    @Test func pack16in24ScalarVsSIMD8IsIdentical() {
        let count = frames
        var left = [Int16](repeating: 0, count: count)
        var right = [Int16](repeating: 0, count: count)
        for i in 0..<count {
            left[i] = Int16(truncatingIfNeeded: -1_000 &+ i)
            right[i] = Int16(truncatingIfNeeded: 2_000 &+ i)
        }
        var a = [UInt8](repeating: 0, count: count * 6)
        var b = [UInt8](repeating: 0, count: count * 6)
        pack16in24Scalar(left: left, right: right, frames: count, out: &a)
        pack16in24SIMD8(left: left, right: right, frames: count, out: &b)
        #expect(a == b)

        let scalarNs = time(repeat: callbacks) {
            pack16in24Scalar(left: left, right: right, frames: count, out: &a)
        }
        let simdNs = time(repeat: callbacks) {
            pack16in24SIMD8(left: left, right: right, frames: count, out: &b)
        }
        report("pack16in24 512 frames (1s)", names: ["scalar <<8", "SIMD8"], nanos: [scalarNs, simdNs])
    }

    /// Exact-24 → int24 place: SIMD8 mask+6-byte must match scalar layout.
    @Test func packInt24ScalarVsSIMD8IsIdentical() {
        let count = frames
        var left = [Int32](repeating: 0, count: count)
        var right = [Int32](repeating: 0, count: count)
        for i in 0..<count {
            left[i] = Int32((i % 2 == 0 ? 1 : -1) * (1_000 &+ i))
            right[i] = Int32((i % 3 == 0 ? -1 : 1) * (2_000 &+ i))
        }
        var a = [UInt8](repeating: 0, count: count * 6)
        var b = [UInt8](repeating: 0, count: count * 6)
        packInt24Scalar(left: left, right: right, frames: count, out: &a)
        packInt24SIMD8(left: left, right: right, frames: count, out: &b)
        #expect(a == b)

        let scalarNs = time(repeat: callbacks) {
            packInt24Scalar(left: left, right: right, frames: count, out: &a)
        }
        let simdNs = time(repeat: callbacks) {
            packInt24SIMD8(left: left, right: right, frames: count, out: &b)
        }
        report("packInt24 512 frames (1s)", names: ["scalar mask", "SIMD8"], nanos: [scalarNs, simdNs])
    }

    /// Exact-24 → int32 place: SIMD8 <<8 vst2 must match scalar.
    @Test func packInt32ShiftScalarVsSIMD8IsIdentical() {
        let count = frames
        var left = [Int32](repeating: 0, count: count)
        var right = [Int32](repeating: 0, count: count)
        for i in 0..<count {
            left[i] = Int32((i % 2 == 0 ? 1 : -1) * (1_000 &+ i))
            right[i] = Int32((i % 3 == 0 ? -1 : 1) * (2_000 &+ i))
        }
        var a = [UInt8](repeating: 0, count: count * 8)
        var b = [UInt8](repeating: 0, count: count * 8)
        packInt32ShiftScalar(left: left, right: right, frames: count, out: &a)
        packInt32ShiftSIMD8(left: left, right: right, frames: count, out: &b)
        let live = TapProbeFixtures.packInt32Shift(left: left, right: right)
        #expect(a == live)
        #expect(b == live)

        let scalarNs = time(repeat: callbacks) {
            packInt32ShiftScalar(left: left, right: right, frames: count, out: &a)
        }
        let simdNs = time(repeat: callbacks) {
            packInt32ShiftSIMD8(left: left, right: right, frames: count, out: &b)
        }
        report("packInt32Shift 512 frames (1s)", names: ["scalar <<8", "SIMD8"], nanos: [scalarNs, simdNs])
    }

    @Test func packPointee4Plus2MatchesByteStores() {
        let count = frames
        var left = [Int32](repeating: 0, count: count)
        var right = [Int32](repeating: 0, count: count)
        for i in 0..<count {
            left[i] = Int32((i % 2 == 0 ? 1 : -1) * (1_000 &+ i)) << 8 | Int32(0x40 &+ (i & 0x3F))
            right[i] = Int32((i % 3 == 0 ? -1 : 1) * (2_000 &+ i)) << 8 | Int32(0x41 &+ (i & 0x3F))
        }
        var a = [UInt8](repeating: 0, count: count * 6)
        var b = [UInt8](repeating: 0, count: count * 6)
        packBytes(left: left, right: right, frames: count, out: &a)
        packPointee4Plus2(left: left, right: right, frames: count, out: &b)
        #expect(a == b)

        let byteNs = time(repeat: callbacks) {
            packBytes(left: left, right: right, frames: count, out: &a)
        }
        let pointeeNs = time(repeat: callbacks) {
            packPointee4Plus2(left: left, right: right, frames: count, out: &b)
        }
        report("packStereoInt24 pointee 4+2 (1s)", names: ["6 byte stores", "pointee UInt32+UInt16"], nanos: [byteNs, pointeeNs])
    }

    @Test func expandByteVsU32U16IsIdentical() {
        let count = frames
        var left = [Int32](repeating: 0, count: count)
        var right = [Int32](repeating: 0, count: count)
        for i in 0..<count {
            left[i] = Int32((i % 2 == 0 ? 1 : -1) * (1_000 &+ i)) << 8 | Int32(0x40 &+ (i & 0x3F))
            right[i] = Int32((i % 3 == 0 ? -1 : 1) * (2_000 &+ i)) << 8 | Int32(0x41 &+ (i & 0x3F))
        }
        var packed = [UInt8](repeating: 0, count: count * 6)
        packBytes(left: left, right: right, frames: count, out: &packed)

        var aL = [Int32](repeating: 0, count: count)
        var aR = [Int32](repeating: 0, count: count)
        var bL = [Int32](repeating: 0, count: count)
        var bR = [Int32](repeating: 0, count: count)
        expandInt24(packed, frames: count, left: &aL, right: &aR)
        expandInt24U32U16(packed, frames: count, left: &bL, right: &bR)
        #expect(aL == bL)
        #expect(aR == bR)
        #expect(aL == left)
        #expect(aR == right)

        let byteNs = time(repeat: callbacks) {
            expandInt24(packed, frames: count, left: &aL, right: &aR)
        }
        let wideNs = time(repeat: callbacks) {
            expandInt24U32U16(packed, frames: count, left: &bL, right: &bR)
        }
        report("expandInt24 512 frames (1s)", names: ["6 byte loads", "UInt32+UInt16"], nanos: [byteNs, wideNs])
    }

    @Test func probeAndConvertCostPerSecondOfAudio() {
        let n = frames * 2
        var interleaved = [Float](repeating: 0, count: n)
        for i in 0..<frames {
            interleaved[i * 2] = TapProbeFixtures.floatFromI24((1_000 << 8) | 0x40)
            interleaved[i * 2 + 1] = TapProbeFixtures.floatFromI24((2_000 << 8) | 0x41)
        }
        let analyzer = AudioFormatAnalyzer(maxSamples: n)
        var scratch = [Float](repeating: 0, count: frames)
        var i32L = [Int32](repeating: 0, count: frames)
        var i32R = [Int32](repeating: 0, count: frames)
        var packed = [UInt8](repeating: 0, count: frames * 6)
        var i32ExpL = [Int32](repeating: 0, count: frames)
        var i32ExpR = [Int32](repeating: 0, count: frames)
        var fL = [Float](repeating: 0, count: frames)
        var fR = [Float](repeating: 0, count: frames)

        interleaved.withUnsafeBufferPointer { src in
            let probeNs = time(repeat: callbacks) {
                _ = analyzer.probe(buffer: src.baseAddress!, stride: 1, count: n)
            }
            let left = src.baseAddress!
            let right = left.advanced(by: 1)
            let convertNs = time(repeat: callbacks) {
                scratch.withUnsafeMutableBufferPointer { s in
                    i32L.withUnsafeMutableBufferPointer { dL in
                        i32R.withUnsafeMutableBufferPointer { dR in
                            quantap_tap_convert_int24(left, 2, Int32(frames), s.baseAddress, dL.baseAddress)
                            quantap_tap_convert_int24(right, 2, Int32(frames), s.baseAddress, dR.baseAddress)
                        }
                    }
                }
            }
            let packNs = time(repeat: callbacks) {
                packBytes(left: i32L, right: i32R, frames: frames, out: &packed)
            }
            let expandNs = time(repeat: callbacks) {
                expandInt24(packed, frames: frames, left: &i32ExpL, right: &i32ExpR)
            }
            let unpackNs = time(repeat: callbacks) {
                unpackFloat(left: &i32ExpL, right: &i32ExpR, destL: &fL, destR: &fR)
            }
            report(
                "24-bit 44.1 kHz · 512 frames · 86 callbacks ≈ 1 s",
                names: [
                    "probe() interleaved 1024",
                    "quantap_tap_convert_int24 L+R",
                    "pack 6-byte",
                    "Local DAC expandInt24",
                    "Local DAC vflt32+vsmul",
                ],
                nanos: [probeNs, convertNs, packNs, expandNs, unpackNs]
            )
        }
    }
}
