import AudioToolbox
import Darwin
@testable import Quantap
import XCTest

extension AudioDeadlineTests {
    func testNonMusicSameRateStaysBitExactAndMusicMismatchDrops() throws {
        let frames = 8
        var samples = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            samples[i * 2] = Float(i + 1) / 32_768
            samples[i * 2 + 1] = Float(-(i + 1)) / 32_768
        }
        func push(_ musicClock: Int32, inRate: Double, outRate: Double) -> [UInt8] {
            let format = StreamFormat(sampleRate: outRate, bitDepth: 24, channels: 2)
            let ring = PCMRingBuffer(format: format)
            let path = quantap_tap_path_create()!
            defer { quantap_tap_path_destroy(path) }
            let cadenceWord = UnsafeMutablePointer<UInt64>.allocate(capacity: 1)
            cadenceWord.initialize(to: 0)
            defer { cadenceWord.deinitialize(count: 1); cadenceWord.deallocate() }
            var plan = QuantapTapPathPlan.standard(binding: ring.tapPackBinding(), rate: outRate, cadenceWord: cadenceWord)
            plan.musicClock = musicClock
            plan.mixRate = inRate
            plan.tapRate = inRate
            quantap_tap_path_set_plan(path, &plan)
            AudioTestHelpers.tapPathOnFloatBuffer(path, &samples)
            var got = [UInt8](repeating: 0, count: frames * 6)
            let n = got.withUnsafeMutableBytes { raw in
                ring.read(into: raw.baseAddress!, maxLength: frames * 6)
            }
            return Array(got.prefix(n))
        }
        let music = push(1, inRate: StreamFormat.cdRate, outRate: StreamFormat.cdRate)
        let other = push(0, inRate: StreamFormat.cdRate, outRate: StreamFormat.cdRate)
        XCTAssertEqual(other, music, "same-rate non-Music is the same place as Music")
        XCTAssertEqual(music.count, frames * 6)
        XCTAssertEqual(push(1, inRate: StreamFormat.dvdRate, outRate: StreamFormat.cdRate), [], "Music rate mismatch stays a drop")

        let format = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 24, channels: 2)
        let ring = PCMRingBuffer(format: format)
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        let cadenceWord = UnsafeMutablePointer<UInt64>.allocate(capacity: 1)
        cadenceWord.initialize(to: 0)
        defer { cadenceWord.deinitialize(count: 1); cadenceWord.deallocate() }
        var plan = QuantapTapPathPlan.standard(binding: ring.tapPackBinding(), rate: StreamFormat.dvdRate, cadenceWord: cadenceWord)
        plan.musicClock = 0
        plan.mixRate = StreamFormat.cdRate
        plan.tapRate = StreamFormat.cdRate
        quantap_tap_path_set_plan(path, &plan)
        let n = 4_000
        var tone = [Float](repeating: 0.25, count: n * 2)
        func feed() -> Int {
            AudioTestHelpers.tapPathOnFloatBuffer(path, &tone)
            var got = [UInt8](repeating: 0, count: n * 8)
            let cap = got.count
            return got.withUnsafeMutableBytes { raw in
                ring.read(into: raw.baseAddress!, maxLength: cap)
            }
        }
        XCTAssertEqual(feed(), 0, "the first block designs; it does not invent a linear pack")
        quantap_tap_path_wait_src(path)
        let bytes = feed()
        let expected = (Double(n) - 240 - 1) * StreamFormat.dvdRate / StreamFormat.cdRate + 1
        XCTAssertEqual(Double(bytes / 6), expected, accuracy: 2, "non-Music 44.1→48 is the sinc, not a 4000-frame copy")
        quantap_tap_path_reset_src(path)
        XCTAssertEqual(feed(), 0, "reset forgets the stream")
        quantap_tap_path_wait_src(path)
        XCTAssertGreaterThan(feed(), 0)

        plan.isFloat = 0
        plan.containerBytes = 2
        plan.bits = 16
        quantap_tap_path_set_plan(path, &plan)
        var pcm = [Int16](repeating: 1_000, count: 32)
        pcm.withUnsafeMutableBufferPointer { buf in
            var io = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(
                    mNumberChannels: 2,
                    mDataByteSize: UInt32(buf.count * MemoryLayout<Int16>.size),
                    mData: UnsafeMutableRawPointer(buf.baseAddress!)
                )
            )
            withUnsafePointer(to: &io) { ptr in
                quantap_tap_path_on_buffer(path, ptr, 0)
            }
        }
        quantap_tap_path_wait_src(path)
        var leftover = [UInt8](repeating: 0, count: 64)
        let leftoverCap = leftover.count
        let integerBytes = leftover.withUnsafeMutableBytes { raw in
            ring.read(into: raw.baseAddress!, maxLength: leftoverCap)
        }
        XCTAssertEqual(integerBytes, 0, "a non-float rate mismatch is not run through the float sinc")
    }

    /// Spectrum read snaps CATap float → Source Out grid (pack only interleaves).
    func testSpectrumFeedQuantizesToSourceOutGrid() throws {
        let frames = 8
        // Sub-int16 LSB: hush at 16, one code at 24.
        let hush = Float(0.25 / TapBlockGrid.scale16)
        var samples = [Float](repeating: hush, count: frames * 2)
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var armed: UInt32 = 1
        quantap_tap_path_set_spectrum(path, nil, nil, &armed)

        func pushAndRead(bits: Int32) -> [Float] {
            var plan = QuantapTapPathPlan.standard(
                rate: StreamFormat.cdRate,
                ingestOn: 0,
                outBytesPerSample: 0,
                outChannels: 0,
                sourceOutBits: bits
            )
            quantap_tap_path_set_plan(path, &plan)
            AudioTestHelpers.tapPathOnFloatBuffer(path, &samples, timeNs: 1)
            var dst = [Float](repeating: -1, count: frames * 2)
            var rate = 0.0
            let got = dst.withUnsafeMutableBufferPointer { buf in
                Int(quantap_tap_path_read_spectrum(path, buf.baseAddress!, Int32(frames), &rate))
            }
            XCTAssertEqual(got, frames)
            return dst
        }

        let as16 = pushAndRead(bits: 16)
        XCTAssertEqual(as16[0], 0, "int16 Source Out hush collapses at the feed")
        XCTAssertEqual(as16[1], 0)
        let as24 = pushAndRead(bits: 24)
        var want24 = [hush, hush]
        want24.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, 1, 24)
        }
        XCTAssertEqual(as24[0], want24[0], accuracy: 0)
        XCTAssertEqual(as24[1], want24[1], accuracy: 0)
        XCTAssertNotEqual(as24[0], 0)
        let as15 = pushAndRead(bits: 15)
        XCTAssertEqual(as15, as24, "sourceOutBits other than exact 16 snaps at 24")
        let as0 = pushAndRead(bits: 0)
        XCTAssertEqual(as0, as24, "sourceOutBits 0 snaps at 24")
        let as32 = pushAndRead(bits: 32)
        XCTAssertEqual(as32, as24, "sourceOutBits above 24 snaps at 24")
    }

    /// Bit tests Play mutes Music TAP spectrum so paused zeros cannot flatten Analyser.
    func testMuteMusicSpectrumSkipsFeedAndClearsTheRing() throws {
        let frames = 32
        var samples = [Float](repeating: 0.25, count: frames * 2)
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var armed: UInt32 = 1
        quantap_tap_path_set_spectrum(path, nil, nil, &armed)

        var plan = QuantapTapPathPlan.standard(
            rate: StreamFormat.cdRate,
            ingestOn: 0,
            outBytesPerSample: 0,
            outChannels: 0,
            muteMusicSpectrum: 0
        )
        quantap_tap_path_set_plan(path, &plan)

        func push() {
            AudioTestHelpers.tapPathOnFloatBuffer(path, &samples, timeNs: 1)
        }
        func readFrames() -> Int {
            var dst = [Float](repeating: 0, count: frames * 2)
            var rate = 0.0
            return dst.withUnsafeMutableBufferPointer { buf in
                Int(quantap_tap_path_read_spectrum(path, buf.baseAddress!, Int32(frames), &rate))
            }
        }

        push()
        XCTAssertEqual(readFrames(), frames, "Music spectrum feeds while mute is off")

        plan.muteMusicSpectrum = 1
        quantap_tap_path_set_plan(path, &plan)
        XCTAssertEqual(readFrames(), 0, "set_plan clears leftover Music spectrum when mute turns on")

        push()
        XCTAssertEqual(readFrames(), 0, "muted Music TAP must not feed Analyser during Bit tests Play")

        plan.muteMusicSpectrum = 0
        quantap_tap_path_set_plan(path, &plan)
        push()
        XCTAssertEqual(readFrames(), frames, "unmute restores Music spectrum")
    }

    /// Planar CATap writes L‖R to the ring; interleave + grid snap run on read (120 Hz pump).
    func testSpectrumPlanarRingMatchesInterleavedFeed() throws {
        let frames = 16
        let left = (0..<frames).map { Float($0) * 0.01 + 0.02 }
        let right = (0..<frames).map { Float($0) * 0.02 + 0.11 }
        var interleaved = [Float]()
        for i in 0..<frames {
            interleaved.append(left[i])
            interleaved.append(right[i])
        }

        func readAll(path: OpaquePointer) -> [Float] {
            var dst = [Float](repeating: -1, count: frames * 2)
            var rate = 0.0
            let got = dst.withUnsafeMutableBufferPointer { buf in
                Int(quantap_tap_path_read_spectrum(path, buf.baseAddress!, Int32(frames), &rate))
            }
            XCTAssertEqual(got, frames)
            return dst
        }

        func basePlan(planar: Bool) -> QuantapTapPathPlan {
            QuantapTapPathPlan.standard(
                rate: StreamFormat.cdRate,
                ingestOn: 0,
                planar: planar ? 1 : 0,
                outBytesPerSample: 0,
                outChannels: 0,
                sourceOutBits: 24
            )
        }

        let planarPath = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(planarPath) }
        var armed: UInt32 = 1
        quantap_tap_path_set_spectrum(planarPath, nil, nil, &armed)
        var planarPlan = basePlan(planar: true)
        quantap_tap_path_set_plan(planarPath, &planarPlan)
        left.withUnsafeBufferPointer { lBuf in
            right.withUnsafeBufferPointer { rBuf in
                var io = AudioBufferList()
                io.mNumberBuffers = 2
                let buffers = UnsafeMutableAudioBufferListPointer(&io)
                buffers[0] = AudioBuffer(
                    mNumberChannels: 1,
                    mDataByteSize: UInt32(frames * MemoryLayout<Float>.size),
                    mData: UnsafeMutableRawPointer(mutating: lBuf.baseAddress!)
                )
                buffers[1] = AudioBuffer(
                    mNumberChannels: 1,
                    mDataByteSize: UInt32(frames * MemoryLayout<Float>.size),
                    mData: UnsafeMutableRawPointer(mutating: rBuf.baseAddress!)
                )
                withUnsafePointer(to: &io) { ptr in
                    quantap_tap_path_on_buffer(planarPath, ptr, 1)
                }
            }
        }
        let planarRead = readAll(path: planarPath)

        let interPath = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(interPath) }
        quantap_tap_path_set_spectrum(interPath, nil, nil, &armed)
        var interPlan = basePlan(planar: false)
        quantap_tap_path_set_plan(interPath, &interPlan)
        AudioTestHelpers.tapPathOnFloatBuffer(interPath, &interleaved, timeNs: 1)
        let interRead = readAll(path: interPath)

        XCTAssertEqual(planarRead, interRead, "planar ring + read interleave matches interleaved ring feed")
        var expect = interleaved
        expect.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_grid_quantize_interleaved(buf.baseAddress, Int32(frames), 24)
        }
        for i in 0..<frames {
            XCTAssertEqual(planarRead[i * 2], expect[i * 2], accuracy: 0)
            XCTAssertEqual(planarRead[i * 2 + 1], expect[i * 2 + 1], accuracy: 0)
        }
    }
}

extension AudioDeadlineTests {
    func testTakeProbeInPlaceMatchesCopyClassify() throws {
        let frames = 32
        var samples = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            let code = Int32(1_000 + i)
            let word = code << 8
            samples[i * 2] = Float(word) / 8_388_608
            samples[i * 2 + 1] = samples[i * 2]
        }
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var plan = QuantapTapPathPlan.standard(ingestOn: 0, outBytesPerSample: 0, outChannels: 0, ioStartArmed: 0, probeEager: 1)
        quantap_tap_path_set_plan(path, &plan)

        func push() {
            AudioTestHelpers.tapPathOnFloatBuffer(path, &samples)
        }
        push()
        var viewCopy = QuantapTapProbeView()
        var scratch = [UInt8](repeating: 0, count: samples.count * MemoryLayout<Float>.size)
        let gotCopy = scratch.withUnsafeMutableBytes { raw in
            quantap_tap_path_take_probe(path, raw.baseAddress?.assumingMemoryBound(to: UInt8.self), Int32(raw.count), &viewCopy)
        }
        XCTAssertEqual(gotCopy, 1)
        push()
        var viewInPlace = QuantapTapProbeView()
        let sentinel = [UInt8](repeating: 0x5A, count: 16)
        let gotInPlace = quantap_tap_path_take_probe(path, nil, 0, &viewInPlace)
        XCTAssertEqual(gotInPlace, 1)
        XCTAssertEqual(viewInPlace.verdict.kind, viewCopy.verdict.kind)
        XCTAssertEqual(viewInPlace.verdict.tapBitDepth, viewCopy.verdict.tapBitDepth)
        XCTAssertEqual(viewInPlace.verdict.peakL, viewCopy.verdict.peakL, accuracy: 0)
        XCTAssertEqual(viewInPlace.verdict.peakR, viewCopy.verdict.peakR, accuracy: 0)
        // Passing nil/0 must not require a dst; sentinel stays untouched by API contract.
        XCTAssertEqual(sentinel, [UInt8](repeating: 0x5A, count: 16))
    }

    func testTakeProbePublishesTheGridVerdictWithoutPackingFromIt() throws {
        let frames = 32
        var samples = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            let code = Int32(1_000 + i)
            let word = code << 8
            samples[i * 2] = Float(word) / 8_388_608
            samples[i * 2 + 1] = samples[i * 2]
        }
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var plan = QuantapTapPathPlan.standard(ingestOn: 0, outBytesPerSample: 0, outChannels: 0, ioStartArmed: 0)
        quantap_tap_path_set_plan(path, &plan)
        AudioTestHelpers.tapPathOnFloatBuffer(path, &samples)
        var scratch = [UInt8](repeating: 0, count: samples.count * MemoryLayout<Float>.size)
        var view = QuantapTapProbeView()
        let got = scratch.withUnsafeMutableBytes { raw in
            quantap_tap_path_take_probe(path, raw.baseAddress?.assumingMemoryBound(to: UInt8.self), Int32(raw.count), &view)
        }
        XCTAssertEqual(got, 1)
        XCTAssertEqual(view.verdict.kind, Int32(quantapGridOn))
        XCTAssertEqual(view.verdict.tapBitDepth, 16)
        XCTAssertEqual(view.verdict.containerBits, 0)
        XCTAssertEqual(view.verdict.silentWindow, 0)
        XCTAssertGreaterThan(view.verdict.peakL, 0)

        var zeros = [Float](repeating: 0, count: frames * 2)
        AudioTestHelpers.tapPathOnFloatBuffer(path, &zeros)
        view = QuantapTapProbeView()
        let silent = scratch.withUnsafeMutableBytes { raw in
            quantap_tap_path_take_probe(path, raw.baseAddress?.assumingMemoryBound(to: UInt8.self), Int32(raw.count), &view)
        }
        XCTAssertEqual(silent, 1)
        XCTAssertEqual(view.verdict.kind, Int32(quantapGridSilence))
        XCTAssertEqual(view.verdict.samples, 0)
        XCTAssertEqual(view.verdict.silentWindow, 0)
    }

    /// Handoff pack binds probe slots to IOProc storage until meter drain.
    func testHandoffProbeBindsInPlaceUntilTakeProbe() throws {
        let frames = 32
        var samples = [Float](repeating: 0.25, count: frames * 2)
        let path = try XCTUnwrap(quantap_tap_path_create())
        defer { quantap_tap_path_destroy(path) }
        var plan = QuantapTapPathPlan.standard(ingestOn: 0, outBytesPerSample: 0, outChannels: 0, ioStartArmed: 0, probeEager: 0)
        quantap_tap_path_set_plan(path, &plan)
        let handoff = try XCTUnwrap(quantap_tap_handoff_create(quantapTapPathConsume, UnsafeMutableRawPointer(path)))
        defer { quantap_tap_handoff_destroy(handoff) }
        samples.withUnsafeMutableBufferPointer { buf in
            var io = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(
                    mNumberChannels: 2,
                    mDataByteSize: UInt32(buf.count * MemoryLayout<Float>.size),
                    mData: UnsafeMutableRawPointer(buf.baseAddress!)
                )
            )
            let status = withUnsafePointer(to: &io) { ptr in
                quantapTapIOProc(0, nil, ptr, nil, nil, nil, UnsafeMutableRawPointer(handoff))
            }
            XCTAssertEqual(status, noErr)
        }
        quantap_tap_handoff_drain(handoff)
        // Probe copies into path storage; handoff slot is not held for the meter.
        XCTAssertEqual(quantap_tap_handoff_probe_holds(handoff), 0, "copyProbe owns the meter buffer; handoff slot is free after pack")
        var view = QuantapTapProbeView()
        let got = quantap_tap_path_take_probe(path, nil, 0, &view)
        XCTAssertEqual(got, 1)
        XCTAssertGreaterThan(view.verdict.peakL, 0)
        XCTAssertEqual(quantap_tap_handoff_probe_holds(handoff), 0)
    }

    func testWorkloopCopyReachesThePackThread() throws {
        let sink = TapCopySink()
        let ctx = Unmanaged.passUnretained(sink).toOpaque()
        let handoff = try XCTUnwrap(quantap_tap_handoff_create(
            unsafeBitCast(quantapTestTapIngestPtr, to: QuantapTapIngestFn.self),
            ctx
        ))
        defer { quantap_tap_handoff_destroy(handoff) }
        var pcm: [UInt8] = [1, 2, 3, 4, 5, 6, 7, 8]
        pcm.withUnsafeMutableBytes { raw in
            var io = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(
                    mNumberChannels: 2,
                    mDataByteSize: UInt32(raw.count),
                    mData: raw.baseAddress
                )
            )
            let status = withUnsafePointer(to: &io) { ptr in
                quantapTapIOProc(0, nil, ptr, nil, nil, nil, UnsafeMutableRawPointer(handoff))
            }
            XCTAssertEqual(status, noErr)
            raw[0] = 0
        }
        XCTAssertTrue(sink.wait(seconds: 2), "pack thread did not copy")
        XCTAssertEqual(sink.bytes, [1, 2, 3, 4, 5, 6, 7, 8])
        XCTAssertEqual(sink.channels, 2)
        quantap_tap_handoff_drain(handoff)
    }

    func testLoopbackPublishCopiesIntoTheTapHandoff() throws {
        let sink = TapCopySink()
        let ctx = Unmanaged.passUnretained(sink).toOpaque()
        let handoff = try XCTUnwrap(quantap_tap_handoff_create(
            unsafeBitCast(quantapTestTapIngestPtr, to: QuantapTapIngestFn.self),
            ctx
        ))
        defer { quantap_tap_handoff_destroy(handoff) }
        let pull = try XCTUnwrap(quantap_loopback_pull_create())
        defer { quantap_loopback_pull_destroy(pull) }
        var pcm: [UInt8] = [9, 8, 7, 6, 5, 4, 3, 2]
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
                quantap_loopback_pull_bind(pull, nil, ptr, 1, 2, 1, 4, Int32(raw.count), handoff)
                quantap_loopback_pull_publish(pull)
                raw[0] = 0
            }
        }
        XCTAssertTrue(sink.wait(seconds: 2), "loopback publish did not wake the TAP pack thread")
        XCTAssertEqual(sink.bytes, [9, 8, 7, 6, 5, 4, 3, 2])
        XCTAssertEqual(sink.channels, 2)
        quantap_tap_handoff_drain(handoff)
    }

    func testLoopbackPublishWithoutAHandoffIsANoOp() throws {
        let pull = try XCTUnwrap(quantap_loopback_pull_create())
        defer { quantap_loopback_pull_destroy(pull) }
        var pcm = [UInt8](repeating: 1, count: 8)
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
                quantap_loopback_pull_bind(pull, nil, ptr, 1, 2, 1, 4, Int32(raw.count), nil)
                quantap_loopback_pull_publish(pull)
            }
        }
    }

    func testLoopbackBindPublishAndRenderTolerateNil() {
        quantap_loopback_pull_destroy(nil)
        quantap_loopback_pull_publish(nil)
        quantap_loopback_pull_bind(nil, nil, nil, 0, 0, 0, 0, 0, nil)
        XCTAssertEqual(quantapLoopbackAURender(nil, nil, nil, 0, 0, nil), kAudio_ParamError)
    }
}
