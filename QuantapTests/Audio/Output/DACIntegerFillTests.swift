import CoreAudio
@testable import Quantap
import Testing

struct DACIntegerFillTests {
    @Test func layoutRejectsFloatAndMarksUSB24In32HighAligned() throws {
        var floatASBD = AudioStreamBasicDescription()
        floatASBD.mFormatID = kAudioFormatLinearPCM
        floatASBD.mFormatFlags = kAudioFormatFlagsNativeFloatPacked
        floatASBD.mSampleRate = StreamFormat.cdRate
        floatASBD.mChannelsPerFrame = 2
        floatASBD.mBitsPerChannel = 32
        floatASBD.mBytesPerFrame = 8
        floatASBD.mBytesPerPacket = 8
        floatASBD.mFramesPerPacket = 1
        #expect(DACIntegerFill.layout(from: floatASBD) == nil)
        #expect(DACIntegerFill.clientCandidates(physical: floatASBD, rate: StreamFormat.cdRate).isEmpty)

        var packed24 = AudioStreamBasicDescription()
        packed24.mFormatID = kAudioFormatLinearPCM
        packed24.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked
        packed24.mSampleRate = StreamFormat.dvdRate
        packed24.mChannelsPerFrame = 2
        packed24.mBitsPerChannel = 24
        packed24.mBytesPerFrame = 8
        packed24.mBytesPerPacket = 8
        packed24.mFramesPerPacket = 1
        let layout = DACIntegerFill.layout(from: packed24)
        #expect(layout?.containerBytes == 4)
        #expect(layout?.bits == 24)
        #expect(layout?.alignedHigh == true)
        #expect(layout?.planar == false)
        #expect(layout?.clientLabel == "int24")
        #expect(try HopWidth.dacClient(.integer(#require(layout))).cardLabel == "int24")
        #expect(DACHALClientKind.float32.shortLabel == "float32")
        #expect(DACHALClientKind.float32Declined.shortLabel == "float32 · integer declined")
        #expect(try DACHALClientKind.integer(#require(layout)).shortLabel == "int24")
        #expect(DACIntegerFill.clientCandidates(physical: packed24, rate: 96_000).count == 2)
        packed24.mSampleRate = 192_000
        #expect(!(DACIntegerFill.physicalMatchesClientRate(packed24, clock: 176_400)))
        packed24.mSampleRate = 1_000
        #expect(!(DACIntegerFill.physicalMatchesClientRate(packed24, clock: 176_400)))
        packed24.mSampleRate = 176_400
        #expect(!(DACIntegerFill.physicalMatchesClientRate(packed24, clock: 1_000)))
        #expect(DACIntegerFill.physicalMatchesClientRate(packed24, clock: 176_400))
        #expect(DACIntegerFill.physicalMatchesClientRate(packed24, clock: 176_400.4))

        var usb32Container = packed24
        usb32Container.mBitsPerChannel = 32
        let usb24in32 = DACIntegerFill.layout(from: usb32Container)
        #expect(usb24in32?.bits == 32)
        #expect(usb24in32?.containerBytes == 4)
        #expect(usb24in32?.alignedHigh == true)
        #expect(usb24in32?.clientLabel == "24-in-int32")
        #expect(try HopWidth.dacClient(.integer(#require(usb24in32))).cardLabel == "24-in-int32")
        #expect(HopWidth.physical(packed24).cardLabel == "int24")
        #expect(HopWidth.physical(packed24, softwareVolume: true) == .int24)
        #expect(HopWidth.physical(usb32Container).cardLabel == "int32")
        var sixteenIn32 = try #require(usb24in32)
        sixteenIn32.payloadBits = 16
        #expect(sixteenIn32.clientLabel == "16-in-int32")
        #expect(HopWidth.dacClient(.integer(sixteenIn32)).cardLabel == "16-in-int32")
        #expect(HopWidth.physical(usb32Container, softwareVolume: true).cardLabel == "int32")
        #expect(HopWidth.physical(usb32Container, softwareVolume: true) == .int32)
        var sixteenIn32Word = usb32Container
        sixteenIn32Word.mBitsPerChannel = 16
        #expect(HopWidth.physical(sixteenIn32Word, softwareVolume: true) == .int16in32)
        #expect(HopWidth.physical(sixteenIn32Word) == .int16in32)
        var native24 = packed24
        native24.mBytesPerFrame = 6
        native24.mBytesPerPacket = 6
        #expect(HopWidth.physical(native24, softwareVolume: true) == .int24)
        #expect(HopWidth.physical(native24) == .int24)
    }

    @Test func packed16To24In32LeftJustifiesSixteenIntoHighWord() {
        let frames = 2
        let samples: [Int16] = [32_767, -32_768, 1, -1]
        let packed = AudioTestHelpers.packI16(samples)
        let layout = DACIntegerLayout.make(bits: 24)
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: layout)
            }
            for i in 0..<samples.count {
                let word = AudioTestHelpers.readI32LE(dest.advanced(by: i * 4))
                #expect(word == Int32(samples[i]) << 16, "16-in-24-in-32 \(i)")
            }
        }
    }

    @Test func interleavedInt16MemcpyIsBitPerfect() {
        let frames = 4
        let samples: [Int16] = [0, 1, -1, 32_767, -32_768, 123, -400, 7]
        let packed = AudioTestHelpers.packI16(samples)
        let layout = DACIntegerLayout.make(container: 2, bits: 16, alignedHigh: false)
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: 2) { abl, dest in
            let peaks = packed.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: layout)
            }
            let out = Array(UnsafeBufferPointer(start: dest, count: packed.count))
            #expect(out == packed)
            #expect(abs((peaks.peakL) - 1) <= 0.0001)
            #expect(abs((peaks.peakR) - 1) <= 0.0001)
        }
    }

    @Test func packed24MemcpyIsBitPerfect() {
        let frames = 3
        let samples: [Int32] = [0x12_3456, -1, 0x7F_FFFF, -0x80_0000, 1, 0]
        let packed = AudioTestHelpers.packI24(samples)
        let layout = DACIntegerLayout.make(container: 3, bits: 24, alignedHigh: false)
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: 3) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 3, layout: layout)
            }
            let out = Array(UnsafeBufferPointer(start: dest, count: packed.count))
            #expect(out == packed)
        }
    }

    @Test func packed24To24In32LeftJustifiesAndRecoversTapWord() {
        let frames = 4
        let samples: [Int32] = [
            0x12_3456, -0x12_3456,
            0x7F_FFFF, -0x80_0000,
            1, -1,
            0, 0x00_0100,
        ]
        let packed = AudioTestHelpers.packI24(samples)
        let layout = DACIntegerLayout.make(bits: 24)
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 3, layout: layout)
            }
            for i in 0..<samples.count {
                let got = DACIntegerFill.readClient(dest, index: i, layout: layout)
                #expect(got == samples[i], "sample \(i)")
                let word = AudioTestHelpers.readI32LE(dest.advanced(by: i * 4))
                #expect(word == samples[i] << 8, "left-justified \(i)")
            }
        }
    }

    @Test func packed32MemcpyIsBitPerfectAndDoesNotShift() {
        let frames = 2
        let samples: [Int32] = [0x1234_5678, -0x0100_0001, 1, Int32.min]
        let packed = AudioTestHelpers.packI32(samples)
        let layout = DACIntegerLayout.make()
        #expect(layout.clientLabel == "int32")
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 4, layout: layout)
            }
            let out = Array(UnsafeBufferPointer(start: dest, count: packed.count))
            #expect(out == packed)
            for i in 0..<samples.count {
                #expect(DACIntegerFill.readClient(dest, index: i, layout: layout) == samples[i])
                #expect(AudioTestHelpers.readI32LE(dest.advanced(by: i * 4)) == samples[i], "must not << 8")
            }
        }
    }

    @Test func nonUnityInt32GainDoesNotWrapOrLeftJustify() {
        let frames = 1
        let samples: [Int32] = [1_000_000_000, -1_000_000_000]
        let packed = AudioTestHelpers.packI32(samples)
        let layout = DACIntegerLayout.make()
        // HP-TPDF at the int32 LSB plus one rounding: within ±1.5 LSB of the
        // exact product, never a wrap, never a << 8.
        let tenPercent: Float = 0.1
        let want = Double(samples[0]) * Double(tenPercent)
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 4, layout: layout, gain: tenPercent)
            }
            #expect(abs(Double(DACIntegerFill.readClient(dest, index: 0, layout: layout)) - want) <= 1.5)
            #expect(abs(Double(DACIntegerFill.readClient(dest, index: 1, layout: layout)) - -want) <= 1.5)
            #expect(abs(Double(AudioTestHelpers.readI32LE(dest)) - want) <= 1.5)
            #expect(Int64(AudioTestHelpers.readI32LE(dest)) != Int64(samples[0]) << 8)
            #expect(abs(want) < Double(abs(samples[0])))
        }
        let minus20dB = HALDeviceVolume.linearGain(decibels: -20)
        #expect(abs(minus20dB - 0.1) <= 0.0001)
        let want20 = Double(samples[0]) * Double(minus20dB)
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 4, layout: layout, gain: minus20dB)
            }
            #expect(abs(Double(DACIntegerFill.readClient(dest, index: 0, layout: layout)) - want20) <= 1.5)
            #expect(abs(Double(AudioTestHelpers.readI32LE(dest)) - want20) <= 1.5)
            #expect(Int64(AudioTestHelpers.readI32LE(dest)) != Int64(want20.rounded()) << 8)
            #expect(abs(AudioTestHelpers.readI32LE(dest)) < abs(samples[0]))
        }
    }

    @Test func planar24In32LeftJustifiesTapWords() {
        let frames = 2
        let samples: [Int32] = [0x00_0100, -0x00_0200, 0x7F_FFFF, -1]
        let packed = AudioTestHelpers.packI24(samples)
        let layout = DACIntegerLayout.make(planar: true, bits: 24)
        AudioTestHelpers.withPlanarABL(frames: frames, containerBytes: 4) { abl, left, right in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 3, layout: layout)
            }
            #expect(DACIntegerFill.readClient(left, index: 0, layout: layout) == samples[0])
            #expect(DACIntegerFill.readClient(right, index: 0, layout: layout) == samples[1])
            #expect(DACIntegerFill.readClient(left, index: 1, layout: layout) == samples[2])
            #expect(DACIntegerFill.readClient(right, index: 1, layout: layout) == samples[3])
            #expect(AudioTestHelpers.readI32LE(left) == samples[0] << 8)
            #expect(AudioTestHelpers.readI32LE(right) == samples[1] << 8)
        }
    }

    @Test func nonUnityGainIsNotBitPerfect() {
        let frames = 1
        let samples: [Int32] = [1_000_000, -1_000_000]
        let packed = AudioTestHelpers.packI24(samples)
        let layout = DACIntegerLayout.make(bits: 24)
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 3, layout: layout, gain: 0.5)
            }
            #expect(abs(Double(DACIntegerFill.readClient(dest, index: 0, layout: layout)) - 500_000) <= 1.5)
            #expect(abs(Double(DACIntegerFill.readClient(dest, index: 1, layout: layout)) - -500_000) <= 1.5)
            #expect(DACIntegerFill.readClient(dest, index: 0, layout: layout) != samples[0])
            #expect(AudioTestHelpers.readI32LE(dest) & 0xFF == 0, "24-in-int32 keeps the pad byte clear")
        }
    }

    @Test func deviceGridOfEveryClientLayout() {
        func layout(_ container: Int, bits: Int, high: Bool, planar: Bool = false) -> DACIntegerLayout {
            DACIntegerLayout(planar: planar, containerBytes: container, bits: bits, alignedHigh: high, channels: 2)
        }
        #expect(DACDeviceGrid.of(layout(2, bits: 16, high: false)) == DACDeviceGrid(bits: 16, placementShift: 0))
        #expect(DACDeviceGrid.of(layout(3, bits: 24, high: false)) == DACDeviceGrid(bits: 24, placementShift: 0))
        #expect(DACDeviceGrid.of(layout(4, bits: 16, high: true)) == DACDeviceGrid(bits: 16, placementShift: 16))
        #expect(DACDeviceGrid.of(layout(4, bits: 24, high: true)) == DACDeviceGrid(bits: 24, placementShift: 8))
        #expect(DACDeviceGrid.of(layout(4, bits: 24, high: false)) == DACDeviceGrid(bits: 24, placementShift: 0))
        #expect(DACDeviceGrid.of(layout(4, bits: 32, high: true)) == DACDeviceGrid(bits: 32, placementShift: 0))
        #expect(DACDeviceGrid.of(layout(4, bits: 32, high: true, planar: true)) == DACDeviceGrid(bits: 32, placementShift: 0))
        #expect(DACDeviceGrid(bits: 16, placementShift: 0).maxValue == 32_767)
        #expect(DACDeviceGrid(bits: 16, placementShift: 0).minValue == -32_768)
        #expect(DACDeviceGrid(bits: 24, placementShift: 0).maxValue == 8_388_607)
        #expect(DACDeviceGrid(bits: 24, placementShift: 0).minValue == -8_388_608)
        #expect(DACDeviceGrid(bits: 32, placementShift: 0).maxValue == 2_147_483_647)
        #expect(DACDeviceGrid(bits: 32, placementShift: 0).minValue == -2_147_483_648)
    }

    // The C fill and the C volume word are the only rounding. The renderer calls that fill once per slice.

    // Unity peaks are the live fill. Known words, including `Int32.min`,
    // have constant peaks. Planar and interleaved both copy those bytes.
}
