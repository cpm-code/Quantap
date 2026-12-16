import CoreAudio
@testable import Quantap
import Testing

extension DACGainRampTests {
    @Test func floatInterleavedFillEveryWidthAndMono() {
        let frames = 4
        let s16: [Int16] = [32_767, -32_768, 100, -100, 0, 1, -1, 2]
        withInterleavedFloatABL(frames: frames, channels: 2) { abl, out in
            let peaks = packI16(s16).withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 2, channels: 2, gain: 0.5, gainEnd: 0.5)
            }
            for i in 0..<s16.count {
                #expect(out[i] == Float(Double(s16[i]) * 0.5 / 32_768), "\(i)")
            }
            #expect(abs((peaks.peakL) - (32_767 / 32_768)) <= 1e-7)
            #expect(peaks.peakR == 1)
        }
        let s32: [Int32] = [Int32.max, Int32.min, 65_536, -65_536, 1, -1, 0, 3]
        withInterleavedFloatABL(frames: frames, channels: 2) { abl, out in
            let peaks = packI32(s32).withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 4, channels: 2, gain: 1, gainEnd: 1)
            }
            for i in 0..<s32.count {
                #expect(out[i] == Float(Double(s32[i]) / 2_147_483_648), "\(i)")
            }
            #expect(abs((peaks.peakL) - 1) <= 1e-9, "Int32.max meters as full scale")
            #expect(peaks.peakR == 1, "Int32.min meters as full scale, no trap")
        }
        let mono: [Int32] = [0x20_0000, -0x20_0000, 0x08_0000, 0]
        withInterleavedFloatABL(frames: frames, channels: 1) { abl, out in
            let peaks = packI24(mono).withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, channels: 1, gain: 1, gainEnd: 1)
            }
            for i in 0..<mono.count {
                #expect(out[i] == Float(mono[i]) / 8_388_608, "\(i)")
            }
            #expect(abs((peaks.peakL) - 0.25) <= 1e-7)
            #expect(peaks.peakR == peaks.peakL)
        }
        withPlanarFloatABL(frames: frames) { abl, left, right in
            _ = packI24(mono).withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, channels: 1, gain: 1, gainEnd: 1)
            }
            for i in 0..<mono.count {
                #expect(left[i] == Float(mono[i]) / 8_388_608)
                #expect(right[i] == left[i])
            }
        }
    }

    @Test func floatFillSilenceShortSliceAndGuards() {
        let frames = 4
        let words: [Int32] = [0x40_0000, -0x40_0000, 0x10_0000, -0x20_0000, 1, 2, 3, 4]
        let packed = packI24(words)
        withInterleavedFloatABL(frames: frames, channels: 2) { abl, out in
            let peaks = packed.withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, channels: 2, gain: 0, gainEnd: 0)
            }
            for i in 0..<(frames * 2) {
                #expect(out[i].bitPattern == 0, "\(i) is +0.0")
            }
            #expect(abs((peaks.peakL) - 0.5) <= 1e-7)
            #expect(abs((peaks.peakR) - 0.5) <= 1e-7)
        }
        let uneven: [Int32] = [0x40_0000, 0x10_0000, 0, 0, 0, 0, 0, 0]
        withInterleavedFloatABL(frames: frames, channels: 1) { abl, out in
            let peaks = packI24(uneven).withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, channels: 2, gain: 0, gainEnd: 0)
            }
            #expect(out[0].bitPattern == 0)
            #expect(abs((peaks.peakL) - 0.5) <= 1e-7)
            #expect(abs((peaks.peakR) - (Float(0x10_0000) / 8_388_608)) <= 1e-7)
        }
        let monoMute: [Int32] = [0x20_0000, -0x10_0000, 0x08_0000, 0]
        withInterleavedFloatABL(frames: frames, channels: 1) { abl, out in
            let peaks = packI24(monoMute).withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, channels: 1, gain: 0, gainEnd: 0)
            }
            #expect(out[0].bitPattern == 0)
            #expect(abs((peaks.peakL) - 0.25) <= 1e-7)
            #expect(peaks.peakR == peaks.peakL)
        }
        withInterleavedFloatABL(frames: frames, channels: 2) { abl, out in
            let peaks = packed.withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: frames, gotFrames: 1, pipeBytesPerSample: 3, channels: 2, gain: 1, gainEnd: 1)
            }
            #expect(out[0] == 0.5)
            #expect(out[1] == -0.5)
            for i in 2..<(frames * 2) {
                #expect(out[i] == 0)
            }
            #expect(peaks.peakL == 0.5)
        }
        withInterleavedFloatABL(frames: frames, channels: 2) { abl, out in
            let none = packed.withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: 0, gotFrames: 4, pipeBytesPerSample: 3, channels: 2, gain: 1, gainEnd: 1)
            }
            #expect(none.peakL == 0)
            #expect(out[0].bitPattern == 0xFFFF_FFFF, "untouched sentinel")
            let clamped = packed.withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: 2, gotFrames: 99, pipeBytesPerSample: 3, channels: 2, gain: 1, gainEnd: 1)
            }
            #expect(clamped.peakL == 0.5)
            #expect(out[3] == Float(-0x20_0000) / 8_388_608)
            let negative = packed.withUnsafeBufferPointer { src in
                probeFillFloat(abl: abl, packed: src.baseAddress!, frames: 2, gotFrames: -1, pipeBytesPerSample: 3, channels: 2, gain: 1, gainEnd: 1)
            }
            #expect(negative.peakL == 0)
            #expect(out[0] == 0)
        }
        var empty = AudioBufferList(mNumberBuffers: 1, mBuffers: AudioBuffer(mNumberChannels: 2, mDataByteSize: 0, mData: nil))
        withUnsafeMutablePointer(to: &empty) { ptr in
            let peaks = packed.withUnsafeBufferPointer { src in
                probeFillFloat(abl: UnsafeMutableAudioBufferListPointer(ptr), packed: src.baseAddress!, frames: frames, gotFrames: frames, pipeBytesPerSample: 3, channels: 2, gain: 1, gainEnd: 1)
            }
            #expect(peaks.peakL == 0)
            #expect(peaks.peakR == 0)
        }
    }

    func packI16(_ samples: [Int16]) -> [UInt8] {
        var out = [UInt8]()
        for s in samples {
            let u = UInt16(bitPattern: s)
            out.append(UInt8(truncatingIfNeeded: u))
            out.append(UInt8(truncatingIfNeeded: u >> 8))
        }
        return out
    }

    func packI24(_ samples: [Int32]) -> [UInt8] {
        var out = [UInt8]()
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
        for s in samples {
            let u = UInt32(bitPattern: s)
            for shift in stride(from: 0, to: 32, by: 8) {
                out.append(UInt8(truncatingIfNeeded: u >> UInt32(shift)))
            }
        }
        return out
    }

    func readI24LE(_ p: UnsafePointer<UInt8>) -> Int32 {
        var v = Int32(p[0]) | Int32(p[1]) << 8 | Int32(p[2]) << 16
        if v & 0x80_0000 != 0 { v |= ~0xFF_FFFF }
        return v
    }

    func readI32LE(_ p: UnsafePointer<UInt8>) -> Int32 {
        let u = UInt32(p[0]) | UInt32(p[1]) << 8 | UInt32(p[2]) << 16 | UInt32(p[3]) << 24
        return Int32(bitPattern: u)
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
        body: (UnsafeMutableAudioBufferListPointer, UnsafeMutablePointer<UInt8>, UnsafeMutablePointer<UInt8>) -> Void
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

    @discardableResult
    func probeFillFloat(
        abl: UnsafeMutableAudioBufferListPointer,
        packed: UnsafePointer<UInt8>,
        frames: Int,
        gotFrames: Int,
        pipeBytesPerSample: Int,
        channels: Int,
        gain: Float,
        gainEnd: Float
    ) -> (peakL: Float, peakR: Float) {
        let peaks = quantap_dac_fill_float(
            abl.unsafeMutablePointer,
            packed,
            Int32(frames),
            Int32(gotFrames),
            Int32(pipeBytesPerSample),
            Int32(channels),
            gain,
            gainEnd
        )
        return (peaks.peakL, peaks.peakR)
    }

    func withInterleavedFloatABL(
        frames: Int,
        channels: Int,
        body: (UnsafeMutableAudioBufferListPointer, UnsafeMutablePointer<Float>) -> Void
    ) {
        let count = frames * channels
        let dest = UnsafeMutablePointer<Float>.allocate(capacity: count)
        dest.initialize(repeating: Float(bitPattern: 0xFFFF_FFFF), count: count)
        defer { dest.deallocate() }
        var abl = AudioBufferList(
            mNumberBuffers: 1,
            mBuffers: AudioBuffer(
                mNumberChannels: UInt32(channels),
                mDataByteSize: UInt32(count * MemoryLayout<Float>.size),
                mData: dest
            )
        )
        withUnsafeMutablePointer(to: &abl) { ptr in
            body(UnsafeMutableAudioBufferListPointer(ptr), dest)
        }
    }

    func withPlanarFloatABL(
        frames: Int,
        body: (UnsafeMutableAudioBufferListPointer, UnsafeMutablePointer<Float>, UnsafeMutablePointer<Float>) -> Void
    ) {
        let left = UnsafeMutablePointer<Float>.allocate(capacity: frames)
        let right = UnsafeMutablePointer<Float>.allocate(capacity: frames)
        left.initialize(repeating: .nan, count: frames)
        right.initialize(repeating: .nan, count: frames)
        defer {
            left.deallocate()
            right.deallocate()
        }
        let storage = AudioBufferList.allocate(maximumBuffers: 2)
        defer { storage.unsafeMutablePointer.deallocate() }
        let bytes = UInt32(frames * MemoryLayout<Float>.size)
        storage[0] = AudioBuffer(mNumberChannels: 1, mDataByteSize: bytes, mData: left)
        storage[1] = AudioBuffer(mNumberChannels: 1, mDataByteSize: bytes, mData: right)
        body(storage, left, right)
    }
}

extension DACGainRampTests {
    @Test func floatConstantGainOnePassMatchesTheScalarCastOnVectorWidths() {
        func pipePeak(_ word: Int32, full: Double) -> Float {
            if word == Int32.min { return 1 }
            let mag = word < 0 ? -Double(word) : Double(word)
            return Float(mag / full)
        }
        func check(
            frames: Int,
            pipe: Int,
            words: [Int32],
            full: Double,
            gain: Float,
            samples: [Float],
            channels: Int,
            peaks: (peakL: Float, peakR: Float),
            layout: String
        ) {
            var maxL = Float(0)
            var maxR = Float(0)
            let scale = Double(gain) / full
            for i in 0..<frames {
                let l = words[i * 2]
                let r = words[i * 2 + 1]
                #expect(samples[i * channels] == Float(Double(l) * scale), "\(layout) pipe \(pipe) frame \(i) L")
                if channels >= 2 {
                    #expect(samples[i * channels + 1] == Float(Double(r) * scale), "\(layout) pipe \(pipe) frame \(i) R")
                }
                maxL = max(maxL, pipePeak(l, full: full))
                maxR = max(maxR, pipePeak(r, full: full))
            }
            #expect(abs((peaks.peakL) - maxL) <= 0, "\(layout) pipe \(pipe) frames \(frames) L")
            #expect(abs((peaks.peakR) - maxR) <= 0, "\(layout) pipe \(pipe) frames \(frames) R")
        }
        let widths: [(pipe: Int, full: Double, lo: Int32, hi: Int32)] = [
            (2, 32_768, -32_768, 32_767),
            (3, 8_388_608, -8_388_608, 8_388_607),
            (4, 2_147_483_648, Int32.min, Int32.max),
        ]
        for frames in [1, 8, 9, 17] {
            for width in widths {
                var words = [Int32]()
                words.reserveCapacity(frames * 2)
                for i in 0..<frames {
                    let left: Int32 = i == 0 ? width.lo : Int32(i * 17)
                    let right: Int32 = i == frames - 1 ? width.hi : Int32(-i * 3)
                    words.append(left)
                    words.append(right)
                }
                let packed: [UInt8] = if width.pipe == 2 {
                    packI16(words.map { Int16(truncatingIfNeeded: $0) })
                } else if width.pipe == 3 {
                    packI24(words)
                } else {
                    packI32(words)
                }
                for gain in [Float(1), Float(0.5)] {
                    withInterleavedFloatABL(frames: frames, channels: 2) { abl, out in
                        let peaks = packed.withUnsafeBufferPointer { src in
                            probeFillFloat(
                                abl: abl,
                                packed: src.baseAddress!,
                                frames: frames,
                                gotFrames: frames,
                                pipeBytesPerSample: width.pipe,
                                channels: 2,
                                gain: gain,
                                gainEnd: gain
                            )
                        }
                        let samples = (0..<(frames * 2)).map { out[$0] }
                        check(
                            frames: frames,
                            pipe: width.pipe,
                            words: words,
                            full: width.full,
                            gain: gain,
                            samples: samples,
                            channels: 2,
                            peaks: peaks,
                            layout: "interleaved gain \(gain)"
                        )
                    }
                    withPlanarFloatABL(frames: frames) { abl, left, right in
                        let peaks = packed.withUnsafeBufferPointer { src in
                            probeFillFloat(
                                abl: abl,
                                packed: src.baseAddress!,
                                frames: frames,
                                gotFrames: frames,
                                pipeBytesPerSample: width.pipe,
                                channels: 2,
                                gain: gain,
                                gainEnd: gain
                            )
                        }
                        var samples = [Float]()
                        samples.reserveCapacity(frames * 2)
                        for i in 0..<frames {
                            samples.append(left[i])
                            samples.append(right[i])
                        }
                        check(
                            frames: frames,
                            pipe: width.pipe,
                            words: words,
                            full: width.full,
                            gain: gain,
                            samples: samples,
                            channels: 2,
                            peaks: peaks,
                            layout: "planar gain \(gain)"
                        )
                    }
                }
            }
        }
    }
}
