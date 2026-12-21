import CoreAudio
@testable import Quantap
import Testing

extension SyntheticTapPipelineTests {
    @Test func dSPBypassGuaranteesBitFidelity() throws {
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
        #expect(!(lock.dspEnabled))
        #expect(!(lock.dspABBypass))
        #expect(lock.toneABBypass)
        #expect(lock.outputVolume == 1)
        #expect(lock.allowAboveSafety)
        #expect(!(lock.outputMuted))
        #expect(lock.duration == 5)
        #expect(EngineDiagnosticModeController.needsPackedPipeRebuild(from: snapshot))
        #expect(EngineDiagnosticModeController.needsDSPKernelRebuild(from: snapshot))
        #expect(EngineDiagnosticModeController.volumeNeedsFullScale(from: snapshot))
        #expect(EngineDiagnosticModeController.clampedDuration(1) == 5)
        #expect(EngineDiagnosticModeController.clampedDuration(8) == 8)
        #expect(EngineDiagnosticModeController.clampedDuration(30) == 10)
        #expect(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 4) == EngineDiagnosticModeController.wavSafetyCap)
        #expect(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 0.5) == EngineDiagnosticModeController.wavSafetyCap)
        #expect(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 40) == EngineDiagnosticModeController.wavSafetyCap)
        #expect(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 0) == EngineDiagnosticModeController.wavSafetyCap)
        let wavLock = EngineDiagnosticModeController.lock(from: snapshot, duration: EngineDiagnosticModeController.wavSafetyCap)
        #expect(wavLock.duration == 120)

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
        #expect(EngineDiagnosticModeController.syntheticSafetyCap == 30)
        #expect(EngineDiagnosticModeController.wavSafetyCap == 120)
        #expect(EngineDiagnosticModeController.needsPackedPipeRebuild(from: always24Only))
        #expect(!(EngineDiagnosticModeController.needsDSPKernelRebuild(from: always24Only)))
        #expect(!(EngineDiagnosticModeController.volumeNeedsFullScale(from: always24Only)))

        let frames = 64
        var generator = SyntheticTestPatternGenerator(depth: .int24, sampleRate: StreamFormat.cdRate)
        let packed = generator.nextPackedFrames(frames)
        generator.reset()
        let expected = generator.nextIntegerFrames(frames)
        #expect(TapProbeFixtures.storePacked(expected, bits: 24) == [UInt8](packed))
        let converter = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 24
        )
        let planar = try converter.convertPacked(packed, frames: frames)
        let tapL = TapProbeFixtures.liveConvertInt24(planar.left)
        let tapR = TapProbeFixtures.liveConvertInt24(planar.right)
        for i in 0..<frames {
            #expect(tapL[i] == expected[i * 2])
            #expect(tapR[i] == expected[i * 2 + 1])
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
        #expect(shaped != [UInt8](packed), "HP-TPDF last stage must not be the bit-exact TAP pack")
    }

    @Test func test16BitPatternRoundTrip() throws {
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
            #expect(recovered[i] == Int16(clamping: expected[i * 2]))
        }
    }

    @Test func convertAndPackFits192kHzHALBlockDeadline() throws {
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
        #expect(TapProbeFixtures.storePacked(TapProbeFixtures.zipChannels(i32L, i32R), bits: 24) == [UInt8](packed))
        #expect(Double(best) < budgetNs, "512-frame convert+pack must fit a 192 kHz HAL period (\(budgetNs / 1_000_000) ms); best=\(Double(best) / 1_000_000) ms")
    }

    /// True int32 cannot survive float TAP (24-bit mantissa). Prove generator →
    /// packed ring → DAC client without the float hop.
    @Test func test32BitSyntheticPatternIsBitPerfectThroughRingAndDACClient() {
        let frames = 512
        let hz = StreamFormat.cdRate
        let format = StreamFormat(sampleRate: hz, bitDepth: 32, channels: 2)
        var generator = SyntheticTestPatternGenerator(depth: .int32, sampleRate: hz)
        let sourcePacked = generator.nextPackedFrames(frames)
        generator.reset()
        let expected = generator.nextIntegerFrames(frames)
        #expect(TapProbeFixtures.storePacked(expected, bits: 32) == [UInt8](sourcePacked))

        let ring = PCMRingBuffer(capacitySeconds: 2, format: format)
        ring.setMode(.hold)
        ring.write(sourcePacked)
        let want = frames * format.bytesPerFrame
        #expect(ring.availableBytes == want)
        let packed = [UInt8](ring.read(maxLength: want))
        #expect(packed == [UInt8](sourcePacked))

        let layout = DACIntegerLayout.make()
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: 4) { abl, dest in
            packed.withUnsafeBufferPointer { src in
                _ = DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: 4, layout: layout)
            }
            let out = Array(UnsafeBufferPointer(start: dest, count: packed.count))
            #expect(out == packed, "int32 DAC memcpy must keep packed bytes")
            for i in 0..<expected.count {
                #expect(DACIntegerFill.readClient(dest, index: i, layout: layout) == expected[i], "int32 DAC client sample \(i)")
            }
        }
    }

    @Test func bitExactWAVFileLoads16And24Rejects32AndFloat() throws {
        var pcm16Gen = SyntheticTestPatternGenerator(depth: .int16)
        let pcm16 = pcm16Gen.nextPackedFrames(8)
        let wav16 = try BitExactWAVFile.load(data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: pcm16))
        #expect(wav16.format.bitDepth == 16)
        #expect(wav16.pcm == pcm16)
        #expect(abs((wav16.durationSeconds) - (8.0 / StreamFormat.cdRate)) <= 1e-9)

        var pcm24Gen = SyntheticTestPatternGenerator(depth: .int24)
        let pcm24 = pcm24Gen.nextPackedFrames(4)
        let wav24 = try BitExactWAVFile.load(data: AudioTestHelpers.makeWAV(rate: 96_000, depth: 24, pcm: pcm24))
        #expect(wav24.format.bitDepth == 24)
        #expect(abs((wav24.format.sampleRate) - 96_000) <= 0.1)
        #expect(wav24.pcm == pcm24)
        #expect(abs((wav24.durationSeconds) - (4.0 / 96_000.0)) <= 1e-9)

        var pcm32Gen = SyntheticTestPatternGenerator(depth: .int32)
        let pcm32 = pcm32Gen.nextPackedFrames(4)
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 32, pcm: pcm32))
        }) {
            guard case BitExactWAVFile.LoadError.unsupportedDepth(32) = err else {
                Issue.record("expected unsupportedDepth(32), got \(err)")
                return
            }
        }

        var floatPCM = Data(count: 8 * 8)
        floatPCM.withUnsafeMutableBytes { raw in
            let f = raw.bindMemory(to: Float.self)
            for i in 0..<8 {
                f[i] = Float(i) * 0.01
            }
        }
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 32, pcm: floatPCM, audioFormat: 3))
        }) {
            guard case BitExactWAVFile.LoadError.notIntegerPCM = err else {
                Issue.record("expected notIntegerPCM, got \(err)")
                return
            }
        }

        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: pcm16, channels: 1))
        }) {
            guard case BitExactWAVFile.LoadError.notStereo(1) = err else {
                Issue.record("expected notStereo, got \(err)")
                return
            }
        }
    }
}

extension SyntheticTapPipelineTests {
    @Test func bitExactWAVFileLoadsWAVEFORMATEXTENSIBLE24In32() throws {
        var packed24Gen = SyntheticTestPatternGenerator(depth: .int24)
        let packed24 = packed24Gen.nextPackedFrames(8)
        let high = pad24To32(packed24, highAligned: true)
        let wavHigh = try BitExactWAVFile.load(
            data: AudioTestHelpers.makeWAV(
                rate: StreamFormat.cdRateHz,
                depth: 32,
                pcm: high,
                audioFormat: 0xFFFE,
                validBits: 24,
                containerBytes: 4
            )
        )
        #expect(wavHigh.format.bitDepth == 24)
        #expect(wavHigh.pcm == packed24)

        let low = pad24To32(packed24, highAligned: false)
        let wavLow = try BitExactWAVFile.load(
            data: AudioTestHelpers.makeWAV(
                rate: StreamFormat.dvdRateHz,
                depth: 32,
                pcm: low,
                audioFormat: 0xFFFE,
                validBits: 24,
                containerBytes: 4
            )
        )
        #expect(wavLow.format.bitDepth == 24)
        #expect(abs((wavLow.format.sampleRate) - (StreamFormat.dvdRate)) <= 0.1)
        #expect(wavLow.pcm == packed24)

        var packed16Gen = SyntheticTestPatternGenerator(depth: .int16)
        let packed16 = packed16Gen.nextPackedFrames(4)
        let wavExt16 = try BitExactWAVFile.load(
            data: AudioTestHelpers.makeWAV(
                rate: StreamFormat.cdRateHz,
                depth: 16,
                pcm: packed16,
                audioFormat: 0xFFFE,
                validBits: 16,
                containerBytes: 2
            )
        )
        #expect(wavExt16.format.bitDepth == 16)
        #expect(wavExt16.pcm == packed16)
    }

    @Test func bitExactWAVFileRejectsExtensibleFloatAndTrue32() {
        var pcm32Gen = SyntheticTestPatternGenerator(depth: .int32)
        let pcm32 = pcm32Gen.nextPackedFrames(4)
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(
                data: AudioTestHelpers.makeWAV(
                    rate: StreamFormat.cdRateHz,
                    depth: 32,
                    pcm: pcm32,
                    audioFormat: 0xFFFE,
                    validBits: 32,
                    containerBytes: 4
                )
            )
        }) {
            guard case BitExactWAVFile.LoadError.unsupportedDepth(32) = err else {
                Issue.record("expected unsupportedDepth(32), got \(err)")
                return
            }
        }

        var floatPCM = Data(count: 8 * 8)
        floatPCM.withUnsafeMutableBytes { raw in
            let f = raw.bindMemory(to: Float.self)
            for i in 0..<8 {
                f[i] = Float(i) * 0.01
            }
        }
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(
                data: AudioTestHelpers.makeWAV(
                    rate: StreamFormat.cdRateHz,
                    depth: 32,
                    pcm: floatPCM,
                    audioFormat: 0xFFFE,
                    validBits: 32,
                    containerBytes: 4,
                    ieeeFloat: true
                )
            )
        }) {
            guard case BitExactWAVFile.LoadError.notIntegerPCM = err else {
                Issue.record("expected notIntegerPCM, got \(err)")
                return
            }
        }
    }

    @Test func bitExactPathListsEveryDACHopAndSkipsMusic() {
        let snap = AudioTestHelpers.bitExactPathSnap()
        let ids = snap.diagnosticHops().map(\.id)
        #expect(ids == ["source", "convert", "tap-out", "handoff", "dsp", "packed", "dac-packed", "auhal", "device", "verdict"])
        let text = snap.diagnosticText()
        #expect(text.contains("not Music"), "\(text)")
        #expect(text.contains("L=R"), "\(text)")
        #expect(text.contains("Music IOProc skipped"), "\(text)")
        #expect(text.contains("float32"), "\(text)")
        #expect(text.contains("DAC Packed"), "\(text)")
        #expect(text.contains("memcpy"), "\(text)")
        #expect(text.contains("USB Feature Unit"), "\(text)")
        #expect(text.contains("direct integer (unity gain)"), "\(text)")
        #expect(!(text.contains("HTTP→")), "\(text)")
        let chain = snap.diagnosticDACChain()
        #expect(chain.contains("DAC Packed int24"), "\(chain)")
        #expect(chain.contains("AUHAL int24 direct integer"), "\(chain)")
        #expect(chain.contains("Device int24 USB"), "\(chain)")
        #expect(snap.diagnosticHeader().contains("Look at Quantap verdict"), "\(snap.diagnosticHeader())")
        #expect(!(snap.diagnosticHeader().contains("not ADI-2")), "\(snap.diagnosticHeader())")
        #expect(!(snap.diagnosticHasWarning()))
        #expect(snap.quantapVerdictSummary().contains("direct integer PCM (unity gain)"), "\(snap.quantapVerdictSummary())")
    }

    @Test func bitExactPathParksAlways24AndWarnsFloatAUHAL() {
        let parked = AudioTestHelpers.bitExactPathSnap(handoff: .int16, packed: .int16, always24: false, always24Parked: true)
        #expect(!(parked.diagnosticHasWarning()))
        #expect(parked.diagnosticText().contains("Always-24 paused for this test"), "\(parked.diagnosticText())")

        let willPark = AudioTestHelpers.bitExactPathSnap(
            handoff: .int16in24,
            packed: .int16in24,
            always24: true,
            always24Parked: false,
            remaining: nil,
            active: false
        )
        #expect(!(willPark.diagnosticHasWarning()), "\(willPark.diagnosticText())")
        #expect(willPark.diagnosticText().contains("Always-24 is paused during 16-bit tests"), "\(willPark.diagnosticText())")

        let leaked = AudioTestHelpers.bitExactPathSnap(handoff: .int16in24, packed: .int16in24, always24: true)
        #expect(leaked.diagnosticHasWarning())
        #expect(leaked.diagnosticText().contains("16-bit bit tests will fail"), "\(leaked.diagnosticText())")

        let declined = AudioTestHelpers.bitExactPathSnap(auhal: .float32, integerClient: false, integerDeclined: true)
        #expect(declined.diagnosticHasWarning())
        #expect(declined.diagnosticDACChain().contains("integer unsupported"), "\(declined.diagnosticDACChain())")
        #expect(declined.quantapVerdictSummary().contains("DAC integer unsupported"), "\(declined.quantapVerdictSummary())")
    }

    @Test func bitExactPathHTTPOnlyAndWAVSource() {
        let http = AudioTestHelpers.bitExactPathSnap(showsHTTP: true, httpSending: true, showsDAC: false)
        let ids = http.diagnosticHops().map(\.id)
        #expect(ids.contains("http"))
        #expect(ids.contains("verdict"))
        #expect(!(ids.contains("dac-packed")))
        #expect(http.diagnosticDACChain().contains("DAC hop not in path"))

        let wav = AudioTestHelpers.bitExactPathSnap(
            source: .wav(name: "bittest24.wav", formatLabel: "24-bit 96 kHz", width: .int24),
            packedRate: "96 kHz"
        )
        #expect(wav.diagnosticText().contains("bittest24.wav"))
        #expect(wav.diagnosticText().contains("not Music decode"))
        #expect(wav.diagnosticText().contains("loops until Stop"))
        #expect(wav.diagnosticHeader().contains("Bit Test Passed"), "\(wav.diagnosticHeader())")
        #expect(wav.diagnosticHeader().contains("FiiO KA3"), "\(wav.diagnosticHeader())")
        #expect(wav.diagnosticHeader().contains("Stop when locked"), "\(wav.diagnosticHeader())")

        let idle = AudioTestHelpers.bitExactPathSnap(remaining: nil, active: false, ingestOn: false)
        #expect(idle.diagnosticHeader().contains("Start ingest"), "\(idle.diagnosticHeader())")
        #expect(idle.diagnosticHeader().contains("Pause Music"), "\(idle.diagnosticHeader())")
        #expect(idle.diagnosticHeader().contains("amp or headphones"), "\(idle.diagnosticHeader())")

        let playing = AudioTestHelpers.bitExactPathSnap(remaining: nil, active: false, musicPlaying: true)
        #expect(playing.diagnosticHasWarning())
        #expect(playing.diagnosticHeader().contains("Music is playing"), "\(playing.diagnosticHeader())")
        #expect(playing.diagnosticHeader().contains("jumps onto the DAC"), "\(playing.diagnosticHeader())")
        #expect(!(BitExactMusicBanner.mayBegin(ingestOn: true, musicPlaying: true)))
        #expect(BitExactMusicBanner.mayBegin(ingestOn: true, musicPlaying: false))
        #expect(BitExactMusicBanner.banner(active: false, ingestOn: true, musicPlaying: true)?.text == BitExactMusicBanner.pauseBeforePlay)

        let during = AudioTestHelpers.bitExactPathSnap()
        #expect(during.diagnosticHeader().contains("do not start Music"), "\(during.diagnosticHeader())")
        #expect(BitExactMusicBanner.banner(active: true, ingestOn: true, musicPlaying: false)?.text == BitExactMusicBanner.doNotStart)

        let jumped = AudioTestHelpers.bitExactPathSnap(musicPlaying: true)
        #expect(jumped.diagnosticHasWarning())
        #expect(jumped.diagnosticHeader().contains("MUSIC IS PLAYING"), "\(jumped.diagnosticHeader())")
        #expect(BitExactMusicBanner.banner(active: true, ingestOn: true, musicPlaying: true)?.text == BitExactMusicBanner.pauseBeforeStop)

        let decorrelated = AudioTestHelpers.bitExactPathSnap(source: .synthetic(depth: .int16, rateLabel: "44.1 kHz", stereo: .decorrelated))
        #expect(decorrelated.diagnosticText().contains("L!=R"))
    }

    @Test func bitExactWAVFileRoundTripsQuantapPattern() throws {
        let file = BitExactWAVFile.quantapPattern(depth: .int16, sampleRate: StreamFormat.cdRate, stereo: .decorrelated, seconds: 0.02)
        #expect(file.format.bitDepth == 16)
        #expect(file.pcm.count > 0)
        let loaded = try BitExactWAVFile.load(data: file.encoded())
        #expect(loaded.format.bitDepth == 16)
        #expect(abs((loaded.format.sampleRate) - (StreamFormat.cdRate)) <= 1)
        #expect(loaded.pcm == file.pcm)
        #expect(loaded.format.channels == 2)
        let bpf = loaded.format.bytesPerFrame
        #expect(loaded.pcm.count >= bpf)
        var differed = false
        let frames = loaded.pcm.count / bpf
        for i in 0..<frames {
            let o = i * bpf
            if loaded.pcm[o] != loaded.pcm[o + 2] || loaded.pcm[o + 1] != loaded.pcm[o + 3] {
                differed = true
                break
            }
        }
        #expect(differed, "decorrelated export must differ L/R somewhere in the cycle")
        #expect(EngineDiagnosticModeController.quantapWAVExportSeconds == 8)
    }
}
