import AudioToolbox
import Darwin
@testable import Quantap
import XCTest

extension AudioDeadlineTests {
    func testLockedPreRollFollowsRealTapIOProcs() throws {
        let frames = 2_048
        let rate = 192_000.0
        let window = Int(quantapGridHuntCadenceWindowSamples)
        let procs = Int(quantap_hunt_preroll_samples(rate)) / frames
        XCTAssertEqual(procs, 17)
        XCTAssertEqual(window / frames, 8)
        let fx = try TapPathTestHarness(frames: frames, rate: rate)
        quantap_grid_hunt_set_proven_rate(fx.hunt, rate)
        quantap_tap_path_set_grid_hunt(fx.path, fx.hunt, &fx.cadenceSeq, nil, nil)
        quantap_tap_path_set_hunt_tap_native_hz(fx.path, rate)
        quantap_tap_path_set_hunt_sensors(fx.path, 0, 0, 0, 0, 1, 0, 0)

        let good = Float(Double(0x12_3456) / Double(AudioFormatAnalyzer.scale24))
        let push = fx.push
        let pending = fx.pending
        let path = fx.path
        let hunt = fx.hunt
        let ring = fx.ring

        fx.waitUntilTheVoteIsOpen("lock", good: good)
        push { _ in good }
        XCTAssertEqual(pending().apply, 0, "clean audio does not step")

        push { _ in 0.001 }
        XCTAssertEqual(quantap_tap_path_ioproc_first_off(path), 0)
        XCTAssertEqual(quantap_tap_path_sliding_is_off(path), 1)
        XCTAssertEqual(quantap_tap_path_ioproc_saw_off_unit_dyadic(path), 1)
        XCTAssertTrue(CaptureChrome.showsScrubWitness(sawOffUnitDyadic: quantap_tap_path_ioproc_saw_off_unit_dyadic(path) != 0))
        XCTAssertEqual(CaptureChrome.qLabel(off: true), "off-grid", "one off IOProc paints off-grid data on the Source hop")
        XCTAssertEqual(quantap_grid_hunt_pre_roll_open(hunt), 1)
        XCTAssertEqual(pending().apply, 0, "one bad IOProc stays inside the Source window")

        push { _ in good }
        XCTAssertEqual(quantap_tap_path_sliding_is_on(path), 1)
        XCTAssertEqual(quantap_tap_path_ioproc_first_off(path), -1)
        XCTAssertEqual(quantap_grid_hunt_pre_roll_open(hunt), 0)
        XCTAssertEqual(pending().apply, 0, "a clean IOProc recovers")

        let kept = ring.availableBytes
        let marker = 64
        let need = Int(quantap_grid_hunt_allowance_scrub_units(rate))
        XCTAssertGreaterThanOrEqual(need, 2, "locked same-rate Off needs a multi-IOProc allowance")
        push { i in i < marker ? good : 0.001 }
        XCTAssertEqual(quantap_tap_path_ioproc_first_off(path), Int32(marker))
        XCTAssertEqual(pending().apply, 0)
        for n in 1..<(need - 1) {
            push { _ in 0.001 }
            XCTAssertEqual(pending().apply, 0, "bad IOProc \(n + 1) is still inside the scrub allowance")
        }
        push { _ in 0.001 }
        let stepped = pending()
        XCTAssertEqual(stepped.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(stepped.apply, 1)
        XCTAssertEqual(Int(stepped.cutFrames), need * frames)
        ring.discardNewest(frames: Int(stepped.cutFrames))
        XCTAssertEqual(ring.availableBytes, kept, "allowance cut is the credited Off callbacks")

        quantap_grid_hunt_arm(
            hunt,
            Int32(quantapGridHuntStateHunting),
            rate,
            rate,
            0,
            clock_gettime_nsec_np(CLOCK_UPTIME_RAW),
            fx.cadenceSeq,
            24
        )
        XCTAssertEqual(quantap_grid_hunt_pre_roll_open(hunt), 0, "leave-lock does not stick srcBlock")
        XCTAssertEqual(quantap_tap_path_sliding_confirm_windows(path), 0, "the Off run zeroed the grid's clean-window count")
        let cleanNeed = max(1, Int(quantap_grid_ioproc_count(rate, Int32(quantapIOProcDialClean))))
        var cleanSinceArm = 0
        var played = QuantapGridHuntDecision()
        var playedAt = -1
        while quantap_grid_hunt_cadence_ready(hunt) == 0, playedAt < 0 {
            push { _ in good }
            cleanSinceArm += 1
            let decision = pending()
            if decision.apply != 0 {
                XCTAssertEqual(
                    decision.action,
                    Int32(quantapGridHuntActionPlay),
                    "after step settle callback \(cleanSinceArm) must not Step"
                )
                played = decision
                playedAt = cleanSinceArm
                break
            }
            XCTAssertLessThan(cleanSinceArm, 40, "after step cadence did not settle")
        }
        if playedAt < 0 {
            for _ in 0..<(procs * 4) {
                push { _ in good }
                cleanSinceArm += 1
                let decision = pending()
                if decision.apply != 0 {
                    played = decision
                    playedAt = cleanSinceArm
                    break
                }
            }
        }
        XCTAssertEqual(played.action, Int32(quantapGridHuntActionPlay), "clean windows on the grid Play")
        XCTAssertEqual(played.apply, 1)
        XCTAssertEqual(played.bits, 24, "bits come from the grid fold")
        XCTAssertGreaterThanOrEqual(playedAt, 1, "Play follows Cadence")
        XCTAssertLessThan(playedAt, procs, "SRC pre-roll is not the Play bar (clean dial \(cleanNeed))")
        let confirmed = Int(quantap_tap_path_sliding_confirm_windows(path))
        if confirmed > 0 {
            XCTAssertEqual(quantap_tap_path_sliding_confirm_bits(path), 24)
        }
        XCTAssertEqual(quantap_grid_hunt_pre_roll_open(hunt), 0)
    }

    /// Advance mid-window with clean IOProcs first so a cadence close lands during the Off run.
    func testCadenceCloseStillBumpsSeqWhenAnOffListenAlreadyVotedOnThatCallback() throws {
        let frames = 2_048
        let rate = 192_000.0
        let window = Int(quantapGridHuntCadenceWindowSamples)
        let hops = Int(quantapGridHuntCadenceHopsPerWindow)
        XCTAssertEqual(window / frames, hops)
        XCTAssertGreaterThan(hops, 4, "mid-window Off must leave room before Source commit")
        let fx = try TapPathTestHarness(frames: frames, rate: rate)
        quantap_grid_hunt_set_proven_rate(fx.hunt, rate)
        quantap_tap_path_set_grid_hunt(fx.path, fx.hunt, &fx.cadenceSeq, nil, nil)
        quantap_tap_path_set_hunt_tap_native_hz(fx.path, rate)
        quantap_tap_path_set_hunt_sensors(fx.path, 0, 0, 0, 0, 1, 0, 0)

        let good = Float(Double(0x12_3456) / Double(AudioFormatAnalyzer.scale24))
        let push = fx.push
        let path = fx.path
        let hunt = fx.hunt
        fx.waitUntilTheVoteIsOpen("pre-close", good: good)
        let seqAtVoteOpen = fx.cadenceSeq
        XCTAssertGreaterThan(seqAtVoteOpen, 0, "settle closed at least one window")

        let mid = hops / 2
        for _ in 1...mid {
            push { _ in good }
            XCTAssertEqual(quantap_grid_hunt_take_apply(hunt).apply, 0, "mid-window clean must not apply")
        }
        let offCount = hops - mid
        XCTAssertLessThan(offCount * frames, window, "Off run stays inside the Source window")
        for n in 1...offCount {
            push { _ in 0.001 }
            XCTAssertEqual(quantap_tap_path_sliding_is_off(path), 1, "Off callback \(n)")
            XCTAssertEqual(quantap_grid_hunt_pre_roll_open(hunt), 1, "Off run \(n) is inside the Source window")
            XCTAssertEqual(quantap_grid_hunt_take_apply(hunt).apply, 0, "Off callback \(n) must not Step")
        }
        XCTAssertGreaterThan(fx.cadenceSeq, seqAtVoteOpen, "a cadence window closed during the Off run must still bump the seq")
        let last = quantap_grid_hunt_last_decision(hunt)
        XCTAssertGreaterThanOrEqual(last.cadenceHz, rate * 0.98, "the Off listens read the window the close just published")

        push { _ in good }
        XCTAssertEqual(quantap_tap_path_sliding_is_on(path), 1)
        XCTAssertEqual(quantap_grid_hunt_pre_roll_open(hunt), 0, "a clean IOProc recovers")
        XCTAssertEqual(quantap_grid_hunt_take_apply(hunt).apply, 0)
    }
}

extension AudioDeadlineTests {
    func testLoopbackRenderRefusesAMissingUnitOrOversizeSlice() throws {
        let pull = try XCTUnwrap(quantap_loopback_pull_create())
        defer { quantap_loopback_pull_destroy(pull) }
        var pcm = [UInt8](repeating: 0, count: 16)
        pcm.withUnsafeMutableBytes { raw in
            var io = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(
                    mNumberChannels: 2,
                    mDataByteSize: UInt32(raw.count),
                    mData: raw.baseAddress
                )
            )
            withUnsafeMutablePointer(to: &io) { ptr in
                quantap_loopback_pull_bind(pull, nil, ptr, 1, 2, 1, 8, Int32(raw.count), nil)
                XCTAssertEqual(
                    quantapLoopbackAURender(UnsafeMutableRawPointer(pull), nil, nil, 0, 64, nil),
                    kAudio_ParamError,
                    "unit is required before the size check"
                )
                let unit = AudioUnit.allocate(capacity: 1)
                defer { unit.deallocate() }
                quantap_loopback_pull_bind(pull, unit, ptr, 1, 2, 0, 8, Int32(raw.count), nil)
                XCTAssertEqual(
                    quantapLoopbackAURender(UnsafeMutableRawPointer(pull), nil, nil, 0, 8, nil),
                    kAudio_ParamError,
                    "planar channel count must not exceed the bound buffer count"
                )
                quantap_loopback_pull_bind(pull, unit, ptr, 1, 2, 1, 8, Int32(raw.count), nil)
                XCTAssertEqual(
                    quantapLoopbackAURender(UnsafeMutableRawPointer(pull), nil, nil, 0, 64, nil),
                    kAudio_ParamError,
                    "a slice larger than the preallocated ABL must be refused"
                )
                quantap_loopback_pull_bind(pull, unit, ptr, 0, 2, 1, 8, 0, nil)
                XCTAssertEqual(
                    quantapLoopbackAURender(UnsafeMutableRawPointer(pull), nil, nil, 0, 8, nil),
                    kAudio_ParamError,
                    "zero bufferCount leaves no capacity"
                )
            }
        }
    }

    func testHandoffPacksInCaptureOrderWhenASlotFreesMidPack() throws {
        let sink = TapGateSink()
        sink.gated = [0, 1]
        let handoff = try makeGateHandoff(sink)
        defer { quantap_tap_handoff_destroy(handoff) }
        pushTapBuffer(handoff, first: 0)
        XCTAssertTrue(sink.waitEntered(), "pack thread never entered #0")
        pushTapBuffer(handoff, first: 1)
        sink.resumeOne()
        XCTAssertTrue(sink.waitEntered(), "pack thread never entered #1")
        pushTapBuffer(handoff, first: 2)
        pushTapBuffer(handoff, first: 3)
        sink.resumeOne()
        XCTAssertTrue(sink.waitSeen(4))
        quantap_tap_handoff_drain(handoff)
        XCTAssertEqual(sink.seen, [0, 1, 2, 3], "TAP blocks must pack in capture order")
    }

    func testEarlyProbeReleaseDoesNotHandThePackingSlotBackToTheIOProc() throws {
        let sink = TapGateSink()
        sink.gated = [0]
        sink.borrowOn = 0
        let handoff = try makeGateHandoff(sink)
        defer { quantap_tap_handoff_destroy(handoff) }
        pushTapBuffer(handoff, first: 0)
        XCTAssertTrue(sink.waitEntered(), "pack thread never entered #0")
        XCTAssertGreaterThanOrEqual(sink.borrowedSlot, 0)
        quantap_tap_handoff_release_borrow(handoff, sink.borrowedSlot)
        pushTapBuffer(handoff, first: 1)
        sink.resumeOne()
        XCTAssertTrue(sink.waitSeen(2), "the buffer that raced the early release was lost")
        XCTAssertTrue(sink.intactAfterRelease, "IOProc overwrote PCM the pack thread was still reading")
        XCTAssertEqual(sink.seen.count, 2, "an extra buffer was packed")
        quantap_tap_handoff_drain(handoff)
        XCTAssertEqual(sink.seen, [0, 1])
        XCTAssertEqual(quantap_tap_handoff_probe_holds(handoff), 0)
    }

    func testProbeBorrowHeldPastThePackKeepsTheSlotUntilReleased() throws {
        let sink = TapGateSink()
        sink.borrowOn = 0
        let handoff = try makeGateHandoff(sink)
        defer { quantap_tap_handoff_destroy(handoff) }
        pushTapBuffer(handoff, first: 0)
        XCTAssertTrue(sink.waitSeen(1))
        quantap_tap_handoff_drain(handoff)
        XCTAssertGreaterThanOrEqual(sink.borrowedSlot, 0)
        XCTAssertEqual(quantap_tap_handoff_probe_holds(handoff), 1, "borrow outlives the pack")
        quantap_tap_handoff_release_borrow(handoff, sink.borrowedSlot)
        XCTAssertEqual(quantap_tap_handoff_probe_holds(handoff), 0, "last release empties the slot")
        XCTAssertEqual(quantap_tap_handoff_borrow_packing(handoff), -1, "no slot is packing outside the callback")
    }

    func makeGateHandoff(_ sink: TapGateSink) throws -> OpaquePointer {
        let handoff = try XCTUnwrap(
            quantap_tap_handoff_create(
                unsafeBitCast(
                    quantapTestTapGateIngestPtr,
                    to: QuantapTapIngestFn.self
                ),
                Unmanaged.passUnretained(sink).toOpaque()
            )
        )
        sink.handoff = handoff
        return handoff
    }

    func pushTapBuffer(_ handoff: OpaquePointer, first: UInt8) {
        var pcm = [UInt8](repeating: first, count: 16)
        pcm.withUnsafeMutableBytes { raw in
            var io = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(mNumberChannels: 2, mDataByteSize: UInt32(raw.count), mData: raw.baseAddress)
            )
            let status = withUnsafePointer(to: &io) { ptr in
                quantapTapIOProc(0, nil, ptr, nil, nil, nil, UnsafeMutableRawPointer(handoff))
            }
            XCTAssertEqual(status, noErr)
        }
    }

    func testLivePathPackMatchesTheSwiftPacker() throws {
        let frames = 8
        var samples = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            samples[i * 2] = Float(i) / 32_768
            samples[i * 2 + 1] = Float(-i) / 32_768
        }
        let format = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let ring = PCMRingBuffer(format: format)
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var plan = QuantapTapPathPlan.standard(binding: ring.tapPackBinding(), rate: StreamFormat.cdRate, musicClock: 1)
        quantap_tap_path_set_plan(path, &plan)
        AudioTestHelpers.tapPathOnFloatBuffer(path, &samples)
        let byteCount = frames * 6
        var got = [UInt8](repeating: 0, count: byteCount)
        let n = got.withUnsafeMutableBytes { raw in
            ring.read(into: raw.baseAddress!, maxLength: byteCount)
        }
        var expect = [UInt8](repeating: 0, count: frames * 6)
        var scratch = [Float](repeating: 0, count: frames)
        var i16L = [Int16](repeating: 0, count: frames)
        var i16R = [Int16](repeating: 0, count: frames)
        var i32L = [Int32](repeating: 0, count: frames)
        var i32R = [Int32](repeating: 0, count: frames)
        var dither = HPTPDFDither(seed: 0x7A9D_1616)
        samples.withUnsafeBufferPointer { src in
            expect.withUnsafeMutableBytes { dest in
                scratch.withUnsafeMutableBufferPointer { work in
                    i16L.withUnsafeMutableBufferPointer { l in
                        i16R.withUnsafeMutableBufferPointer { r in
                            i32L.withUnsafeMutableBufferPointer { il in
                                i32R.withUnsafeMutableBufferPointer { ir in
                                    dither.withLiveDitherState { state, prevL, prevR in
                                        quantap_tap_pack_float(
                                            src.baseAddress!,
                                            2,
                                            src.baseAddress! + 1,
                                            2,
                                            Int32(frames),
                                            3,
                                            work.baseAddress!,
                                            l.baseAddress!,
                                            r.baseAddress!,
                                            il.baseAddress!,
                                            ir.baseAddress!,
                                            state,
                                            prevL,
                                            prevR,
                                            dest.baseAddress!.assumingMemoryBound(to: UInt8.self)
                                        )
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        XCTAssertEqual(n, frames * 6)
        XCTAssertEqual(Array(got.prefix(n)), expect)
    }

    /// hop==1 dual-write vs aliased single-write must leave identical egress bytes.
    func testNoopHopAliasMatchesDualWriteEgress() throws {
        let frames = 16
        var samples = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            samples[i * 2] = Float(i + 1) / 32_768
            samples[i * 2 + 1] = Float(-(i + 1)) / 32_768
        }
        let format = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        let byteCount = frames * 6

        func pushNoop(
            dsp: PCMRingBuffer,
            packed: PCMRingBuffer,
            alias: Bool
        ) -> [UInt8] {
            let dspBind = dsp.tapPackBinding()
            let packedBind = packed.tapPackBinding()
            var plan = QuantapTapPathPlan.standard(
                binding: packedBind,
                rate: StreamFormat.cdRate,
                ingressBinding: alias ? packedBind : dspBind,
                musicClock: 1,
                processHop: Int32(quantapPipeProcessHopNoop),
                dspRate: StreamFormat.cdRate
            )
            quantap_tap_path_set_plan(path, &plan)
            AudioTestHelpers.tapPathOnFloatBuffer(path, &samples)
            var got = [UInt8](repeating: 0, count: byteCount)
            let n = got.withUnsafeMutableBytes { raw in
                packed.read(into: raw.baseAddress!, maxLength: byteCount)
            }
            XCTAssertEqual(n, byteCount)
            return Array(got.prefix(n))
        }

        let dualIngress = PCMRingBuffer(format: format)
        dualIngress.setMode(.hold)
        let dualEgress = PCMRingBuffer(format: format)
        let dualBytes = pushNoop(dsp: dualIngress, packed: dualEgress, alias: false)

        var ingressBytes = [UInt8](repeating: 0, count: byteCount)
        let ingressN = ingressBytes.withUnsafeMutableBytes { raw in
            dualIngress.read(into: raw.baseAddress!, maxLength: byteCount)
        }
        XCTAssertEqual(ingressN, byteCount)
        XCTAssertEqual(dualBytes, Array(ingressBytes.prefix(ingressN)), "dual-write Mix ingress must match egress")

        let aliasRing = PCMRingBuffer(format: format)
        let aliasBytes = pushNoop(dsp: aliasRing, packed: aliasRing, alias: true)
        XCTAssertEqual(dualBytes, aliasBytes, "aliased hop==1 egress must be bit-identical to dual-write")
    }
}
