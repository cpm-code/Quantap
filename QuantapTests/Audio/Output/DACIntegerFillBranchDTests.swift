import CoreAudio
@testable import Quantap
import XCTest

extension DACIntegerFillTests {
    func testUnityPeaksAreConstantsOnKnownWords() {
        func assertPeaks(
            pipe: Int,
            frameCount: Int,
            pattern: [(Int32, Int32)],
            peakL: Float,
            peakR: Float
        ) {
            var codes: [Int32] = []
            codes.reserveCapacity(frameCount * 2)
            for i in 0..<frameCount {
                let pair = pattern[i % pattern.count]
                codes.append(pair.0)
                codes.append(pair.1)
            }
            let bits = pipe == 2 ? 16 : (pipe == 3 ? 24 : 32)
            let raw = TapProbeFixtures.storePacked(codes, bits: bits)
            let planar = DACIntegerLayout.make(planar: true, container: pipe, bits: bits, alignedHigh: false)
            XCTAssertTrue(DACIntegerFill.unityCopiesPackedBytes(pipeBPS: pipe, layout: planar))
            withPlanarABL(frames: frameCount, containerBytes: pipe) { abl, left, right in
                let filled = raw.withUnsafeBufferPointer { src in
                    DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frameCount, pipeBPS: pipe, layout: planar)
                }
                XCTAssertEqual(filled.peakL, peakL, accuracy: 0, "planar pipe \(pipe) frames \(frameCount) L")
                XCTAssertEqual(filled.peakR, peakR, accuracy: 0, "planar pipe \(pipe) frames \(frameCount) R")
                for i in 0..<frameCount {
                    let lo = i * 2 * pipe
                    for b in 0..<pipe {
                        XCTAssertEqual(left[i * pipe + b], raw[lo + b], "L pipe \(pipe) frame \(i)")
                        XCTAssertEqual(right[i * pipe + b], raw[lo + pipe + b], "R pipe \(pipe) frame \(i)")
                    }
                }
            }
            let interleaved = DACIntegerLayout.make(container: pipe, bits: bits, alignedHigh: false)
            withInterleavedABL(frames: frameCount, containerBytes: pipe) { abl, dest in
                let filled = raw.withUnsafeBufferPointer { src in
                    DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frameCount, pipeBPS: pipe, layout: interleaved)
                }
                XCTAssertEqual(filled.peakL, peakL, accuracy: 0, "interleaved pipe \(pipe) frames \(frameCount) L")
                XCTAssertEqual(filled.peakR, peakR, accuracy: 0, "interleaved pipe \(pipe) frames \(frameCount) R")
                XCTAssertEqual(Array(UnsafeBufferPointer(start: dest, count: raw.count)), raw)
            }
        }

        let pairs16: [(Int32, Int32)] = [(-32_768, 8_192), (16_384, -1)]
        let pairs24: [(Int32, Int32)] = [(-8_388_608, 2_097_152), (4_194_304, -100)]
        let pairs32: [(Int32, Int32)] = [(.min, 536_870_912), (1_073_741_824, -1_000)]
        for frames in [1, 7, 8, 9, 17] {
            assertPeaks(pipe: 2, frameCount: frames, pattern: pairs16, peakL: 1, peakR: 0.25)
        }
        for frames in [1, 5, 8] {
            assertPeaks(pipe: 3, frameCount: frames, pattern: pairs24, peakL: 1, peakR: 0.25)
        }
        for frames in [1, 3, 4, 6] {
            assertPeaks(pipe: 4, frameCount: frames, pattern: pairs32, peakL: 1, peakR: 0.25)
        }
    }

    func packI16(_ samples: [Int16]) -> [UInt8] {
        var out = [UInt8]()
        out.reserveCapacity(samples.count * 2)
        for s in samples {
            let u = UInt16(bitPattern: s)
            out.append(UInt8(truncatingIfNeeded: u))
            out.append(UInt8(truncatingIfNeeded: u >> 8))
        }
        return out
    }

    func packI24(_ samples: [Int32]) -> [UInt8] {
        var out = [UInt8]()
        out.reserveCapacity(samples.count * 3)
        for s in samples {
            let v = UInt32(bitPattern: s) & 0x00FF_FFFF
            out.append(UInt8(truncatingIfNeeded: v))
            out.append(UInt8(truncatingIfNeeded: v >> 8))
            out.append(UInt8(truncatingIfNeeded: v >> 16))
        }
        return out
    }

    func packI32(_ samples: [Int32]) -> [UInt8] {
        var out = [UInt8]()
        out.reserveCapacity(samples.count * 4)
        for s in samples {
            let u = UInt32(bitPattern: s)
            out.append(UInt8(truncatingIfNeeded: u))
            out.append(UInt8(truncatingIfNeeded: u >> 8))
            out.append(UInt8(truncatingIfNeeded: u >> 16))
            out.append(UInt8(truncatingIfNeeded: u >> 24))
        }
        return out
    }

    func readI32LE(_ p: UnsafePointer<UInt8>) -> Int32 {
        let u = UInt32(p[0]) | UInt32(p[1]) << 8 | UInt32(p[2]) << 16 | UInt32(p[3]) << 24
        return Int32(bitPattern: u)
    }

    func stereoInt16Pipe(frames: Int) -> [UInt8] {
        var packed = [UInt8]()
        for i in 0..<frames {
            for value in [Int16(100 * (i + 1)), Int16(-100 * (i + 1))] {
                let u = UInt16(bitPattern: value)
                packed.append(UInt8(truncatingIfNeeded: u))
                packed.append(UInt8(truncatingIfNeeded: u >> 8))
            }
        }
        return packed
    }

    /// Followed by 16 guard bytes the fill must not touch.
    func withClientABL(
        frames: Int,
        channels: Int,
        sampleBytes: Int,
        body: (UnsafeMutableAudioBufferListPointer, UnsafeMutableRawPointer) -> Void
    ) -> [UInt8] {
        let bytes = frames * channels * sampleBytes
        let raw = UnsafeMutableRawPointer.allocate(byteCount: bytes + 16, alignment: 16)
        defer { raw.deallocate() }
        raw.initializeMemory(as: UInt8.self, repeating: 0xAB, count: bytes + 16)
        var abl = AudioBufferList(
            mNumberBuffers: 1,
            mBuffers: AudioBuffer(mNumberChannels: UInt32(channels), mDataByteSize: UInt32(bytes), mData: raw)
        )
        withUnsafeMutablePointer(to: &abl) { body(UnsafeMutableAudioBufferListPointer($0), raw) }
        return Array(UnsafeRawBufferPointer(start: raw + bytes, count: 16))
    }

    func fillInt16(_ abl: UnsafeMutableAudioBufferListPointer, _ packed: [UInt8], frames: Int, gain: Float) {
        packed.withUnsafeBufferPointer { src in
            _ = quantap_dac_fill_integer(
                abl.unsafeMutablePointer, src.baseAddress, Int32(frames), Int32(frames), 2,
                2, 16, 0, gain, gain, nil, nil, nil
            )
        }
    }

    func testMonoIntegerClientTakesTheLeftWordAndStaysInItsBuffer() {
        let frames = 8
        let packed = stereoInt16Pipe(frames: frames)
        for gain: Float in [1, 0.5] {
            var words = [Int16]()
            let guardBytes = withClientABL(frames: frames, channels: 1, sampleBytes: 2) { abl, raw in
                fillInt16(abl, packed, frames: frames, gain: gain)
                words = (0..<frames).map { raw.load(fromByteOffset: $0 * 2, as: Int16.self) }
            }
            XCTAssertEqual(guardBytes, [UInt8](repeating: 0xAB, count: 16), "mono fill overran the client buffer (gain \(gain))")
            if gain == 1 {
                XCTAssertEqual(words, (0..<frames).map { Int16(100 * ($0 + 1)) }, "unity mono is the left word, bit for bit")
            } else {
                XCTAssertTrue(zip(words, 0..<frames).allSatisfy { $0 > 0 && Int($0) < 100 * ($1 + 1) }, "\(words)")
            }
        }
    }

    func testWideIntegerClientGetsLeftRightThenZeros() {
        let frames = 8
        let packed = stereoInt16Pipe(frames: frames)
        for gain: Float in [1, 0.5] {
            var frameWords = [[Int16]]()
            let guardBytes = withClientABL(frames: frames, channels: 4, sampleBytes: 2) { abl, raw in
                fillInt16(abl, packed, frames: frames, gain: gain)
                frameWords = (0..<frames).map { i in
                    (0..<4).map { c in raw.load(fromByteOffset: (i * 4 + c) * 2, as: Int16.self) }
                }
            }
            XCTAssertEqual(guardBytes, [UInt8](repeating: 0xAB, count: 16))
            for (i, words) in frameWords.enumerated() {
                XCTAssertEqual(Array(words[2...]), [0, 0], "channels past R are silent (gain \(gain), frame \(i))")
                if gain == 1 {
                    XCTAssertEqual(Array(words[..<2]), [Int16(100 * (i + 1)), Int16(-100 * (i + 1))])
                } else {
                    XCTAssertGreaterThan(words[0], 0)
                    XCTAssertLessThan(words[1], 0)
                }
            }
        }
    }

    func testPlanarIntegerClientSilencesBuffersPastTheStereoPair() {
        let frames = 4
        let packed = stereoInt16Pipe(frames: frames)
        let bytes = frames * 2
        let planes = (0..<3).map { _ in UnsafeMutablePointer<UInt8>.allocate(capacity: bytes) }
        defer { planes.forEach { $0.deallocate() } }
        planes.forEach { $0.initialize(repeating: 0xFF, count: bytes) }
        let storage = AudioBufferList.allocate(maximumBuffers: 3)
        defer { storage.unsafeMutablePointer.deallocate() }
        for (b, plane) in planes.enumerated() {
            storage[b] = AudioBuffer(mNumberChannels: 1, mDataByteSize: UInt32(bytes), mData: plane)
        }
        fillInt16(storage, packed, frames: frames, gain: 1)
        XCTAssertEqual(Array(UnsafeBufferPointer(start: planes[2], count: bytes)), [UInt8](repeating: 0, count: bytes))
        let left = UnsafeRawPointer(planes[0]).load(as: Int16.self)
        XCTAssertEqual(left, 100)
    }

    func testFloatFillUsesTheClientFrameNotThePipeChannelCount() {
        let frames = 4
        let packed = stereoInt16Pipe(frames: frames)
        for channels in [1, 2, 4] {
            var samples = [Float]()
            let guardBytes = withClientABL(frames: frames, channels: channels, sampleBytes: 4) { abl, raw in
                packed.withUnsafeBufferPointer { src in
                    _ = quantap_dac_fill_float(abl.unsafeMutablePointer, src.baseAddress, Int32(frames), Int32(frames), 2, 2, 1, 1)
                }
                samples = (0..<(frames * channels)).map { raw.load(fromByteOffset: $0 * 4, as: Float.self) }
            }
            XCTAssertEqual(guardBytes, [UInt8](repeating: 0xAB, count: 16), "float fill overran a \(channels)-channel client")
            for i in 0..<frames {
                let left = Float(100 * (i + 1)) / 32_768
                XCTAssertEqual(samples[i * channels], left, "frame \(i), \(channels) ch")
                if channels >= 2 { XCTAssertEqual(samples[i * channels + 1], -left) }
                for c in 2..<max(channels, 2) {
                    XCTAssertEqual(samples[i * channels + c], 0)
                }
            }
        }
    }

    func withInterleavedABL(
        frames: Int,
        containerBytes: Int,
        body: (UnsafeMutableAudioBufferListPointer, UnsafeMutablePointer<UInt8>) -> Void
    ) {
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: containerBytes, body: body)
    }

    func withPlanarABL(
        frames: Int,
        containerBytes: Int,
        body: (
            UnsafeMutableAudioBufferListPointer,
            UnsafeMutablePointer<UInt8>,
            UnsafeMutablePointer<UInt8>
        ) -> Void
    ) {
        let bytes = frames * containerBytes
        let left = UnsafeMutablePointer<UInt8>.allocate(capacity: bytes)
        let right = UnsafeMutablePointer<UInt8>.allocate(capacity: bytes)
        left.initialize(repeating: 0xFF, count: bytes)
        right.initialize(repeating: 0xFF, count: bytes)
        defer {
            left.deallocate()
            right.deallocate()
        }
        let storage = AudioBufferList.allocate(maximumBuffers: 2)
        defer { storage.unsafeMutablePointer.deallocate() }
        storage[0] = AudioBuffer(mNumberChannels: 1, mDataByteSize: UInt32(bytes), mData: left)
        storage[1] = AudioBuffer(mNumberChannels: 1, mDataByteSize: UInt32(bytes), mData: right)
        body(storage, left, right)
    }

    func testUnity16In32NarrowsA24BitPipeFromTheTop() {
        let sample: Int32 = 0x12_3400
        var packed = [UInt8]()
        for word in [sample, sample] {
            let u = UInt32(bitPattern: word)
            packed.append(UInt8(truncatingIfNeeded: u))
            packed.append(UInt8(truncatingIfNeeded: u >> 8))
            packed.append(UInt8(truncatingIfNeeded: u >> 16))
        }
        var word: Int32 = 0
        _ = withClientABL(frames: 1, channels: 2, sampleBytes: 4) { abl, raw in
            packed.withUnsafeBufferPointer { src in
                _ = quantap_dac_fill_integer(abl.unsafeMutablePointer, src.baseAddress, 1, 1, 3, 4, 16, 1, 1, 1, nil, nil, nil)
            }
            word = raw.load(as: Int32.self)
        }
        XCTAssertEqual(word, Int32(0x1234) << 16)
    }
}

extension DACIntegerFillTests {
    func testVolumeDitherIsDeterministicBoundedAndPerChannel() {
        var a = HPTPDFDither(seed: 7)
        var b = HPTPDFDither(seed: 7)
        var other = HPTPDFDither(seed: 8)
        var sawDifferentSeeds = false
        for _ in 0..<64 {
            let u = a.withLiveDitherState { s, _, _ in quantap_dither_lcg_uniform(s) }
            let v = b.withLiveDitherState { s, _, _ in quantap_dither_lcg_uniform(s) }
            XCTAssertEqual(u, v)
            XCTAssertGreaterThanOrEqual(u, 0)
            XCTAssertLessThanOrEqual(u, 1)
            let w = other.withLiveDitherState { s, _, _ in quantap_dither_lcg_uniform(s) }
            if u != w { sawDifferentSeeds = true }
        }
        XCTAssertTrue(sawDifferentSeeds)

        var d = HPTPDFDither(seed: 7)
        var ref = HPTPDFDither(seed: 7)
        let l1 = d.withLiveDitherState { s, l, r in quantap_dither_hptpdf(s, l, r, 0) }
        let r1 = ref.withLiveDitherState { s, _, _ in quantap_dither_lcg_uniform(s) }
        XCTAssertEqual(l1, r1)
        let l2 = d.withLiveDitherState { s, l, r in quantap_dither_hptpdf(s, l, r, 0) }
        let r2 = ref.withLiveDitherState { s, _, _ in quantap_dither_lcg_uniform(s) }
        XCTAssertEqual(l2, r2 - r1, accuracy: 1e-12)
        let right1 = d.withLiveDitherState { s, l, r in quantap_dither_hptpdf(s, l, r, 1) }
        let r3 = ref.withLiveDitherState { s, _, _ in quantap_dither_lcg_uniform(s) }
        XCTAssertEqual(right1, r3, "right channel starts from its own zero history")
        let l3 = d.withLiveDitherState { s, l, r in quantap_dither_hptpdf(s, l, r, 0) }
        let r4 = ref.withLiveDitherState { s, _, _ in quantap_dither_lcg_uniform(s) }
        XCTAssertEqual(l3, r4 - r2, accuracy: 1e-12, "left history was not disturbed by the right draw")
        XCTAssertNotEqual(HPTPDFDither(seed: 1), HPTPDFDither(seed: 2))
        XCTAssertEqual(HPTPDFDither(), HPTPDFDither())

        var e = HPTPDFDither()
        for i in 0..<4_096 {
            let t = e.withLiveDitherState { s, l, r in quantap_dither_hptpdf(s, l, r, Int32(i & 1)) }
            XCTAssertGreaterThan(t, -1)
            XCTAssertLessThan(t, 1)
        }
    }

    func testSoftwareVolumeUsesTheWholeDeviceWordForANarrowPipe() {
        let samples: [Int16] = [0x4000, -0x4000, 12_345, -12_345, 1, -1, 32_767, -32_768]
        let frames = samples.count / 2
        let packed = packI16(samples)
        let gain: Float = 0.3

        let int32 = DACIntegerLayout(planar: false, containerBytes: 4, bits: 32, payloadBits: 16, alignedHigh: true, channels: 2)
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: int32, gain: gain)
            }
            var lowHalfUsed = false
            for i in 0..<samples.count {
                let word = readI32LE(dest.advanced(by: i * 4))
                let ideal = Double(samples[i]) * 65_536 * Double(gain)
                XCTAssertEqual(Double(word), ideal, accuracy: 1.5, "sample \(i)")
                let old = Int32((Double(samples[i]) * Double(gain)).rounded()) << 16
                XCTAssertNotEqual(word, old, "pipe-grid rounding would be off by up to 32 768 device LSB (\(i))")
                if word & 0xFFFF != 0 { lowHalfUsed = true }
            }
            XCTAssertTrue(lowHalfUsed)
        }

        let in24in32 = DACIntegerLayout(planar: false, containerBytes: 4, bits: 24, payloadBits: 16, alignedHigh: true, channels: 2)
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: in24in32, gain: gain)
            }
            for i in 0..<samples.count {
                let word = readI32LE(dest.advanced(by: i * 4))
                XCTAssertEqual(word & 0xFF, 0, "pad byte stays clear (\(i))")
                let ideal = Double(samples[i]) * 256 * Double(gain)
                XCTAssertEqual(Double(DACIntegerFill.readClient(dest, index: i, layout: in24in32)), ideal, accuracy: 1.5, "sample \(i)")
            }
        }

        let int24 = DACIntegerLayout(planar: false, containerBytes: 3, bits: 24, alignedHigh: false, channels: 2)
        withInterleavedABL(frames: frames, containerBytes: 3) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: int24, gain: gain)
            }
            for i in 0..<samples.count {
                let ideal = Double(samples[i]) * 256 * Double(gain)
                XCTAssertEqual(Double(DACIntegerFill.readClient(dest, index: i, layout: int24)), ideal, accuracy: 1.5, "sample \(i)")
            }
        }

        let planar32 = DACIntegerLayout(planar: true, containerBytes: 4, bits: 32, payloadBits: 16, alignedHigh: true, channels: 2)
        withPlanarABL(frames: frames, containerBytes: 4) { abl, left, right in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: planar32, gain: gain)
            }
            for i in 0..<frames {
                let idealL = Double(samples[i * 2]) * 65_536 * Double(gain)
                let idealR = Double(samples[i * 2 + 1]) * 65_536 * Double(gain)
                XCTAssertEqual(Double(readI32LE(left.advanced(by: i * 4))), idealL, accuracy: 1.5, "L \(i)")
                XCTAssertEqual(Double(readI32LE(right.advanced(by: i * 4))), idealR, accuracy: 1.5, "R \(i)")
            }
        }
    }

    func testSoftwareVolumeRoundsOnceAcrossPipeAndDeviceWidths() {
        let i32: [Int32] = [0x1234_5678, -0x1234_5678, 0x0000_0180, -0x0000_0180]
        let packed32 = packI32(i32)
        let in24in32 = DACIntegerLayout(planar: false, containerBytes: 4, bits: 24, alignedHigh: true, channels: 2)
        withInterleavedABL(frames: 2, containerBytes: 4) { abl, dest in
            packed32.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 2, pipeBPS: 4, layout: in24in32, gain: 0.5)
            }
            for i in 0..<i32.count {
                let ideal = Double(i32[i]) * 0.5 / 256
                XCTAssertEqual(Double(DACIntegerFill.readClient(dest, index: i, layout: in24in32)), ideal, accuracy: 1.5, "sample \(i)")
            }
        }
        let i24: [Int32] = [0x12_3456, -0x12_3456, 0x00_0001, -0x00_0001]
        let packed24 = packI24(i24)
        let gain: Float = 0.3
        let int32 = DACIntegerLayout(planar: false, containerBytes: 4, bits: 32, payloadBits: 24, alignedHigh: true, channels: 2)
        withInterleavedABL(frames: 2, containerBytes: 4) { abl, dest in
            packed24.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 2, pipeBPS: 3, layout: int32, gain: gain)
            }
            for i in 0..<i24.count {
                let ideal = Double(i24[i]) * 256 * Double(gain)
                XCTAssertEqual(Double(readI32LE(dest.advanced(by: i * 4))), ideal, accuracy: 1.5, "sample \(i)")
            }
            XCTAssertNotEqual(readI32LE(dest) & 0xFF, 0, "0x123456 × 76.8 uses the low byte")
        }
    }

    func testSoftwareVolumeDitherIsUnbiasedHighPassTPDFAtTheDeviceLSB() {
        let frames = 8_192
        let value: Int16 = 1_000
        let gain: Float = 0.123457
        let ideal = Double(value) * Double(gain)
        let packed = packI16([[Int16]](repeating: [value, -value], count: frames).flatMap { $0 })
        let layout = DACIntegerLayout(planar: false, containerBytes: 2, bits: 16, alignedHigh: false, channels: 2)
        var errorsL: [Double] = []
        var errorsR: [Double] = []
        var dither = HPTPDFDither(seed: 0x1234_5678)
        withInterleavedABL(frames: frames, containerBytes: 2) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fill(
                    abl: abl,
                    packed: src.baseAddress!,
                    frames: frames,
                    gotFrames: frames,
                    pipeBytesPerSample: 2,
                    layout: layout,
                    gain: gain,
                    dither: &dither
                )
            }
            for i in 0..<frames {
                let l = Int16(bitPattern: UInt16(dest[i * 4]) | UInt16(dest[i * 4 + 1]) << 8)
                let r = Int16(bitPattern: UInt16(dest[i * 4 + 2]) | UInt16(dest[i * 4 + 3]) << 8)
                errorsL.append(Double(l) - ideal)
                errorsR.append(Double(r) + ideal)
            }
        }
        for errors in [errorsL, errorsR] {
            let mean = errors.reduce(0, +) / Double(errors.count)
            XCTAssertEqual(mean, 0, accuracy: 0.05, "dithered mean sits on the true value; plain rounding is biased by \(ideal - ideal.rounded())")
            XCTAssertLessThan(errors.map(abs).max() ?? 9, 1.5)
            let variance = errors.reduce(0) { $0 + ($1 - mean) * ($1 - mean) } / Double(errors.count)
            XCTAssertEqual(variance, 0.25, accuracy: 0.06, "1/12 rounding + 1/6 HP-TPDF")
            var lag1 = 0.0
            for i in 1..<errors.count {
                lag1 += (errors[i] - mean) * (errors[i - 1] - mean)
            }
            lag1 /= Double(errors.count - 1) * variance
            XCTAssertLessThan(lag1, -0.15, "high-pass: successive errors anti-correlate")
            XCTAssertGreaterThan(lag1, -0.6)
            XCTAssertGreaterThan(Set(errors.map { Int($0.rounded()) }).count, 1, "not a constant offset")
        }
        XCTAssertEqual(ideal - ideal.rounded(), 0.457, accuracy: 0.001)
    }
}
