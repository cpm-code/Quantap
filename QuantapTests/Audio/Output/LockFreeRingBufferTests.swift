@testable import Quantap
import XCTest

/// Byte ring via the C API (`quantap_pcm_ring_*`): one producer, one consumer, drops from any thread, fixed physical storage. No HAL.
final class LockFreeRingBufferTests: XCTestCase {
    /// Every lead-holding reader (direct DAC, fanout, DSP input, DAC behind fanout/DSP) must be able to open its gate (avail > lead and avail - lead >= read) under any producer ceiling, at every rate and every AUHAL period.
    /// For example 44.1k DSP-off at avail=17640 lead=16384 want=4096 under the 0.40 s DAC fill ceiling.
    func testConsumerFloorOpensEveryLeadGateAtEveryRateAndHALPeriod() throws {
        let rates: [Double] = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000,
                               352_800, 384_000, 705_600, 768_000]
        let q = Int(quantapTapIOProcFrames)
        let bpf = 8
        struct Reader { let name: String; let lead: Int; let read: Int }
        for rate in rates {
            let hold = Int(quantap_play_hold_samples(rate))
            let halNow = Int(HALIOPeriod.bufferFrames(for: rate))
            let periods = Set([256, 512, 1_024, 2_048, 4_096, 8_192, halNow]).sorted()
            var readers: [Reader] = []
            for p in periods {
                // DSP off, direct: the DAC holds the whole pre-roll.
                readers.append(Reader(name: "direct p=\(p)", lead: Int(quantap_clock_domain_dac_frames(rate, Int32(p))), read: p))
                // Fanout / DSP on: the DAC lead is 0, upstream holds it.
                readers.append(Reader(name: "dac-behind p=\(p)", lead: 0, read: p))
            }
            readers.append(Reader(name: "fanout", lead: hold, read: FanoutPump.maxChunkFrames))
            for block in [2_048, 4_096, 8_192, 16_384] {
                readers.append(Reader(name: "dsp-in block=\(block)", lead: hold, read: block))
            }
            let ceilings = [0.05, PCMRingBuffer.minLiveSeconds + PCMRingBuffer.liveSlackSeconds,
                            PCMRingBuffer.dspLiveSeconds(tapRate: rate)]
            for r in readers {
                let floor = Int(quantap_ring_consumer_floor_frames(Int32(r.lead), Int32(r.read)))
                XCTAssertEqual(floor % q, 0, "\(rate) \(r.name): whole IOProcs")
                XCTAssertGreaterThanOrEqual(floor, r.lead + r.read + q, "\(rate) \(r.name)")
                for seconds in ceilings {
                    let ceilingBytes = Int((seconds * rate).rounded(.up)) * bpf
                    let physical = (max(ceilingBytes, floor * bpf) + 4 * q * bpf)
                    let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(physical))
                    defer { quantap_pcm_ring_storage_destroy(ring) }
                    quantap_pcm_ring_storage_set_producer_ceiling(ring, Int32(ceilingBytes))
                    quantap_pcm_ring_set_consumer_floor(ring, Int32(floor * bpf))
                    let chunk = [UInt8](repeating: 0x11, count: q * bpf)
                    for _ in 0..<(floor / q + 4) {
                        _ = quantap_pcm_ring_write(UnsafeMutableRawPointer(ring), chunk, Int32(chunk.count),
                                                   Int32(bpf), 2, 32, 0, nil, nil, nil)
                    }
                    let avail = Int(quantap_pcm_ring_storage_available(ring)) / bpf
                    XCTAssertTrue(avail > r.lead && avail - r.lead >= r.read,
                                  "\(rate) \(r.name) ceiling=\(seconds)s: avail=\(avail) lead=\(r.lead) want=\(r.read)")
                }
            }
        }
    }

    func testConsumerFloorRaisesButNeverCreatesACeiling() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(1 << 16))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        quantap_pcm_ring_set_consumer_floor(ring, 4_096)
        XCTAssertEqual(quantap_pcm_ring_storage_producer_ceiling(ring), 0, "no ceiling stays uncapped")
        quantap_pcm_ring_storage_set_producer_ceiling(ring, 1_024)
        XCTAssertEqual(quantap_pcm_ring_storage_producer_ceiling(ring), 4_096)
        quantap_pcm_ring_storage_set_producer_ceiling(ring, 8_192)
        XCTAssertEqual(quantap_pcm_ring_storage_producer_ceiling(ring), 8_192)
        quantap_pcm_ring_set_consumer_floor(ring, 0)
        quantap_pcm_ring_storage_set_producer_ceiling(ring, 1_024)
        XCTAssertEqual(quantap_pcm_ring_storage_producer_ceiling(ring), 1_024)
    }

    func testSetCapacityClampsToPhysicalAndDropsUnread() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(64))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        XCTAssertEqual(Int(quantap_pcm_ring_storage_physical_capacity(ring)), 64)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_capacity(ring)), 64)
        _ = quantap_pcm_ring_storage_write(ring, [UInt8](repeating: 3, count: 40), 40)
        XCTAssertEqual(quantap_pcm_ring_storage_set_capacity(ring, 1_024), 64, "logical never exceeds the physical bound")
        XCTAssertEqual(Int(quantap_pcm_ring_storage_available(ring)), 0, "capacity change drops everything unread")
        XCTAssertEqual(quantap_pcm_ring_storage_set_capacity(ring, 16), 16)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_capacity(ring)), 16)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_physical_capacity(ring)), 64)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, [UInt8](repeating: 3, count: 40), 40), 16)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_free_space(ring)), 0)
        XCTAssertEqual(quantap_pcm_ring_storage_set_capacity(ring, 0), 16, "zero is ignored and reports the capacity in effect")
        XCTAssertEqual(quantap_pcm_ring_storage_set_capacity(ring, -5), 16)
    }

    func testNonPositiveLengthsAreNoOps() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(16))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        var dest = [UInt8](repeating: 0, count: 4)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, [UInt8](repeating: 1, count: 4), 0), 0)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, [UInt8](repeating: 1, count: 4), -1), 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(ring, &dest, 0)), 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(ring, &dest, -1)), 0)
        XCTAssertEqual(quantap_pcm_ring_storage_drop(ring, 0), 0)
        XCTAssertEqual(quantap_pcm_ring_storage_drop(ring, -4), 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_available(ring)), 0)
    }

    func testZeroPhysicalCapacityNeverStores() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(0))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        var dest = [UInt8](repeating: 0, count: 4)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_physical_capacity(ring)), 0)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, [UInt8](repeating: 1, count: 4), 4), 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(ring, &dest, 4)), 0)
        XCTAssertEqual(quantap_pcm_ring_storage_drop(ring, 4), 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_free_space(ring)), 0)
        XCTAssertEqual(quantap_pcm_ring_storage_set_capacity(ring, 8), 0)
    }

    func testDropMoreThanAvailableIsBounded() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(32))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        _ = quantap_pcm_ring_storage_write(ring, [UInt8](repeating: 1, count: 10), 10)
        XCTAssertEqual(quantap_pcm_ring_storage_drop(ring, 100), 10)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_available(ring)), 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_free_space(ring)), 32)
        XCTAssertEqual(quantap_pcm_ring_storage_drop(ring, 1), 0)
    }

    /// Producer writes 4-byte frames whose bytes all equal one value while a
    /// third thread drops at random. A torn read shows as bytes disagreeing
    /// inside one frame; a drop that handed the consumer's region back to the
    /// producer would show exactly that.
    func testConcurrentDropNeverTearsAConsumerRead() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(1_024))
        let shared = RingHandle(ring)
        defer { quantap_pcm_ring_storage_destroy(ring) }
        let stop = ManagedAtomicFlag()
        let torn = ManagedCounter()
        let frames = ManagedCounter()
        let group = DispatchGroup()

        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            var value: UInt8 = 0
            var block = [UInt8](repeating: 0, count: 64)
            while !stop.isSet {
                for i in stride(from: 0, to: 64, by: 4) {
                    for k in 0..<4 {
                        block[i + k] = value
                    }
                    value &+= 1
                }
                let free = (Int(quantap_pcm_ring_storage_free_space(ring)) / 4) * 4
                if free < 64 { _ = quantap_pcm_ring_storage_drop(ring, 64 - free) }
                let writable = (Int(quantap_pcm_ring_storage_free_space(ring)) / 4) * 4
                let n = min(writable, 64)
                if n > 0 {
                    block.withUnsafeBufferPointer { _ = quantap_pcm_ring_storage_write(ring, $0.baseAddress!, n) }
                }
            }
            group.leave()
        }
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            var dest = [UInt8](repeating: 0, count: 128)
            while !stop.isSet {
                let want = (min(Int(quantap_pcm_ring_storage_available(ring)), 128) / 4) * 4
                if want == 0 { continue }
                let got = dest.withUnsafeMutableBufferPointer { Int(quantap_pcm_ring_storage_read(ring, $0.baseAddress!, want)) }
                var i = 0
                while i + 4 <= got {
                    let v = dest[i]
                    if dest[i + 1] != v || dest[i + 2] != v || dest[i + 3] != v { torn.increment() }
                    frames.increment()
                    i += 4
                }
            }
            group.leave()
        }
        group.enter()
        DispatchQueue.global(qos: .utility).async {
            let ring = shared.ring
            var seed: UInt32 = 7
            while !stop.isSet {
                seed = seed &* 1_103_515_245 &+ 12_345
                _ = quantap_pcm_ring_storage_drop(ring, Int((seed >> 8) % 64) * 4)
                if seed & 0xFFF == 0 { quantap_pcm_ring_storage_wipe(ring) }
                sched_yield()
            }
            group.leave()
        }

        Thread.sleep(forTimeInterval: 0.6)
        stop.set()
        XCTAssertEqual(group.wait(timeout: .now() + 5), .success)
        XCTAssertGreaterThan(frames.value, 500)
        XCTAssertEqual(torn.value, 0)
    }

    func testWriteReadRoundTrip() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(64))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        let payload = Array("quantap-ring".utf8)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, payload, payload.count), payload.count)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_available(ring)), payload.count)
        var dest = [UInt8](repeating: 0, count: payload.count)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(ring, &dest, dest.count)), payload.count)
        XCTAssertEqual(dest, payload)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_available(ring)), 0)
    }

    func testPartialReadAndDrop() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(32))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        let payload = [UInt8](0..<20)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, payload, payload.count), 20)
        var dest = [UInt8](repeating: 0, count: 8)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(ring, &dest, 8)), 8)
        XCTAssertEqual(Array(dest), Array(0..<8))
        XCTAssertEqual(quantap_pcm_ring_storage_drop(ring, 4), 4)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_available(ring)), 8)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(ring, &dest, 8)), 8)
        XCTAssertEqual(Array(dest), Array(12..<20))
    }

    func testOverflowStopsAtCapacity() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(16))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        let payload = [UInt8](repeating: 7, count: 40)
        let wrote = quantap_pcm_ring_storage_write(ring, payload, payload.count)
        XCTAssertLessThan(wrote, payload.count)
        XCTAssertGreaterThan(wrote, 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_available(ring)), wrote)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_free_space(ring)), 0)
    }

    func testWrapAround() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(16))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, [UInt8](repeating: 1, count: 10), 10), 10)
        XCTAssertEqual(quantap_pcm_ring_storage_drop(ring, 8), 8)
        XCTAssertEqual(quantap_pcm_ring_storage_write(ring, [UInt8](repeating: 2, count: 12), 12), 12)
        var dest = [UInt8](repeating: 0, count: 14)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_read(ring, &dest, 14)), 14)
        XCTAssertEqual(Array(dest.prefix(2)), [1, 1])
        XCTAssertEqual(Array(dest.dropFirst(2)), [UInt8](repeating: 2, count: 12))
    }

    func testClear() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(16))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        _ = quantap_pcm_ring_storage_write(ring, [UInt8](repeating: 9, count: 8), 8)
        quantap_pcm_ring_storage_wipe(ring)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_available(ring)), 0)
        XCTAssertEqual(Int(quantap_pcm_ring_storage_free_space(ring)), 16)
    }

    func testSPSCPingPong() throws {
        let ring = try XCTUnwrap(quantap_pcm_ring_storage_create(4_096))
        let shared = RingHandle(ring)
        defer { quantap_pcm_ring_storage_destroy(ring) }
        let rounds = 64
        let chunk = [UInt8](repeating: 0x5A, count: 64)
        let done = expectation(description: "spsc")
        done.expectedFulfillmentCount = 2
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            for _ in 0..<rounds {
                var offset = 0
                while offset < chunk.count {
                    let n = chunk.withUnsafeBufferPointer { buf in
                        quantap_pcm_ring_storage_write(ring, buf.baseAddress! + offset, chunk.count - offset)
                    }
                    if n > 0 { offset += n }
                }
            }
            done.fulfill()
        }
        DispatchQueue.global(qos: .userInitiated).async {
            let ring = shared.ring
            var dest = [UInt8](repeating: 0, count: chunk.count)
            let destCount = dest.count
            for _ in 0..<rounds {
                var got = 0
                while got < destCount {
                    let n = dest.withUnsafeMutableBufferPointer { buf in
                        Int(quantap_pcm_ring_storage_read(ring, buf.baseAddress! + got, destCount - got))
                    }
                    if n > 0 { got += n }
                }
                XCTAssertEqual(dest, chunk)
            }
            done.fulfill()
        }
        wait(for: [done], timeout: 2)
    }

    // discardNewest + read must not let claim pass write, or the next read underflows `available` and copyOut memcpys past storage.
}
