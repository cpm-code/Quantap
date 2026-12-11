import CoreAudio
@testable import Quantap
import Testing

extension DACIntegerFillTests {
    @Test func fullScaleNegativeInt32MetersFullScaleInsteadOfTrapping() {
        let frames = 2
        let samples: [Int32] = [.min, .min, 0, .max]
        let packed = packI32(samples)
        let layout = DACIntegerLayout.make()
        for gain: Float in [1, 0.5] {
            withInterleavedABL(frames: frames, containerBytes: 4) { abl, _ in
                let peaks = packed.withUnsafeBufferPointer { src in
                    DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 4, layout: layout, gain: gain)
                }
                #expect(abs((peaks.peakL) - 1) <= 0, "gain \(gain)")
                #expect(abs((peaks.peakR) - 1) <= 0, "gain \(gain)")
            }
        }
        withPlanarABL(frames: frames, containerBytes: 4) { abl, _, _ in
            let peaks = packed.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 4, layout: DACIntegerLayout.make(planar: true))
            }
            #expect(abs((peaks.peakL) - 1) <= 0)
            #expect(abs((peaks.peakR) - 1) <= 0)
        }
    }

    @Test func narrowedToInt16RoundsToNearestTiesAwayFromZero() {
        #expect(DACIntegerFill.narrowedToInt16(0x40_0000, pipeBPS: 3) == 0x4000)
        #expect(DACIntegerFill.narrowedToInt16(-0x40_0000, pipeBPS: 3) == -0x4000)
        #expect(DACIntegerFill.narrowedToInt16(0x7F, pipeBPS: 3) == 0, "below half a step rounds down")
        #expect(DACIntegerFill.narrowedToInt16(0x80, pipeBPS: 3) == 1, "tie rounds away from zero")
        #expect(DACIntegerFill.narrowedToInt16(0x81, pipeBPS: 3) == 1)
        #expect(DACIntegerFill.narrowedToInt16(0x17F, pipeBPS: 3) == 1)
        #expect(DACIntegerFill.narrowedToInt16(0x180, pipeBPS: 3) == 2)
        #expect(DACIntegerFill.narrowedToInt16(-0x7F, pipeBPS: 3) == 0)
        #expect(DACIntegerFill.narrowedToInt16(-0x80, pipeBPS: 3) == -1, "negative tie rounds away from zero")
        #expect(DACIntegerFill.narrowedToInt16(-0x81, pipeBPS: 3) == -1, "a plain arithmetic shift gave −2 here")
        #expect(DACIntegerFill.narrowedToInt16(-0x17F, pipeBPS: 3) == -1)
        #expect(DACIntegerFill.narrowedToInt16(-0x180, pipeBPS: 3) == -2)
        #expect(DACIntegerFill.narrowedToInt16(0x7F_FFFF, pipeBPS: 3) == 0x7FFF, "full scale rounds up and saturates at Int16.max")
        #expect(DACIntegerFill.narrowedToInt16(-0x80_0000, pipeBPS: 3) == -0x8000)

        #expect(DACIntegerFill.narrowedToInt16(0x4000_0000, pipeBPS: 4) == 0x4000)
        #expect(DACIntegerFill.narrowedToInt16(0x7FFF, pipeBPS: 4) == 0)
        #expect(DACIntegerFill.narrowedToInt16(0x8000, pipeBPS: 4) == 1)
        #expect(DACIntegerFill.narrowedToInt16(-0x8000, pipeBPS: 4) == -1)
        #expect(DACIntegerFill.narrowedToInt16(-0x8001, pipeBPS: 4) == -1)
        #expect(DACIntegerFill.narrowedToInt16(.max, pipeBPS: 4) == 0x7FFF, "no Int32 overflow adding the half step; saturates")
        #expect(DACIntegerFill.narrowedToInt16(.min, pipeBPS: 4) == -0x8000)

        for v: Int32 in [0, 1, -1, 0x7FFF, -0x8000, 12_345] {
            #expect(DACIntegerFill.narrowedToInt16(v, pipeBPS: 2) == v)
        }
        #expect(DACIntegerFill.narrowedToInt16(0x1234, pipeBPS: 1) == 0x1234, "pipe narrower than 2 bytes is treated as 16-bit")
    }

    @Test func widerPipeIntoInt16ContainerNarrowsToNearestInsteadOfClipping() {
        let layout = DACIntegerLayout.make(container: 2, bits: 16, alignedHigh: false)
        let i24: [Int32] = [0x40_0000, -0x40_0000, 0x00_0080, -0x80_0000]
        let packed24 = packI24(i24)
        withInterleavedABL(frames: 2, containerBytes: 2) { abl, dest in
            _ = packed24.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 2, pipeBPS: 3, layout: layout)
            }
            let out = (0..<4).map { i -> Int16 in
                Int16(bitPattern: UInt16(dest[i * 2]) | UInt16(dest[i * 2 + 1]) << 8)
            }
            #expect(out[0] == 0x4000)
            #expect(out[1] == -0x4000)
            #expect(out[2] == 1, "half a step rounds up — a shift would have floored it to 0")
            #expect(out[3] == -0x8000)
        }
        withInterleavedABL(frames: 2, containerBytes: 2) { abl, dest in
            _ = packed24.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 2, pipeBPS: 3, layout: layout, gain: 0.5)
            }
            let out = (0..<4).map { i -> Int16 in
                Int16(bitPattern: UInt16(dest[i * 2]) | UInt16(dest[i * 2 + 1]) << 8)
            }
            #expect(abs(Double(out[0]) - 0x2000) <= 1.5)
            #expect(abs(Double(out[1]) - -0x2000) <= 1.5)
            #expect(abs(Double(out[2]) - 0.25) <= 1.5)
            #expect(abs(Double(out[3]) - -0x4000) <= 1.5)
        }
        let i32: [Int32] = [0x4000_0000, -0x4000_0000, .max, .min]
        let packed32 = packI32(i32)
        withInterleavedABL(frames: 2, containerBytes: 2) { abl, dest in
            _ = packed32.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 2, pipeBPS: 4, layout: layout)
            }
            let out = (0..<4).map { i -> Int16 in
                Int16(bitPattern: UInt16(dest[i * 2]) | UInt16(dest[i * 2 + 1]) << 8)
            }
            #expect(out[0] == 0x4000)
            #expect(out[1] == -0x4000)
            #expect(out[2] == .max, "Int32.max rounds one past 0x7FFF and clamps")
            #expect(out[3] == .min)
        }
        withInterleavedABL(frames: 2, containerBytes: 2) { abl, dest in
            _ = packed32.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 2, pipeBPS: 4, layout: layout, gain: 0.5)
            }
            let out = (0..<4).map { i -> Int16 in
                Int16(bitPattern: UInt16(dest[i * 2]) | UInt16(dest[i * 2 + 1]) << 8)
            }
            #expect(abs(Double(out[0]) - 0x2000) <= 1.5)
            #expect(abs(Double(out[1]) - -0x2000) <= 1.5)
            #expect(abs(Double(out[2]) - 0x4000) <= 1.5)
            #expect(abs(Double(out[3]) - -0x4000) <= 1.5)
        }
        let i16: [Int16] = [30_000, -30_000]
        let packed16 = packI16(i16)
        withInterleavedABL(frames: 1, containerBytes: 2) { abl, dest in
            _ = packed16.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 1, pipeBPS: 2, layout: layout, gain: 2)
            }
            let l = Int16(bitPattern: UInt16(dest[0]) | UInt16(dest[1]) << 8)
            let r = Int16(bitPattern: UInt16(dest[2]) | UInt16(dest[3]) << 8)
            #expect(l == .max)
            #expect(r == .min)
        }
    }

    private func loopbackBytesPerBuffer(totalBytes: Int, buffers: Int) -> Int {
        guard totalBytes > 0, buffers > 0 else { return 0 }
        return totalBytes / buffers
    }

    @Test func loopbackABLBoundSplitsTheAllocationPerBuffer() {
        #expect(loopbackBytesPerBuffer(totalBytes: 32_768, buffers: 2) == 16_384)
        #expect(loopbackBytesPerBuffer(totalBytes: 32_768, buffers: 1) == 32_768)
        #expect(loopbackBytesPerBuffer(totalBytes: 0, buffers: 2) == 0, "nothing allocated refuses every slice")
        #expect(loopbackBytesPerBuffer(totalBytes: 32_768, buffers: 0) == 0)
        #expect(loopbackBytesPerBuffer(totalBytes: -1, buffers: 2) == 0)
    }

    @Test func unityByteCopyPredicateAndPlanarDeinterleave() {
        for pipe in [2, 3, 4] {
            for container in [2, 3, 4] {
                for bits in [16, 24, 32] {
                    for high in [false, true] {
                        let layout = DACIntegerLayout.make(planar: true, container: container, bits: bits, alignedHigh: high)
                        let want: Bool = switch container {
                        case 2: pipe == 2
                        case 3: pipe == 3
                        case 4: bits >= 32 && pipe >= 4
                        default: false
                        }
                        #expect(DACIntegerFill.unityCopiesPackedBytes(pipeBPS: pipe, layout: layout) == want, "pipe \(pipe) container \(container) bits \(bits) high \(high)")
                    }
                }
            }
        }

        for (pipe, frames) in [(2, 1), (2, 7), (2, 8), (2, 9), (2, 17), (3, 5), (3, 8), (4, 1), (4, 3), (4, 4), (4, 6)] {
            var raw = [UInt8](repeating: 0, count: frames * pipe * 2)
            for i in 0..<raw.count {
                raw[i] = UInt8(truncatingIfNeeded: (i * 37 + pipe * 13) & 0xFF)
            }
            if pipe == 4, frames >= 1 {
                // Full-scale negative int32 still copies. Its peak is the known-word fixture.
                raw[0] = 0x00
                raw[1] = 0x00
                raw[2] = 0x00
                raw[3] = 0x80
            }
            let bits = pipe == 2 ? 16 : (pipe == 3 ? 24 : 32)
            let layout = DACIntegerLayout.make(planar: true, container: pipe, bits: bits, alignedHigh: false)
            #expect(DACIntegerFill.unityCopiesPackedBytes(pipeBPS: pipe, layout: layout))
            withPlanarABL(frames: frames, containerBytes: pipe) { abl, left, right in
                raw.withUnsafeBufferPointer { src in
                    _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: pipe, layout: layout)
                    for i in 0..<frames {
                        let lo = i * 2 * pipe
                        for b in 0..<pipe {
                            #expect(left[i * pipe + b] == raw[lo + b], "L pipe \(pipe) frame \(i) byte \(b)")
                            #expect(right[i * pipe + b] == raw[lo + pipe + b], "R pipe \(pipe) frame \(i)")
                        }
                    }
                }
            }
        }

        let shifted = DACIntegerLayout.make(planar: true, bits: 24)
        #expect(!(DACIntegerFill.unityCopiesPackedBytes(pipeBPS: 3, layout: shifted)))
    }
}

extension DACIntegerFillTests {
    @Test func softwareVolumeDitherSequenceContinuesAcrossSlices() {
        let value: Int16 = 1_000
        let packed = packI16([value, value])
        let layout = DACIntegerLayout(planar: false, containerBytes: 2, bits: 16, alignedHigh: false, channels: 2)
        var continued = HPTPDFDither(seed: 42)
        var oneShot: [Int16] = []
        var chained: [Int16] = []
        for _ in 0..<64 {
            withInterleavedABL(frames: 1, containerBytes: 2) { abl, dest in
                packed.withUnsafeBufferPointer { src in
                    _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 1, pipeBPS: 2, layout: layout, gain: 0.1234)
                }
                oneShot.append(Int16(bitPattern: UInt16(dest[0]) | UInt16(dest[1]) << 8))
            }
            withInterleavedABL(frames: 1, containerBytes: 2) { abl, dest in
                packed.withUnsafeBufferPointer { src in
                    _ = DACIntegerFill.fill(
                        abl: abl,
                        packed: src.baseAddress!,
                        frames: 1,
                        gotFrames: 1,
                        pipeBytesPerSample: 2,
                        layout: layout,
                        gain: 0.1234,
                        dither: &continued
                    )
                }
                chained.append(Int16(bitPattern: UInt16(dest[0]) | UInt16(dest[1]) << 8))
            }
        }
        #expect(Set(oneShot).count == 1, "the stateless overload restarts the sequence every call")
        #expect(Set(chained).count > 1, "the renderer's state keeps the dither running")
        #expect(chained.allSatisfy { abs(Double($0) - 123.4) < 1.5 })
    }

    @Test func unityMismatchFallbackIntoInt24Container() {
        let layout = DACIntegerLayout(planar: false, containerBytes: 3, bits: 24, alignedHigh: false, channels: 2)
        // A 16-bit pipe sits high in the 24-bit word; a raw copy would be 48 dB down.
        let i16: [Int16] = [0x4000, -0x4000, 1, -1]
        let packed16 = packI16(i16)
        withInterleavedABL(frames: 2, containerBytes: 3) { abl, dest in
            _ = packed16.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 2, pipeBPS: 2, layout: layout)
            }
            for i in 0..<i16.count {
                #expect(DACIntegerFill.readClient(dest, index: i, layout: layout) == Int32(i16[i]) << 8, "sample \(i)")
            }
        }
        // 32-bit pipe narrows to nearest, ties away, and full scale clamps
        // instead of wrapping negative in the 3-byte pack.
        let i32: [Int32] = [0x4000_0080, -0x4000_0080, .max, .min, 0x7F, -0x7F]
        let packed32 = packI32(i32)
        withInterleavedABL(frames: 3, containerBytes: 3) { abl, dest in
            _ = packed32.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 3, pipeBPS: 4, layout: layout)
            }
            #expect(DACIntegerFill.readClient(dest, index: 0, layout: layout) == 0x40_0001, "tie rounds away from zero")
            #expect(DACIntegerFill.readClient(dest, index: 1, layout: layout) == -0x40_0001)
            #expect(DACIntegerFill.readClient(dest, index: 2, layout: layout) == 0x7F_FFFF, "Int32.max rounds one past and clamps")
            #expect(DACIntegerFill.readClient(dest, index: 3, layout: layout) == -0x80_0000)
            #expect(DACIntegerFill.readClient(dest, index: 4, layout: layout) == 0, "below half a step")
            #expect(DACIntegerFill.readClient(dest, index: 5, layout: layout) == 0)
        }
        #expect(DACIntegerFill.narrowedToInt24(0x80) == 1)
        #expect(DACIntegerFill.narrowedToInt24(-0x80) == -1)
        #expect(DACIntegerFill.narrowedToInt24(0x7F) == 0)
        #expect(DACIntegerFill.narrowedToInt24(.max) == 0x7F_FFFF)
        #expect(DACIntegerFill.narrowedToInt24(.min) == -0x80_0000)
        #expect(DACIntegerFill.narrowedToInt24(0x7FFF_FF7F) == 0x7F_FFFF, "just under the tie stays in range")
    }

    @Test func zeroGainSilencesAndMeterStaysOnTapPeaksWhenGained() {
        let frames = 1
        let samples: [Int16] = [16_384, -16_384]
        let packed = packI16(samples)
        let layout = DACIntegerLayout.make(container: 2, bits: 16, alignedHigh: false)
        withInterleavedABL(frames: frames, containerBytes: 2) { abl, _ in
            let peaks = packed.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: layout, gain: 0.5)
            }
            #expect(abs((peaks.peakL) - 0.5) <= 0.0001)
            #expect(abs((peaks.peakR) - 0.5) <= 0.0001)
        }
        for muted: Float in [0, -0.5, .nan, -.infinity] {
            withInterleavedABL(frames: frames, containerBytes: 2) { abl, dest in
                let peaks = packed.withUnsafeBufferPointer { src in
                    DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: layout, gain: muted)
                }
                #expect(dest[0] == 0, "gain \(muted)")
                #expect(dest[1] == 0)
                #expect(dest[2] == 0)
                #expect(dest[3] == 0)
                #expect(abs((peaks.peakL) - 0.5) <= 0.0001, "muted output still meters the program (gain \(muted))")
                #expect(abs((peaks.peakR) - 0.5) <= 0.0001)
            }
        }
        withInterleavedABL(frames: frames, containerBytes: 2) { abl, _ in
            let peaks = packed.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 0, pipeBPS: 2, layout: layout, gain: 0.5)
            }
            #expect(peaks.peakL == 0, "no frames, no program")
            #expect(peaks.peakR == 0)
        }
    }

    @Test func muteAndUnityInt24PeaksMatchSampleWordViews() {
        let i24: [Int32] = [0x40_0000, -0x20_0000, 0x10_0000, -0x08_0000]
        let packed24 = packI24(i24)
        let layout24 = DACIntegerLayout.make(container: 3, bits: 24, alignedHigh: false)
        withInterleavedABL(frames: 2, containerBytes: 3) { abl, dest in
            let unity = packed24.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 2, pipeBPS: 3, layout: layout24)
            }
            let muted = packed24.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 2, pipeBPS: 3, layout: layout24, gain: 0)
            }
            #expect(dest[0] == 0)
            #expect(abs((muted.peakL) - (unity.peakL)) <= 0)
            #expect(abs((muted.peakR) - (unity.peakR)) <= 0)
            #expect(abs((unity.peakL) - (Float(0x40_0000) / 8_388_608)) <= 0)
            #expect(abs((unity.peakR) - (Float(0x20_0000) / 8_388_608)) <= 0)
        }

        let i32: [Int32] = [0x4000_0000, -0x2000_0000]
        let packed32 = packI32(i32)
        let layout32 = DACIntegerLayout.make(alignedHigh: false)
        withInterleavedABL(frames: 1, containerBytes: 4) { abl, dest in
            let unity = packed32.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 1, pipeBPS: 4, layout: layout32)
            }
            let muted = packed32.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: 1, pipeBPS: 4, layout: layout32, gain: 0)
            }
            #expect(dest[0] == 0)
            #expect(abs((muted.peakL) - (unity.peakL)) <= 0)
            #expect(abs((muted.peakR) - (unity.peakR)) <= 0)
            #expect(abs((unity.peakL) - 0.5) <= 0)
            #expect(abs((unity.peakR) - 0.25) <= 0)
        }
    }

    @Test func unityFillIntegerInt16MicrobenchUnderHALQuantum() {
        let frames = 4_096
        var samples = [Int16](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            samples[i * 2] = Int16(truncatingIfNeeded: i)
            samples[i * 2 + 1] = Int16(truncatingIfNeeded: -i)
        }
        let packed = packI16(samples)
        let layout = DACIntegerLayout.make(container: 2, bits: 16, alignedHigh: false)
        let repeats = 64
        var sink: Float = 0
        let start = DispatchTime.now().uptimeNanoseconds
        for _ in 0..<repeats {
            withInterleavedABL(frames: frames, containerBytes: 2) { abl, _ in
                let peaks = packed.withUnsafeBufferPointer { src in
                    DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: layout)
                }
                sink += peaks.peakL + peaks.peakR
            }
        }
        let elapsed = DispatchTime.now().uptimeNanoseconds - start
        let perCallNs = Double(elapsed) / Double(repeats)
        let budgetNs = 10_666_666.0
        #expect(sink.isFinite)
        #expect(perCallNs < budgetNs, "unity int16 fill \(perCallNs) ns exceeds one 192k/2048 HAL quantum")
    }

    @Test func meterPeaksFollowIntegerLevelInsteadOfPinningFullScale() {
        let frames = 4
        let quiet: [Int16] = [16_384, -8_192, 4_096, -1_024, 512, -256, 128, -64]
        let packed = packI16(quiet)
        let layout = DACIntegerLayout.make(container: 2, bits: 16, alignedHigh: false)
        withInterleavedABL(frames: frames, containerBytes: 2) { abl, dest in
            for i in packed.indices {
                dest[i] = packed[i]
            }
            let peaks = DACIntegerFill.meterPeaks(abl: abl, frames: frames, layout: layout)
            #expect(abs((peaks.l) - 0.5) <= 0.02)
            #expect(abs((peaks.r) - 0.25) <= 0.02)
            #expect(peaks.l < 0.9)
            #expect(peaks.r < 0.9)
        }
        withInterleavedABL(frames: frames, containerBytes: 2) { abl, dest in
            for i in 0..<(frames * 4) {
                dest[i] = 0
            }
            let peaks = DACIntegerFill.meterPeaks(abl: abl, frames: frames, layout: layout)
            #expect(abs((peaks.l) - 0) <= 0.0001)
            #expect(abs((peaks.r) - 0) <= 0.0001)
        }
    }

    @Test func softwareVolumeScaleIsGainTimesAnExactPowerOfTwo() {
        let l16 = DACDeviceGrid(bits: 16, placementShift: 0)
        let l24 = DACDeviceGrid(bits: 24, placementShift: 8)
        let l32 = DACDeviceGrid(bits: 32, placementShift: 0)
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0.5, pipeBPS: 2, grid: l32) == 0.5 * 65_536)
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0.5, pipeBPS: 2, grid: l24) == 0.5 * 256)
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0.5, pipeBPS: 2, grid: l16) == 0.5)
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0.5, pipeBPS: 3, grid: l32) == 0.5 * 256)
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0.5, pipeBPS: 3, grid: l16) == 0.5 / 256)
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0.5, pipeBPS: 4, grid: l24) == 0.5 / 256)
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0.5, pipeBPS: 4, grid: l16) == 0.5 / 65_536)
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0.3, pipeBPS: 4, grid: l32) == 0.3)
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0.3, pipeBPS: 1, grid: l32) == 0.3 * 65_536, "narrower than 2 bytes is treated as 16-bit")
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0.3, pipeBPS: 9, grid: l32) == 0.3, "wider than 4 bytes is treated as 32-bit")
        #expect(DACIntegerFill.softwareVolumeScale(gain: .nan, pipeBPS: 2, grid: l32) == 0)
        #expect(DACIntegerFill.softwareVolumeScale(gain: .infinity, pipeBPS: 2, grid: l32) == 0)
        #expect(DACIntegerFill.softwareVolumeScale(gain: -0.5, pipeBPS: 2, grid: l32) == 0)
        #expect(DACIntegerFill.softwareVolumeScale(gain: 0, pipeBPS: 2, grid: l32) == 0)
    }

    @Test func softwareVolumeWordRoundsOnceClampsAndPlaces() {
        let l16 = DACDeviceGrid(bits: 16, placementShift: 0)
        let l16in32 = DACDeviceGrid(bits: 16, placementShift: 16)
        let l24in32 = DACDeviceGrid(bits: 24, placementShift: 8)
        let l24 = DACDeviceGrid(bits: 24, placementShift: 0)
        let l32 = DACDeviceGrid(bits: 32, placementShift: 0)

        #expect(DACIntegerFill.softwareVolumeWord(1_000, scale: 0.5, grid: l16, dither: 0) == 500)
        #expect(DACIntegerFill.softwareVolumeWord(-1_000, scale: 0.5, grid: l16, dither: 0) == -500)
        #expect(DACIntegerFill.softwareVolumeWord(1_001, scale: 0.5, grid: l16, dither: 0) == 501, "500.5 rounds away from zero")
        #expect(DACIntegerFill.softwareVolumeWord(1_001, scale: 0.5, grid: l16, dither: -0.6) == 500, "dither moves the rounding")
        #expect(DACIntegerFill.softwareVolumeWord(1_001, scale: 0.5, grid: l16, dither: .nan) == 501, "non-finite dither is no dither")
        #expect(DACIntegerFill.softwareVolumeWord(1_001, scale: 0.5, grid: l16, dither: .infinity) == 501)

        #expect(DACIntegerFill.softwareVolumeWord(32_767, scale: 1.5, grid: l16, dither: 0) == 32_767, "clamps to the grid")
        #expect(DACIntegerFill.softwareVolumeWord(-32_768, scale: 1.5, grid: l16, dither: 0) == -32_768)
        #expect(DACIntegerFill.softwareVolumeWord(32_767, scale: 1.5 * 256, grid: l24in32, dither: 0) == 0x7F_FFFF << 8)
        #expect(DACIntegerFill.softwareVolumeWord(-32_768, scale: 1.5 * 256, grid: l24in32, dither: 0) == -0x80_0000 << 8)
        #expect(DACIntegerFill.softwareVolumeWord(0x7F_FFFF, scale: 2, grid: l24, dither: 0) == 0x7F_FFFF)
        #expect(DACIntegerFill.softwareVolumeWord(.max, scale: 2, grid: l32, dither: 0) == .max)
        #expect(DACIntegerFill.softwareVolumeWord(.min, scale: 2, grid: l32, dither: 0) == .min)
        #expect(DACIntegerFill.softwareVolumeWord(.max, scale: 1, grid: l32, dither: 0.9) == .max, "dither past full scale clamps")

        #expect(DACIntegerFill.softwareVolumeWord(0x4000, scale: 0.5, grid: l16in32, dither: 0) == 0x2000 << 16)
        #expect(DACIntegerFill.softwareVolumeWord(-0x8000, scale: 1, grid: l16in32, dither: 0) == Int32.min)
        #expect(DACIntegerFill.softwareVolumeWord(0x4000, scale: 0.5 * 256, grid: l24in32, dither: 0) == 0x20_0000 << 8)
        #expect(DACIntegerFill.softwareVolumeWord(0x4000, scale: 0.5 * 65_536, grid: l32, dither: 0) == 0x2000_0000)
        #expect(DACIntegerFill.softwareVolumeWord(0x4000, scale: 0, grid: l32, dither: 0) == 0)
    }
}
