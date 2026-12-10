import AudioToolbox
import Darwin
@testable import Quantap
import XCTest

extension AudioDeadlineTests {
    func testDSPOnRecoversInt32BeforeTheRing() throws {
        let frames = 4
        var samples = [Float](repeating: 0, count: frames * 2)
        samples[0] = 1 / 32_768
        samples[1] = -2 / 32_768
        samples[2] = 3 / 32_768
        samples[3] = -4 / 32_768
        samples[4] = 5 / 32_768
        samples[5] = -6 / 32_768
        samples[6] = 7 / 32_768
        samples[7] = -8 / 32_768
        let ring = PCMRingBuffer(format: .dspIngress(sampleRate: StreamFormat.cdRate))
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var plan = QuantapTapPathPlan.standard(
            rate: StreamFormat.cdRate,
            ingressBinding: ring.tapPackBinding(),
            musicClock: 1,
            dspOn: 1,
            outRate: 96_000,
            dspRate: StreamFormat.cdRate
        )
        quantap_tap_path_set_plan(path, &plan)
        AudioTestHelpers.tapPathOnFloatBuffer(path, &samples)
        let byteCount = frames * 8
        var got = [UInt8](repeating: 0, count: byteCount)
        let n = got.withUnsafeMutableBytes { raw in
            ring.read(into: raw.baseAddress!, maxLength: byteCount)
        }
        var expect = [UInt8](repeating: 0, count: byteCount)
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
                                            4,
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
        XCTAssertEqual(n, byteCount)
        XCTAssertEqual(got, expect)
        let words = got.withUnsafeBytes { raw in
            Array(raw.bindMemory(to: Int32.self))
        }
        XCTAssertEqual(words[0], 1 << 16)
        XCTAssertEqual(words[1], Int32(bitPattern: UInt32(UInt16(bitPattern: Int16(-2))) << 16))
        // quantap_dsp_lift_i32: native-cpp-tests (DSPLiftProcessWordsPolicyTests).

        var wide = [Float](repeating: 0, count: frames * 2)
        wide[0] = 3 / 8_388_608
        wide[1] = -4 / 8_388_608
        AudioTestHelpers.tapPathOnFloatBuffer(path, &wide)
        var got24 = [UInt8](repeating: 0, count: byteCount)
        let n24 = got24.withUnsafeMutableBytes { raw in
            ring.read(into: raw.baseAddress!, maxLength: byteCount)
        }
        let words24 = got24.withUnsafeBytes { raw in
            Array(raw.bindMemory(to: Int32.self))
        }
        XCTAssertEqual(n24, byteCount)
        XCTAssertEqual(words24[0], 3 << 8)
        XCTAssertEqual(words24[1], Int32(bitPattern: UInt32(bitPattern: Int32(-4)) << 8))
    }

    func testDSPIngressSourcePacksInt32() throws {
        let root = TestSourceLayout.repoRoot()
        let cpp = try quantapDeadlineFamilySource(root: root)
        XCTAssertFalse(cpp.contains("interleaveFloat"))
        XCTAssertTrue(cpp.contains("packFloat(path, left, leftStride, right, rightStride, frames, 4, path->packed.get())"))
        let dsp = try String(contentsOf: root.appendingPathComponent("Quantap/Audio/Native/DSP/DSPBlock.cpp"), encoding: .utf8)
        XCTAssertTrue(dsp.contains("quantap_dsp_block_process_words"))
        XCTAssertTrue(dsp.contains("quantap_dsp_lift_i32"))
    }

    func testHTTPReadCopiesFromTheCPlusPlusRing() {
        let format = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 1, format: format)
        var samples = [Int16](repeating: 0, count: 4)
        samples[0] = 16_384
        samples[1] = -16_384
        samples.withUnsafeBytes { raw in
            ring.write(bytes: raw.baseAddress!, length: raw.count)
        }
        var dest = [UInt8](repeating: 0, count: 16)
        var peakL: Float = 0
        var peakR: Float = 0
        let n = dest.withUnsafeMutableBytes { raw in
            quantap_pcm_ring_read(ring.rawRingPointer(), raw.baseAddress, 16, 4, 2, 16, 0, &peakL, &peakR)
        }
        XCTAssertEqual(n, 8)
        XCTAssertEqual(peakL, 0.5, accuracy: 0.001)
        XCTAssertEqual(peakR, 0.5, accuracy: 0.001)
        let missing = dest.withUnsafeMutableBytes { raw in
            quantap_pcm_ring_read(nil, raw.baseAddress, 4, 4, 2, 16, 0, nil, nil)
        }
        XCTAssertEqual(missing, 0)
        var againL: Float = 1
        var againR: Float = 1
        let empty = dest.withUnsafeMutableBytes { raw in
            quantap_pcm_ring_read(ring.rawRingPointer(), raw.baseAddress, 0, 4, 2, 16, 0, &againL, &againR)
        }
        XCTAssertEqual(empty, 0)
        XCTAssertEqual(againL, 0)
        XCTAssertEqual(againR, 0)
    }

    func testFloatTapFeedsDSPRingWithPackedIngressPeaks() throws {
        let frames = 4
        var samples = [Float](repeating: 0, count: frames * 2)
        samples[0] = 0.5
        samples[1] = -0.5
        samples[2] = 0.25
        samples[3] = -0.25
        let ring = PCMRingBuffer(format: .dspIngress(sampleRate: StreamFormat.cdRate))
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var plan = QuantapTapPathPlan.standard(
            ingressBinding: ring.tapPackBinding(),
            dspOn: 1,
            outBytesPerSample: 0,
            outChannels: 0,
            dspRate: StreamFormat.cdRate,
            ioStartArmed: 0
        )
        quantap_tap_path_set_plan(path, &plan)
        samples.withUnsafeMutableBytes { raw in
            var io = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(
                    mNumberChannels: 2,
                    mDataByteSize: UInt32(raw.count),
                    mData: raw.baseAddress
                )
            )
            withUnsafePointer(to: &io) { ptr in
                quantap_tap_path_on_buffer(path, ptr, 0)
            }
        }
        var peakL: Float = 0
        var peakR: Float = 0
        quantap_tap_path_take_ingress_peaks(path, &peakL, &peakR)
        XCTAssertEqual(peakL, 0.5, accuracy: 0.001)
        XCTAssertEqual(peakR, 0.5, accuracy: 0.001)
    }

    func testIntegerTapFeedsTheDSPRing() throws {
        let frames = 2
        var samples = [Int16](repeating: 0, count: frames * 2)
        samples[0] = 16_384
        samples[1] = -16_384
        samples[2] = 8_192
        samples[3] = -8_192
        let ring = PCMRingBuffer(format: .dspIngress(sampleRate: StreamFormat.cdRate))
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var plan = QuantapTapPathPlan.standard(
            ingressBinding: ring.tapPackBinding(),
            dspOn: 1,
            isFloat: 0,
            containerBytes: 2,
            bits: 16,
            outBytesPerSample: 0,
            outChannels: 0,
            dspRate: StreamFormat.cdRate,
            ioStartArmed: 0
        )
        quantap_tap_path_set_plan(path, &plan)
        samples.withUnsafeMutableBytes { raw in
            var io = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(
                    mNumberChannels: 2,
                    mDataByteSize: UInt32(raw.count),
                    mData: raw.baseAddress
                )
            )
            withUnsafePointer(to: &io) { ptr in
                quantap_tap_path_on_buffer(path, ptr, 0)
            }
        }
        var words = [Int32](repeating: 0, count: frames * 2)
        let n = words.withUnsafeMutableBytes { raw in
            ring.read(into: raw.baseAddress!, maxLength: raw.count)
        }
        XCTAssertEqual(n, frames * 8)
        XCTAssertEqual(words[0], Int32(16_384) << 16)
        XCTAssertEqual(words[1], Int32(bitPattern: UInt32(bitPattern: Int32(-16_384)) << 16))
        var peakL: Float = 0
        var peakR: Float = 0
        quantap_tap_path_take_ingress_peaks(path, &peakL, &peakR)
        XCTAssertEqual(peakL, 0.5, accuracy: 0.001)
        XCTAssertEqual(peakR, 0.5, accuracy: 0.001)
    }

    /// 24-in-32 is not a 3-byte pipe. DSP off still packs it.
    func testDSPOffPacksHighAligned24In32IntoThe24BitPipe() throws {
        let frames = 2
        var words: [UInt32] = [0x1234_5600, 0x00AB_CDEF, 0x0102_0300, 0x0001_0000]
        let format = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let ring = PCMRingBuffer(format: format)
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var plan = QuantapTapPathPlan.standard(
            binding: ring.tapPackBinding(),
            rate: StreamFormat.cdRate,
            isFloat: 0,
            bits: 24,
            alignedHigh: 1,
            ioStartArmed: 0
        )
        quantap_tap_path_set_plan(path, &plan)
        words.withUnsafeMutableBytes { raw in
            var io = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(
                    mNumberChannels: 2,
                    mDataByteSize: UInt32(raw.count),
                    mData: raw.baseAddress
                )
            )
            withUnsafePointer(to: &io) { ptr in
                quantap_tap_path_on_buffer(path, ptr, 0)
            }
        }
        var packed = [UInt8](repeating: 0, count: frames * 6)
        let n = packed.withUnsafeMutableBytes { raw in
            ring.read(into: raw.baseAddress!, maxLength: raw.count)
        }
        XCTAssertEqual(n, frames * 6)
        XCTAssertFalse(packed.allSatisfy { $0 == 0 })
    }
}

extension AudioDeadlineTests {
    func testHuntingPlayIsVotedFromThePackThreadGridWithoutASwiftConfirm() throws {
        let fx = try TapPathTestHarness(frames: 2_048, rate: 192_000.0)
        let rate = fx.rate
        let path = fx.path
        let hunt = fx.hunt
        quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), rate, rate, 0, clock_gettime_nsec_np(CLOCK_UPTIME_RAW), 0, 24)
        quantap_tap_path_set_grid_hunt(path, hunt, &fx.cadenceSeq, nil, nil)
        quantap_tap_path_set_hunt_tap_native_hz(path, rate)
        // Music IO live; nothing else. No confirm16 / confirm24 from Swift.
        quantap_tap_path_set_hunt_sensors(path, 0, 0, 0, 0, 1, 0, 0)

        let good = Float(Double(0x12_3456) / Double(AudioFormatAnalyzer.scale24))
        let push = fx.push

        let need = Int(quantap_grid_hunt_play_windows(24))
        XCTAssertEqual(need, 1, "24 is positive evidence — one dense clean window")
        var played = QuantapGridHuntDecision()
        var confirmAtPlay = 0
        var pushes = 0
        for _ in 0..<60 {
            push { _ in good }
            pushes += 1
            let confirmNow = Int(quantap_tap_path_sliding_confirm_windows(path))
            let decision = quantap_grid_hunt_take_apply(hunt)
            if decision.apply != 0 {
                played = decision
                confirmAtPlay = confirmNow
                break
            }
            if confirmNow < need {
                XCTAssertEqual(decision.apply, 0, "no Play before \(need) clean windows on the grid")
            }
        }
        XCTAssertEqual(played.action, Int32(quantapGridHuntActionPlay), "grid clean windows Play (pushes=\(pushes))")
        XCTAssertEqual(played.apply, 1)
        XCTAssertEqual(played.bits, 24, "bits come from the grid fold, not a Swift sensor")
        XCTAssertEqual(played.confirm24, Int32(need), "decision carries the grid count")
        XCTAssertEqual(played.confirm16, 0)
        XCTAssertGreaterThanOrEqual(confirmAtPlay, need)
        XCTAssertGreaterThanOrEqual(fx.cadenceSeq, UInt64(need), "at least one close per counted window")
        XCTAssertEqual(quantap_tap_path_sliding_confirm_bits(path), 24)
    }

    /// One real IOProc: the first sample is off unit-dyadic and the rest are
    /// clean. The callback stays Off. The next clean callback paints On.
    func testOneOffSampleInARealIOProcStaysOffUntilTheNextCleanCallback() throws {
        let fx = try TapPathTestHarness(frames: 2_048, rate: 192_000.0)
        let good = Float(Double(0x12_3456) / Double(AudioFormatAnalyzer.scale24))
        let path = fx.path
        let push = fx.push

        push { i in i == 0 ? 0.001 : good }
        XCTAssertEqual(quantap_tap_path_ioproc_first_off(path), 0)
        XCTAssertEqual(quantap_tap_path_sliding_is_off(path), 1)
        XCTAssertEqual(quantap_tap_path_sliding_is_on(path), 0)
        XCTAssertEqual(quantap_tap_path_ioproc_saw_off_unit_dyadic(path), 1)
        XCTAssertTrue(CaptureChrome.showsScrubWitness(sawOffUnitDyadic: true))

        push { _ in good }
        XCTAssertEqual(quantap_tap_path_sliding_is_on(path), 1)
        XCTAssertEqual(quantap_tap_path_ioproc_first_off(path), -1)
    }

    /// A DAC that stops at 48 kHz caps a 192 kHz file and the hop says SRC.
    /// A DAC that lists 192 kHz keeps the rate, and an off grid there is the hunt.
    func testEndpointMaxIsSRCAndASupportedRateOffGridIsTheHunt() {
        let file = StreamFormat(sampleRate: 192_000, bitDepth: 24, channels: 2)
        let dac48 = RendererCapabilities.make()
        let capped = file.capped(to: dac48)
        XCTAssertEqual(capped.sampleRate, StreamFormat.dvdRate)
        let limited = capped.sampleRate + 1 < file.sampleRate
        XCTAssertTrue(limited)
        XCTAssertEqual(CaptureChrome.qLabel(on: true, limited: limited), "SRC")

        let dac192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 96_000, 192_000], bits: [24])
        let kept = file.capped(to: dac192)
        XCTAssertEqual(kept.sampleRate, 192_000)
        XCTAssertFalse(kept.sampleRate + 1 < file.sampleRate)
        XCTAssertEqual(CaptureChrome.qLabel(off: true), "off-grid")
    }

    func testGridOfDoubleCanReturnInt32ButSourceFloatCannot() {
        XCTAssertEqual(quantap_grid_of_double(0), Int32(quantapGridInt16))
        XCTAssertEqual(quantap_grid_of_double(1.0 / 2_147_483_648.0), Int32(quantapGridInt32))
        XCTAssertEqual(quantap_grid_of_source_float(1.0 / 2_147_483_648.0), Int32(quantapGridOffUnitDyadic))
        XCTAssertEqual(quantap_grid_of_source_float(1.0 / 8_388_608.0), Int32(quantapGridInt24))
        XCTAssertEqual(quantap_grid_join(Int32(quantapGridInt16), Int32(quantapGridInt24)), Int32(quantapGridInt24))
    }

    /// `dac-status`: the callback publishes why it wrote what it wrote.
    func testDACStatusNamesPrerollThenPlay() throws {
        let rate = StreamFormat.cdRate
        // Sticky gate would report HuntGated before preroll; open for status path.
        guard let hunt = quantapTestOpenHuntEgress(rate) else {
            return XCTFail("hunt create")
        }
        defer { quantap_grid_hunt_destroy(hunt) }
        let format = StreamFormat(sampleRate: rate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 2, format: format)
        ring.setLiveSeconds(2, fillCeiling: 2)
        let deadline = try XCTUnwrap(quantap_dac_deadline_create())
        defer { quantap_dac_deadline_destroy(deadline) }
        var status = QuantapDACStatus()
        XCTAssertEqual(quantap_dac_deadline_status(deadline, &status), 0, "nothing before the first callback")
        quantap_dac_deadline_set_transport(deadline, ring.rawRingPointer(), rate, 2, 4, 0, 2, 16, 0, 1, 1, 0)
        quantap_dac_deadline_snap_gain(deadline, 1)
        var host = [UInt8](repeating: 0, count: 512 * 4)
        func render() {
            host.withUnsafeMutableBytes { raw in
                var io = AudioBufferList(
                    mNumberBuffers: 1,
                    mBuffers: AudioBuffer(mNumberChannels: 2, mDataByteSize: 512 * 4, mData: raw.baseAddress)
                )
                _ = withUnsafeMutablePointer(to: &io) { ptr in
                    quantapLocalDACAURender(UnsafeMutableRawPointer(deadline), nil, nil, 0, 512, ptr)
                }
            }
        }
        render()
        XCTAssertEqual(quantap_dac_deadline_status(deadline, &status), 1)
        XCTAssertEqual(status.reason, Int32(quantapDACStatusPreroll))
        XCTAssertEqual(Int(status.leadFrames), Int(quantap_play_hold_samples(rate)))
        XCTAssertEqual(status.gotFrames, 0)
        XCTAssertEqual(status.silentCallbacks, 1)
        let seed = [UInt8](repeating: 0x11, count: (Int(quantap_play_hold_samples(rate)) + 1_024) * 4)
        seed.withUnsafeBytes { raw in ring.write(bytes: raw.baseAddress!, length: raw.count) }
        render()
        _ = quantap_dac_deadline_status(deadline, &status)
        XCTAssertEqual(status.reason, Int32(quantapDACStatusPlayed))
        XCTAssertEqual(status.preRollMet, 1)
        XCTAssertEqual(status.gotFrames, 512)
        XCTAssertEqual(status.callbacks, 2)
        XCTAssertEqual(status.silentCallbacks, 1)
        XCTAssertEqual(status.halLive, 1)
        quantap_dac_deadline_set_egress_accepting(deadline, 0)
        render()
        _ = quantap_dac_deadline_status(deadline, &status)
        XCTAssertEqual(status.reason, Int32(quantapDACStatusEgressClosed))
        XCTAssertTrue(DACStatusLog.line(status, running: true).hasPrefix("dac-status why=egressClosed run=1"))
        XCTAssertEqual(status.halFrames, 3 * 512, "running HAL frame total")
        XCTAssertEqual(status.readFrames, 512, "running ring read total")
        let row = DACStatusLog.line(status, running: true, perSecond: (read: StreamFormat.cdRate, hal: 705_600))
        XCTAssertTrue(row.hasSuffix(" bpf=\(status.bytesPerFrame) ch=\(status.channels) rd/s=44100 hal/s=705600"), row)
    }

    func testDACFormatMismatchNamesRenderVersusDeviceFields() {
        func asbd(_ hz: Double, float: Bool, bytes: UInt32) -> AudioStreamBasicDescription {
            var a = AudioStreamBasicDescription()
            a.mSampleRate = hz
            a.mFormatFlags = float ? kAudioFormatFlagIsFloat : kAudioFormatFlagIsSignedInteger
            a.mBytesPerFrame = bytes * 2
            a.mChannelsPerFrame = 2
            a.mBitsPerChannel = bytes * 8
            return a
        }
        let ring16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let xport = DeadlineTransportSnapshot(
            ring: nil, sampleRate: StreamFormat.cdRate, channels: 2, bytesPerFrame: 4, clientIsFloat: 1,
            containerBytes: 4, bits: 32, alignedHigh: 0, live: 1, egressAccepting: 1, usbPassthrough: 0
        )
        XCTAssertEqual(LocalDACClock.dacFormatMismatches(
            nominal: StreamFormat.cdRate, physical: asbd(StreamFormat.cdRate, float: false, bytes: 4), client: asbd(StreamFormat.cdRate, float: true, bytes: 4),
            xport: xport, ring: ring16, ringFormat: ring16
        ), [])
        // First DSP-on shape: device at Mix×L, render still on the Mix/16-bit transport, DSP ring 32-bit.
        let ring32 = StreamFormat(sampleRate: 705_600, bitDepth: 32, channels: 2)
        XCTAssertEqual(LocalDACClock.dacFormatMismatches(
            nominal: 705_600, physical: asbd(705_600, float: false, bytes: 4), client: asbd(StreamFormat.cdRate, float: true, bytes: 4),
            xport: xport, ring: ring32, ringFormat: ring16
        ), ["nominalR", "physR", "ringR", "ringBpf"])
        XCTAssertEqual(LocalDACClock.dacFormatText(asbd(705_600, float: false, bytes: 4)), "705600/32b/8B/2ch/int")
        XCTAssertEqual(LocalDACClock.dacFormatText(nil), "-")
    }

    func testDACStatusLogNextDeduplicatesWhenIdle() {
        var log = DACStatusLog()
        var status = QuantapDACStatus()
        status.reason = Int32(quantapDACStatusPlayed)
        status.callbacks = 1
        XCTAssertNotNil(log.next(status, streaming: false))
        // Transition from run=1 to run=0 emits once, then repeated idle state is suppressed.
        XCTAssertNotNil(log.next(status, streaming: false))
        XCTAssertNil(log.next(status, streaming: false))
        // Streaming with advancing callbacks -> emitted.
        status.callbacks = 2
        XCTAssertNotNil(log.next(status, streaming: true))
    }
}
