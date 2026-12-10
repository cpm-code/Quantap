import Foundation

extension CaptureChrome {
    static func qualityLabel(
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        gridPhase: GridSessionPhase = .idle,
        musicPlaying: Bool = true,
        silent: Bool,
        slidingOn: Bool,
        slidingOff: Bool,
        slidingBuilding: Bool,
        endpointLimited: Bool = false,
        scrubProving: Bool = false,
        noData: Bool = false,
        cleanWord: String = "bit-perfect"
    ) -> String {
        MixHuntChrome.qualityLabel(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: gridPhase,
            musicPlaying: musicPlaying,
            silent: silent,
            slidingOn: slidingOn,
            slidingOff: slidingOff,
            slidingBuilding: slidingBuilding,
            endpointLimited: endpointLimited,
            scrubProving: scrubProving,
            noData: noData,
            cleanWord: cleanWord
        )
    }

    /// Source Out hop facts, including the C++ silence door verdict.
    var tapHop: TapHopChromeSnapshot {
        TapHopChromeSnapshot(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: gridPhase,
            musicPlaying: musicPlaying,
            silent: silent,
            slidingOn: slidingOn,
            slidingOff: slidingOff,
            slidingBuilding: slidingBuilding,
            endpointLimited: endpointLimited,
            scrubProving: scrubProving,
            silence: silence,
            noData: noData
        )
    }

    var qualityLabel: String {
        MixHuntChrome.qualityLabel(tapHop, cleanWord: payloadKind.cleanHopWord)
    }

    static func nativeBits(
        kind: TapPayloadKind,
        confirmed: Bool,
        modified: Bool,
        musicBits: Int
    ) -> Int {
        PackedPipe.hopNativeBits(kind: kind, tapConfirmed: confirmed, tapModified: modified, musicBits: musicBits)
    }

    var nativeBits: Int {
        Self.nativeBits(kind: payloadKind, confirmed: depthConfirmed, modified: modified24, musicBits: lastMusicFormat.bitDepth)
    }

    static func rateLabel(clockHz: Double, audioFormat: StreamFormat?) -> String? {
        clockHz >= StreamFormat.minRate ? StreamFormat.rateLabel(for: clockHz) : audioFormat?.rateLabel
    }

    var rateLabel: String? {
        Self.rateLabel(clockHz: clockHz, audioFormat: audioFormat)
    }

    static func identifiedWidth(modified: Bool, nativeBits: Int) -> HopWidth {
        HopWidth.tapIdentified(modified: modified, nativeBits: nativeBits)
    }

    var identifiedWidth: HopWidth {
        Self.identifiedWidth(modified: modified24, nativeBits: nativeBits)
    }

    static func showsBitPerfect(
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        gridPhase: GridSessionPhase = .idle,
        musicPlaying: Bool = true,
        silent: Bool,
        slidingOn: Bool,
        slidingOff: Bool,
        scrubProving: Bool = false,
        noData: Bool = false
    ) -> Bool {
        MixHuntChrome.showsBitPerfect(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: gridPhase,
            musicPlaying: musicPlaying,
            silent: silent,
            slidingOn: slidingOn,
            slidingOff: slidingOff,
            scrubProving: scrubProving,
            noData: noData
        )
    }

    var showsBitPerfect: Bool {
        Self.showsBitPerfect(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: gridPhase,
            musicPlaying: musicPlaying,
            silent: silent,
            slidingOn: slidingOn,
            slidingOff: slidingOff,
            scrubProving: scrubProving,
            noData: noData
        )
    }

    static func statusHelp(holdCause: LocalDACHoldCause) -> String? {
        holdCause.qualityHelp
    }

    var statusHelp: String? {
        Self.statusHelp(holdCause: holdCause)
    }

    static func huntLabel(
        streaming: Bool,
        phase: ReclockPhase,
        holdCause: LocalDACHoldCause
    ) -> String? {
        // Hold cause can outlive Stop; show TAP hunt labels only while streaming.
        if streaming, let label = holdCause.tapCardLabel { return label }
        return TapCardHuntLabel.resolve(streaming: streaming, phase: phase, holdCause: .none)?.rawValue
    }

    var huntLabel: String? {
        Self.huntLabel(streaming: streaming, phase: reclockPhase, holdCause: holdCause)
    }

    static func qualityHelp(
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        gridPhase: GridSessionPhase = .idle,
        musicPlaying: Bool = true,
        silent: Bool,
        slidingOn: Bool,
        slidingOff: Bool,
        slidingBuilding: Bool,
        floatPCMUnitDyadic: Bool,
        payloadKind: TapPayloadKind,
        handoff24: Bool,
        scrubProving: Bool = false,
        silence: Int32 = 0,
        noData: Bool = false
    ) -> String {
        if let huntHelp = MixHuntChrome.qualityHelp(
            TapHopChromeSnapshot(
                huntCadence: huntCadence,
                streaming: streaming,
                gridPhase: gridPhase,
                musicPlaying: musicPlaying,
                silent: silent,
                slidingOn: slidingOn,
                slidingOff: slidingOff,
                slidingBuilding: slidingBuilding,
                scrubProving: scrubProving,
                silence: silence,
                noData: noData
            )
        ) {
            return huntHelp
        }
        let mayPaint = MixHuntChrome.mayPaintSlidingHopQuality(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: gridPhase,
            scrubProving: scrubProving
        )
        return CaptureChromePaint.cString(cap: 192) { buf, cap in
            quantap_capture_quality_tail_help(
                silent ? 1 : 0,
                musicPlaying ? 1 : 0,
                slidingOff ? 1 : 0,
                slidingOn ? 1 : 0,
                mayPaint ? 1 : 0,
                TapPayloadChrome.qualityIsInt16(payloadKind) ? 1 : 0,
                handoff24 ? 1 : 0,
                floatPCMUnitDyadic ? 1 : 0,
                buf,
                cap
            )
        }
    }

    func qualityHelp(handoff24: Bool) -> String {
        Self.qualityHelp(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: gridPhase,
            musicPlaying: musicPlaying,
            silent: silent,
            slidingOn: slidingOn,
            slidingOff: slidingOff,
            slidingBuilding: slidingBuilding,
            floatPCMUnitDyadic: floatPCMUnitDyadic,
            payloadKind: payloadKind,
            handoff24: handoff24,
            scrubProving: scrubProving,
            silence: silence,
            noData: noData
        )
    }

    static func qualityTone(
        huntCadence: MixHuntCadenceSnapshot = .inactive,
        streaming: Bool = true,
        gridPhase: GridSessionPhase = .idle,
        musicPlaying: Bool = true,
        silent: Bool,
        slidingOn: Bool,
        slidingOff: Bool,
        slidingBuilding: Bool,
        endpointLimited: Bool = false,
        scrubProving: Bool = false,
        noData: Bool = false,
        cleanWord: String = "bit-perfect"
    ) -> Tone {
        MixHuntChrome.qualityTone(
            huntCadence: huntCadence,
            streaming: streaming,
            gridPhase: gridPhase,
            musicPlaying: musicPlaying,
            silent: silent,
            slidingOn: slidingOn,
            slidingOff: slidingOff,
            slidingBuilding: slidingBuilding,
            endpointLimited: endpointLimited,
            scrubProving: scrubProving,
            noData: noData,
            cleanWord: cleanWord
        )
    }

    var qualityTone: Tone {
        MixHuntChrome.qualityTone(tapHop, cleanWord: payloadKind.cleanHopWord)
    }

    static func status(
        streaming: Bool,
        phase: ReclockPhase,
        holdCause: LocalDACHoldCause,
        stateKind: StateKind,
        halPressure: Bool,
        tapAllowed: Bool
    ) -> String {
        if let hunt = huntLabel(streaming: streaming, phase: phase, holdCause: holdCause) {
            return hunt
        }
        return CaptureChromePaint.cString(cap: 48) { buf, cap in
            quantap_capture_status_line(policyCode(stateKind), halPressure ? 1 : 0, streaming ? 1 : 0, tapAllowed ? 1 : 0, buf, cap)
        }
    }

    var status: String {
        Self.status(
            streaming: streaming,
            phase: reclockPhase,
            holdCause: holdCause,
            stateKind: stateKind,
            halPressure: halPressure,
            tapAllowed: tapAllowed
        )
    }

    static func statusTone(
        streaming: Bool,
        phase: ReclockPhase,
        holdCause: LocalDACHoldCause,
        stateKind: StateKind,
        halPressure: Bool,
        tapAllowed: Bool,
        pipeBitPerfect: Bool
    ) -> Tone {
        policyFromCode(
            quantap_capture_status_tone(
                TapCardHuntLabel.forcesYellow(streaming: streaming, holdCause: holdCause) ? 1 : 0,
                TapCardHuntLabel.forcesOrange(
                    streaming: streaming, phase: phase, holdCause: holdCause
                ) ? 1 : 0,
                policyCode(stateKind),
                halPressure ? 1 : 0,
                streaming ? 1 : 0,
                tapAllowed ? 1 : 0,
                pipeBitPerfect ? 1 : 0
            ),
            unknown: .secondary
        )
    }

    func statusTone(pipeBitPerfect: Bool) -> Tone {
        Self.statusTone(
            streaming: streaming,
            phase: reclockPhase,
            holdCause: holdCause,
            stateKind: stateKind,
            halPressure: halPressure,
            tapAllowed: tapAllowed,
            pipeBitPerfect: pipeBitPerfect
        )
    }

    static func rateMatch(_ music: StreamFormat?, _ tap: StreamFormat?) -> Match? {
        guard let music, let tap else { return nil }
        let code = quantap_capture_rate_match(music.sampleRate, tap.sampleRate, StreamFormat.minRate)
        if code < 0 { return nil }
        return policyFromCode(code, unknown: .mismatch)
    }

    var match: Match? {
        Self.rateMatch(inputFormat, audioFormat)
    }
}

extension CaptureChrome {
    static func matchRow(
        stateKind: StateKind,
        musicSource: Bool,
        musicTrackKnown: Bool,
        outputWarning: String?,
        music: StreamFormat?,
        tap: StreamFormat?
    ) -> String {
        let warning = outputWarning ?? ""
        let musicLabel = music?.rateLabel ?? ""
        let tapLabel = tap?.rateLabel ?? ""
        let matchCode: Int32 = {
            guard let match = rateMatch(music, tap) else { return -2 }
            return policyCode(match)
        }()
        return warning.withCString { warningPtr in
            musicLabel.withCString { musicPtr in
                tapLabel.withCString { tapPtr in
                    CaptureChromePaint.cString(cap: 160) { buf, cap in
                        quantap_capture_match_row(
                            policyCode(stateKind),
                            musicSource ? 1 : 0,
                            musicTrackKnown ? 1 : 0,
                            outputWarning != nil ? 1 : 0,
                            warningPtr,
                            musicPtr,
                            tapPtr,
                            matchCode,
                            buf,
                            cap
                        )
                    }
                }
            }
        }
    }

    var matchRow: String {
        Self.matchRow(
            stateKind: stateKind,
            musicSource: musicSource,
            musicTrackKnown: musicTrackKnown,
            outputWarning: outputWarning,
            music: inputFormat,
            tap: audioFormat
        )
    }
}
