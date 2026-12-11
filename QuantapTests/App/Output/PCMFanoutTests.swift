@testable import Quantap
import Testing

struct PCMFanoutTests {
    private func fanoutRings(rate: Double = StreamFormat.cdRate, depth: Int = 16, seconds: Double = 1) -> (PCMRingBuffer, PCMRingBuffer, StreamFormat) {
        let format = StreamFormat(sampleRate: rate, bitDepth: depth, channels: 2)
        let source = PCMRingBuffer(capacitySeconds: seconds, format: format)
        let http = PCMRingBuffer(capacitySeconds: seconds, format: format)
        for ring in [source, http] {
            ring.setMode(.live)
        }
        return (source, http, format)
    }

    @Test func fanoutCopiesPackedFramesToHTTPSink() {
        guard let hunt = quantapTestOpenHuntEgress(StreamFormat.cdRate) else {
            Issue.record("hunt create")
            return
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

        #expect(http.read(maxLength: packed.count) == packed)
    }

    @Test func fanoutDropsSourceAndCopiesNothingWhileHuntEgressGated() {
        guard let hunt = quantap_grid_hunt_create() else {
            Issue.record("hunt create")
            return
        }
        defer { quantap_grid_hunt_destroy(hunt) }
        // Process-wide gate: clear sticky-close state from prior tests.
        quantap_grid_hunt_disarm(hunt)
        #expect(quantap_audio_hunt_egress_gated() == 1, "disarm sticky-closes")

        let (source, http, format) = fanoutRings(seconds: 2)
        let fanout = PCMFanout(source: source, httpRing: http)
        fanout.reset(to: format)
        fanout.start()

        quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), StreamFormat.cdRate, StreamFormat.cdRate, 0, 1, 1, 24)
        #expect(quantap_audio_hunt_egress_gated() == 1, "arm closes the gate")

        let gated = Data(repeating: 0xAA, count: format.bytesPerFrame * 4_096)
        source.write(gated)
        let dropDeadline = Date().addingTimeInterval(2)
        while Date() < dropDeadline, source.availableBytes > 0 {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        #expect(source.availableBytes == 0, "gated pack is dropped at the source")
        #expect(http.availableBytes == 0, "gated pack must not reach the HTTP ring")

        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)
        #expect(quantap_audio_hunt_egress_gated() == 1)
        source.write(gated)
        let stillDeadline = Date().addingTimeInterval(2)
        while Date() < stillDeadline, source.availableBytes > 0 {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        #expect(http.availableBytes == 0, "proven-but-unopened still copies nothing")

        quantap_grid_hunt_open_egress(hunt)
        #expect(quantap_audio_hunt_egress_gated() == 0, "open_egress opens the gate")
        let fresh = Data(repeating: 0xBB, count: format.bytesPerFrame * 256)
        source.write(fresh)
        let copyDeadline = Date().addingTimeInterval(2)
        while Date() < copyDeadline, http.availableBytes < fresh.count {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        fanout.stop()

        let httpOut = http.read(maxLength: http.availableBytes)
        #expect(httpOut.count == fresh.count, "only post-open PCM reaches HTTP")
        #expect(!(httpOut.contains(0xAA)), "no gated byte leaks to HTTP after open")
        #expect(httpOut.allSatisfy { $0 == 0xBB })
        quantap_grid_hunt_disarm(hunt)
        #expect(quantap_audio_hunt_egress_gated() == 1, "disarm sticky-closes")
    }

    @Test func wipePlayPathWithBarrierClearsHTTPBeforeNewTrackPCM() {
        guard let hunt = quantapTestOpenHuntEgress(StreamFormat.cdRate) else {
            Issue.record("hunt create")
            return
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
        #expect(http.availableBytes > 0, "fanout should copy old-track PCM before notify flush")

        fanout.wipePlayPathWithBarrier(packRing: source)
        #expect(http.availableBytes == 0, "barrier flush must empty httpRing")

        let newFrames = 256
        let new = Data(repeating: 0xBB, count: format.bytesPerFrame * newFrames)
        source.write(new)

        let copyDeadline = Date().addingTimeInterval(2)
        while Date() < copyDeadline, http.availableBytes < new.count {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        fanout.stop()

        let out = http.read(maxLength: http.availableBytes)
        #expect(out.count >= new.count)
        #expect(!(out.prefix(new.count).contains(0xAA)), "httpRing must not replay old-track tail after barrier flush")
        #expect(out.prefix(new.count).allSatisfy { $0 == 0xBB })
    }

    @Test func resetPlayPathWithBarrierClearsStalePCMAndPublishesFormat() {
        // A format hop under the barrier must not leave stale sink PCM and must publish the new rate so the feeder cannot copy under the old stride.
        guard let hunt = quantapTestOpenHuntEgress(StreamFormat.dvdRate) else {
            Issue.record("hunt create")
            return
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
        #expect(http.availableBytes > 0, "fanout should copy pre-hop PCM")

        fanout.resetPlayPathWithBarrier(packRing: source, format: newFmt)
        #expect(http.availableBytes == 0, "reset barrier must empty httpRing")
        #expect(abs((source.format.sampleRate) - (newFmt.sampleRate)) <= 0.1)
        #expect(abs((http.format.sampleRate) - (newFmt.sampleRate)) <= 0.1)

        let fresh = Data(repeating: 0xCC, count: newFmt.bytesPerFrame * 256)
        source.write(fresh)
        let copyDeadline = Date().addingTimeInterval(2)
        while Date() < copyDeadline, http.availableBytes < fresh.count {
            RunLoop.current.run(until: Date().addingTimeInterval(0.005))
        }
        fanout.stop()

        let out = http.read(maxLength: http.availableBytes)
        #expect(out.count >= fresh.count)
        #expect(!(out.prefix(fresh.count).contains(0xBB)), "httpRing must not replay pre-hop PCM after reset barrier")
        #expect(out.prefix(fresh.count).allSatisfy { $0 == 0xCC })
    }

    @Test func stepStormWipeBarrierDoesNotHangAndClearsStalePCM() {
        guard let hunt = quantapTestOpenHuntEgress(StreamFormat.cdRate) else {
            Issue.record("hunt create")
            return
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
        #expect(http.availableBytes > 0, "feeder must copy before Step-storm")

        let storms = 48
        let started = Date()
        for _ in 0..<storms {
            fanout.wipePlayPathWithBarrier(packRing: source)
        }
        let elapsed = Date().timeIntervalSince(started)
        #expect(elapsed < 5.0, "Step-storm barrier must not hang (elapsed \(elapsed)s)")
        #expect(http.availableBytes == 0, "last barrier must leave httpRing empty")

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
        #expect(out.count >= fresh.count, "fanout must resume after Step-storm")
        #expect(!(out.prefix(fresh.count).contains(0xAA)), "httpRing must not replay pre-storm PCM")
        #expect(out.prefix(fresh.count).allSatisfy { $0 == 0xBB })
    }
}
