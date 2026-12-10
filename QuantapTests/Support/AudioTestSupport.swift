import AVFoundation
@testable import Quantap
import XCTest

enum AudioTestHelpers {
    static func withFloatABL<T>(
        samples: inout [Float],
        channels: UInt32 = 2,
        _ body: (UnsafeMutablePointer<AudioBufferList>) -> T
    ) -> T {
        withInterleavedABL(samples: &samples, channels: channels, body)
    }

    static func withInterleavedABL<S, T>(
        samples: inout [S],
        channels: UInt32 = 2,
        _ body: (UnsafeMutablePointer<AudioBufferList>) -> T
    ) -> T {
        samples.withUnsafeMutableBufferPointer { buf in
            var abl = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(
                    mNumberChannels: channels,
                    mDataByteSize: UInt32(buf.count * MemoryLayout<S>.stride),
                    mData: buf.baseAddress
                )
            )
            return body(&abl)
        }
    }

    static func tapPathOnFloatBuffer(
        _ path: OpaquePointer,
        _ samples: inout [Float],
        channels: UInt32 = 2,
        timeNs: Int32 = 0
    ) {
        withInterleavedABL(samples: &samples, channels: channels) { abl in
            quantap_tap_path_on_buffer(path, abl, timeNs)
        }
    }

    static func withBytesABL<T>(
        bytes: inout [UInt8],
        channels: UInt32 = 2,
        _ body: (UnsafeMutablePointer<AudioBufferList>) -> T
    ) -> T {
        bytes.withUnsafeMutableBufferPointer { buf in
            var abl = AudioBufferList(
                mNumberBuffers: 1,
                mBuffers: AudioBuffer(
                    mNumberChannels: channels,
                    mDataByteSize: UInt32(buf.count),
                    mData: buf.baseAddress
                )
            )
            return body(&abl)
        }
    }

    static func withPlanarFloatABL<T>(
        left: inout [Float],
        right: inout [Float],
        _ body: (UnsafeMutablePointer<AudioBufferList>) -> T
    ) -> T {
        left.withUnsafeMutableBufferPointer { lBuf in
            right.withUnsafeMutableBufferPointer { rBuf in
                let raw = UnsafeMutablePointer<AudioBufferList>.allocate(capacity: 2)
                defer { raw.deallocate() }
                raw.pointee.mNumberBuffers = 2
                let bufs = UnsafeMutableAudioBufferListPointer(raw)
                bufs[0] = AudioBuffer(
                    mNumberChannels: 1,
                    mDataByteSize: UInt32(lBuf.count * MemoryLayout<Float>.stride),
                    mData: lBuf.baseAddress
                )
                bufs[1] = AudioBuffer(
                    mNumberChannels: 1,
                    mDataByteSize: UInt32(rBuf.count * MemoryLayout<Float>.stride),
                    mData: rBuf.baseAddress
                )
                return body(raw)
            }
        }
    }

    static func makeTapPathPlan(
        ingestOn: Int32 = 1,
        isFloat: Int32 = 1,
        containerBytes: Int32 = 4,
        channels: Int32 = 2,
        bits: Int32 = 32,
        rate: Double = 48_000,
        alignedHigh: Int32 = 1,
        planar: Int32 = 0
    ) -> QuantapTapPathPlan {
        var plan = QuantapTapPathPlan()
        plan.ingestOn = ingestOn
        plan.isFloat = isFloat
        plan.containerBytes = containerBytes
        plan.channels = channels
        plan.bits = bits
        plan.mixRate = rate
        plan.tapRate = rate
        plan.outRate = rate
        plan.alignedHigh = alignedHigh
        plan.planar = planar
        return plan
    }
}

extension TrackRateRace {
    static func notify(
        prev: TrackRateIdentity?,
        next: TrackRateIdentity?,
        state: GridMixHuntState,
        pending: Double? = nil,
        clean: Bool = true,
        age: TimeInterval? = nil,
        locked: Double? = nil,
        seed: Double? = nil,
        cand: Double? = nil
    ) -> NotifyAction {
        notifyAction(
            previousIdentity: prev,
            nextIdentity: next,
            huntState: state,
            pendingLockHz: pending,
            gridClean: clean,
            pendingAgeSeconds: age,
            lockedHz: locked,
            nextSeedHz: seed,
            candidateHz: cand
        )
    }

    static func softKeep(
        bitPerfect: Bool = true,
        clean: Bool = false,
        cadenceAlive: Bool = false,
        ownsLock: Bool = false,
        locked: Double? = nil,
        seed: Double? = nil,
        prev: TrackRateIdentity? = nil,
        next: TrackRateIdentity? = nil,
        albumUnchanged: Bool = false
    ) -> Bool {
        maySoftCrossTrackKeepLock(
            bitPerfectAtNotify: bitPerfect,
            gridCleanAtNotify: clean,
            cadenceAliveAtLock: cadenceAlive,
            sessionOwnsLockRate: ownsLock,
            lockedHz: locked,
            nextSeedHz: seed,
            previous: prev,
            next: next,
            albumUnchanged: albumUnchanged
        )
    }
}

extension GridSession {
    static func parkSkip(
        _ state: GridMixHuntState = .hunting,
        park: Double = 0,
        locked: Double = 0,
        cand: Double = 0,
        mix: Double = 0,
        follows: Bool = true,
        armed: Bool = true,
        alive: Int = 0
    ) -> StartParkSkip {
        startParkSkip(
            state: state,
            parkHz: park,
            lockedHz: locked,
            candidateHz: cand,
            mixHz: mix,
            followsMusic: follows,
            armed: armed,
            aliveWindows: alive
        )
    }

    static func step(
        _ phase: GridSessionPhase,
        _ event: GridSessionEvent,
        mode: GridPlayingMode = .proven,
        packMatch: Bool = true,
        seed: Bool = true,
        seedMatch: Bool = true,
        history: Bool = true,
        bitPerfect: Bool = true
    ) -> GridSessionTransition {
        transition(
            phase: phase,
            event: event,
            sensors: GridSessionSensors(
                hasTrustedSeed: seed,
                seedMatchesLock: seedMatch,
                packMatchesCandidate: packMatch,
                historyEnabled: history,
                gridBitPerfect: bitPerfect,
                playingMode: mode
            )
        )
    }
}

extension GridMixHunt {
    static func mayPlayShort(
        _ hz: Double,
        measured: Double? = nil,
        lost: Bool = false,
        slidingOn: Bool = true,
        silent: Bool = false,
        absorb: Bool = true,
        deduped: Bool = false,
        bits: Int = 0
    ) -> Bool {
        mayPlay(
            candidateHz: hz,
            cadence: TapCadenceSnapshot(measuredHz: measured ?? hz, lost: lost),
            slidingOn: slidingOn,
            silent: silent,
            gridMayAbsorb: absorb,
            dedupedSameRateRepark: deduped,
            depthFoldedBits: bits
        )
    }

    static func skipWhy(
        _ hz: Double,
        measured: Double? = nil,
        lost: Bool = false,
        silent: Bool = false,
        absorb: Bool = true,
        musicIO: Bool = true,
        offGrid: Bool = false
    ) -> GridMixHuntSkipReason? {
        skipPlayReason(
            cadence: TapCadenceSnapshot(measuredHz: measured ?? hz, lost: lost),
            silent: silent,
            candidateHz: hz,
            gridMayAbsorb: absorb,
            musicIO: musicIO,
            offGrid: offGrid
        )
    }
}

extension CaptureChrome {
    static func qLabel(
        cadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        phase: GridSessionPhase = .idle,
        music: Bool = true,
        silent: Bool = false,
        on: Bool = false,
        off: Bool = false,
        building: Bool = false,
        limited: Bool = false,
        proving: Bool = false,
        noData: Bool = false,
        cleanWord: String = "bit-perfect"
    ) -> String {
        qualityLabel(
            huntCadence: cadence,
            streaming: streaming,
            gridPhase: phase,
            musicPlaying: music,
            silent: silent,
            slidingOn: on,
            slidingOff: off,
            slidingBuilding: building,
            endpointLimited: limited,
            scrubProving: proving,
            noData: noData,
            cleanWord: cleanWord
        )
    }

    static func match(
        _ state: StateKind,
        musicSource: Bool = true,
        known: Bool = true,
        warn: String? = nil,
        music: StreamFormat? = nil,
        tap: StreamFormat? = nil
    ) -> String {
        matchRow(stateKind: state, musicSource: musicSource, musicTrackKnown: known, outputWarning: warn, music: music, tap: tap)
    }
}

extension DACIntegerLayout {
    static func make(
        planar: Bool = false,
        container: Int = 4,
        bits: Int = 32,
        payload: Int? = nil,
        alignedHigh: Bool = true,
        channels: Int = 2
    ) -> DACIntegerLayout {
        DACIntegerLayout(
            planar: planar,
            containerBytes: container,
            bits: bits,
            payloadBits: payload ?? bits,
            alignedHigh: alignedHigh,
            channels: channels
        )
    }
}

extension DACIntegerFill {
    static func fillShort(
        _ abl: UnsafeMutableAudioBufferListPointer,
        _ packed: UnsafePointer<UInt8>,
        frames: Int,
        got: Int? = nil,
        pipeBPS: Int,
        layout: DACIntegerLayout = .make(),
        gain: Float = 1
    ) -> (peakL: Float, peakR: Float) {
        fill(
            abl: abl,
            packed: packed,
            frames: frames,
            gotFrames: got ?? frames,
            pipeBytesPerSample: pipeBPS,
            layout: layout,
            gain: gain
        )
    }
}

extension DACIOPhaseMachine {
    static func clock(
        _ phase: DACIOPhase,
        target: Double,
        want: Double,
        matched: Bool = false,
        downstream: Downstream = .present,
        mixHz: Double = 0,
        finalHz: Double = 0
    ) -> ClockDecision {
        clockDecision(
            phase: phase,
            targetHz: target,
            wantHz: want,
            alreadyMatched: matched,
            downstream: downstream,
            mixHz: mixHz,
            finalHz: finalHz
        )
    }

    static func mayEgress(
        _ phase: DACIOPhase,
        target: Double,
        want: Double,
        clockMatched: Bool = true,
        clientMatched: Bool = true,
        downstream: Downstream = .present,
        mixHz: Double = 0,
        finalHz: Double = 0
    ) -> Bool {
        mayProgramEgress(
            phase: phase,
            targetHz: target,
            wantHz: want,
            clockMatched: clockMatched,
            clientRateMatched: clientMatched,
            downstream: downstream,
            mixHz: mixHz,
            finalHz: finalHz
        )
    }
}

extension DSPABCompare {
    static func verdictShort(
        _ target: DSPABCompareTarget,
        dsp: Bool = true,
        liveL: Int = 4,
        shaping: Bool = false,
        dspPreset: DSPUserConfig? = nil,
        peqPreset: DSPToneUserConfig? = nil,
        matches: Bool = false,
        presetL: Int? = nil
    ) -> DSPABCompareVerdict {
        verdict(
            target: target,
            dspEnabled: dsp,
            liveL: liveL,
            toneShaping: shaping,
            dspPreset: dspPreset,
            peqPreset: peqPreset,
            liveMatchesDSP: matches,
            resolvedPresetL: presetL
        )
    }
}

extension RendererCapabilities {
    static func make(
        rates: [Double] = [StreamFormat.cdRate, StreamFormat.dvdRate],
        bits: [Int] = [16, 24],
        channels: Int = 2,
        modes: [StreamFormat] = [],
        pcmRateOpen: Bool = false,
        userCeiling: Bool = false,
        noSharedModes: Bool = false
    ) -> RendererCapabilities {
        RendererCapabilities(
            rates: rates,
            bitDepths: bits,
            channels: channels,
            modes: modes,
            pcmRateOpen: pcmRateOpen,
            userCeiling: userCeiling,
            noSharedModes: noSharedModes
        )
    }
}

extension MusicBrainzHit {
    static func make(
        id: String = "",
        title: String = "",
        artist: String = "",
        album: String = "",
        date: String = "",
        label: String = "",
        rg: String = "",
        artistID: String = "",
        disambiguation: String = "",
        solid: Bool = true
    ) -> MusicBrainzHit {
        MusicBrainzHit(
            id: id,
            title: title,
            artist: artist,
            album: album,
            date: date,
            label: label,
            releaseGroupID: rg,
            artistID: artistID,
            disambiguation: disambiguation,
            notesIdentitySolid: solid
        )
    }
}

extension CaptureChrome {
    static func fmt(
        loopback: Bool = false,
        tapIO: StreamFormat? = nil,
        tapHz: Double = 0,
        loopbackHz: Double = 0,
        input: StreamFormat? = nil,
        lastMusic: StreamFormat = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
        kind: TapPayloadKind = .unknown
    ) -> StreamFormat? {
        audioFormat(
            usesLoopback: loopback,
            tapIOFormat: tapIO,
            tapSampleRate: tapHz,
            loopbackSampleRate: loopbackHz,
            inputFormat: input,
            lastMusicFormat: lastMusic,
            payloadKind: kind
        )
    }
}

extension MixSwitchPlaybackAction {
    static func from(
        unmute: Bool = false,
        packMatch: Bool = true,
        outputLive: Bool = true,
        pipeMatch: Bool = true,
        clockMatch: Bool = true,
        dacRendering: Bool = true,
        silent: Bool = false
    ) -> MixSwitchPlaybackAction {
        fromNative(
            mayUnmute: unmute,
            packMatches: packMatch,
            outputLive: outputLive,
            pipeMatches: pipeMatch,
            clockMatches: clockMatch,
            dacRendering: dacRendering,
            digitallySilent: silent
        )
    }
}

extension TapLifecycleStartChrome {
    static func mintStatus(
        _ current: String,
        minted: Bool = true,
        armed: Bool = false,
        streaming: Bool = false,
        canStart: Bool = true,
        renderer: String = "DAC"
    ) -> String? {
        statusAfterMintProgress(
            current: current,
            tccMinted: minted,
            ioStartArmed: armed,
            isStreaming: streaming,
            canStart: canStart,
            rendererName: renderer
        )
    }
}

extension DSPLoopAttach {
    static func mustAdopt(
        dsp: Bool = true,
        tapHz: Double = 44_100,
        ringHz: Double = 44_100,
        liveL: Int = 4,
        wantL: Int = 4
    ) -> Bool {
        mustAdoptTapClock(dspEnabled: dsp, tapHz: tapHz, ringHz: ringHz, liveMultiplier: liveL, wantMultiplier: wantL)
    }
}

extension SpectrumPlotPaint {
    static func bgRedraw(
        pLive: Bool = false,
        pTap: Double = 22_050,
        pOverlay: Double = 22_050,
        pBits: Int = 16,
        cLive: Bool = false,
        cTap: Double = 22_050,
        cOverlay: Double = 22_050,
        cBits: Int = 16
    ) -> Bool {
        backgroundNeedsRedraw(
            paintedDSPLive: pLive,
            paintedTapNyquist: pTap,
            paintedOverlayNyquist: pOverlay,
            paintedSourceOutBits: pBits,
            chromeDSPLive: cLive,
            chromeTapNyquist: cTap,
            chromeOverlayNyquist: cOverlay,
            chromeSourceOutBits: cBits
        )
    }
}

extension HALAudioDevice {
    static func make(
        id: AudioObjectID = 1,
        name: String = "DAC",
        uid: String = "uid",
        inCh: Int = 0,
        outCh: Int = 2,
        rates: [Double] = [],
        transport: UInt32? = nil
    ) -> HALAudioDevice {
        HALAudioDevice(
            id: id,
            name: name,
            uid: uid,
            inputChannels: inCh,
            outputChannels: outCh,
            availableRates: rates,
            cachedTransportType: transport
        )
    }
}

extension DSPUserConfig {
    static func make(
        id: UUID = UUID(),
        name: String = "Night",
        enabled: Bool = true,
        mode: DSPMultiplierMode = .times4,
        taps: Int = 16_384,
        phase: DSPPhase = .minimum,
        passband: DSPPassband = .sox,
        imaging: Bool = false
    ) -> DSPUserConfig {
        DSPUserConfig(
            id: id,
            name: name,
            isUpsamplingEnabled: enabled,
            upsampleMultiplierMode: mode,
            taps: taps,
            phase: phase,
            passband: passband,
            allowImaging: imaging
        )
    }
}

extension MusicInsightMerge {
    static func make(
        query: MusicInsightQuery.Request,
        itunes: ITunesSong? = nil,
        track: AudioDBTrack? = nil,
        artist: AudioDBArtist? = nil,
        album: AudioDBAlbum? = nil,
        recording: MusicBrainzHit? = nil,
        archiveCover: URL? = nil,
        archiveImages: [MusicInsightImage] = [],
        background: String = "",
        grokipedia: String = "",
        albumBackground: String = "",
        wikipediaImages: [MusicInsightImage] = []
    ) -> MusicInsightLoad {
        insight(
            query: query,
            itunes: itunes,
            track: track,
            artist: artist,
            album: album,
            recording: recording,
            archiveCover: archiveCover,
            archiveImages: archiveImages,
            background: background,
            grokipedia: grokipedia,
            albumBackground: albumBackground,
            wikipediaImages: wikipediaImages
        )
    }
}

extension AudioTestHelpers {
    static func withInterleavedABL(
        frames: Int,
        containerBytes: Int,
        channels: Int = 2,
        fillByte: UInt8 = 0xFF,
        body: (UnsafeMutableAudioBufferListPointer, UnsafeMutablePointer<UInt8>) -> Void
    ) {
        let bytes = frames * containerBytes * channels
        let dest = UnsafeMutablePointer<UInt8>.allocate(capacity: bytes)
        dest.initialize(repeating: fillByte, count: bytes)
        defer { dest.deallocate() }
        var abl = AudioBufferList(
            mNumberBuffers: 1,
            mBuffers: AudioBuffer(
                mNumberChannels: UInt32(channels),
                mDataByteSize: UInt32(bytes),
                mData: dest
            )
        )
        withUnsafeMutablePointer(to: &abl) { ptr in
            body(UnsafeMutableAudioBufferListPointer(ptr), dest)
        }
    }

    static func bitExactPathSnap(
        source: BitExactDiagnosticSourceKind = .synthetic(
            depth: .int24,
            rateLabel: "44.1 kHz",
            stereo: .identical
        ),
        tapOut: HopWidth = .int24,
        tapQuality: String = "bit-perfect",
        handoff: HopWidth = .int24,
        packed: HopWidth = .int24,
        packedRate: String = "44.1 kHz",
        dspOn: Bool = false,
        always24: Bool = false,
        always24Parked: Bool = false,
        showsHTTP: Bool = false,
        httpSending: Bool = false,
        showsDAC: Bool = true,
        auhal: HopWidth = .int24,
        device: HopWidth = .int24,
        integerClient: Bool = true,
        integerDeclined: Bool = false,
        usbVolume: Bool = true,
        deviceName: String = "FiiO KA3",
        remaining: Int? = 4,
        active: Bool = true,
        ingestOn: Bool = true,
        musicPlaying: Bool = false
    ) -> BitExactPathSnapshot {
        BitExactPathSnapshot(
            source: source,
            tapOutWidth: tapOut,
            tapQuality: tapQuality,
            handoffWidth: handoff,
            packedWidth: packed,
            packedRateLabel: packedRate,
            dspOn: dspOn,
            always24: always24,
            always24Parked: always24Parked,
            showsHTTP: showsHTTP,
            httpSending: httpSending,
            showsDAC: showsDAC,
            auhalWidth: auhal,
            deviceWidth: device,
            integerClient: integerClient,
            integerDeclined: integerDeclined,
            usbVolume: usbVolume,
            deviceName: deviceName,
            remainingSeconds: remaining,
            active: active,
            ingestOn: ingestOn,
            musicPlaying: musicPlaying
        )
    }

    /// Minimal little-endian RIFF/WAVE PCM for loader tests (not an RME file).
    static func makeWAV(
        rate: Int,
        depth: Int,
        pcm: Data,
        channels: Int = 2,
        audioFormat: UInt16 = 1,
        validBits: Int? = nil,
        containerBytes: Int? = nil,
        ieeeFloat: Bool = false,
        fmtSize: UInt32? = nil,
        extraOddList: Bool = false
    ) -> Data {
        let container = containerBytes ?? max(depth / 8, 1)
        let bpf = channels * container
        let byteRate = rate * bpf
        let extensible = audioFormat == 0xFFFE
        let fmtPayload: UInt32 = fmtSize ?? (extensible ? 40 : 16)
        var data = Data()
        func appendASCII(_ s: String) {
            data.append(contentsOf: s.utf8)
        }
        func appendU16(_ v: UInt16) {
            var le = v.littleEndian
            withUnsafeBytes(of: &le) { data.append(contentsOf: $0) }
        }
        func appendU32(_ v: UInt32) {
            var le = v.littleEndian
            withUnsafeBytes(of: &le) { data.append(contentsOf: $0) }
        }
        appendASCII("RIFF")
        let listBytes = extraOddList ? 10 : 0
        appendU32(UInt32(20 + Int(fmtPayload) + pcm.count + listBytes))
        appendASCII("WAVE")
        appendASCII("fmt ")
        appendU32(fmtPayload)
        let fmtStart = data.count
        appendU16(audioFormat)
        appendU16(UInt16(channels))
        appendU32(UInt32(rate))
        appendU32(UInt32(byteRate))
        appendU16(UInt16(bpf))
        appendU16(UInt16(depth))
        if extensible, fmtPayload >= 40 {
            appendU16(22)
            appendU16(UInt16(validBits ?? depth))
            appendU32(0x3)
            if ieeeFloat {
                data.append(contentsOf: [
                    0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                    0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
                ])
            } else {
                data.append(contentsOf: [
                    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                    0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71,
                ])
            }
        }
        let writtenFmt = data.count - fmtStart
        if writtenFmt < Int(fmtPayload) {
            data.append(contentsOf: Data(count: Int(fmtPayload) - writtenFmt))
        }
        if extraOddList {
            appendASCII("LIST")
            appendU32(1)
            data.append(0x58)
            data.append(0x00)
        }
        appendASCII("data")
        appendU32(UInt32(pcm.count))
        data.append(pcm)
        return data
    }
}
