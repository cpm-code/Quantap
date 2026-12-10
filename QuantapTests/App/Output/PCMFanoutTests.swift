@testable import Quantap
import XCTest

final class PCMFanoutTests: XCTestCase {
    private func fanoutRings(rate: Double = StreamFormat.cdRate, depth: Int = 16, seconds: Double = 1) -> (PCMRingBuffer, PCMRingBuffer, StreamFormat) {
        let format = StreamFormat(sampleRate: rate, bitDepth: depth, channels: 2)
        let source = PCMRingBuffer(capacitySeconds: seconds, format: format)
        let http = PCMRingBuffer(capacitySeconds: seconds, format: format)
        for ring in [source, http] {
            ring.setMode(.live)
        }
        return (source, http, format)
    }

    func testFanoutCopiesPackedFramesToHTTPSink() {
        guard let hunt = quantapTestOpenHuntEgress(StreamFormat.cdRate) else {
            return XCTFail("hunt create")
        }
        defer { quantap_grid_hunt_destroy(hunt) }
        let (source, http, format) = fanoutRings()
        let fanout = PCMFanout(source: source, httpRing: http)
        fanout.reset(to: format)

        var packed = Data(count: format.bytesPerFrame * 256)
        for i in packed.indices {
            packed[i] = UInt8(i & 0xFF)
        }
        source.write(packed)
        fanout.start()

        let deadline = Date().addingTimeInterval(1)
        while Date() < deadline, http.availableBytes < packed.count {
            RunLoop.current.run(until: Date().addingTimeInterval(0.01))
        }
        fanout.stop()

        XCTAssertEqual(http.read(maxLength: packed.count), packed)
    }

    func testFanoutDropsSourceAndCopiesNothingWhileHuntEgressGated() {
        guard let hunt = quantap_grid_hunt_create() else {
            return XCTFail("hunt create")
        }
        defer { quantap_grid_hunt_destroy(hunt) }
        // Process-wide gate: clear sticky-close state from prior tests.
        quantap_grid_hunt_disarm(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "disarm sticky-closes")

        let (source, http, format) = fanoutRings(seconds: 2)
        let fanout = PCMFanout(source: source, httpRing: http)
        fanout.reset(to: format)
        fanout.start()

        quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), StreamFormat.cdRate, StreamFormat.cdRate, 0, 1, 1, 24)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "arm closes the gate")

        let gated = Data(repeating: 0xAA, count: format.bytesPerFrame * 4_096)
        source.write(gated)
        let dropDeadline = Date().addingTimeInterval(2)
        while Date() < dropDeadline, source.availableBytes > 0 {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        XCTAssertEqual(source.availableBytes, 0, "gated pack is dropped at the source")
        XCTAssertEqual(http.availableBytes, 0, "gated pack must not reach the HTTP ring")

        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1)
        source.write(gated)
        let stillDeadline = Date().addingTimeInterval(2)
        while Date() < stillDeadline, source.availableBytes > 0 {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        XCTAssertEqual(http.availableBytes, 0, "proven-but-unopened still copies nothing")

        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "open_egress opens the gate")
        let fresh = Data(repeating: 0xBB, count: format.bytesPerFrame * 256)
        source.write(fresh)
        let copyDeadline = Date().addingTimeInterval(2)
        while Date() < copyDeadline, http.availableBytes < fresh.count {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        fanout.stop()

        let httpOut = http.read(maxLength: http.availableBytes)
        XCTAssertEqual(httpOut.count, fresh.count, "only post-open PCM reaches HTTP")
        XCTAssertFalse(httpOut.contains(0xAA), "no gated byte leaks to HTTP after open")
        XCTAssertTrue(httpOut.allSatisfy { $0 == 0xBB })
        quantap_grid_hunt_disarm(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "disarm sticky-closes")
    }

    func testWipePlayPathWithBarrierClearsHTTPBeforeNewTrackPCM() {
        guard let hunt = quantapTestOpenHuntEgress(StreamFormat.cdRate) else {
            return XCTFail("hunt create")
        }
        defer { quantap_grid_hunt_destroy(hunt) }
        let (source, http, format) = fanoutRings(seconds: 2)
        let fanout = PCMFanout(source: source, httpRing: http)
        fanout.reset(to: format)
        fanout.start()

        let oldFrames = 4_096
        let old = Data(repeating: 0xAA, count: format.bytesPerFrame * oldFrames)
        source.write(old)

        let partialDeadline = Date().addingTimeInterval(2)
        while Date() < partialDeadline, http.availableBytes < format.bytesPerFrame * 512 {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        XCTAssertGreaterThan(http.availableBytes, 0, "fanout should copy old-track PCM before notify flush")

        fanout.wipePlayPathWithBarrier(packRing: source)
        XCTAssertEqual(http.availableBytes, 0, "barrier flush must empty httpRing")

        let newFrames = 256
        let new = Data(repeating: 0xBB, count: format.bytesPerFrame * newFrames)
        source.write(new)

        let copyDeadline = Date().addingTimeInterval(2)
        while Date() < copyDeadline, http.availableBytes < new.count {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        fanout.stop()

        let out = http.read(maxLength: http.availableBytes)
        XCTAssertGreaterThanOrEqual(out.count, new.count)
        XCTAssertFalse(out.prefix(new.count).contains(0xAA), "httpRing must not replay old-track tail after barrier flush")
        XCTAssertTrue(out.prefix(new.count).allSatisfy { $0 == 0xBB })
    }

    func testResetPlayPathWithBarrierClearsStalePCMAndPublishesFormat() {
        // A format hop under the barrier must not leave stale sink PCM and must publish the new rate so the feeder cannot copy under the old stride.
        guard let hunt = quantapTestOpenHuntEgress(StreamFormat.dvdRate) else {
            return XCTFail("hunt create")
        }
        defer { quantap_grid_hunt_destroy(hunt) }
        let old = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 24, channels: 2)
        let newFmt = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        let source = PCMRingBuffer(capacitySeconds: 2, format: old)
        let http = PCMRingBuffer(capacitySeconds: 2, format: old)
        [source, http].forEach { $0.setMode(.live) }
        let fanout = PCMFanout(source: source, httpRing: http)
        fanout.reset(to: old)
        fanout.start()

        let stale = Data(repeating: 0xBB, count: old.bytesPerFrame * 4_096)
        source.write(stale)
        let partialDeadline = Date().addingTimeInterval(2)
        while Date() < partialDeadline, http.availableBytes < old.bytesPerFrame * 512 {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        XCTAssertGreaterThan(http.availableBytes, 0, "fanout should copy pre-hop PCM")

        fanout.resetPlayPathWithBarrier(packRing: source, format: newFmt)
        XCTAssertEqual(http.availableBytes, 0, "reset barrier must empty httpRing")
        XCTAssertEqual(source.format.sampleRate, newFmt.sampleRate, accuracy: 0.1)
        XCTAssertEqual(http.format.sampleRate, newFmt.sampleRate, accuracy: 0.1)

        let fresh = Data(repeating: 0xCC, count: newFmt.bytesPerFrame * 256)
        source.write(fresh)
        let copyDeadline = Date().addingTimeInterval(2)
        while Date() < copyDeadline, http.availableBytes < fresh.count {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        fanout.stop()

        let out = http.read(maxLength: http.availableBytes)
        XCTAssertGreaterThanOrEqual(out.count, fresh.count)
        XCTAssertFalse(out.prefix(fresh.count).contains(0xBB), "httpRing must not replay pre-hop PCM after reset barrier")
        XCTAssertTrue(out.prefix(fresh.count).allSatisfy { $0 == 0xCC })
    }

    func testStepStormWipeBarrierDoesNotHangAndClearsStalePCM() {
        guard let hunt = quantapTestOpenHuntEgress(StreamFormat.cdRate) else {
            return XCTFail("hunt create")
        }
        defer { quantap_grid_hunt_destroy(hunt) }
        let (source, http, format) = fanoutRings(seconds: 2)
        let fanout = PCMFanout(source: source, httpRing: http)
        fanout.reset(to: format)
        fanout.start()

        let bpf = format.bytesPerFrame
        let chunk = Data(repeating: 0xAA, count: bpf * 512)
        let stop = ManagedAtomicFlag()
        let writer = Thread {
            while !stop.isSet {
                if source.availableBytes < bpf * 8_192 {
                    source.write(chunk)
                }
                Thread.sleep(forTimeInterval: 0.001)
            }
        }
        writer.name = "Quantap.Test.StepStormWriter"
        writer.start()

        let stormDeadline = Date().addingTimeInterval(3)
        while Date() < stormDeadline, http.availableBytes < bpf * 256 {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        XCTAssertGreaterThan(http.availableBytes, 0, "feeder must copy before Step-storm")

        let storms = 48
        let started = Date()
        for _ in 0..<storms {
            fanout.wipePlayPathWithBarrier(packRing: source)
        }
        let elapsed = Date().timeIntervalSince(started)
        XCTAssertLessThan(elapsed, 5.0, "Step-storm barrier must not hang (elapsed \(elapsed)s)")
        XCTAssertEqual(http.availableBytes, 0, "last barrier must leave httpRing empty")

        stop.set()
        while !writer.isFinished {
            Thread.sleep(forTimeInterval: 0.001)
        }

        fanout.wipePlayPathWithBarrier(packRing: source)
        let fresh = Data(repeating: 0xBB, count: bpf * 256)
        source.write(fresh)
        let copyDeadline = Date().addingTimeInterval(2)
        while Date() < copyDeadline, http.availableBytes < fresh.count {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        fanout.stop()

        let out = http.read(maxLength: max(http.availableBytes, fresh.count))
        XCTAssertGreaterThanOrEqual(out.count, fresh.count, "fanout must resume after Step-storm")
        XCTAssertFalse(out.prefix(fresh.count).contains(0xAA), "httpRing must not replay pre-storm PCM")
        XCTAssertTrue(out.prefix(fresh.count).allSatisfy { $0 == 0xBB })
    }
}
