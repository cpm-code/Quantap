import AudioToolbox
import Darwin
@testable import Quantap
import XCTest

extension AudioDeadlineTests {
    func testUSBPassthroughDoesNotScaleOnTapGapFade() throws {
        let rate = StreamFormat.cdRate
        guard let hunt = quantapTestOpenHuntEgress(rate) else {
            return XCTFail("hunt create")
        }
        defer { quantap_grid_hunt_destroy(hunt) }
        let format = StreamFormat(sampleRate: rate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 2, format: format)
        ring.setLiveSeconds(2, fillCeiling: 2)
        let pattern: [UInt8] = [0x34, 0x12, 0x78, 0x56]
        let preroll = Int(quantap_play_hold_samples(rate))
        var seed = [UInt8]()
        for _ in 0..<(preroll + 512) {
            seed.append(contentsOf: pattern)
        }
        seed.withUnsafeBytes { raw in
            ring.write(bytes: raw.baseAddress!, length: raw.count)
        }
        let deadline = try XCTUnwrap(quantap_dac_deadline_create())
        defer { quantap_dac_deadline_destroy(deadline) }
        quantap_dac_deadline_set_transport(deadline, ring.rawRingPointer(), rate, 2, 4, 0, 2, 16, 0, 1, 1, 0)
        quantap_dac_deadline_reset_preroll(deadline)
        quantap_dac_deadline_snap_gain(deadline, 1)
        var host = [UInt8](repeating: 0, count: 512 * 4)
        func render(_ frames: UInt32) {
            host.withUnsafeMutableBytes { raw in
                var io = AudioBufferList(
                    mNumberBuffers: 1,
                    mBuffers: AudioBuffer(
                        mNumberChannels: 2,
                        mDataByteSize: UInt32(frames) * 4,
                        mData: raw.baseAddress
                    )
                )
                _ = withUnsafeMutablePointer(to: &io) { ptr in
                    quantapLocalDACAURender(UnsafeMutableRawPointer(deadline), nil, nil, 0, frames, ptr)
                }
            }
        }
        var rendered = 0
        while rendered < preroll {
            render(512)
            rendered += 512
        }
        while ring.availableBytes > 0 {
            var drop = [UInt8](repeating: 0, count: 4_096)
            _ = drop.withUnsafeMutableBytes { raw in
                ring.read(into: raw.baseAddress!, maxLength: raw.count)
            }
        }
        for _ in 0..<6 {
            render(64)
        }
        var gain: Float = 1
        var fade: Float = 1
        var egressAccepting: Int32 = 0
        var silent: Int32 = 0
        quantap_dac_deadline_gain_snapshot(deadline, &gain, &fade, &egressAccepting, &silent, nil)
        XCTAssertLessThan(gain, 1, "software TAP-gap fade must scale PCM")

        quantap_dac_deadline_set_transport(deadline, ring.rawRingPointer(), rate, 2, 4, 0, 2, 16, 0, 1, 1, 1)
        render(64)
        quantap_dac_deadline_gain_snapshot(deadline, &gain, &fade, &egressAccepting, &silent, nil)
        XCTAssertEqual(gain, 1, accuracy: 0.0001, "USB passthrough cancels an in-progress gap fade")

        quantap_dac_deadline_snap_gain(deadline, 0.2)
        render(1)
        quantap_dac_deadline_gain_snapshot(deadline, &gain, &fade, &egressAccepting, &silent, nil)
        XCTAssertEqual(gain, 0.2, accuracy: 0.0001, "reclock snap stays under USB")

        quantap_dac_deadline_snap_gain(deadline, 1)
        render(1)
        seed.withUnsafeBytes { raw in
            ring.write(bytes: raw.baseAddress!, length: raw.count)
        }
        quantap_dac_deadline_reset_preroll(deadline)
        render(512)
        render(512)
        render(512)
        render(512)
        while ring.availableBytes > 0 {
            var drop = [UInt8](repeating: 0, count: 4_096)
            _ = drop.withUnsafeMutableBytes { raw in
                ring.read(into: raw.baseAddress!, maxLength: raw.count)
            }
        }
        for _ in 0..<6 {
            render(64)
        }
        quantap_dac_deadline_gain_snapshot(deadline, &gain, &fade, &egressAccepting, &silent, nil)
        XCTAssertEqual(gain, 1, accuracy: 0.0001, "USB TAP-gap starve must not scale")

        seed.withUnsafeBytes { raw in
            ring.write(bytes: raw.baseAddress!, length: raw.count)
        }
        quantap_dac_deadline_reset_preroll(deadline)
        render(512)
        render(512)
        render(512)
        render(512)
        seed.withUnsafeBytes { raw in
            ring.write(bytes: raw.baseAddress!, length: raw.count)
        }
        host = [UInt8](repeating: 0, count: 8)
        host.withUnsafeMutableBytes { raw in
            var io = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(
                    mNumberChannels: 2,
                    mDataByteSize: 8,
                    mData: raw.baseAddress
                )
            )
            _ = withUnsafeMutablePointer(to: &io) { ptr in
                quantapLocalDACAURender(UnsafeMutableRawPointer(deadline), nil, nil, 0, 2, ptr)
            }
        }
        XCTAssertEqual(Array(host.prefix(4)), pattern)
    }

    /// An explicit fade during a TAP gap sets the level to come back to. A
    /// fade to 0 must not be undone when TAP resumes; a later fade up is.
    func testExplicitFadeDuringATapGapIsTheLevelAfterResume() throws {
        let rate = StreamFormat.cdRate
        guard let hunt = quantapTestOpenHuntEgress(rate) else {
            return XCTFail("hunt create")
        }
        defer { quantap_grid_hunt_destroy(hunt) }
        let format = StreamFormat(sampleRate: rate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 2, format: format)
        ring.setLiveSeconds(2, fillCeiling: 2)
        // DAC unread lead is play hold (scrub+fade), not the five-IOProc floor.
        let preroll = Int(quantap_play_hold_samples(rate))
        var seed = [UInt8]()
        for _ in 0..<(preroll + 512) {
            seed.append(contentsOf: [0x34, 0x12, 0x78, 0x56])
        }
        func refill() {
            seed.withUnsafeBytes { raw in
                ring.write(bytes: raw.baseAddress!, length: raw.count)
            }
        }
        func drain() {
            while ring.availableBytes > 0 {
                var drop = [UInt8](repeating: 0, count: 4_096)
                _ = drop.withUnsafeMutableBytes { raw in
                    ring.read(into: raw.baseAddress!, maxLength: raw.count)
                }
            }
        }
        let deadline = try XCTUnwrap(quantap_dac_deadline_create())
        defer { quantap_dac_deadline_destroy(deadline) }
        quantap_dac_deadline_set_transport(deadline, ring.rawRingPointer(), rate, 2, 4, 0, 2, 16, 0, 1, 1, 0)
        quantap_dac_deadline_reset_preroll(deadline)
        quantap_dac_deadline_snap_gain(deadline, 1)
        var host = [UInt8](repeating: 0, count: 512 * 4)
        func render(_ frames: UInt32) {
            host.withUnsafeMutableBytes { raw in
                var io = AudioBufferList(
                    mNumberBuffers: 1,
                    mBuffers: AudioBuffer(mNumberChannels: 2, mDataByteSize: UInt32(frames) * 4, mData: raw.baseAddress)
                )
                _ = withUnsafeMutablePointer(to: &io) { ptr in
                    quantapLocalDACAURender(UnsafeMutableRawPointer(deadline), nil, nil, 0, frames, ptr)
                }
            }
        }
        func gain() -> Float {
            var gain: Float = 0
            var fade: Float = 0
            var egressAccepting: Int32 = 0
            var silent: Int32 = 0
            quantap_dac_deadline_gain_snapshot(deadline, &gain, &fade, &egressAccepting, &silent, nil)
            return gain
        }
        refill()
        var rendered = 0
        while rendered < preroll {
            render(512)
            rendered += 512
        }
        drain()
        for _ in 0..<6 {
            render(64)
        }
        XCTAssertLessThan(gain(), 1, "TAP gap fade is running")

        // Fade-out, leftover discard and fade-in span about 16.6k frames at 44.1 kHz.
        func playFed() {
            for _ in 0..<48 {
                if ring.availableBytes < seed.count * 2 { refill() }
                render(512)
            }
        }
        quantap_dac_deadline_fade(deadline, 0, 64)
        render(64)
        playFed()
        XCTAssertEqual(gain(), 0, accuracy: 0.0005, "fade to 0 mid-gap stays muted after TAP resumes")
        XCTAssertTrue(host.allSatisfy { $0 == 0 }, "muted output is digital silence")

        quantap_dac_deadline_fade(deadline, 0.5, 64)
        playFed()
        XCTAssertEqual(gain(), 0.5, accuracy: 0.0005, "a later fade up is the level TAP comes back to")
    }

    func testSilenceFoldTripsOnlyAfterAFullWindow() {
        var acc: Int32 = 0
        XCTAssertEqual(quantap_silence_fold(&acc, 1, 0, 8_192), 0)
        XCTAssertEqual(acc, 0)
        XCTAssertEqual(quantap_silence_fold(&acc, 1, 8_000, 8_192), 0)
        XCTAssertEqual(acc, 8_000)
        XCTAssertEqual(quantap_silence_fold(&acc, 1, 192, 8_192), 1)
        XCTAssertEqual(acc, 0)
        acc = 100
        XCTAssertEqual(quantap_silence_fold(&acc, 0, 100, 8_192), 0)
        XCTAssertEqual(acc, 0)
    }

    /// Gated copyProbe: with a ready slot waiting, a second buffer must not overwrite.
    func testCopyProbeSkipsWhileAReadySlotWaitsUnlessEager() throws {
        let frames = 32
        var first = [Float](repeating: 0.25, count: frames * 2)
        var second = [Float](repeating: -0.5, count: frames * 2)
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var plan = QuantapTapPathPlan.standard(ingestOn: 0, outBytesPerSample: 0, outChannels: 0, ioStartArmed: 0)
        quantap_tap_path_set_plan(path, &plan)

        func push(_ samples: inout [Float]) {
            AudioTestHelpers.tapPathOnFloatBuffer(path, &samples)
        }
        push(&first)
        push(&second)

        var scratch = [UInt8](repeating: 0xAB, count: first.count * MemoryLayout<Float>.size)
        var view = QuantapTapProbeView()
        let got = scratch.withUnsafeMutableBytes { raw in
            quantap_tap_path_take_probe(path, raw.baseAddress?.assumingMemoryBound(to: UInt8.self), Int32(raw.count), &view)
        }
        XCTAssertEqual(got, 1)
        let floats = scratch.withUnsafeBytes { raw in
            Array(raw.bindMemory(to: Float.self).prefix(4))
        }
        XCTAssertEqual(floats[0], 0.25, accuracy: 0, "gated path keeps the first ready slot")
        XCTAssertEqual(floats[1], 0.25, accuracy: 0)

        // Eager fills the second free slot while the first is still ready.
        plan.probeEager = 1
        quantap_tap_path_set_plan(path, &plan)
        push(&first)
        push(&second)
        var taken = 0
        var lastPeak: Float = 0
        for _ in 0..<2 {
            view = QuantapTapProbeView()
            let n = quantap_tap_path_take_probe(path, nil, 0, &view)
            if n == 0 { break }
            taken += 1
            lastPeak = max(lastPeak, view.verdict.peakL)
        }
        XCTAssertEqual(taken, 2, "probeEager must allow both slots to fill")
        XCTAssertGreaterThan(lastPeak, 0)
    }
}
