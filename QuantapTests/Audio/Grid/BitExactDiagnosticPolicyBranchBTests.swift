import CoreAudio
@testable import Quantap
import Testing

extension BitExactDiagnosticPolicyTests {
    @Test func generatorZeroFramesResetIdenticalAndClamp() {
        var gen = SyntheticTestPatternGenerator(depth: .int16, stereo: .identical)
        #expect(gen.nextPackedFrames(0).count == 0)
        #expect(gen.nextPackedFrames(-3).count == 0)
        #expect(gen.nextIntegerFrames(0).count == 0)
        let first = gen.nextIntegerFrames(4)
        gen.reset()
        #expect(gen.nextIntegerFrames(4) == first)
        var packedGen = SyntheticTestPatternGenerator(depth: .int16, stereo: .identical)
        let packed = packedGen.nextPackedFrames(16)
        for i in 0..<16 {
            #expect(packed[i * 4] == packed[i * 4 + 2], "identical L=R byte 0 frame \(i)")
            #expect(packed[i * 4 + 1] == packed[i * 4 + 3], "identical L=R byte 1 frame \(i)")
        }
        var bytes = [UInt8](repeating: 0, count: 2)
        bytes.withUnsafeMutableBufferPointer { buf in
            SyntheticTestPatternGenerator.storePacked(40_000, bits: .int16, dest: buf.baseAddress!)
        }
        #expect(bytes == [0xFF, 0x7F])
        #expect(SyntheticTestPatternGenerator.lfsr16(count: 0).count == 0)
        #expect(SyntheticTestPatternGenerator.lfsr16(count: 3, seed: 0).count == 3)
        #expect(SyntheticTestPatternGenerator.lfsr24(count: 0).count == 0)
        #expect(SyntheticTestPatternGenerator.lfsr24(count: 2, seed: 0).count == 2)
        #expect(SyntheticTestPatternGenerator.lfsr32(count: 1, seed: 0).count == 1)
        #expect(TapProbeFixtures.liveConvertInt16([]) == [])
        #expect(TapProbeFixtures.liveConvertInt24([]) == [])
        #expect(TapProbeFixtures.storePacked16([1, -1]) == [0x01, 0x00, 0xFF, 0xFF])
    }

    @Test func loadErrorDescriptions() {
        #expect(BitExactWAVFile.LoadError.unreadable.errorDescription == "Could not read the WAV file.")
        #expect(BitExactWAVFile.LoadError.notWAV.errorDescription == "Not a RIFF/WAVE file.")
        #expect(BitExactWAVFile.LoadError.notIntegerPCM.errorDescription == "WAV must be integer PCM (not float).")
        #expect(BitExactWAVFile.LoadError.notStereo(1).errorDescription == "WAV must be stereo (got 1 channel(s)).")
        #expect(BitExactWAVFile.LoadError.notStereo(6).errorDescription == "WAV must be stereo (got 6 channel(s)).")
        #expect(BitExactWAVFile.LoadError.unsupportedDepth(32).errorDescription?.contains("32-bit WAV") == true)
        #expect(BitExactWAVFile.LoadError.empty.errorDescription == "WAV has no PCM samples.")
    }

    @Test func wAVLoadRejectsGarbageEmptyTruncatedAndOddFormats() throws {
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: Data(repeating: 0, count: 12))
        }) {
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                Issue.record("short file must be notWAV, got \(err)")
                return
            }
        }
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: Data("not a wave file............".utf8))
        }) {
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                Issue.record("expected notWAV, got \(err)")
                return
            }
        }
        var riffAVI = Data("RIFF".utf8)
        riffAVI.append(contentsOf: [0, 0, 0, 0])
        riffAVI.append(contentsOf: "AVI ".utf8)
        riffAVI.append(contentsOf: Data(repeating: 0, count: 32))
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: riffAVI)
        }) {
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                Issue.record("AVI must be notWAV, got \(err)")
                return
            }
        }

        var pcm16Gen = SyntheticTestPatternGenerator(depth: .int16)
        let pcm16 = pcm16Gen.nextPackedFrames(4)
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: pcm16, fmtSize: 8))
        }) {
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                Issue.record("tiny fmt must be notWAV, got \(err)")
                return
            }
        }
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(
                data: AudioTestHelpers.makeWAV(
                    rate: StreamFormat.cdRateHz,
                    depth: 16,
                    pcm: pcm16,
                    audioFormat: 0xFFFE,
                    validBits: 16,
                    containerBytes: 2,
                    fmtSize: 20
                )
            )
        }) {
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                Issue.record("short extensible fmt must be notWAV, got \(err)")
                return
            }
        }
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(
                data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: pcm16, audioFormat: 6)
            )
        }) {
            guard case BitExactWAVFile.LoadError.notIntegerPCM = err else {
                Issue.record("A-law must be notIntegerPCM, got \(err)")
                return
            }
        }
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: Data()))
        }) {
            guard case BitExactWAVFile.LoadError.empty = err else {
                Issue.record("empty data chunk must be empty, got \(err)")
                return
            }
        }
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: Data([0x00])))
        }) {
            guard case BitExactWAVFile.LoadError.empty = err else {
                Issue.record("unaligned leftover must be empty, got \(err)")
                return
            }
        }
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: makeWAVFmtOnly(rate: StreamFormat.cdRateHz, depth: 16))
        }) {
            guard case BitExactWAVFile.LoadError.notWAV = err else {
                Issue.record("fmt without data must be notWAV, got \(err)")
                return
            }
        }
        var pcm32Gen = SyntheticTestPatternGenerator(depth: .int32)
        let pcm32 = pcm32Gen.nextPackedFrames(2)
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 32, pcm: pcm32))
        }) {
            guard case BitExactWAVFile.LoadError.unsupportedDepth(32) = err else {
                Issue.record("32-bit must be unsupportedDepth(32), got \(err)")
                return
            }
        }

        let loaded = try BitExactWAVFile.load(
            data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: pcm16, extraOddList: true)
        )
        #expect(loaded.pcm == pcm16)

        let extraByte = pcm16 + Data([0x99])
        let trimmed = try BitExactWAVFile.load(
            data: AudioTestHelpers.makeWAV(rate: StreamFormat.cdRateHz, depth: 16, pcm: extraByte)
        )
        #expect(trimmed.pcm == pcm16)

        #expect(BitExactWAVFile(format: StreamFormat.fallback, pcm: Data()).durationSeconds == 0)
    }

    @Test func wAVLoadURLUnreadableAndRoundTrip() throws {
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.load(url: URL(fileURLWithPath: "/no/such/quantap-bitexact-\(UUID().uuidString).wav"))
        }) {
            guard case BitExactWAVFile.LoadError.unreadable = err else {
                Issue.record("missing path must be unreadable, got \(err)")
                return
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
        #expect(loaded.format.bitDepth == 24)
        #expect(loaded.pcm == pcm)
        #expect(loaded.encoded() == encoded)
        #expect(abs((loaded.durationSeconds) - (8.0 / StreamFormat.cdRate)) <= 1e-9)
    }

    @Test func quantapPatternCapsSecondsCoercesInt32AndRoundTrips() throws {
        let identical = BitExactWAVFile.quantapPattern(
            depth: .int24,
            sampleRate: StreamFormat.cdRate,
            stereo: .identical,
            seconds: 0.02
        )
        #expect(identical.format.bitDepth == 24)
        let loaded = try BitExactWAVFile.load(data: identical.encoded())
        #expect(loaded.pcm == identical.pcm)
        let bpf = identical.format.bytesPerFrame
        #expect(identical.pcm.count >= bpf * 2)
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
        #expect(same, "identical 24-bit export must match L/R packed bytes")

        let coerced = BitExactWAVFile.quantapPattern(depth: .int32, sampleRate: StreamFormat.cdRate, stereo: .identical, seconds: 0.01)
        #expect(coerced.format.bitDepth == 24)

        let capped = BitExactWAVFile.quantapPattern(depth: .int16, sampleRate: StreamFormat.cdRate, stereo: .identical, seconds: 40)
        #expect(capped.pcm.count == 30 * StreamFormat.cdRateHz * 4)

        let fallback = BitExactWAVFile.quantapPattern(depth: .int16, sampleRate: StreamFormat.cdRate, stereo: .identical, seconds: 0)
        #expect(fallback.pcm.count == Int((EngineDiagnosticModeController.quantapWAVExportSeconds * StreamFormat.cdRate).rounded(.up)) * 4)
        let nanSec = BitExactWAVFile.quantapPattern(depth: .int16, sampleRate: StreamFormat.cdRate, stereo: .identical, seconds: .nan)
        #expect(nanSec.pcm.count == fallback.pcm.count)
    }

    @Test func packedIntegerPCM16In32AndUnsupportedContainer() throws {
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
        #expect(try BitExactWAVFile.packedIntegerPCM(high, channels: 2, containerBytes: 4, validBits: 16) == packed16)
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
        #expect(try BitExactWAVFile.packedIntegerPCM(low, channels: 2, containerBytes: 4, validBits: 16) == packed16)
        #expect(try BitExactWAVFile.packedIntegerPCM(packed16, channels: 2, containerBytes: 2, validBits: 16) == packed16)
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.packedIntegerPCM(Data(count: 6), channels: 2, containerBytes: 3, validBits: 16)
        }) {
            guard case BitExactWAVFile.LoadError.unsupportedDepth(24) = err else {
                Issue.record("3-byte 16-bit container must be unsupportedDepth(24), got \(err)")
                return
            }
        }
        if let err = #expect(throws: (any Error).self, performing: {
            try BitExactWAVFile.packedIntegerPCM(Data(), channels: 2, containerBytes: 4, validBits: 24)
        }) {
            guard case BitExactWAVFile.LoadError.empty = err else {
                Issue.record("empty 24-in-32 must be empty, got \(err)")
                return
            }
        }
    }
}

extension BitExactDiagnosticPolicyTests {
    @Test func playQuantapTestChromeLabel() {
        #expect(BitExactPlayChrome.allCases.count == 1)
        #expect(BitExactPlayChrome.playQuantapTest.label == "Play Quantap Test")
        #expect(BitExactPlayChrome.playQuantapTest.label == "Play Quantap Test")
        for chrome in BitExactPlayChrome.allCases {
            #expect(chrome.label == "Play Quantap Test")
            #expect(!(chrome.label.isEmpty))
            #expect(chrome.label != "Play Quantap")
            #expect(chrome.label.hasPrefix("Play Quantap"))
            #expect(chrome.label.hasSuffix("Test"))
        }
    }

    @Test func headerCoversIdleActiveWAVAndMusic() {
        #expect(AudioTestHelpers.bitExactPathSnap(remaining: nil, active: false, ingestOn: false).diagnosticHeader().contains("Start ingest, then Play"))
        let idlePlaying = AudioTestHelpers.bitExactPathSnap(remaining: nil, active: false, musicPlaying: true)
        let idlePlayingHeader = idlePlaying.diagnosticHeader()
        #expect(idlePlayingHeader.contains(BitExactMusicBanner.pauseBeforePlay))
        #expect(idlePlayingHeader.contains(BitExactListenSafety.short))
        #expect(idlePlaying.diagnosticHasWarning())

        let ready = AudioTestHelpers.bitExactPathSnap(remaining: nil, active: false)
        #expect(ready.diagnosticHeader().contains(BitExactListenSafety.short))
        #expect(ready.diagnosticHeader().contains("Pause Music"))

        let during = AudioTestHelpers.bitExactPathSnap()
        #expect(during.diagnosticHeader().contains("Look at Quantap verdict"))
        #expect(!(during.diagnosticHeader().contains("not ADI-2")))
        #expect(during.diagnosticHeader().contains("4 s cap"))
        #expect(during.diagnosticHeader().contains("do not start Music"))

        let jumped = AudioTestHelpers.bitExactPathSnap(musicPlaying: true)
        #expect(jumped.diagnosticHeader().contains("MUSIC IS PLAYING"))
        #expect(jumped.diagnosticHasWarning())

        let wav = AudioTestHelpers.bitExactPathSnap(
            source: .wav(name: "rme.wav", formatLabel: "24-bit 96 kHz", width: .int24),
            packedRate: "96 kHz",
            remaining: nil
        )
        let wavHeader = wav.diagnosticHeader()
        #expect(wavHeader.contains("Bit Test Passed"), "\(wavHeader)")
        #expect(wavHeader.contains("Stop when locked"), "\(wavHeader)")
        #expect(wavHeader.contains("FiiO KA3"), "\(wavHeader)")
        #expect(wavHeader.contains("Stop anytime"), "\(wavHeader)")

        let nameless = AudioTestHelpers.bitExactPathSnap(source: .wav(name: "x.wav", formatLabel: "16-bit", width: .int16), deviceName: "—")
        #expect(nameless.diagnosticHeader().contains("the DAC"))
        let blank = AudioTestHelpers.bitExactPathSnap(source: .wav(name: "x.wav", formatLabel: "16-bit", width: .int16), deviceName: "   ")
        #expect(blank.diagnosticHeader().contains("the DAC"))
        let empty = AudioTestHelpers.bitExactPathSnap(source: .wav(name: "x.wav", formatLabel: "16-bit", width: .int16), deviceName: "")
        #expect(empty.diagnosticHeader().contains("the DAC"))
    }

    @Test func dACChainIntegerDeclinedFloatUSBAndHTTP() {
        let integer = AudioTestHelpers.bitExactPathSnap().diagnosticDACChain()
        #expect(integer.contains("DAC Packed int24 44.1 kHz"))
        #expect(integer.contains("AUHAL int24 direct integer (unity gain)"))
        #expect(integer.contains("Device int24 USB Feature Unit 0 dBFS"))

        let software = AudioTestHelpers.bitExactPathSnap(usbVolume: false).diagnosticDACChain()
        #expect(software.contains("Device int24 software PCM 1"), "\(software)")

        let declined =
            AudioTestHelpers.bitExactPathSnap(auhal: .float32, integerClient: false, integerDeclined: true)
                .diagnosticDACChain()
        #expect(declined.contains("integer unsupported"), "\(declined)")

        let floatClient =
            AudioTestHelpers.bitExactPathSnap(auhal: .float32, integerClient: false, integerDeclined: false)
                .diagnosticDACChain()
        #expect(floatClient.contains("AUHAL float32"), "\(floatClient)")
        #expect(!(floatClient.contains("memcpy")), "\(floatClient)")
        #expect(!(floatClient.contains("declined")), "\(floatClient)")

        #expect(AudioTestHelpers.bitExactPathSnap(showsHTTP: true, showsDAC: false).diagnosticDACChain() == "HTTP→ int24 44.1 kHz · DAC hop not in path")
        #expect(AudioTestHelpers.bitExactPathSnap(showsDAC: false).diagnosticDACChain() == "No DAC / HTTP hop armed — Start ingest first")
    }

    @Test func hopsCoverDSPHTTPIdleTapOutAndAlways24() {
        #expect(AudioTestHelpers.bitExactPathSnap().diagnosticHops().map(\.id) == ["source", "convert", "tap-out", "handoff", "dsp", "packed", "dac-packed", "auhal", "device", "verdict"])
        #expect(AudioTestHelpers.bitExactPathSnap() == AudioTestHelpers.bitExactPathSnap())

        let both = AudioTestHelpers.bitExactPathSnap(showsHTTP: true, httpSending: true)
        #expect(both.diagnosticHops().map(\.id) == [
            "source", "convert", "tap-out", "handoff", "dsp", "packed",
            "http", "dac-packed", "auhal", "device", "verdict",
        ])
        #expect(hop(both, "http").detail.contains("same packed PCM"))

        let httpIdle = AudioTestHelpers.bitExactPathSnap(showsHTTP: true, httpSending: false, showsDAC: false)
        #expect(hop(httpIdle, "http").detail.contains("idle — not sending"))
        #expect(hop(httpIdle, "dac").width == "—")
        #expect(hop(httpIdle, "dac").detail.contains("HTTP only"))

        let noPath = AudioTestHelpers.bitExactPathSnap(showsDAC: false)
        #expect(hop(noPath, "dac").detail == "not in path")

        let dspOn = AudioTestHelpers.bitExactPathSnap(dspOn: true)
        #expect(hop(dspOn, "dsp").warning)
        #expect(hop(dspOn, "dsp").width == HopWidth.float64.label)
        #expect(hop(dspOn, "dsp").detail.contains("not bit-perfect Source"))
        #expect(dspOn.diagnosticHasWarning())
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "dsp").width == "—")
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "dsp").detail.contains("off · Source words"))

        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "tap-out").detail.contains("grid vote"))
        #expect(!(hop(AudioTestHelpers.bitExactPathSnap(), "tap-out").detail.contains("not ADI-2")))
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "tap-out").caption == CaptureChrome.GridVoteHop.hopTitle, "Diagnostics grid-vote hop caption is Source Out")
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "tap-out").caption != CaptureChrome.GridVoteHop.gridAlias, "TAP Out must not compete as Diagnostics hop caption")
        let idle = AudioTestHelpers.bitExactPathSnap(remaining: nil, active: false)
        #expect(hop(idle, "tap-out").detail.contains("still Music until Play"))
        #expect(hop(idle, "tap-out").caption == CaptureChrome.GridVoteHop.hopTitle)
        #expect(hop(idle, "tap-out").width == HopWidth.int24.label)

        let idle16 = AudioTestHelpers.bitExactPathSnap(source: .wav(name: "a.wav", formatLabel: "16-bit", width: .int16), remaining: nil, active: false)
        #expect(hop(idle16, "tap-out").width == HopWidth.int16.label)
        let idle16in32 = AudioTestHelpers.bitExactPathSnap(source: .wav(name: "a.wav", formatLabel: "16-in-32", width: .int16in32), remaining: nil, active: false)
        #expect(hop(idle16in32, "tap-out").width == HopWidth.int16.label)
        let idleFloatWidth = AudioTestHelpers.bitExactPathSnap(source: .wav(name: "a.wav", formatLabel: "float", width: .float32), remaining: nil, active: false)
        #expect(hop(idleFloatWidth, "tap-out").width == HopWidth.int24.label)

        #expect(hop(AudioTestHelpers.bitExactPathSnap(always24Parked: true), "handoff").detail.contains("Always-24 paused"))
        #expect(hop(AudioTestHelpers.bitExactPathSnap(always24: true, remaining: nil, active: false), "handoff").detail.contains("Always-24 is paused"))
        let leaked = AudioTestHelpers.bitExactPathSnap(handoff: .int16in24, packed: .int16in24, always24: true)
        #expect(hop(leaked, "handoff").warning)
        #expect(hop(leaked, "handoff").detail.contains("16-bit padded in 24-bit"))
        #expect(hop(AudioTestHelpers.bitExactPathSnap(always24: true), "handoff").detail.contains("Always-24 on · Source words in int24"))
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "handoff").detail.contains("Source words to the output buffer"))

        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "source").detail.contains("L=R"))
        #expect(hop(
            AudioTestHelpers.bitExactPathSnap(source: .synthetic(depth: .int16, rateLabel: "44.1 kHz", stereo: .decorrelated)),
            "source"
        ).detail.contains("L!=R"))
        let wav = AudioTestHelpers.bitExactPathSnap(source: .wav(name: "bittest24.wav", formatLabel: "24-bit", width: .int24))
        #expect(hop(wav, "source").detail.contains("bittest24.wav"))
        #expect(hop(wav, "source").detail.contains("loops until Stop"))
        #expect(wav.source.loopsUntilStop)
        #expect(!(AudioTestHelpers.bitExactPathSnap().source.loopsUntilStop))

        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "convert").detail.contains("Music IOProc skipped"))
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "convert").detail.contains("float Source In"))
        #expect(!(hop(AudioTestHelpers.bitExactPathSnap(), "convert").detail.contains("CATap")))
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "convert").width == HopWidth.float32.label)

        let declined = AudioTestHelpers.bitExactPathSnap(auhal: .float32, integerClient: false, integerDeclined: true)
        #expect(hop(declined, "auhal").warning)
        #expect(hop(declined, "auhal").detail.contains("integer unsupported"))
        let floatClient = AudioTestHelpers.bitExactPathSnap(auhal: .float32, integerClient: false, integerDeclined: false)
        #expect(hop(floatClient, "auhal").warning)
        #expect(hop(floatClient, "auhal").detail.contains("float32 client"))
        #expect(!(hop(AudioTestHelpers.bitExactPathSnap(), "auhal").warning))
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "auhal").detail.contains("direct integer (unity gain)"))
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "device").detail.contains("USB Feature Unit 0 dBFS"))
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "device").detail.contains("FiiO KA3"))
        let softwareNameless = hop(AudioTestHelpers.bitExactPathSnap(usbVolume: false, deviceName: "—"), "device").detail
        #expect(softwareNameless.contains("software PCM 1 memcpy"), "\(softwareNameless)")
        #expect(softwareNameless.contains("chip held 0 dBFS analog"), "\(softwareNameless)")
        #expect(!(softwareNameless.contains("FiiO")), "\(softwareNameless)")
        #expect(!(softwareNameless.contains("analog · ")), "\(softwareNameless)")
    }

    @Test func hopLinePadsCaptionAndWidth() {
        let hop = BitExactDiagnosticHop(id: "x", caption: "Source", width: "int16", detail: "hello")
        let cap = "Source".padding(toLength: 10, withPad: " ", startingAt: 0)
        let w = "int16".padding(toLength: 12, withPad: " ", startingAt: 0)
        #expect(hop.line == "\(cap) \(w) hello")
        #expect(!(hop.warning))
        #expect(AudioTestHelpers.bitExactPathSnap().diagnosticText().split(separator: "\n").count == AudioTestHelpers.bitExactPathSnap().diagnosticHops().count)
    }

    @Test func quantapVerdictEveryBranch() {
        #expect(AudioTestHelpers.bitExactPathSnap().quantapVerdictSummary().contains("direct integer PCM (unity gain)"))
        #expect(hop(AudioTestHelpers.bitExactPathSnap(), "verdict").width == "packed int")
        #expect(!(hop(AudioTestHelpers.bitExactPathSnap(), "verdict").warning))

        let parked = AudioTestHelpers.bitExactPathSnap(always24Parked: true)
        #expect(parked.quantapVerdictSummary().contains("direct integer PCM"))
        #expect(hop(parked, "verdict").detail.contains("Always-24 paused"))

        let willPark = AudioTestHelpers.bitExactPathSnap(always24: true, remaining: nil, active: false)
        #expect(hop(willPark, "verdict").detail.contains("Play pauses Always-24"))

        let dsp = AudioTestHelpers.bitExactPathSnap(dspOn: true)
        #expect(dsp.quantapVerdictSummary().contains("DSP on"))
        #expect(hop(dsp, "verdict").width == "blocked")
        #expect(hop(dsp, "verdict").warning)

        let leaked = AudioTestHelpers.bitExactPathSnap(handoff: .int16in24, packed: .int16in24, always24: true)
        #expect(leaked.quantapVerdictSummary().contains("Always-24 16-in-24"))
        #expect(hop(leaked, "verdict").width == "blocked")

        let dspWins = AudioTestHelpers.bitExactPathSnap(handoff: .int16in24, packed: .int16in24, dspOn: true, always24: true)
        #expect(dspWins.quantapVerdictSummary().contains("DSP on"))

        let declined = AudioTestHelpers.bitExactPathSnap(integerClient: false, integerDeclined: true)
        #expect(declined.quantapVerdictSummary().contains("DAC integer unsupported"))
        #expect(hop(declined, "verdict").warning)

        let floatClient = AudioTestHelpers.bitExactPathSnap(integerClient: false, integerDeclined: false)
        #expect(floatClient.quantapVerdictSummary().contains("DAC float32 client"))

        let idle = AudioTestHelpers.bitExactPathSnap(showsDAC: false)
        #expect(idle.quantapVerdictSummary().contains("Start ingest first"))
        #expect(hop(idle, "verdict").width == "idle")

        let http = AudioTestHelpers.bitExactPathSnap(showsHTTP: true, showsDAC: false, integerClient: false)
        #expect(http.quantapVerdictSummary().contains("packed PCM on HTTP"))
        #expect(hop(http, "verdict").width == HopWidth.int24.label)
        #expect(!(hop(http, "verdict").warning))
    }

    @Test func stereoLabelsAndSourceKindEquality() {
        #expect(SyntheticStereoMode.identical.bitTestLabel == "L=R")
        #expect(SyntheticStereoMode.decorrelated.bitTestLabel == "L!=R")
        #expect(SyntheticBitDepth.int16.bytesPerSample == 2)
        #expect(SyntheticBitDepth.int24.bytesPerSample == 3)
        #expect(SyntheticBitDepth.int32.bytesPerSample == 4)
        let a = BitExactDiagnosticSourceKind.synthetic(depth: .int24, rateLabel: "44.1 kHz", stereo: .identical)
        #expect(a == AudioTestHelpers.bitExactPathSnap().source)
        #expect(a != BitExactDiagnosticSourceKind.wav(name: "x", formatLabel: "24", width: .int24))
    }
}
