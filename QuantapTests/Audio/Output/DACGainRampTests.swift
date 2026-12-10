import CoreAudio
@testable import Quantap
import XCTest

final class DACGainRampTests: XCTestCase {
    func testFloatFillClampsNonFiniteEndsBeforeTheGainLine() {
        let word: Int16 = 16_384
        let packed = packI16([word, word])
        withInterleavedFloatABL(frames: 1, channels: 2) { abl, out in
            let silent = packed.withUnsafeBufferPointer { src in
                probeFillFloat(
                    abl: abl, packed: src.baseAddress!, frames: 1, gotFrames: 1,
                    pipeBytesPerSample: 2, channels: 2, gain: .nan, gainEnd: -3
                )
            }
            XCTAssertEqual(out[0].bitPattern, 0, "NaN start is silence")
            XCTAssertEqual(out[1].bitPattern, 0)
            XCTAssertEqual(silent.peakL, 0.5, accuracy: 1e-6, "silence still meters the pipe")
        }
        withInterleavedFloatABL(frames: 1, channels: 2) { abl, out in
            _ = packed.withUnsafeBufferPointer { src in
                probeFillFloat(
                    abl: abl, packed: src.baseAddress!, frames: 1, gotFrames: 1,
                    pipeBytesPerSample: 2, channels: 2, gain: -0.5, gainEnd: 0
                )
            }
            XCTAssertEqual(out[0].bitPattern, 0, "a negative end clamps to silence")
        }
        let rampPacked = packI16([Int16](repeating: word, count: 8))
        withInterleavedFloatABL(frames: 4, channels: 2) { abl, out in
            _ = rampPacked.withUnsafeBufferPointer { src in
                probeFillFloat(
                    abl: abl, packed: src.baseAddress!, frames: 4, gotFrames: 4,
                    pipeBytesPerSample: 2, channels: 2, gain: .infinity, gainEnd: 0.25
                )
            }
            let g0 = quantap_dac_gain_at(0, 0.25, 4, 0)
            XCTAssertEqual(g0, 0.0625, accuracy: 1e-15)
            XCTAssertEqual(out[0], Float(Double(word) * g0 / 32_768), "+inf start clamps to 0 before the line")
        }
        withInterleavedFloatABL(frames: 1, channels: 2) { abl, out in
            _ = packed.withUnsafeBufferPointer { src in
                probeFillFloat(
                    abl: abl, packed: src.baseAddress!, frames: 1, gotFrames: 1,
                    pipeBytesPerSample: 2, channels: 2, gain: 2, gainEnd: 2
                )
            }
            XCTAssertEqual(out[0], 1, "gain 2 on a half-scale word stays over unity")
        }
    }

    func testRampedIntegerFillWalksTheLineAndKeepsPreGainPeaks() {
        let frames = 64
        let word: Int32 = 0x40_0000 // 0.5 FS int24
        let packed = packI24([Int32](repeating: word, count: frames * 2))
        let layout = DACIntegerLayout(planar: false, containerBytes: 3, bits: 24, alignedHigh: false, channels: 2)
        var dither = HPTPDFDither()
        withInterleavedABL(frames: frames, containerBytes: 3) { abl, dest in
            let peaks = packed.withUnsafeBufferPointer { src in
                DACIntegerFill.fill(
                    abl: abl,
                    packed: src.baseAddress!,
                    frames: frames,
                    gotFrames: frames,
                    pipeBytesPerSample: 3,
                    layout: layout,
                    gain: 1,
                    gainEnd: 0,
                    dither: &dither
                )
            }
            XCTAssertEqual(peaks.peakL, 0.5, accuracy: 1e-6, "peaks are the pipe, not the faded output")
            XCTAssertEqual(peaks.peakR, 0.5, accuracy: 1e-6)
            var previous = Int64(Int32.max)
            for i in 0..<frames {
                let l = readI24LE(dest.advanced(by: i * 6))
                let r = readI24LE(dest.advanced(by: i * 6 + 3))
                let want = Double(word) * quantap_dac_gain_at(1, 0, Int32(frames), Int32(i))
                // HP-TPDF in (−1, 1) plus round-to-nearest: |error| < 1.5 LSB.
                XCTAssertEqual(Double(l), want, accuracy: 1.5, "L \(i) on the line to within dither")
                XCTAssertEqual(Double(r), want, accuracy: 1.5, "R \(i)")
                XCTAssertLessThanOrEqual(Int64(l), previous + 2, "monotone to within dither")
                previous = Int64(l)
            }
            XCTAssertLessThanOrEqual(abs(readI24LE(dest.advanced(by: (frames - 1) * 6))), 1, "last frame at the target")
        }
    }

    func testRampedFillOnA16BitPipeIntoInt32UsesTheDeviceGrid() {
        let frames = 32
        let packed = packI16([Int16](repeating: 16_384, count: frames * 2))
        let layout = DACIntegerLayout(planar: true, containerBytes: 4, bits: 32, payloadBits: 32, alignedHigh: false, channels: 2)
        var dither = HPTPDFDither()
        withPlanarABL(frames: frames, containerBytes: 4) { abl, left, right in
            _ = packed.withUnsafeBufferPointer { src in
                DACIntegerFill.fill(
                    abl: abl,
                    packed: src.baseAddress!,
                    frames: frames,
                    gotFrames: frames,
                    pipeBytesPerSample: 2,
                    layout: layout,
                    gain: 0.5,
                    gainEnd: 0.25,
                    dither: &dither
                )
            }
            for i in 0..<frames {
                let want = 16_384.0 * 65_536 * quantap_dac_gain_at(0.5, 0.25, Int32(frames), Int32(i))
                XCTAssertEqual(Double(readI32LE(left.advanced(by: i * 4))), want, accuracy: 1.5, "L \(i)")
                XCTAssertEqual(Double(readI32LE(right.advanced(by: i * 4))), want, accuracy: 1.5, "R \(i)")
            }
        }
    }

    func testFlatRampIsTheSameBytesAsTheGainOnlyOverload() {
        let frames = 24
        let samples = (0..<(frames * 2)).map { Int32(($0 * 104_729) % 0x7F_FFFF) - 0x3F_FFFF }
        let packed = packI24(samples)
        let layout = DACIntegerLayout(planar: false, containerBytes: 4, bits: 24, alignedHigh: true, channels: 2)
        var a = [UInt8]()
        var b = [UInt8]()
        var ditherA = HPTPDFDither(seed: 77)
        var ditherB = HPTPDFDither(seed: 77)
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fill(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, layout: layout, gain: 0.7, dither: &ditherA)
            }
            a = Array(UnsafeBufferPointer(start: dest, count: frames * 8))
        }
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fill(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, layout: layout, gain: 0.7, gainEnd: 0.7, dither: &ditherB)
            }
            b = Array(UnsafeBufferPointer(start: dest, count: frames * 8))
        }
        XCTAssertEqual(a, b)
        XCTAssertEqual(ditherA, ditherB, "same draws")
    }

    func testBothEndsZeroIsSilenceWithPipePeaksAndOneEndAboveZeroIsNot() {
        let frames = 8
        let packed = packI24([Int32](repeating: 0x20_0000, count: frames * 2))
        let layout = DACIntegerLayout(planar: false, containerBytes: 3, bits: 24, alignedHigh: false, channels: 2)
        var dither = HPTPDFDither()
        withInterleavedABL(frames: frames, containerBytes: 3) { abl, dest in
            let peaks = packed.withUnsafeBufferPointer { src in
                DACIntegerFill.fill(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, layout: layout, gain: 0, gainEnd: 0, dither: &dither)
            }
            XCTAssertEqual(Array(UnsafeBufferPointer(start: dest, count: frames * 6)), [UInt8](repeating: 0, count: frames * 6))
            XCTAssertEqual(peaks.peakL, 0.25, accuracy: 1e-6)
            XCTAssertEqual(dither, HPTPDFDither(), "silence draws no dither")
        }
        withInterleavedABL(frames: frames, containerBytes: 3) { abl, dest in
            _ = packed.withUnsafeBufferPointer { src in
                DACIntegerFill.fill(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, layout: layout, gain: 0, gainEnd: 1, dither: &dither)
            }
            XCTAssertEqual(Double(readI24LE(dest.advanced(by: (frames - 1) * 6))), Double(0x20_0000), accuracy: 1.5, "last frame is gain 1 (to within dither)")
            XCTAssertEqual(Double(readI24LE(dest.advanced(by: 0))), Double(0x20_0000) / 8, accuracy: 1.5, "first frame is one step in")
        }
    }

    func testConsecutiveSlicesJoinWithoutAStep() {
        let frames = 16
        let word: Int32 = 0x7F_0000
        let packed = packI24([Int32](repeating: word, count: frames * 2))
        let layout = DACIntegerLayout(planar: false, containerBytes: 3, bits: 24, alignedHigh: false, channels: 2)
        var dither = HPTPDFDither()
        var out = [Int32]()
        // A 1 → 0 fade split over two slices: 1 → 0.5, then 0.5 → 0.
        for (from, to) in [(Float(1), Float(0.5)), (Float(0.5), Float(0))] {
            withInterleavedABL(frames: frames, containerBytes: 3) { abl, dest in
                _ = packed.withUnsafeBufferPointer { src in
                    DACIntegerFill.fill(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, layout: layout, gain: from, gainEnd: to, dither: &dither)
                }
                for i in 0..<frames {
                    out.append(readI24LE(dest.advanced(by: i * 6)))
                }
            }
        }
        let step = Double(word) * 0.5 / Double(frames)
        for i in 1..<out.count {
            XCTAssertLessThanOrEqual(abs(Double(out[i] - out[i - 1])), step + 3.01, "frame \(i): one ramp step plus dither, also across the slice join")
        }
    }

    func testFloatJustUnderOneStaysTheIntegerPlace() {
        let frames = 4
        let word: Int16 = 16_000
        let packed = packI16([Int16](repeating: word, count: frames * 2))
        let layout = DACIntegerLayout(planar: false, containerBytes: 2, bits: 16, alignedHigh: false, channels: 2)
        func rendered(gain: Float, gainEnd: Float) -> [UInt8] {
            var bytes = [UInt8]()
            var dither = HPTPDFDither()
            withInterleavedABL(frames: frames, containerBytes: 2) { abl, dest in
                _ = packed.withUnsafeBufferPointer { src in
                    DACIntegerFill.fill(
                        abl: abl,
                        packed: src.baseAddress!,
                        frames: frames,
                        gotFrames: frames,
                        pipeBytesPerSample: 2,
                        layout: layout,
                        gain: gain,
                        gainEnd: gainEnd,
                        dither: &dither
                    )
                }
                bytes = Array(UnsafeBufferPointer(start: dest, count: frames * 4))
            }
            return bytes
        }
        let near = Float(1).nextDown
        XCTAssertLessThan(near, 1)
        XCTAssertGreaterThan(Double(near), 1 - 0.0000001)
        let unity = rendered(gain: 1, gainEnd: 1)
        XCTAssertEqual(rendered(gain: near, gainEnd: near), unity, "the float just under 1 is still the bit-exact place")
        XCTAssertNotEqual(rendered(gain: 1, gainEnd: 0.999), unity, "a ramp is never the bit-exact place")
    }

    func testFloatFillIsOneRoundingOfTheExactProduct() {
        XCTAssertEqual(leftFloat(packI16([16_384, 0]), bps: 0, gain: 1), 0.5, "clamped to 16-bit")
        XCTAssertEqual(leftFloat(packI16([16_384, 0]), bps: 2, gain: 1), 0.5)
        XCTAssertEqual(leftFloat(packI32([1_073_741_824, 0]), bps: 4, gain: 1), 0.5)
        XCTAssertEqual(leftFloat(packI32([1_073_741_824, 0]), bps: 9, gain: 1), 0.5, "clamped to 32-bit")

        let gF: Float = 0.70710677
        let g = Double(gF)
        for w: Int32 in [1, -1, 0x12_3456, 0x7F_FFFF, -0x80_0000, 5_000_001] {
            let packed = packI24([w, 0])
            XCTAssertEqual(leftFloat(packed, bps: 3, gain: gF), Float(Double(w) * g / 8_388_608), "\(w)")
            XCTAssertEqual(leftFloat(packed, bps: 3, gain: 1), Float(Double(w) / 8_388_608), "unity unpack is exact")
        }
        let inv32 = 1 / 2_147_483_648.0
        var words = [Int32]()
        words.reserveCapacity(20_000)
        for k in 0..<10_000 {
            let w = Int32(truncatingIfNeeded: k &* 1_103_515_245 &+ 12_345)
            words.append(w)
            words.append(0)
        }
        let packed = packI32(words)
        var differs = 0
        withInterleavedFloatABL(frames: 10_000, channels: 2) { abl, out in
            _ = packed.withUnsafeBufferPointer { src in
                probeFillFloat(
                    abl: abl, packed: src.baseAddress!, frames: 10_000, gotFrames: 10_000,
                    pipeBytesPerSample: 4, channels: 2, gain: gF, gainEnd: gF
                )
            }
            for k in 0..<10_000 {
                let w = words[k * 2]
                let single = out[k * 2]
                let twice = (Float(w) * Float(inv32)) * gF
                let exact = Double(w) * g * inv32
                XCTAssertLessThanOrEqual(abs(Double(single) - exact), abs(Double(twice) - exact) + 1e-12, "\(w): never worse than the two-step")
                if single != twice { differs += 1 }
            }
        }
        XCTAssertGreaterThan(differs, 0, "a 32-bit pipe is where the second rounding showed")
    }

    func leftFloat(_ packed: [UInt8], bps: Int, gain: Float) -> Float {
        var sample = Float.nan
        withInterleavedFloatABL(frames: 1, channels: 2) { abl, out in
            _ = packed.withUnsafeBufferPointer { src in
                probeFillFloat(
                    abl: abl, packed: src.baseAddress!, frames: 1, gotFrames: 1,
                    pipeBytesPerSample: bps, channels: 2, gain: gain, gainEnd: gain
                )
            }
            sample = out[0]
        }
        return sample
    }

    func testFloatPlanarFillRampsPeaksAndZeroesTheShortTail() {
        let frames = 8
        let got = 6
        let words: [Int32] = [0x40_0000, -0x40_0000, 0x10_0000, -0x20_0000, 0x7F_FFFF, -0x80_0000, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9]
        let packed = packI24(words)
        withPlanarFloatABL(frames: frames) { abl, left, right in
            let peaks = packed.withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: got, pipeBytesPerSample: 3, channels: 2, gain: 1, gainEnd: 0.5)
            }
            XCTAssertEqual(peaks.peakL, 0x7F_FFFF / 8_388_608, accuracy: 1e-7, "pre-gain pipe peak")
            XCTAssertEqual(peaks.peakR, 1, "−1.0 rail")
            for i in 0..<got {
                let gain = quantap_dac_gain_at(1, 0.5, Int32(frames), Int32(i))
                XCTAssertEqual(left[i], Float(Double(words[i * 2]) * gain / 8_388_608), "L \(i)")
                XCTAssertEqual(right[i], Float(Double(words[i * 2 + 1]) * gain / 8_388_608), "R \(i)")
            }
            for i in got..<frames {
                XCTAssertEqual(left[i], 0, "tail \(i)")
                XCTAssertEqual(right[i], 0)
            }
        }
    }

    func testFloatPlanarFillSilencesBuffersPastTheStereoPair() {
        let frames = 2
        let packed = packI16([Int16](repeating: 100, count: frames * 2))
        let planes = (0..<3).map { _ in UnsafeMutablePointer<Float>.allocate(capacity: frames) }
        defer { planes.forEach { $0.deallocate() } }
        planes.forEach { $0.initialize(repeating: Float(bitPattern: 0xFFFF_FFFF), count: frames) }
        let storage = AudioBufferList.allocate(maximumBuffers: 3)
        defer { storage.unsafeMutablePointer.deallocate() }
        let bytes = UInt32(frames * MemoryLayout<Float>.size)
        for (b, plane) in planes.enumerated() {
            storage[b] = AudioBuffer(mNumberChannels: 1, mDataByteSize: bytes, mData: plane)
        }
        _ = packed.withUnsafeBufferPointer { src in
            probeFillFloat(
                abl: storage, packed: src.baseAddress!, frames: frames, gotFrames: frames,
                pipeBytesPerSample: 2, channels: 2, gain: 1, gainEnd: 1
            )
        }
        XCTAssertEqual(planes[0][0], Float(100) / 32_768)
        XCTAssertEqual(planes[2][0].bitPattern, 0)
        XCTAssertEqual(planes[2][1].bitPattern, 0)
    }
}
