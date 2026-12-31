import Foundation

extension CaptureChrome {
    /// Source Out hop facts, including the C++ silence bridge verdict.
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

    var showsBitPerfect: Bool {
        MixHuntChrome.showsBitPerfect(tapHop)
    }

    static func statusHelp(holdCause: LocalDACHoldCause) -> String? {
        holdCause.qualityHelp
    }

    var statusHelp: String? {
        Self.statusHelp(holdCause: holdCause)
    }

    static func albumBadgeHuntHintLine(_ hint: AlbumBadgeHint) -> String? {
        switch hint {
        case .none: nil
        case .lossless: "Lossless"
        case .hiResLossless: "Hi-Res Lossless"
        }
    }

    static func qualityHelp(
        _ tapHop: TapHopChromeSnapshot,
        floatPCMUnitDyadic: Bool,
        payloadKind: TapPayloadKind,
        handoff24: Bool
    ) -> String {
        if let huntHelp = MixHuntChrome.qualityHelp(tapHop) {
            return huntHelp
        }
        let mayPaint = MixHuntChrome.mayPaintSlidingHopQuality(
            huntCadence: tapHop.huntCadence,
            streaming: tapHop.streaming,
            gridPhase: tapHop.gridPhase,
            scrubProving: tapHop.scrubProving
        )
        return QuantapCString.fill(192) { buf, cap in
            quantap_capture_quality_tail_help(
                tapHop.silent ? 1 : 0,
                tapHop.musicPlaying ? 1 : 0,
                tapHop.slidingOff ? 1 : 0,
                tapHop.slidingOn ? 1 : 0,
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
            tapHop,
            floatPCMUnitDyadic: floatPCMUnitDyadic,
            payloadKind: payloadKind,
            handoff24: handoff24
        )
    }

    var qualityTone: Tone {
        MixHuntChrome.qualityTone(tapHop, cleanWord: payloadKind.cleanHopWord)
    }

    static func rateMatch(_ music: StreamFormat?, _ tap: StreamFormat?) -> Match? {
        guard let music, let tap else { return nil }
        let code = quantap_capture_rate_match(music.sampleRate, tap.sampleRate, StreamFormat.minRate)
        if code < 0 { return nil }
        return policyFromCode(code, unknown: .mismatch)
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
                    QuantapCString.fill(160) { buf, cap in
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
