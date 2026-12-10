import CoreAudio
@testable import Quantap
import XCTest

final class DACIntegerFillTests: XCTestCase {
    func testLayoutRejectsFloatAndMarksUSB24In32HighAligned() throws {
        var floatASBD = AudioStreamBasicDescription()
        floatASBD.mFormatID = kAudioFormatLinearPCM
        floatASBD.mFormatFlags = kAudioFormatFlagsNativeFloatPacked
        floatASBD.mSampleRate = StreamFormat.cdRate
        floatASBD.mChannelsPerFrame = 2
        floatASBD.mBitsPerChannel = 32
        floatASBD.mBytesPerFrame = 8
        floatASBD.mBytesPerPacket = 8
        floatASBD.mFramesPerPacket = 1
        XCTAssertNil(DACIntegerFill.layout(from: floatASBD))
        XCTAssertTrue(DACIntegerFill.clientCandidates(physical: floatASBD, rate: StreamFormat.cdRate).isEmpty)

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
        XCTAssertEqual(layout?.containerBytes, 4)
        XCTAssertEqual(layout?.bits, 24)
        XCTAssertEqual(layout?.alignedHigh, true)
        XCTAssertEqual(layout?.planar, false)
        XCTAssertEqual(layout?.clientLabel, "int24")
        XCTAssertEqual(try HopWidth.dacClient(.integer(XCTUnwrap(layout))).cardLabel, "int24")
        XCTAssertEqual(DACHALClientKind.float32.shortLabel, "float32")
        XCTAssertEqual(DACHALClientKind.float32Declined.shortLabel, "float32 · integer declined")
        XCTAssertEqual(try DACHALClientKind.integer(XCTUnwrap(layout)).shortLabel, "int24")
        XCTAssertEqual(DACIntegerFill.clientCandidates(physical: packed24, rate: 96_000).count, 2)
        packed24.mSampleRate = 192_000
        XCTAssertFalse(DACIntegerFill.physicalMatchesClientRate(packed24, clock: 176_400))
        packed24.mSampleRate = 1_000
        XCTAssertFalse(DACIntegerFill.physicalMatchesClientRate(packed24, clock: 176_400))
        packed24.mSampleRate = 176_400
        XCTAssertFalse(DACIntegerFill.physicalMatchesClientRate(packed24, clock: 1_000))
        XCTAssertTrue(DACIntegerFill.physicalMatchesClientRate(packed24, clock: 176_400))
        XCTAssertTrue(DACIntegerFill.physicalMatchesClientRate(packed24, clock: 176_400.4))

        var usb32Container = packed24
        usb32Container.mBitsPerChannel = 32
        let usb24in32 = DACIntegerFill.layout(from: usb32Container)
        XCTAssertEqual(usb24in32?.bits, 32)
        XCTAssertEqual(usb24in32?.containerBytes, 4)
        XCTAssertEqual(usb24in32?.alignedHigh, true)
        XCTAssertEqual(usb24in32?.clientLabel, "24-in-int32")
        XCTAssertEqual(try HopWidth.dacClient(.integer(XCTUnwrap(usb24in32))).cardLabel, "24-in-int32")
        XCTAssertEqual(HopWidth.physical(packed24).cardLabel, "int24")
        XCTAssertEqual(HopWidth.physical(packed24, softwareVolume: true), .int24)
        XCTAssertEqual(HopWidth.physical(usb32Container).cardLabel, "int32")
        var sixteenIn32 = try XCTUnwrap(usb24in32)
        sixteenIn32.payloadBits = 16
        XCTAssertEqual(sixteenIn32.clientLabel, "16-in-int32")
        XCTAssertEqual(HopWidth.dacClient(.integer(sixteenIn32)).cardLabel, "16-in-int32")
        XCTAssertEqual(HopWidth.physical(usb32Container, softwareVolume: true).cardLabel, "int32")
        XCTAssertEqual(HopWidth.physical(usb32Container, softwareVolume: true), .int32)
        var sixteenIn32Word = usb32Container
        sixteenIn32Word.mBitsPerChannel = 16
        XCTAssertEqual(HopWidth.physical(sixteenIn32Word, softwareVolume: true), .int16in32)
        XCTAssertEqual(HopWidth.physical(sixteenIn32Word), .int16in32)
        var native24 = packed24
        native24.mBytesPerFrame = 6
        native24.mBytesPerPacket = 6
        XCTAssertEqual(HopWidth.physical(native24, softwareVolume: true), .int24)
        XCTAssertEqual(HopWidth.physical(native24), .int24)
    }

    func testPacked16To24In32LeftJustifiesSixteenIntoHighWord() {
        let frames = 2
        let samples: [Int16] = [32_767, -32_768, 1, -1]
        let packed = packI16(samples)
        let layout = DACIntegerLayout.make(bits: 24)
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: layout)
            }
            for i in 0..<samples.count {
                let word = readI32LE(dest.advanced(by: i * 4))
                XCTAssertEqual(word, Int32(samples[i]) << 16, "16-in-24-in-32 \(i)")
            }
        }
    }

    func testInterleavedInt16MemcpyIsBitPerfect() {
        let frames = 4
        let samples: [Int16] = [0, 1, -1, 32_767, -32_768, 123, -400, 7]
        let packed = packI16(samples)
        let layout = DACIntegerLayout.make(container: 2, bits: 16, alignedHigh: false)
        withInterleavedABL(frames: frames, containerBytes: 2) { abl, dest in
            let peaks = packed.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 2, layout: layout)
            }
            let out = Array(UnsafeBufferPointer(start: dest, count: packed.count))
            XCTAssertEqual(out, packed)
            XCTAssertEqual(peaks.peakL, 1, accuracy: 0.0001)
            XCTAssertEqual(peaks.peakR, 1, accuracy: 0.0001)
        }
    }

    func testPacked24MemcpyIsBitPerfect() {
        let frames = 3
        let samples: [Int32] = [0x12_3456, -1, 0x7F_FFFF, -0x80_0000, 1, 0]
        let packed = packI24(samples)
        let layout = DACIntegerLayout.make(container: 3, bits: 24, alignedHigh: false)
        withInterleavedABL(frames: frames, containerBytes: 3) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 3, layout: layout)
            }
            let out = Array(UnsafeBufferPointer(start: dest, count: packed.count))
            XCTAssertEqual(out, packed)
        }
    }

    func testPacked24To24In32LeftJustifiesAndRecoversTapWord() {
        let frames = 4
        let samples: [Int32] = [
            0x12_3456, -0x12_3456,
            0x7F_FFFF, -0x80_0000,
            1, -1,
            0, 0x00_0100,
        ]
        let packed = packI24(samples)
        let layout = DACIntegerLayout.make(bits: 24)
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 3, layout: layout)
            }
            for i in 0..<samples.count {
                let got = DACIntegerFill.readClient(dest, index: i, layout: layout)
                XCTAssertEqual(got, samples[i], "sample \(i)")
                let word = readI32LE(dest.advanced(by: i * 4))
                XCTAssertEqual(word, samples[i] << 8, "left-justified \(i)")
            }
        }
    }

    func testPacked32MemcpyIsBitPerfectAndDoesNotShift() {
        let frames = 2
        let samples: [Int32] = [0x1234_5678, -0x0100_0001, 1, Int32.min]
        let packed = packI32(samples)
        let layout = DACIntegerLayout.make()
        XCTAssertEqual(layout.clientLabel, "int32")
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 4, layout: layout)
            }
            let out = Array(UnsafeBufferPointer(start: dest, count: packed.count))
            XCTAssertEqual(out, packed)
            for i in 0..<samples.count {
                XCTAssertEqual(DACIntegerFill.readClient(dest, index: i, layout: layout), samples[i])
                XCTAssertEqual(readI32LE(dest.advanced(by: i * 4)), samples[i], "must not << 8")
            }
        }
    }

    func testNonUnityInt32GainDoesNotWrapOrLeftJustify() {
        let frames = 1
        let samples: [Int32] = [1_000_000_000, -1_000_000_000]
        let packed = packI32(samples)
        let layout = DACIntegerLayout.make()
        // HP-TPDF at the int32 LSB plus one rounding: within ±1.5 LSB of the
        // exact product, never a wrap, never a << 8.
        let tenPercent: Float = 0.1
        let want = Double(samples[0]) * Double(tenPercent)
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 4, layout: layout, gain: tenPercent)
            }
            XCTAssertEqual(Double(DACIntegerFill.readClient(dest, index: 0, layout: layout)), want, accuracy: 1.5)
            XCTAssertEqual(Double(DACIntegerFill.readClient(dest, index: 1, layout: layout)), -want, accuracy: 1.5)
            XCTAssertEqual(Double(readI32LE(dest)), want, accuracy: 1.5)
            XCTAssertNotEqual(Int64(readI32LE(dest)), Int64(samples[0]) << 8)
            XCTAssertLessThan(abs(want), Double(abs(samples[0])))
        }
        let minus20dB = HALDeviceVolume.linearGain(decibels: -20)
        XCTAssertEqual(minus20dB, 0.1, accuracy: 0.0001)
        let want20 = Double(samples[0]) * Double(minus20dB)
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 4, layout: layout, gain: minus20dB)
            }
            XCTAssertEqual(Double(DACIntegerFill.readClient(dest, index: 0, layout: layout)), want20, accuracy: 1.5)
            XCTAssertEqual(Double(readI32LE(dest)), want20, accuracy: 1.5)
            XCTAssertNotEqual(Int64(readI32LE(dest)), Int64(want20.rounded()) << 8)
            XCTAssertLessThan(abs(readI32LE(dest)), abs(samples[0]))
        }
    }

    func testPlanar24In32LeftJustifiesTapWords() {
        let frames = 2
        let samples: [Int32] = [0x00_0100, -0x00_0200, 0x7F_FFFF, -1]
        let packed = packI24(samples)
        let layout = DACIntegerLayout.make(planar: true, bits: 24)
        withPlanarABL(frames: frames, containerBytes: 4) { abl, left, right in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 3, layout: layout)
            }
            XCTAssertEqual(DACIntegerFill.readClient(left, index: 0, layout: layout), samples[0])
            XCTAssertEqual(DACIntegerFill.readClient(right, index: 0, layout: layout), samples[1])
            XCTAssertEqual(DACIntegerFill.readClient(left, index: 1, layout: layout), samples[2])
            XCTAssertEqual(DACIntegerFill.readClient(right, index: 1, layout: layout), samples[3])
            XCTAssertEqual(readI32LE(left), samples[0] << 8)
            XCTAssertEqual(readI32LE(right), samples[1] << 8)
        }
    }

    func testNonUnityGainIsNotBitPerfect() {
        let frames = 1
        let samples: [Int32] = [1_000_000, -1_000_000]
        let packed = packI24(samples)
        let layout = DACIntegerLayout.make(bits: 24)
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 3, layout: layout, gain: 0.5)
            }
            XCTAssertEqual(Double(DACIntegerFill.readClient(dest, index: 0, layout: layout)), 500_000, accuracy: 1.5)
            XCTAssertEqual(Double(DACIntegerFill.readClient(dest, index: 1, layout: layout)), -500_000, accuracy: 1.5)
            XCTAssertNotEqual(DACIntegerFill.readClient(dest, index: 0, layout: layout), samples[0])
            XCTAssertEqual(readI32LE(dest) & 0xFF, 0, "24-in-int32 keeps the pad byte clear")
        }
    }

    func testDeviceGridOfEveryClientLayout() {
        func layout(_ container: Int, bits: Int, high: Bool, planar: Bool = false) -> DACIntegerLayout {
            DACIntegerLayout(planar: planar, containerBytes: container, bits: bits, alignedHigh: high, channels: 2)
        }
        XCTAssertTrue(DACDeviceGrid.of(layout(2, bits: 16, high: false)) == DACDeviceGrid(bits: 16, placementShift: 0))
        XCTAssertTrue(DACDeviceGrid.of(layout(3, bits: 24, high: false)) == DACDeviceGrid(bits: 24, placementShift: 0))
        XCTAssertTrue(DACDeviceGrid.of(layout(4, bits: 16, high: true)) == DACDeviceGrid(bits: 16, placementShift: 16))
        XCTAssertTrue(DACDeviceGrid.of(layout(4, bits: 24, high: true)) == DACDeviceGrid(bits: 24, placementShift: 8))
        XCTAssertTrue(DACDeviceGrid.of(layout(4, bits: 24, high: false)) == DACDeviceGrid(bits: 24, placementShift: 0))
        XCTAssertTrue(DACDeviceGrid.of(layout(4, bits: 32, high: true)) == DACDeviceGrid(bits: 32, placementShift: 0))
        XCTAssertTrue(DACDeviceGrid.of(layout(4, bits: 32, high: true, planar: true)) == DACDeviceGrid(bits: 32, placementShift: 0))
        XCTAssertEqual(DACDeviceGrid(bits: 16, placementShift: 0).maxValue, 32_767)
        XCTAssertEqual(DACDeviceGrid(bits: 16, placementShift: 0).minValue, -32_768)
        XCTAssertEqual(DACDeviceGrid(bits: 24, placementShift: 0).maxValue, 8_388_607)
        XCTAssertEqual(DACDeviceGrid(bits: 24, placementShift: 0).minValue, -8_388_608)
        XCTAssertEqual(DACDeviceGrid(bits: 32, placementShift: 0).maxValue, 2_147_483_647)
        XCTAssertEqual(DACDeviceGrid(bits: 32, placementShift: 0).minValue, -2_147_483_648)
    }

    // The C fill and the C volume word are the only rounding. The renderer calls that fill once per slice.

    // Unity peaks are the live fill. Known words, including `Int32.min`,
    // have constant peaks. Planar and interleaved both copy those bytes.
}
