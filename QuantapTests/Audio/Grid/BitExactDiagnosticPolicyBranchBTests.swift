import CoreAudio
@testable import Quantap
import XCTest

extension BitExactDiagnosticPolicyTests {
    func testGeneratorZeroFramesResetIdenticalAndClamp() {
        var gen = SyntheticTestPatternGenerator(depth: .int16, stereo: .identical)
        XCTAssertEqual(gen.nextPackedFrames(0).count, 0)
        XCTAssertEqual(gen.nextPackedFrames(-3).count, 0)
        XCTAssertEqual(gen.nextIntegerFrames(0).count, 0)
        let first = gen.nextIntegerFrames(4)
        gen.reset()
        XCTAssertEqual(gen.nextIntegerFrames(4), first)
        var packedGen = SyntheticTestPatternGenerator(depth: .int16, stereo: .identical)
        let packed = packedGen.nextPackedFrames(16)
        for i in 0..<16 {
            XCTAssertEqual(packed[i * 4], packed[i * 4 + 2], "identical L=R byte 0 frame \(i)")
            XCTAssertEqual(packed[i * 4 + 1], packed[i * 4 + 3], "identical L=R byte 1 frame \(i)")
        }
        var bytes = [UInt8](repeating: 0, count: 2)
        bytes.withUnsafeMutableBufferPointer { buf in
            SyntheticTestPatternGenerator.storePacked(40_000, bits: .int16, dest: buf.baseAddress!)
        }
        XCTAssertEqual(bytes, [0xFF, 0x7F])
        XCTAssertEqual(SyntheticTestPatternGenerator.lfsr16(count: 0).count, 0)
        XCTAssertEqual(SyntheticTestPatternGenerator.lfsr16(count: 3, seed: 0).count, 3)
        XCTAssertEqual(SyntheticTestPatternGenerator.lfsr24(count: 0).count, 0)
        XCTAssertEqual(SyntheticTestPatternGenerator.lfsr24(count: 2, seed: 0).count, 2)
        XCTAssertEqual(SyntheticTestPatternGenerator.lfsr32(count: 1, seed: 0).count, 1)
        XCTAssertEqual(TapProbeFixtures.liveConvertInt16([]), [])
        XCTAssertEqual(TapProbeFixtures.liveConvertInt24([]), [])
        XCTAssertEqual(TapProbeFixtures.storePacked16([1, -1]), [0x01, 0x00, 0xFF, 0xFF])
    }

    func testLoadErrorDescriptions() {
        XCTAssertEqual(BitExactWAVFile.LoadError.unreadable.errorDescription, "Could not read the WAV file.")
        XCTAssertEqual(BitExactWAVFile.LoadError.notWAV.errorDescription, "Not a RIFF/WAVE file.")
        XCTAssertEqual(BitExactWAVFile.LoadError.notIntegerPCM.errorDescription, "WAV must be integer PCM (not float).")
        XCTAssertEqual(BitExactWAVFile.LoadError.notStereo(1).errorDescription, "WAV must be stereo (got 1 channel(s)).")
        XCTAssertEqual(BitExactWAVFile.LoadError.notStereo(6).errorDescription, "WAV must be stereo (got 6 channel(s)).")
        XCTAssertTrue(BitExactWAVFile.LoadError.unsupportedDepth(32).errorDescription?.contains("32-bit WAV") == true)
        XCTAssertEqual(BitExactWAVFile.LoadError.empty.errorDescription, "WAV has no PCM samples.")
    }

    func testWAVLoadRejectsGarbageEmptyTruncatedAndOddFormats() throws {
        XCTAssertThrowsError(try BitExactWAVFile.load(data: Data(repeating: 0, count: 12))) { err in
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                return XCTFail("short file must be notWAV, got \(err)")
            }
        }
        XCTAssertThrowsError(try BitExactWAVFile.load(data: Data("not a wave file............".utf8))) { err in
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                return XCTFail("expected notWAV, got \(err)")
            }
        }
        var riffAVI = Data("RIFF".utf8)
        riffAVI.append(contentsOf: [0, 0, 0, 0])
        riffAVI.append(contentsOf: "AVI ".utf8)
        riffAVI.append(contentsOf: Data(repeating: 0, count: 32))
        XCTAssertThrowsError(try BitExactWAVFile.load(data: riffAVI)) { err in
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                return XCTFail("AVI must be notWAV, got \(err)")
            }
        }

        var pcm16Gen = SyntheticTestPatternGenerator(depth: .int16)
        let pcm16 = pcm16Gen.nextPackedFrames(4)
        XCTAssertThrowsError(try BitExactWAVFile.load(data: makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: pcm16, fmtSize: 8))) { err in
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                return XCTFail("tiny fmt must be notWAV, got \(err)")
            }
        }
        XCTAssertThrowsError(
            try BitExactWAVFile.load(
                data: makeWAV(
                    rate: StreamFormat.cdRateHz,
                    depth: 16,
                    pcm: pcm16,
                    audioFormat: 0xFFFE,
                    validBits: 16,
                    containerBytes: 2,
                    fmtSize: 20
                )
            )
        ) { err in
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                return XCTFail("short extensible fmt must be notWAV, got \(err)")
            }
        }
        XCTAssertThrowsError(
            try BitExactWAVFile.load(
                data: makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: pcm16, audioFormat: 6)
            )
        ) { err in
            guard case BitExactWAVFile.LoadError.notIntegerPCM = err else {
                return XCTFail("A-law must be notIntegerPCM, got \(err)")
            }
        }
        XCTAssertThrowsError(try BitExactWAVFile.load(data: makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: Data()))) { err in
            guard case BitExactWAVFile.LoadError.empty = err else {
                return XCTFail("empty data chunk must be empty, got \(err)")
            }
        }
        XCTAssertThrowsError(try BitExactWAVFile.load(data: makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: Data([0x00])))) { err in
            guard case BitExactWAVFile.LoadError.empty = err else {
                return XCTFail("unaligned leftover must be empty, got \(err)")
            }
        }
        XCTAssertThrowsError(try BitExactWAVFile.load(data: makeWAVFmtOnly(rate: StreamFormat.cdRateHz, depth: 16))) { err in
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                return XCTFail("fmt without data must be notWAV, got \(err)")
            }
        }
        var pcm32Gen = SyntheticTestPatternGenerator(depth: .int32)
        let pcm32 = pcm32Gen.nextPackedFrames(2)
        XCTAssertThrowsError(try BitExactWAVFile.load(data: makeWAV(rate: StreamFormat.cdRateHz, depth: 32, pcm: pcm32))) { err in
            guard case BitExactWAVFile.LoadError.unsupportedDepth(32) = err else {
                return XCTFail("32-bit must be unsupportedDepth(32), got \(err)")
            }
        }

        let loaded = try BitExactWAVFile.load(
            data: makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: pcm16, extraOddList: true)
        )
        XCTAssertEqual(loaded.pcm, pcm16)

        let extraByte = pcm16 + Data([0x99])
        let trimmed = try BitExactWAVFile.load(
            data: makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: extraByte)
        )
        XCTAssertEqual(trimmed.pcm, pcm16)

        XCTAssertEqual(BitExactWAVFile(format: StreamFormat.fallback, pcm: Data()).durationSeconds, 0)
    }

    func testWAVLoadURLUnreadableAndRoundTrip() throws {
        XCTAssertThrowsError(try BitExactWAVFile.load(url: URL(fileURLWithPath: "/no/such/quantap-bitexact-\(UUID().uuidString).wav"))) { err in
            guard case BitExactWAVFile.LoadError.unreadable = err else {
                return XCTFail("missing path must be unreadable, got \(err)")
            }
        }
        var pcmGen = SyntheticTestPatternGenerator(depth: .int24)
        let pcm = pcmGen.nextPackedFrames(8)
        let encoded = BitExactWAVFile.encode(
            format: StreamFormat.live(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2),
            pcm: pcm
        )
        let dir = FileManager.default.temporaryDirectory
        let url = dir.appendingPathComponent("quantap-bittest-\(UUID().uuidString).wav")
        try encoded.write(to: url)
        defer { try? FileManager.default.removeItem(at: url) }
        let loaded = try BitExactWAVFile.load(url: url)
        XCTAssertEqual(loaded.format.bitDepth, 24)
        XCTAssertEqual(loaded.pcm, pcm)
        XCTAssertEqual(loaded.encoded(), encoded)
        XCTAssertEqual(loaded.durationSeconds, 8.0 / StreamFormat.cdRate, accuracy: 1e-9)
    }

    func testQuantapPatternCapsSecondsCoercesInt32AndRoundTrips() throws {
        let identical = BitExactWAVFile.quantapPattern(
            depth: .int24,
            sampleRate: StreamFormat.cdRate,
            stereo: .identical,
            seconds: 0.02
        )
        XCTAssertEqual(identical.format.bitDepth, 24)
        let loaded = try BitExactWAVFile.load(data: identical.encoded())
        XCTAssertEqual(loaded.pcm, identical.pcm)
        let bpf = identical.format.bytesPerFrame
        XCTAssertGreaterThanOrEqual(identical.pcm.count, bpf * 2)
        var same = true
        let frames = identical.pcm.count / bpf
        for i in 0..<min(frames, 32) {
            let o = i * bpf
            if identical.pcm[o] != identical.pcm[o + 3]
                || identical.pcm[o + 1] != identical.pcm[o + 4]
                || identical.pcm[o + 2] != identical.pcm[o + 5] {
                same = false
                break
            }
        }
        XCTAssertTrue(same, "identical 24-bit export must match L/R packed bytes")

        let coerced = BitExactWAVFile.quantapPattern(depth: .int32, sampleRate: StreamFormat.cdRate, stereo: .identical, seconds: 0.01)
        XCTAssertEqual(coerced.format.bitDepth, 24)

        let capped = BitExactWAVFile.quantapPattern(depth: .int16, sampleRate: StreamFormat.cdRate, stereo: .identical, seconds: 40)
        XCTAssertEqual(capped.pcm.count, 30 * StreamFormat.cdRateHz * 4)

        let fallback = BitExactWAVFile.quantapPattern(depth: .int16, sampleRate: StreamFormat.cdRate, stereo: .identical, seconds: 0)
        XCTAssertEqual(
            fallback.pcm.count,
            Int((EngineDiagnosticModeController.quantapWAVExportSeconds * StreamFormat.cdRate).rounded(.up)) * 4
        )
        let nanSec = BitExactWAVFile.quantapPattern(depth: .int16, sampleRate: StreamFormat.cdRate, stereo: .identical, seconds: .nan)
        XCTAssertEqual(nanSec.pcm.count, fallback.pcm.count)
    }

    func testPackedIntegerPCM16In32AndUnsupportedContainer() throws {
        var packed16Gen = SyntheticTestPatternGenerator(depth: .int16)
        let packed16 = packed16Gen.nextPackedFrames(4)
        var high = Data()
        packed16.withUnsafeBytes { raw in
            let p = raw.bindMemory(to: UInt8.self)
            for i in 0..<(packed16.count / 2) {
                high.append(0)
                high.append(0)
                high.append(p[i * 2])
                high.append(p[i * 2 + 1])
            }
        }
        XCTAssertEqual(try BitExactWAVFile.packedIntegerPCM(high, channels: 2, containerBytes: 4, validBits: 16), packed16)
        var low = Data()
        packed16.withUnsafeBytes { raw in
            let p = raw.bindMemory(to: UInt8.self)
            for i in 0..<(packed16.count / 2) {
                low.append(p[i * 2])
                low.append(p[i * 2 + 1])
                low.append(0x11)
                low.append(0x22)
            }
        }
        XCTAssertEqual(try BitExactWAVFile.packedIntegerPCM(low, channels: 2, containerBytes: 4, validBits: 16), packed16)
        XCTAssertEqual(try BitExactWAVFile.packedIntegerPCM(packed16, channels: 2, containerBytes: 2, validBits: 16), packed16)
        XCTAssertThrowsError(try BitExactWAVFile.packedIntegerPCM(Data(count: 6), channels: 2, containerBytes: 3, validBits: 16)) { err in
            guard case BitExactWAVFile.LoadError.unsupportedDepth(24) = err else {
                return XCTFail("3-byte 16-bit container must be unsupportedDepth(24), got \(err)")
            }
        }
        XCTAssertThrowsError(try BitExactWAVFile.packedIntegerPCM(Data(), channels: 2, containerBytes: 4, validBits: 24)) { err in
            guard case BitExactWAVFile.LoadError.empty = err else {
                return XCTFail("empty 24-in-32 must be empty, got \(err)")
            }
        }
    }
}

extension BitExactDiagnosticPolicyTests {
    func testPlayQuantapTestChromeLabel() {
        XCTAssertEqual(BitExactPlayChrome.allCases.count, 1)
        XCTAssertEqual(BitExactPlayChrome.playQuantapTest.label, "Play Quantap Test")
        XCTAssertEqual(BitExactPlayChrome.playQuantapTest.label, "Play Quantap Test")
        for chrome in BitExactPlayChrome.allCases {
            XCTAssertEqual(chrome.label, "Play Quantap Test")
            XCTAssertFalse(chrome.label.isEmpty)
            XCTAssertNotEqual(chrome.label, "Play Quantap")
            XCTAssertTrue(chrome.label.hasPrefix("Play Quantap"))
            XCTAssertTrue(chrome.label.hasSuffix("Test"))
        }
    }

    func testHeaderCoversIdleActiveWAVAndMusic() {
        XCTAssertTrue(snap(remaining: nil, active: false, ingestOn: false).diagnosticHeader().contains("Start ingest, then Play"))
        let idlePlaying = snap(remaining: nil, active: false, musicPlaying: true)
        let idlePlayingHeader = idlePlaying.diagnosticHeader()
        XCTAssertTrue(idlePlayingHeader.contains(BitExactMusicBanner.pauseBeforePlay))
        XCTAssertTrue(idlePlayingHeader.contains(BitExactListenSafety.short))
        XCTAssertTrue(idlePlaying.diagnosticHasWarning())

        let ready = snap(remaining: nil, active: false)
        XCTAssertTrue(ready.diagnosticHeader().contains(BitExactListenSafety.short))
        XCTAssertTrue(ready.diagnosticHeader().contains("Pause Music"))

        let during = snap()
        XCTAssertTrue(during.diagnosticHeader().contains("Look at Quantap verdict"))
        XCTAssertFalse(during.diagnosticHeader().contains("not ADI-2"))
        XCTAssertTrue(during.diagnosticHeader().contains("4 s cap"))
        XCTAssertTrue(during.diagnosticHeader().contains("do not start Music"))

        let jumped = snap(musicPlaying: true)
        XCTAssertTrue(jumped.diagnosticHeader().contains("MUSIC IS PLAYING"))
        XCTAssertTrue(jumped.diagnosticHasWarning())

        let wav = snap(
            source: .wav(name: "rme.wav", formatLabel: "24-bit 96 kHz", width: .int24),
            packedRate: "96 kHz",
            remaining: nil
        )
        let wavHeader = wav.diagnosticHeader()
        XCTAssertTrue(wavHeader.contains("Bit Test Passed"), wavHeader)
        XCTAssertTrue(wavHeader.contains("Stop when locked"), wavHeader)
        XCTAssertTrue(wavHeader.contains("FiiO KA3"), wavHeader)
        XCTAssertTrue(wavHeader.contains("Stop anytime"), wavHeader)

        let nameless = snap(source: .wav(name: "x.wav", formatLabel: "16-bit", width: .int16), deviceName: "—")
        XCTAssertTrue(nameless.diagnosticHeader().contains("the DAC"))
        let blank = snap(source: .wav(name: "x.wav", formatLabel: "16-bit", width: .int16), deviceName: "   ")
        XCTAssertTrue(blank.diagnosticHeader().contains("the DAC"))
        let empty = snap(source: .wav(name: "x.wav", formatLabel: "16-bit", width: .int16), deviceName: "")
        XCTAssertTrue(empty.diagnosticHeader().contains("the DAC"))
    }

    func testDACChainIntegerDeclinedFloatUSBAndHTTP() {
        let integer = snap().diagnosticDACChain()
        XCTAssertTrue(integer.contains("DAC Packed int24 44.1 kHz"))
        XCTAssertTrue(integer.contains("AUHAL int24 memcpy gain 1"))
        XCTAssertTrue(integer.contains("Device int24 USB Feature Unit 0 dBFS"))

        let software = snap(usbVolume: false).diagnosticDACChain()
        XCTAssertTrue(software.contains("Device int24 software PCM 1"), software)

        let declined =
            snap(auhal: .float32, integerClient: false, integerDeclined: true)
                .diagnosticDACChain()
        XCTAssertTrue(declined.contains("integer declined"), declined)

        let floatClient =
            snap(auhal: .float32, integerClient: false, integerDeclined: false)
                .diagnosticDACChain()
        XCTAssertTrue(floatClient.contains("AUHAL float32"), floatClient)
        XCTAssertFalse(floatClient.contains("memcpy"), floatClient)
        XCTAssertFalse(floatClient.contains("declined"), floatClient)

        XCTAssertEqual(snap(showsHTTP: true, showsDAC: false).diagnosticDACChain(), "HTTP→ int24 44.1 kHz · DAC hop not in path")
        XCTAssertEqual(snap(showsDAC: false).diagnosticDACChain(), "No DAC / HTTP hop armed — Start ingest first")
    }

    func testHopsCoverDSPHTTPIdleTapOutAndAlways24() {
        XCTAssertEqual(
            snap().diagnosticHops().map(\.id),
            ["source", "convert", "tap-out", "handoff", "dsp", "packed", "dac-packed", "auhal", "device", "verdict"]
        )
        XCTAssertEqual(snap(), snap())

        let both = snap(showsHTTP: true, httpSending: true)
        XCTAssertEqual(
            both.diagnosticHops().map(\.id),
            [
                "source", "convert", "tap-out", "handoff", "dsp", "packed",
                "http", "dac-packed", "auhal", "device", "verdict",
            ]
        )
        XCTAssertTrue(hop(both, "http").detail.contains("same packed PCM"))

        let httpIdle = snap(showsHTTP: true, httpSending: false, showsDAC: false)
        XCTAssertTrue(hop(httpIdle, "http").detail.contains("idle — not sending"))
        XCTAssertEqual(hop(httpIdle, "dac").width, "—")
        XCTAssertTrue(hop(httpIdle, "dac").detail.contains("HTTP only"))

        let noPath = snap(showsDAC: false)
        XCTAssertEqual(hop(noPath, "dac").detail, "not in path")

        let dspOn = snap(dspOn: true)
        XCTAssertTrue(hop(dspOn, "dsp").warning)
        XCTAssertEqual(hop(dspOn, "dsp").width, HopWidth.float64.label)
        XCTAssertTrue(hop(dspOn, "dsp").detail.contains("not bit-perfect Source"))
        XCTAssertTrue(dspOn.diagnosticHasWarning())
        XCTAssertEqual(hop(snap(), "dsp").width, "—")
        XCTAssertTrue(hop(snap(), "dsp").detail.contains("off · Source words"))

        XCTAssertTrue(hop(snap(), "tap-out").detail.contains("grid vote"))
        XCTAssertFalse(hop(snap(), "tap-out").detail.contains("not ADI-2"))
        XCTAssertEqual(
            hop(snap(), "tap-out").caption,
            CaptureChrome.GridVoteHop.hopTitle,
            "Diagnostics grid-vote hop caption is Source Out"
        )
        XCTAssertNotEqual(
            hop(snap(), "tap-out").caption,
            CaptureChrome.GridVoteHop.gridAlias,
            "TAP Out must not compete as Diagnostics hop caption"
        )
        let idle = snap(remaining: nil, active: false)
        XCTAssertTrue(hop(idle, "tap-out").detail.contains("still Music until Play"))
        XCTAssertEqual(hop(idle, "tap-out").caption, CaptureChrome.GridVoteHop.hopTitle)
        XCTAssertEqual(hop(idle, "tap-out").width, HopWidth.int24.label)

        let idle16 = snap(source: .wav(name: "a.wav", formatLabel: "16-bit", width: .int16), remaining: nil, active: false)
        XCTAssertEqual(hop(idle16, "tap-out").width, HopWidth.int16.label)
        let idle16in32 = snap(source: .wav(name: "a.wav", formatLabel: "16-in-32", width: .int16in32), remaining: nil, active: false)
        XCTAssertEqual(hop(idle16in32, "tap-out").width, HopWidth.int16.label)
        let idleFloatWidth = snap(source: .wav(name: "a.wav", formatLabel: "float", width: .float32), remaining: nil, active: false)
        XCTAssertEqual(hop(idleFloatWidth, "tap-out").width, HopWidth.int24.label)

        XCTAssertTrue(hop(snap(always24Parked: true), "handoff").detail.contains("Always-24 parked"))
        XCTAssertTrue(hop(snap(always24: true, remaining: nil, active: false), "handoff").detail.contains("Play will park Always-24"))
        let leaked = snap(handoff: .int16in24, packed: .int16in24, always24: true)
        XCTAssertTrue(hop(leaked, "handoff").warning)
        XCTAssertTrue(hop(leaked, "handoff").detail.contains("16 sitting in int24"))
        XCTAssertTrue(hop(snap(always24: true), "handoff").detail.contains("Always-24 on · Source words in int24"))
        XCTAssertTrue(hop(snap(), "handoff").detail.contains("Source words to the packed ring"))

        XCTAssertTrue(hop(snap(), "source").detail.contains("L=R"))
        XCTAssertTrue(
            hop(
                snap(source: .synthetic(depth: .int16, rateLabel: "44.1 kHz", stereo: .decorrelated)),
                "source"
            ).detail.contains("L!=R")
        )
        let wav = snap(source: .wav(name: "bittest24.wav", formatLabel: "24-bit", width: .int24))
        XCTAssertTrue(hop(wav, "source").detail.contains("bittest24.wav"))
        XCTAssertTrue(hop(wav, "source").detail.contains("loops until Stop"))
        XCTAssertTrue(wav.source.loopsUntilStop)
        XCTAssertFalse(snap().source.loopsUntilStop)

        XCTAssertTrue(hop(snap(), "convert").detail.contains("Music IOProc skipped"))
        XCTAssertTrue(hop(snap(), "convert").detail.contains("float Source In"))
        XCTAssertFalse(hop(snap(), "convert").detail.contains("CATap"))
        XCTAssertEqual(hop(snap(), "convert").width, HopWidth.float32.label)

        let declined = snap(auhal: .float32, integerClient: false, integerDeclined: true)
        XCTAssertTrue(hop(declined, "auhal").warning)
        XCTAssertTrue(hop(declined, "auhal").detail.contains("integer declined"))
        let floatClient = snap(auhal: .float32, integerClient: false, integerDeclined: false)
        XCTAssertTrue(hop(floatClient, "auhal").warning)
        XCTAssertTrue(hop(floatClient, "auhal").detail.contains("float32 client"))
        XCTAssertFalse(hop(snap(), "auhal").warning)
        XCTAssertTrue(hop(snap(), "auhal").detail.contains("memcpy gain 1"))
        XCTAssertTrue(hop(snap(), "device").detail.contains("USB Feature Unit 0 dBFS"))
        XCTAssertTrue(hop(snap(), "device").detail.contains("FiiO KA3"))
        let softwareNameless = hop(snap(usbVolume: false, deviceName: "—"), "device").detail
        XCTAssertTrue(softwareNameless.contains("software PCM 1 memcpy"), softwareNameless)
        XCTAssertTrue(softwareNameless.contains("chip held 0 dBFS analog"), softwareNameless)
        XCTAssertFalse(softwareNameless.contains("FiiO"), softwareNameless)
        XCTAssertFalse(softwareNameless.contains("analog · "), softwareNameless)
    }

    func testHopLinePadsCaptionAndWidth() {
        let hop = BitExactDiagnosticHop(id: "x", caption: "Source", width: "int16", detail: "hello")
        let cap = "Source".padding(toLength: 10, withPad: " ", startingAt: 0)
        let w = "int16".padding(toLength: 12, withPad: " ", startingAt: 0)
        XCTAssertEqual(hop.line, "\(cap) \(w) hello")
        XCTAssertFalse(hop.warning)
        XCTAssertEqual(snap().diagnosticText().split(separator: "\n").count, snap().diagnosticHops().count)
    }

    func testQuantapVerdictEveryBranch() {
        XCTAssertTrue(snap().quantapVerdictSummary().contains("packed integer to AUHAL"))
        XCTAssertEqual(hop(snap(), "verdict").width, "packed int")
        XCTAssertFalse(hop(snap(), "verdict").warning)

        let parked = snap(always24Parked: true)
        XCTAssertTrue(parked.quantapVerdictSummary().contains("packed integer"))
        XCTAssertTrue(hop(parked, "verdict").detail.contains("Always-24 parked"))

        let willPark = snap(always24: true, remaining: nil, active: false)
        XCTAssertTrue(hop(willPark, "verdict").detail.contains("Play parks Always-24"))

        let dsp = snap(dspOn: true)
        XCTAssertTrue(dsp.quantapVerdictSummary().contains("DSP on"))
        XCTAssertEqual(hop(dsp, "verdict").width, "blocked")
        XCTAssertTrue(hop(dsp, "verdict").warning)

        let leaked = snap(handoff: .int16in24, packed: .int16in24, always24: true)
        XCTAssertTrue(leaked.quantapVerdictSummary().contains("Always-24 16-in-int24"))
        XCTAssertEqual(hop(leaked, "verdict").width, "blocked")

        let dspWins = snap(handoff: .int16in24, packed: .int16in24, dspOn: true, always24: true)
        XCTAssertTrue(dspWins.quantapVerdictSummary().contains("DSP on"))

        let declined = snap(integerClient: false, integerDeclined: true)
        XCTAssertTrue(declined.quantapVerdictSummary().contains("AUHAL integer declined"))
        XCTAssertTrue(hop(declined, "verdict").warning)

        let floatClient = snap(integerClient: false, integerDeclined: false)
        XCTAssertTrue(floatClient.quantapVerdictSummary().contains("AUHAL float32 client"))

        let idle = snap(showsDAC: false)
        XCTAssertTrue(idle.quantapVerdictSummary().contains("Start ingest first"))
        XCTAssertEqual(hop(idle, "verdict").width, "idle")

        let http = snap(showsHTTP: true, showsDAC: false, integerClient: false)
        XCTAssertTrue(http.quantapVerdictSummary().contains("packed PCM on HTTP"))
        XCTAssertEqual(hop(http, "verdict").width, HopWidth.int24.label)
        XCTAssertFalse(hop(http, "verdict").warning)
    }

    func testStereoLabelsAndSourceKindEquality() {
        XCTAssertEqual(SyntheticStereoMode.identical.bitTestLabel, "L=R")
        XCTAssertEqual(SyntheticStereoMode.decorrelated.bitTestLabel, "L!=R")
        XCTAssertEqual(SyntheticBitDepth.int16.bytesPerSample, 2)
        XCTAssertEqual(SyntheticBitDepth.int24.bytesPerSample, 3)
        XCTAssertEqual(SyntheticBitDepth.int32.bytesPerSample, 4)
        let a = BitExactDiagnosticSourceKind.synthetic(depth: .int24, rateLabel: "44.1 kHz", stereo: .identical)
        XCTAssertEqual(a, snap().source)
        XCTAssertNotEqual(a, BitExactDiagnosticSourceKind.wav(name: "x", formatLabel: "24", width: .int24))
    }
}
