@testable import Quantap
import XCTest

extension LockFreeRingBufferTests {
    func testDiscardNewestRacingReadNeverUnderflowsCopyOut() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(4_096))
        let shared = RingHandle(ring)
        defer { quantap_pcm_ring_storage_destroy(ring) }
        let stop = ManagedAtomicFlag()
        let attempts = ManagedCounter()
        let discards = ManagedCounter()
        let group = DispatchGroup()

        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            let block = [UInt8](repeating: 0xA5, count: 256)
            while !stop.isSet {
                let free = Int(quantap_pcm_ring_storage_free_space(ring))
                if free < 256 { _ = quantap_pcm_ring_storage_drop(ring, 256 - free) }
                let n = min(Int(quantap_pcm_ring_storage_free_space(ring)), 256)
                if n > 0 {
                    block.withUnsafeBufferPointer { _ = quantap_pcm_ring_storage_write(ring, $0.baseAddress!, n) }
                }
            }
            group.leave()
        }
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            var dest = [UInt8](repeating: 0, count: 8_192)
            let destCount = dest.count
            while !stop.isSet {
                _ = dest.withUnsafeMutableBufferPointer { buf in
                    Int(quantap_pcm_ring_storage_read(ring, buf.baseAddress!, destCount))
                }
                attempts.increment()
            }
            group.leave()
        }
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            while !stop.isSet {
                _ = quantap_pcm_ring_storage_discard_newest(ring, 64)
                discards.increment()
                if discards.value & 0x1FF == 0 { quantap_pcm_ring_storage_wipe(ring) }
            }
            group.leave()
        }

        Thread.sleep(forTimeInterval: 0.6)
        stop.set()
        XCTAssertEqual(group.wait(timeout: .now() + 5), .success)
        XCTAssertGreaterThan(attempts.value, 100)
        XCTAssertGreaterThan(discards.value, 100)
        XCTAssertLessThanOrEqual(Int(quantap_pcm_ring_storage_available(ring)), Int(quantap_pcm_ring_storage_capacity(ring)))
        var sink = [UInt8](repeating: 0, count: 8_192)
        let sinkCount = sink.count
        let final = sink.withUnsafeMutableBufferPointer { buf in
            Int(quantap_pcm_ring_storage_read(ring, buf.baseAddress!, sinkCount))
        }
        XCTAssertLessThanOrEqual(final, Int(quantap_pcm_ring_storage_capacity(ring)))
    }

    /// setCapacity shrink while a consumer asks for more than the new cap must
    /// not let copyOut wrap-read past the physical bound.
    func testSetCapacityShrinkDuringOversizedReadStaysInBounds() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(1_024))
        let shared = RingHandle(ring)
        defer { quantap_pcm_ring_storage_destroy(ring) }
        XCTAssertEqual(quantap_pcm_ring_storage_set_capacity(ring, 1_024), 1_024)
        let payload = [UInt8](repeating: 0x3C, count: 800)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, payload, 800), 800)
        let stop = ManagedAtomicFlag()
        let group = DispatchGroup()
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            var dest = [UInt8](repeating: 0, count: 4_096)
            let destCount = dest.count
            while !stop.isSet {
                _ = dest.withUnsafeMutableBufferPointer { buf in
                    Int(quantap_pcm_ring_storage_read(ring, buf.baseAddress!, destCount))
                }
            }
            group.leave()
        }
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            var toggle = false
            while !stop.isSet {
                _ = quantap_pcm_ring_storage_set_capacity(ring, toggle ? 1_024 : 64)
                toggle.toggle()
                let fill = [UInt8](repeating: 0x11, count: 32)
                _ = quantap_pcm_ring_storage_write(ring, fill, 32)
            }
            group.leave()
        }
        Thread.sleep(forTimeInterval: 0.5)
        stop.set()
        XCTAssertEqual(group.wait(timeout: .now() + 5), .success)
        XCTAssertLessThanOrEqual(Int(quantap_pcm_ring_storage_available(ring)), Int(quantap_pcm_ring_storage_capacity(ring)))
        XCTAssertLessThanOrEqual(Int(quantap_pcm_ring_storage_capacity(ring)), Int(quantap_pcm_ring_storage_physical_capacity(ring)))
    }

    /// A drop that lands mid-read must skip `consumed`. If nothing ever catches
    /// it up, a capacity shrink strands that lag past the new capacity: the
    /// producer sees no free space and the reader sees nothing — silence forever.
    func testCapacityShrinkDuringReadsNeverStrandsFreeSpace() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(4_096))
        let shared = RingHandle(ring)
        defer { quantap_pcm_ring_storage_destroy(ring) }
        let stop = ManagedAtomicFlag()
        let group = DispatchGroup()
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            var dest = [UInt8](repeating: 0, count: 256)
            let destCount = dest.count
            while !stop.isSet {
                _ = dest.withUnsafeMutableBufferPointer { buf in
                    Int(quantap_pcm_ring_storage_read(ring, buf.baseAddress!, destCount))
                }
            }
            group.leave()
        }
        let fill = [UInt8](repeating: 0x5A, count: 2_048)
        for i in 0..<20_000 {
            _ = quantap_pcm_ring_storage_write(ring, fill, fill.count)
            _ = quantap_pcm_ring_storage_set_capacity(ring, i.isMultiple(of: 2) ? 4_096 : 128)
        }
        stop.set()
        XCTAssertEqual(group.wait(timeout: .now() + 5), .success)
        XCTAssertEqual(quantap_pcm_ring_storage_set_capacity(ring, 4_096), 4_096)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_available(ring)), 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_free_space(ring)), 4_096, "consumed stranded behind claim")
        let payload = [UInt8](repeating: 0x7E, count: 4_096)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, payload, payload.count), 4_096, "ring wedged")
    }

    /// The deterministic half: an empty read is the consumer's chance to catch up.
    func testEmptyReadAndClearLeaveFullFreeSpace() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(64))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, [UInt8](repeating: 1, count: 48), 48), 48)
        XCTAssertEqual(quantap_pcm_ring_storage_drop(ring, 48), 48)
        var dest = [UInt8](repeating: 0, count: 8)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(ring, &dest, 8)), 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_free_space(ring)), 64)
        quantap_pcm_ring_storage_wipe(ring)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_free_space(ring)), 64)
        XCTAssertEqual(quantap_pcm_ring_storage_drop(ring, 8), 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_free_space(ring)), 64)
    }

    func testUnsetFormatIsTheFallbackSnapshot() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(16))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        let pub = quantap_pcm_ring_load_format(ring)
        XCTAssertEqual(pub.sampleRate, StreamFormat.cdRate, accuracy: 0.5)
        XCTAssertEqual(pub.bitDepth, 16)
        XCTAssertEqual(pub.channels, 2)
        XCTAssertEqual(pub.isFloat, 0)
        let empty = quantap_pcm_ring_load_format(nil)
        XCTAssertEqual(empty.sampleRate, StreamFormat.cdRate, accuracy: 0.5)
        XCTAssertEqual(empty.bitDepth, 16)
        XCTAssertEqual(empty.channels, 2)
        XCTAssertEqual(empty.isFloat, 0)
        quantap_pcm_ring_set_format(nil, pub)
        let afterNil = quantap_pcm_ring_load_format(nil)
        XCTAssertEqual(afterNil.bitDepth, 16)
    }

    func testFormatPublishRoundTripsEveryField() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(16))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        let want = QuantapPCMRingFormat(sampleRate: 192_000, bitDepth: 32, channels: 8, isFloat: 1)
        quantap_pcm_ring_set_format(ring, want)
        let got = quantap_pcm_ring_load_format(ring)
        XCTAssertEqual(got.sampleRate, want.sampleRate, accuracy: 0.0)
        XCTAssertEqual(got.bitDepth, want.bitDepth)
        XCTAssertEqual(got.channels, want.channels)
        XCTAssertEqual(got.isFloat, want.isFloat)
    }

    /// Writer publishes two formats that differ in every field. A torn seqlock
    /// copy would mix rate from one with depth/channels/float from the other.
    func testFormatSeqlockNeverTearsAReader() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(64))
        let shared = RingHandle(ring)
        defer { quantap_pcm_ring_storage_destroy(ring) }
        let a = QuantapPCMRingFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2, isFloat: 0)
        let b = QuantapPCMRingFormat(sampleRate: 192_000, bitDepth: 32, channels: 8, isFloat: 1)
        quantap_pcm_ring_set_format(ring, a)
        let stop = ManagedAtomicFlag()
        let torn = ManagedCounter()
        let ok = ManagedCounter()
        let group = DispatchGroup()

        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            var flip = false
            while !stop.isSet {
                quantap_pcm_ring_set_format(ring, flip ? b : a)
                flip.toggle()
            }
            group.leave()
        }
        for _ in 0..<3 {
            group.enter()
            DispatchQueue.global(qos: .userInitiated).async {
                let ring = shared.ring
                while !stop.isSet {
                    let got = quantap_pcm_ring_load_format(ring)
                    let isA = got.sampleRate == a.sampleRate
                        && got.bitDepth == a.bitDepth
                        && got.channels == a.channels
                        && got.isFloat == a.isFloat
                    let isB = got.sampleRate == b.sampleRate
                        && got.bitDepth == b.bitDepth
                        && got.channels == b.channels
                        && got.isFloat == b.isFloat
                    if isA || isB {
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
        XCTAssertGreaterThan(ok.value, 500)
        XCTAssertEqual(torn.value, 0)
    }
}
