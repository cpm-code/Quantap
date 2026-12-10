import CoreAudio
@testable import Quantap
import XCTest

extension SyntheticTapPipelineTests {
    func testDSPBypassGuaranteesBitFidelity() throws {
        let snapshot = EngineDiagnosticSnapshot(
            dspEnabled: true,
            dspABBypass: false,
            toneABBypass: false,
            toneShaping: true,
            outputVolume: HALDeviceVolume.safetyScalar,
            allowAboveSafety: false,
            outputMuted: false,
            always24BitPipe: false,
            always32BitPipe: false
        )
        let lock = EngineDiagnosticModeController.lock(from: snapshot)
        XCTAssertFalse(lock.dspEnabled)
        XCTAssertFalse(lock.dspABBypass)
        XCTAssertTrue(lock.toneABBypass)
        XCTAssertEqual(lock.outputVolume, 1)
        XCTAssertTrue(lock.allowAboveSafety)
        XCTAssertFalse(lock.outputMuted)
        XCTAssertEqual(lock.duration, 5)
        XCTAssertTrue(EngineDiagnosticModeController.needsPackedPipeRebuild(from: snapshot))
        XCTAssertTrue(EngineDiagnosticModeController.needsDSPKernelRebuild(from: snapshot))
        XCTAssertTrue(EngineDiagnosticModeController.volumeNeedsFullScale(from: snapshot))
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(1), 5)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(8), 8)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(30), 10)
        XCTAssertEqual(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 4), EngineDiagnosticModeController.wavSafetyCap)
        XCTAssertEqual(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 0.5), EngineDiagnosticModeController.wavSafetyCap)
        XCTAssertEqual(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 40), EngineDiagnosticModeController.wavSafetyCap)
        XCTAssertEqual(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 0), EngineDiagnosticModeController.wavSafetyCap)
        let wavLock = EngineDiagnosticModeController.lock(from: snapshot, duration: EngineDiagnosticModeController.wavSafetyCap)
        XCTAssertEqual(wavLock.duration, 120)

        let always24Only = EngineDiagnosticSnapshot(
            dspEnabled: false,
            dspABBypass: false,
            toneABBypass: false,
            toneShaping: false,
            outputVolume: 1,
            allowAboveSafety: true,
            outputMuted: false,
            always24BitPipe: true,
            always32BitPipe: false
        )
        XCTAssertEqual(EngineDiagnosticModeController.syntheticSafetyCap, 30)
        XCTAssertEqual(EngineDiagnosticModeController.wavSafetyCap, 120)
        XCTAssertTrue(EngineDiagnosticModeController.needsPackedPipeRebuild(from: always24Only))
        XCTAssertFalse(EngineDiagnosticModeController.needsDSPKernelRebuild(from: always24Only))
        XCTAssertFalse(EngineDiagnosticModeController.volumeNeedsFullScale(from: always24Only))

        let frames = 64
        var generator = SyntheticTestPatternGenerator(depth: .int24, sampleRate: StreamFormat.cdRate)
        let packed = generator.nextPackedFrames(frames)
        generator.reset()
        let expected = generator.nextIntegerFrames(frames)
        XCTAssertEqual(TapProbeFixtures.storePacked(expected, bits: 24), [UInt8](packed))
        let converter = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 24
        )
        let planar = try converter.convertPacked(packed, frames: frames)
        let tapL = TapProbeFixtures.liveConvertInt24(planar.left)
        let tapR = TapProbeFixtures.liveConvertInt24(planar.right)
        for i in 0..<frames {
            XCTAssertEqual(tapL[i], expected[i * 2])
            XCTAssertEqual(tapR[i], expected[i * 2 + 1])
        }

        let quantizer = quantap_dsp_quantizer_create(DSPLive.quantizerSeed)
        defer { quantap_dsp_quantizer_state_destroy(quantizer) }
        quantap_dsp_quantizer_state_set_dither(quantizer, DSPDither.hpTPDFShaped.cMode)
        let shapedLeft = planar.left.map(Double.init)
        let shapedRight = planar.right.map(Double.init)
        var shaped = [UInt8](repeating: 0, count: frames * 6)
        var peakL: Float = 0
        var peakR: Float = 0
        shapedLeft.withUnsafeBufferPointer { l in
            shapedRight.withUnsafeBufferPointer { r in
                shaped.withUnsafeMutableBytes { dest in
                    quantap_dsp_quantizer_state_pack_stereo24(
                        quantizer,
                        l.baseAddress!,
                        r.baseAddress!,
                        Int32(frames),
                        dest.bindMemory(to: UInt8.self).baseAddress!,
                        &peakL,
                        &peakR
                    )
                }
            }
        }
        XCTAssertNotEqual(shaped, [UInt8](packed), "HP-TPDF last stage must not be the bit-exact TAP pack")
    }

    func test16BitPatternRoundTrip() throws {
        let frames = 128
        var generator = SyntheticTestPatternGenerator(depth: .int16, sampleRate: StreamFormat.cdRate)
        let packed = generator.nextPackedFrames(frames)
        let converter = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 16
        )
        let planar = try converter.convertPacked(packed, frames: frames)
        let recovered = TapProbeFixtures.liveConvertInt16(planar.left)
        generator.reset()
        let expected = generator.nextIntegerFrames(frames)
        for i in 0..<frames {
            XCTAssertEqual(recovered[i], Int16(clamping: expected[i * 2]))
        }
    }

    func testConvertAndPackFits192kHzHALBlockDeadline() throws {
        let frames = 512
        let hz = 192_000.0
        let budgetNs = Double(frames) / hz * 1_000_000_000
        var generator = SyntheticTestPatternGenerator(depth: .int24, sampleRate: hz)
        let packed = generator.nextPackedFrames(frames)
        let converter = try CoreAudioIntegerToFloatConverter(
            sampleRate: hz,
            channels: 2,
            bitsPerChannel: 24
        )
        let planar = try converter.convertPacked(packed, frames: frames)
        var scratch = [Float](repeating: 0, count: frames)
        var i32L = [Int32](repeating: 0, count: frames)
        var i32R = [Int32](repeating: 0, count: frames)

        func convertAndPack() {
            planar.left.withUnsafeBufferPointer { src in
                scratch.withUnsafeMutableBufferPointer { s in
                    i32L.withUnsafeMutableBufferPointer { d in
                        quantap_tap_convert_int24(src.baseAddress, 1, Int32(frames), s.baseAddress, d.baseAddress)
                    }
                }
            }
            planar.right.withUnsafeBufferPointer { src in
                scratch.withUnsafeMutableBufferPointer { s in
                    i32R.withUnsafeMutableBufferPointer { d in
                        quantap_tap_convert_int24(src.baseAddress, 1, Int32(frames), s.baseAddress, d.baseAddress)
                    }
                }
            }
            let interleaved = TapProbeFixtures.zipChannels(i32L, i32R)
            _ = TapProbeFixtures.storePacked(interleaved, bits: 24)
            _ = TapProbeFixtures.packInt32Shift(left: i32L, right: i32R)
        }

        for _ in 0..<8 {
            convertAndPack()
        }
        var best = UInt64.max
        for _ in 0..<32 {
            let t0 = DispatchTime.now().uptimeNanoseconds
            convertAndPack()
            let dt = DispatchTime.now().uptimeNanoseconds &- t0
            if dt < best { best = dt }
        }
        XCTAssertEqual(TapProbeFixtures.storePacked(TapProbeFixtures.zipChannels(i32L, i32R), bits: 24), [UInt8](packed))
        XCTAssertLessThan(
            Double(best),
            budgetNs,
            "512-frame convert+pack must fit a 192 kHz HAL period (\(budgetNs / 1_000_000) ms); best=\(Double(best) / 1_000_000) ms"
        )
    }

    /// True int32 cannot survive float TAP (24-bit mantissa). Prove generator →
    /// packed ring → DAC client without the float hop.
    func test32BitSyntheticPatternIsBitPerfectThroughRingAndDACClient() {
        let frames = 512
        let hz = StreamFormat.cdRate
        let format = StreamFormat(sampleRate: hz, bitDepth: 32, channels: 2)
        var generator = SyntheticTestPatternGenerator(depth: .int32, sampleRate: hz)
        let sourcePacked = generator.nextPackedFrames(frames)
        generator.reset()
        let expected = generator.nextIntegerFrames(frames)
        XCTAssertEqual(TapProbeFixtures.storePacked(expected, bits: 32), [UInt8](sourcePacked))

        let ring = PCMRingBuffer(capacitySeconds: 2, format: format)
        ring.setMode(.hold)
        ring.write(sourcePacked)
        let want = frames * format.bytesPerFrame
        XCTAssertEqual(ring.availableBytes, want)
        let packed = [UInt8](ring.read(maxLength: want))
        XCTAssertEqual(packed, [UInt8](sourcePacked))

        let layout = DACIntegerLayout.make()
        withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 4, layout: layout)
            }
            let out = Array(UnsafeBufferPointer(start: dest, count: packed.count))
            XCTAssertEqual(out, packed, "int32 DAC memcpy must keep packed bytes")
            for i in 0..<expected.count {
                XCTAssertEqual(DACIntegerFill.readClient(dest, index: i, layout: layout), expected[i], "int32 DAC client sample \(i)")
            }
        }
    }

    func testBitExactWAVFileLoads16And24Rejects32AndFloat() throws {
        var pcm16Gen = SyntheticTestPatternGenerator(depth: .int16)
        let pcm16 = pcm16Gen.nextPackedFrames(8)
        let wav16 = try BitExactWAVFile.load(data: makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: pcm16))
        XCTAssertEqual(wav16.format.bitDepth, 16)
        XCTAssertEqual(wav16.pcm, pcm16)
        XCTAssertEqual(wav16.durationSeconds, 8.0 / StreamFormat.cdRate, accuracy: 1e-9)

        var pcm24Gen = SyntheticTestPatternGenerator(depth: .int24)
        let pcm24 = pcm24Gen.nextPackedFrames(4)
        let wav24 = try BitExactWAVFile.load(data: makeWAV(rate: 96_000, depth: 24, pcm: pcm24))
        XCTAssertEqual(wav24.format.bitDepth, 24)
        XCTAssertEqual(wav24.format.sampleRate, 96_000, accuracy: 0.1)
        XCTAssertEqual(wav24.pcm, pcm24)
        XCTAssertEqual(wav24.durationSeconds, 4.0 / 96_000.0, accuracy: 1e-9)

        var pcm32Gen = SyntheticTestPatternGenerator(depth: .int32)
        let pcm32 = pcm32Gen.nextPackedFrames(4)
        XCTAssertThrowsError(try BitExactWAVFile.load(data: makeWAV(rate: StreamFormat.cdRateHz, depth: 32, pcm: pcm32))) { err in
            guard case BitExactWAVFile.LoadError.unsupportedDepth(32) = err else {
                return XCTFail("expected unsupportedDepth(32), got \(err)")
            }
        }

        var floatPCM = Data(count: 8 * 8)
        floatPCM.withUnsafeMutableBytes { raw in
            let f = raw.bindMemory(to: Float.self)
            for i in 0..<8 {
                f[i] = Float(i) * 0.01
            }
        }
        XCTAssertThrowsError(
            try BitExactWAVFile.load(data: makeWAV(rate: StreamFormat.cdRateHz, depth: 32, pcm: floatPCM, audioFormat: 3))
        ) { err in
            guard case BitExactWAVFile.LoadError.notIntegerPCM = err else {
                return XCTFail("expected notIntegerPCM, got \(err)")
            }
        }

        XCTAssertThrowsError(try BitExactWAVFile.load(data: makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: pcm16, channels: 1))) { err in
            guard case BitExactWAVFile.LoadError.notStereo(1) = err else {
                return XCTFail("expected notStereo, got \(err)")
            }
        }
    }
}

extension SyntheticTapPipelineTests {
    func testBitExactWAVFileLoadsWAVEFORMATEXTENSIBLE24In32() throws {
        var packed24Gen = SyntheticTestPatternGenerator(depth: .int24)
        let packed24 = packed24Gen.nextPackedFrames(8)
        let high = pad24To32(packed24, highAligned: true)
        let wavHigh = try BitExactWAVFile.load(
            data: makeWAV(
                rate: StreamFormat.cdRateHz,
                depth: 32,
                pcm: high,
                audioFormat: 0xFFFE,
                validBits: 24,
                containerBytes: 4
            )
        )
        XCTAssertEqual(wavHigh.format.bitDepth, 24)
        XCTAssertEqual(wavHigh.pcm, packed24)

        let low = pad24To32(packed24, highAligned: false)
        let wavLow = try BitExactWAVFile.load(
            data: makeWAV(
                rate: StreamFormat.dvdRateHz,
                depth: 32,
                pcm: low,
                audioFormat: 0xFFFE,
                validBits: 24,
                containerBytes: 4
            )
        )
        XCTAssertEqual(wavLow.format.bitDepth, 24)
        XCTAssertEqual(wavLow.format.sampleRate, StreamFormat.dvdRate, accuracy: 0.1)
        XCTAssertEqual(wavLow.pcm, packed24)

        var packed16Gen = SyntheticTestPatternGenerator(depth: .int16)
        let packed16 = packed16Gen.nextPackedFrames(4)
        let wavExt16 = try BitExactWAVFile.load(
            data: makeWAV(
                rate: StreamFormat.cdRateHz,
                depth: 16,
                pcm: packed16,
                audioFormat: 0xFFFE,
                validBits: 16,
                containerBytes: 2
            )
        )
        XCTAssertEqual(wavExt16.format.bitDepth, 16)
        XCTAssertEqual(wavExt16.pcm, packed16)
    }

    func testBitExactWAVFileRejectsExtensibleFloatAndTrue32() throws {
        var pcm32Gen = SyntheticTestPatternGenerator(depth: .int32)
        let pcm32 = pcm32Gen.nextPackedFrames(4)
        XCTAssertThrowsError(
            try BitExactWAVFile.load(
                data: makeWAV(
                    rate: StreamFormat.cdRateHz,
                    depth: 32,
                    pcm: pcm32,
                    audioFormat: 0xFFFE,
                    validBits: 32,
                    containerBytes: 4
                )
            )
        ) { err in
            guard case BitExactWAVFile.LoadError.unsupportedDepth(32) = err else {
                return XCTFail("expected unsupportedDepth(32), got \(err)")
            }
        }

        var floatPCM = Data(count: 8 * 8)
        floatPCM.withUnsafeMutableBytes { raw in
            let f = raw.bindMemory(to: Float.self)
            for i in 0..<8 {
                f[i] = Float(i) * 0.01
            }
        }
        XCTAssertThrowsError(
            try BitExactWAVFile.load(
                data: makeWAV(
                    rate: StreamFormat.cdRateHz,
                    depth: 32,
                    pcm: floatPCM,
                    audioFormat: 0xFFFE,
                    validBits: 32,
                    containerBytes: 4,
                    ieeeFloat: true
                )
            )
        ) { err in
            guard case BitExactWAVFile.LoadError.notIntegerPCM = err else {
                return XCTFail("expected notIntegerPCM, got \(err)")
            }
        }
    }

    func testBitExactPathListsEveryDACHopAndSkipsMusic() {
        let snap = bitExactPathSnap()
        let ids = snap.diagnosticHops().map(\.id)
        XCTAssertEqual(ids, ["source", "convert", "tap-out", "handoff", "dsp", "packed", "dac-packed", "auhal", "device", "verdict"])
        let text = snap.diagnosticText()
        XCTAssertTrue(text.contains("not Music"), text)
        XCTAssertTrue(text.contains("L=R"), text)
        XCTAssertTrue(text.contains("Music IOProc skipped"), text)
        XCTAssertTrue(text.contains("float32"), text)
        XCTAssertTrue(text.contains("DAC Packed"), text)
        XCTAssertTrue(text.contains("memcpy"), text)
        XCTAssertTrue(text.contains("USB Feature Unit"), text)
        XCTAssertTrue(text.contains("integer AUHAL memcpy"), text)
        XCTAssertFalse(text.contains("HTTP→"), text)
        let chain = snap.diagnosticDACChain()
        XCTAssertTrue(chain.contains("DAC Packed int24"), chain)
        XCTAssertTrue(chain.contains("AUHAL int24 memcpy"), chain)
        XCTAssertTrue(chain.contains("Device int24 USB"), chain)
        XCTAssertTrue(snap.diagnosticHeader().contains("Look at Quantap verdict"), snap.diagnosticHeader())
        XCTAssertFalse(snap.diagnosticHeader().contains("not ADI-2"), snap.diagnosticHeader())
        XCTAssertFalse(snap.diagnosticHasWarning())
        XCTAssertTrue(snap.quantapVerdictSummary().contains("packed integer to AUHAL"), snap.quantapVerdictSummary())
    }

    func testBitExactPathParksAlways24AndWarnsFloatAUHAL() {
        let parked = bitExactPathSnap(handoff: .int16, packed: .int16, always24: false, always24Parked: true)
        XCTAssertFalse(parked.diagnosticHasWarning())
        XCTAssertTrue(parked.diagnosticText().contains("Always-24 parked for this test"), parked.diagnosticText())

        let willPark = bitExactPathSnap(
            handoff: .int16in24,
            packed: .int16in24,
            always24: true,
            always24Parked: false,
            remaining: nil,
            active: false
        )
        XCTAssertFalse(willPark.diagnosticHasWarning(), willPark.diagnosticText())
        XCTAssertTrue(willPark.diagnosticText().contains("Play will park Always-24"), willPark.diagnosticText())

        let leaked = bitExactPathSnap(handoff: .int16in24, packed: .int16in24, always24: true)
        XCTAssertTrue(leaked.diagnosticHasWarning())
        XCTAssertTrue(leaked.diagnosticText().contains("16-bit ADI-2 Bit Test will fail"), leaked.diagnosticText())

        let declined = bitExactPathSnap(auhal: .float32, integerClient: false, integerDeclined: true)
        XCTAssertTrue(declined.diagnosticHasWarning())
        XCTAssertTrue(declined.diagnosticDACChain().contains("integer declined"), declined.diagnosticDACChain())
        XCTAssertTrue(declined.quantapVerdictSummary().contains("AUHAL integer declined"), declined.quantapVerdictSummary())
    }

    func testBitExactPathHTTPOnlyAndWAVSource() {
        let http = bitExactPathSnap(showsHTTP: true, httpSending: true, showsDAC: false)
        let ids = http.diagnosticHops().map(\.id)
        XCTAssertTrue(ids.contains("http"))
        XCTAssertTrue(ids.contains("verdict"))
        XCTAssertFalse(ids.contains("dac-packed"))
        XCTAssertTrue(http.diagnosticDACChain().contains("DAC hop not in path"))

        let wav = bitExactPathSnap(
            source: .wav(name: "bittest24.wav", formatLabel: "24-bit 96 kHz", width: .int24),
            packedRate: "96 kHz"
        )
        XCTAssertTrue(wav.diagnosticText().contains("bittest24.wav"))
        XCTAssertTrue(wav.diagnosticText().contains("not Music decode"))
        XCTAssertTrue(wav.diagnosticText().contains("loops until Stop"))
        XCTAssertTrue(wav.diagnosticHeader().contains("Bit Test Passed"), wav.diagnosticHeader())
        XCTAssertTrue(wav.diagnosticHeader().contains("FiiO KA3"), wav.diagnosticHeader())
        XCTAssertTrue(wav.diagnosticHeader().contains("Stop when locked"), wav.diagnosticHeader())

        let idle = bitExactPathSnap(remaining: nil, active: false, ingestOn: false)
        XCTAssertTrue(idle.diagnosticHeader().contains("Start ingest"), idle.diagnosticHeader())
        XCTAssertTrue(idle.diagnosticHeader().contains("Pause Music"), idle.diagnosticHeader())
        XCTAssertTrue(idle.diagnosticHeader().contains("amp or headphones"), idle.diagnosticHeader())

        let playing = bitExactPathSnap(remaining: nil, active: false, musicPlaying: true)
        XCTAssertTrue(playing.diagnosticHasWarning())
        XCTAssertTrue(playing.diagnosticHeader().contains("Music is playing"), playing.diagnosticHeader())
        XCTAssertTrue(playing.diagnosticHeader().contains("jumps onto the DAC"), playing.diagnosticHeader())
        XCTAssertFalse(BitExactMusicBanner.mayBegin(ingestOn: true, musicPlaying: true))
        XCTAssertTrue(BitExactMusicBanner.mayBegin(ingestOn: true, musicPlaying: false))
        XCTAssertEqual(
            BitExactMusicBanner.banner(active: false, ingestOn: true, musicPlaying: true)?.text,
            BitExactMusicBanner.pauseBeforePlay
        )

        let during = bitExactPathSnap()
        XCTAssertTrue(during.diagnosticHeader().contains("do not start Music"), during.diagnosticHeader())
        XCTAssertEqual(
            BitExactMusicBanner.banner(active: true, ingestOn: true, musicPlaying: false)?.text,
            BitExactMusicBanner.doNotStart
        )

        let jumped = bitExactPathSnap(musicPlaying: true)
        XCTAssertTrue(jumped.diagnosticHasWarning())
        XCTAssertTrue(jumped.diagnosticHeader().contains("MUSIC IS PLAYING"), jumped.diagnosticHeader())
        XCTAssertEqual(
            BitExactMusicBanner.banner(active: true, ingestOn: true, musicPlaying: true)?.text,
            BitExactMusicBanner.pauseBeforeStop
        )

        let decorrelated = bitExactPathSnap(source: .synthetic(depth: .int16, rateLabel: "44.1 kHz", stereo: .decorrelated))
        XCTAssertTrue(decorrelated.diagnosticText().contains("L!=R"))
    }

    func testBitExactWAVFileRoundTripsQuantapPattern() throws {
        let file = BitExactWAVFile.quantapPattern(depth: .int16, sampleRate: StreamFormat.cdRate, stereo: .decorrelated, seconds: 0.02)
        XCTAssertEqual(file.format.bitDepth, 16)
        XCTAssertGreaterThan(file.pcm.count, 0)
        let loaded = try BitExactWAVFile.load(data: file.encoded())
        XCTAssertEqual(loaded.format.bitDepth, 16)
        XCTAssertEqual(loaded.format.sampleRate, StreamFormat.cdRate, accuracy: 1)
        XCTAssertEqual(loaded.pcm, file.pcm)
        XCTAssertEqual(loaded.format.channels, 2)
        let bpf = loaded.format.bytesPerFrame
        XCTAssertGreaterThanOrEqual(loaded.pcm.count, bpf)
        var differed = false
        let frames = loaded.pcm.count / bpf
        for i in 0..<frames {
            let o = i * bpf
            if loaded.pcm[o] != loaded.pcm[o + 2] || loaded.pcm[o + 1] != loaded.pcm[o + 3] {
                differed = true
                break
            }
        }
        XCTAssertTrue(differed, "decorrelated export must differ L/R somewhere in the cycle")
        XCTAssertEqual(EngineDiagnosticModeController.quantapWAVExportSeconds, 8)
    }
}
