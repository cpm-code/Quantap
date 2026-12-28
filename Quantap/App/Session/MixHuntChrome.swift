import Foundation

struct MixHuntCadenceSnapshot: Equatable, Sendable {
    var huntActive: Bool
    /// Internal handoff gate; cadence status lives on the IOProc row.
    var cadenceReady: Bool
    var gridOffMusicLive: Bool = false

    static let inactive = MixHuntCadenceSnapshot(
        huntActive: false,
        cadenceReady: false
    )

    static func gridOffMusicLive(_ decision: QuantapGridHuntDecision) -> Bool {
        decision.why == Int32(quantapGridHuntWhyGridOff) && decision.musicIO != 0
    }

    static func load(hunt: OpaquePointer?, phase: GridSessionPhase) -> Self {
        let status = GridHuntSnapshot.chrome(hunt)
        guard status.armed != 0 else { return .inactive }
        // Keep gridOffMusicLive ungated by .hunting so Park and Held still show the off-grid hover.
        let hunting = phase == .hunting
        return MixHuntCadenceSnapshot(
            huntActive: hunting,
            cadenceReady: hunting && status.cadenceReady != 0,
            gridOffMusicLive: gridOffMusicLive(status.lastDecision)
        )
    }
}

struct TapHopChromeSnapshot: Equatable, Sendable {
    var huntCadence: MixHuntCadenceSnapshot
    /// True when downstream ingest/DAC feed is enabled, not merely when the tap is installed.
    var streaming: Bool
    var gridPhase: GridSessionPhase
    var musicPlaying: Bool = true
    var silent: Bool
    var slidingOn: Bool
    var slidingOff: Bool
    var slidingBuilding: Bool
    var endpointLimited: Bool = false
    var scrubProving: Bool = false
    var silence: Int32 = 0
    var noData: Bool = false

    var isMonitoringIdle: Bool {
        !streaming && (gridPhase == .idle || tapHasGridLock)
    }

    var isStreamingHunt: Bool {
        streaming && gridPhase == .hunting
    }

    var tapHasGridLock: Bool {
        GridSession.mayProgressAfterLock(phase: gridPhase)
    }

    var tapIsHunting: Bool {
        if huntCadence.huntActive { return true }
        return isStreamingHunt
    }
}

enum SourcePlaybackGate: Equatable, Sendable {
    case provingSameRate
    case reclocking
}

enum MixHuntChrome {
    static func hopPaint(
        _ tap: TapHopChromeSnapshot,
        cleanWord: String = "bit-perfect"
    ) -> QuantapTapHopChromePresentation {
        var facts = QuantapTapHopChromeFacts()
        facts.huntActive = tap.huntCadence.huntActive ? 1 : 0
        facts.gridOffMusicLive = tap.huntCadence.gridOffMusicLive ? 1 : 0
        facts.streaming = tap.streaming ? 1 : 0
        facts.musicPlaying = tap.musicPlaying ? 1 : 0
        facts.silent = tap.silent ? 1 : 0
        facts.slidingOn = tap.slidingOn ? 1 : 0
        facts.slidingOff = tap.slidingOff ? 1 : 0
        facts.slidingBuilding = tap.slidingBuilding ? 1 : 0
        facts.endpointLimited = tap.endpointLimited ? 1 : 0
        facts.scrubProving = tap.scrubProving ? 1 : 0
        facts.tapHasGridLock = tap.tapHasGridLock ? 1 : 0
        facts.isStreamingHunt = tap.isStreamingHunt ? 1 : 0
        facts.gridPhaseIdle = tap.gridPhase == .idle ? 1 : 0
        facts.silence = tap.silence
        facts.noData = tap.noData ? 1 : 0
        var out = QuantapTapHopChromePresentation()
        cleanWord.withCString { ptr in
            quantap_tap_hop_chrome_presentation(&facts, ptr, &out)
        }
        return out
    }

    static func sourcePlaybackGate(_ tap: TapHopChromeSnapshot) -> SourcePlaybackGate? {
        switch hopPaint(tap).sourceGate {
        case 1: .provingSameRate
        case 2: .reclocking
        default: nil
        }
    }

    static let gridOffMusicLiveHelp = "Source off-grid"

    enum HuntCadenceHop: Equatable, Sendable {
        case cadence
    }

    static func huntCadenceHop(_ tap: TapHopChromeSnapshot) -> HuntCadenceHop? {
        hopPaint(tap).huntCadenceHop != 0 ? .cadence : nil
    }

    static func mayPaintSlidingHopQuality(_ tap: TapHopChromeSnapshot) -> Bool {
        hopPaint(tap).mayPaintSliding != 0
    }

    static func mayPaintSlidingHopQuality(
        huntCadence: MixHuntCadenceSnapshot,
        streaming: Bool,
        gridPhase: GridSessionPhase,
        scrubProving: Bool = false
    ) -> Bool {
        mayPaintSlidingHopQuality(
            TapHopChromeSnapshot(
                huntCadence: huntCadence,
                streaming: streaming,
                gridPhase: gridPhase,
                musicPlaying: true,
                silent: false,
                slidingOn: true,
                slidingOff: false,
                slidingBuilding: false,
                scrubProving: scrubProving
            )
        )
    }

    static func showsBitPerfect(_ tap: TapHopChromeSnapshot) -> Bool {
        hopPaint(tap).showsBitPerfect != 0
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
        showsBitPerfect(
            TapHopChromeSnapshot(
                huntCadence: huntCadence,
                streaming: streaming,
                gridPhase: gridPhase,
                musicPlaying: musicPlaying,
                silent: silent,
                slidingOn: slidingOn,
                slidingOff: slidingOff,
                slidingBuilding: false,
                scrubProving: scrubProving,
                noData: noData
            )
        )
    }

    static func qualityLabel(
        _ tap: TapHopChromeSnapshot,
        cleanWord: String = "bit-perfect"
    ) -> String {
        quantapBridgedFixedCString(hopPaint(tap, cleanWord: cleanWord).label)
    }

    static let noDataHelp = "No Source PCM callbacks arriving."

    static func qualityHelp(_ tap: TapHopChromeSnapshot) -> String? {
        switch hopPaint(tap).helpCode {
        case 1: gridOffMusicLiveHelp
        case 2:
            "Checking whether the source clock matches this sample rate (within ±2%). Playback starts once bit-perfect 16- or 24-bit audio is confirmed, or moves on to the next rate."
        case 3: TapPCMTraceWaiting.paused.line()
        case 4: IOProcAllowance.provingMark()
        case 5: silencePaint(tap.silence, card: Int32(quantapSilenceCardSource))?.help
        case 6: noDataHelp
        default: nil
        }
    }

    static func qualityTone(
        _ tap: TapHopChromeSnapshot,
        cleanWord: String = "bit-perfect"
    ) -> CaptureChrome.Tone {
        switch hopPaint(tap, cleanWord: cleanWord).tone {
        case 1: .green
        case 2: .orange
        case 3: .red
        default: .secondary
        }
    }

    /// Label, hover and tone the C++ silence bridge paints on `card`, or nil.
    static func silencePaint(_ code: Int32, card: Int32) -> (label: String, help: String, tone: CaptureChrome.Tone)? {
        var tone: Int32 = -1
        let (label, help) = QuantapCString.fillPair(32, 256) { labelBuf, labelCap, helpBuf, helpCap in
            tone = quantap_silence_presentation(code, card, labelBuf, labelCap, helpBuf, helpCap)
        }
        guard tone >= 0 else { return nil }
        return (label, help, tone == 3 ? .red : tone == 2 ? .orange : .secondary)
    }
}
