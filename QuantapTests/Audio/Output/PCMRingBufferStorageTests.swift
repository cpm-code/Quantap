@testable import Quantap
import XCTest

final class PCMRingBufferStorageTests: XCTestCase {
    func testPhysicalBoundIsEightSecondsAtTheWidestPickerFormat() {
        let ring = PCMRingBuffer(capacitySeconds: 1, format: .fallback)
        let bound = PCMRingBuffer.holdBoundFormat
        XCTAssertEqual(bound.sampleRate, 384_000)
        XCTAssertEqual(bound.bitDepth, 32)
        XCTAssertEqual(bound.channels, 2)
        XCTAssertEqual(
            ring.physicalCapacityBytes,
            bound.bytesPerFrame * Int((PCMRingBuffer.holdSeconds * Double(bound.framesPerSecond)).rounded(.up))
        )
        XCTAssertEqual(ring.capacitySeconds, 1, accuracy: 0.001, "init seconds shape the logical window")
        XCTAssertLessThanOrEqual(ring.capacityBytes, ring.physicalCapacityBytes)
    }

    func testResetMovesTheLogicalWindowWithoutReallocating() {
        let ring = PCMRingBuffer(capacitySeconds: 1, format: .fallback)
        let physical = ring.physicalCapacityBytes
        ring.write(Data(repeating: 0x5A, count: 4_096))
        ring.reset(to: StreamFormat(sampleRate: 192_000, bitDepth: 32, channels: 2))
        XCTAssertEqual(ring.physicalCapacityBytes, physical)
        XCTAssertEqual(ring.capacitySeconds, PCMRingBuffer.holdSeconds, accuracy: 0.001)
        XCTAssertEqual(ring.availableBytes, 0, "reset drops the old-format PCM")
        XCTAssertEqual(ring.capacityBytes % ring.format.bytesPerFrame, 0)
        ring.reset(to: .fallback)
        XCTAssertEqual(ring.physicalCapacityBytes, physical)
        XCTAssertEqual(ring.capacitySeconds, PCMRingBuffer.holdSeconds, accuracy: 0.001)
    }

    func testFormatsWiderThanTheBoundGetAShorterHold() {
        let ring = PCMRingBuffer()
        let physical = ring.physicalCapacityBytes
        ring.reset(to: StreamFormat(sampleRate: 768_000, bitDepth: 32, channels: 2))
        XCTAssertEqual(ring.physicalCapacityBytes, physical)
        XCTAssertEqual(ring.capacityBytes, (physical / 8) * 8)
        XCTAssertEqual(ring.capacitySeconds, PCMRingBuffer.holdSeconds / 2, accuracy: 0.01)
        XCTAssertEqual(ring.capacityBytes % ring.format.bytesPerFrame, 0)
    }

    func testProducerWriteNeverLeavesAPartialFrame() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 0.01, format: fmt)
        ring.setMode(.hold)
        let bpf = fmt.bytesPerFrame
        for _ in 0..<40 {
            ring.write(Data(repeating: 0x11, count: bpf * 37 + 1))
        }
        XCTAssertEqual(ring.availableBytes % bpf, 0)
        XCTAssertLessThanOrEqual(ring.availableBytes, ring.capacityBytes)
        XCTAssertGreaterThan(ring.overflowDropCount, 0)
        let read = ring.read(maxLength: bpf * 7 + 2)
        XCTAssertEqual(read.count, bpf * 7, "reads stop on a frame boundary")
    }

    func testWrittenSecondsCountOnlyWhatWasStored() {
        let fmt = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 0.1, format: fmt)
        ring.setMode(.hold)
        ring.write(Data(repeating: 0x22, count: fmt.bytesPerFrame * 4_800))
        XCTAssertEqual(ring.writtenSecondsSinceReset, 0.1, accuracy: 0.002)
        ring.write(Data(repeating: 0x22, count: fmt.bytesPerFrame * 480))
        XCTAssertEqual(ring.writtenSecondsSinceReset, 0.11, accuracy: 0.002, "room-drop then write still counts the block")
        ring.wipe()
        XCTAssertEqual(ring.writtenSecondsSinceReset, 0, accuracy: 0.0001)
        XCTAssertEqual(ring.availableBytes, 0)
        ring.write(Data(repeating: 0x33, count: fmt.bytesPerFrame * 48))
        XCTAssertGreaterThan(ring.availableBytes, 0)
        ring.dropAvailable()
        XCTAssertEqual(ring.availableBytes, 0, "consumer drop must empty unread PCM")
        XCTAssertGreaterThan(ring.writtenSecondsSinceReset, 0, "dropAvailable must not reset producer counts")
    }

    func testRingOffsetSkipsModulusBeforeWrapAndMasksPowerOfTwo() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(24))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        XCTAssertEqual(quantap_pcm_ring_storage_set_capacity(ring, 24), 24)
        let payload = [UInt8](repeating: 0xAB, count: 20)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, payload, 20), 20)
        var dest = [UInt8](repeating: 0, count: 20)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(ring, &dest, 20)), 20)
        XCTAssertEqual(dest, payload)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, payload, 20), 20)
        dest = [UInt8](repeating: 0, count: 20)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(ring, &dest, 20)), 20)
        XCTAssertEqual(dest, payload)
        // Power-of-two logical capacity still round-trips across the seam.
        let pot = try XCTUnwrap(quantap_pcm_ring_storage_create(32))
        defer { quantap_pcm_ring_storage_destroy(pot) }
        XCTAssertEqual(quantap_pcm_ring_storage_set_capacity(pot, 16), 16)
        let block = [UInt8](repeating: 0x5A, count: 12)
        XCTAssertEqual(quantap_pcm_ring_storage_write(pot, block, 12), 12)
        var out = [UInt8](repeating: 0, count: 12)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(pot, &out, 12)), 12)
        XCTAssertEqual(out, block)
        XCTAssertEqual(quantap_pcm_ring_storage_write(pot, block, 12), 12)
        out = [UInt8](repeating: 0, count: 12)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(pot, &out, 12)), 12)
        XCTAssertEqual(out, block)
    }

    func testSwiftFormatIsTheCPPSeqlockSnapshot() {
        let first = StreamFormat.fallback
        let ring = PCMRingBuffer(capacitySeconds: 1, format: first)
        XCTAssertEqual(ring.format, first)
        XCTAssertEqual(ring.format.bitDepth, 16)
        XCTAssertEqual(ring.format.channels, 2)
        XCTAssertFalse(ring.format.isFloat)
        if let raw = ring.rawRingPointer() {
            let pub = quantap_pcm_ring_load_format(OpaquePointer(raw))
            XCTAssertEqual(pub.sampleRate, first.sampleRate, accuracy: 0.5)
            XCTAssertEqual(Int(pub.bitDepth), first.bitDepth)
            XCTAssertEqual(Int(pub.channels), first.channels)
            XCTAssertEqual(pub.isFloat, 0)
        } else {
            XCTFail("raw ring pointer")
        }
        let next = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        ring.reset(to: next)
        XCTAssertEqual(ring.format, next)
        XCTAssertEqual(ring.format.bytesPerFrame, 6)
        if let raw = ring.rawRingPointer() {
            let pub = quantap_pcm_ring_load_format(OpaquePointer(raw))
            XCTAssertEqual(pub.sampleRate, next.sampleRate, accuracy: 0.5)
            XCTAssertEqual(Int(pub.bitDepth), 24)
            XCTAssertEqual(pub.isFloat, 0)
        }
        let dsp = StreamFormat.dspFloat32(sampleRate: StreamFormat.dvdRate)
        ring.reset(to: dsp)
        XCTAssertEqual(ring.format, dsp)
        XCTAssertTrue(ring.format.isFloat)
        XCTAssertEqual(ring.format.bitDepth, 32)
    }

    /// Unfair lock is not recursive. If the callback still ran under the ring
    /// lock, `liveSeconds` would deadlock here.
    func testPackTransportCallbackRunsAfterTheRingUnlocks() {
        let ring = PCMRingBuffer(capacitySeconds: 1, format: .fallback)
        let ran = ManagedAtomicFlag()
        ring.onPackTransportChange = {
            _ = ring.liveSeconds
            _ = ring.format
            _ = ring.capacityBytes
            ran.set()
        }
        ring.reset(to: StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2))
        XCTAssertTrue(ran.isSet)
        XCTAssertEqual(ring.format.sampleRate, 96_000, accuracy: 0.5)

        let again = ManagedAtomicFlag()
        ring.onPackTransportChange = {
            _ = ring.liveSeconds
            again.set()
        }
        ring.setMode(.hold)
        XCTAssertTrue(again.isSet)
        ring.setMode(.live)

        let live = ManagedAtomicFlag()
        ring.onPackTransportChange = {
            _ = ring.liveSeconds
            live.set()
        }
        ring.setLiveSeconds(0.2)
        XCTAssertTrue(live.isSet)
        XCTAssertEqual(ring.liveSeconds, 0.2, accuracy: 0.0001)
    }

    func testConcurrentSwiftFormatReadersNeverSeeATornSnapshot() {
        let ring = PCMRingBuffer(capacitySeconds: 0.2, format: .fallback)
        let a = StreamFormat.fallback
        let b = StreamFormat.dspFloat32(sampleRate: 192_000)
        ring.reset(to: a)
        let stop = ManagedAtomicFlag()
        let torn = ManagedCounter()
        let ok = ManagedCounter()
        let group = DispatchGroup()

        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            var flip = false
            while !stop.isSet {
                ring.reset(to: flip ? b : a)
                flip.toggle()
            }
            group.leave()
        }
        for _ in 0..<3 {
            group.enter()
            DispatchQueue.global(qos: .userInitiated).async {
                while !stop.isSet {
                    let got = ring.format
                    if got == a || got == b {
                        ok.increment()
                    } else {
                        torn.increment()
                    }
                }
                group.leave()
            }
        }

        Thread.sleep(forTimeInterval: 0.4)
        stop.set()
        XCTAssertEqual(group.wait(timeout: .now() + 5), .success)
        XCTAssertGreaterThan(ok.value, 200)
        XCTAssertEqual(torn.value, 0)
    }

    /// One scanner. `read(into:)` bytes and `takeDisplayPeaks` match a direct
    /// `quantap_pcm_ring_read` on a twin ring loaded with the same packed bytes.
    func testReadIntoPeaksMatchTheLiveCScan() {
        var wide16 = [Int32](repeating: 0, count: 80)
        wide16[0] = 1
        wide16[1] = -1
        wide16[76] = 20_000
        wide16[77] = -1_000
        wide16[78] = 32_767
        wide16[79] = 1
        assertReadPeaksMatchCScan(
            format: StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
            payload: TapProbeFixtures.storePacked(wide16, bits: 16)
        )
        assertReadPeaksMatchCScan(
            format: StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 24, channels: 2),
            payload: TapProbeFixtures.storePacked(
                [0x12_3456, -2, 1, -8_388_607, 0, 255],
                bits: 24
            )
        )
        assertReadPeaksMatchCScan(
            format: StreamFormat(sampleRate: 96_000, bitDepth: 32, channels: 2),
            payload: TapProbeFixtures.storePacked(
                [Int32.max, Int32.min, 3, -5],
                bits: 32
            )
        )
        let floats: [Float] = [-0.75, 0.25, 0, 0, 0.5, -1, 0.125, -0.125]
        assertReadPeaksMatchCScan(
            format: .dspFloat32(sampleRate: StreamFormat.cdRate),
            payload: floats.withUnsafeBytes { Array($0) }
        )
    }

    /// The allocating `read(maxLength:)` entry is the same scan.
    func testAllocatingReadPeaksMatchTheLiveCScan() {
        let format = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let payload = TapProbeFixtures.storePacked([16_384, -8_192, 1, -1], bits: 16)
        let facade = PCMRingBuffer(capacitySeconds: 1, format: format)
        let direct = PCMRingBuffer(capacitySeconds: 1, format: format)
        facade.setMode(.hold)
        direct.setMode(.hold)
        payload.withUnsafeBytes { raw in
            facade.write(bytes: raw.baseAddress!, length: raw.count)
            direct.write(bytes: raw.baseAddress!, length: raw.count)
        }
        let data = facade.read(maxLength: payload.count + format.bytesPerFrame - 1)
        var directBytes = [UInt8](repeating: 0, count: payload.count)
        var peakL: Float = -1
        var peakR: Float = -1
        let snap = direct.format
        let nDirect = directBytes.withUnsafeMutableBytes { raw in
            quantap_pcm_ring_read(
                direct.rawRingPointer(),
                raw.baseAddress,
                Int32(raw.count),
                Int32(snap.bytesPerFrame),
                Int32(snap.channels),
                Int32(snap.bitDepth),
                snap.isFloat ? 1 : 0,
                &peakL,
                &peakR
            )
        }
        XCTAssertEqual(data.count, Int(nDirect))
        XCTAssertEqual([UInt8](data), Array(directBytes.prefix(data.count)))
        let shown = facade.takeDisplayPeaks()
        XCTAssertEqual(shown.peakL, peakL)
        XCTAssertEqual(shown.peakR, peakR)
        XCTAssertGreaterThan(peakL, 0)
    }

    private func assertReadPeaksMatchCScan(
        format: StreamFormat,
        payload: [UInt8],
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        XCTAssertGreaterThan(format.bytesPerFrame, 1, file: file, line: line)
        XCTAssertEqual(payload.count % format.bytesPerFrame, 0, file: file, line: line)
        let facade = PCMRingBuffer(capacitySeconds: 1, format: format)
        let direct = PCMRingBuffer(capacitySeconds: 1, format: format)
        facade.setMode(.hold)
        direct.setMode(.hold)
        payload.withUnsafeBytes { raw in
            guard let base = raw.baseAddress else {
                return XCTFail("payload", file: file, line: line)
            }
            facade.write(bytes: base, length: raw.count)
            direct.write(bytes: base, length: raw.count)
        }
        XCTAssertEqual(facade.availableBytes, payload.count, file: file, line: line)
        XCTAssertEqual(facade.format, direct.format, file: file, line: line)

        var scratch = [UInt8](repeating: 0xA5, count: format.bytesPerFrame)
        let short = scratch.withUnsafeMutableBytes { raw -> Int in
            guard let base = raw.baseAddress else { return -1 }
            return facade.read(into: base, maxLength: format.bytesPerFrame - 1)
        }
        XCTAssertEqual(short, 0, file: file, line: line)
        XCTAssertEqual(facade.availableBytes, payload.count, file: file, line: line)
        XCTAssertEqual(scratch, [UInt8](repeating: 0xA5, count: scratch.count), file: file, line: line)
        let untouched = facade.takeDisplayPeaks()
        XCTAssertEqual(untouched.peakL, 0, file: file, line: line)
        XCTAssertEqual(untouched.peakR, 0, file: file, line: line)

        var facadeBytes = [UInt8](repeating: 0, count: payload.count)
        var directBytes = [UInt8](repeating: 0, count: payload.count)
        let nFacade = facadeBytes.withUnsafeMutableBytes { raw -> Int in
            guard let base = raw.baseAddress else { return 0 }
            return facade.read(into: base, maxLength: raw.count)
        }
        var peakL: Float = -1
        var peakR: Float = -1
        let snap = direct.format
        let nDirect = directBytes.withUnsafeMutableBytes { raw -> Int32 in
            guard let base = raw.baseAddress else { return 0 }
            return quantap_pcm_ring_read(
                direct.rawRingPointer(),
                base,
                Int32(raw.count),
                Int32(snap.bytesPerFrame),
                Int32(snap.channels),
                Int32(snap.bitDepth),
                snap.isFloat ? 1 : 0,
                &peakL,
                &peakR
            )
        }
        XCTAssertEqual(nFacade, Int(nDirect), file: file, line: line)
        XCTAssertEqual(nFacade, payload.count, file: file, line: line)
        XCTAssertEqual(facadeBytes, directBytes, file: file, line: line)
        XCTAssertGreaterThan(peakL, 0, file: file, line: line)

        var drainedBuf = [UInt8](repeating: 0, count: format.bytesPerFrame)
        let drained = drainedBuf.withUnsafeMutableBytes { raw -> Int in
            guard let base = raw.baseAddress else { return -1 }
            return facade.read(into: base, maxLength: raw.count)
        }
        XCTAssertEqual(drained, 0, file: file, line: line)
        let first = facade.takeDisplayPeaks()
        let second = facade.takeDisplayPeaks()
        XCTAssertEqual(first.peakL, peakL, file: file, line: line)
        XCTAssertEqual(first.peakR, peakR, file: file, line: line)
        XCTAssertEqual(second.peakL, peakL, file: file, line: line)
        XCTAssertEqual(second.peakR, peakR, file: file, line: line)
    }
}
