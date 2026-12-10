import AudioToolbox
import AVFoundation
import CoreAudio
import Foundation

enum BitExactPlayGate {
    static func playBlock(for cause: LocalDACHoldCause) -> BitExactPlayBlock? {
        let code = quantap_bit_exact_play_block_for_hold(policyCode(cause))
        guard code >= 0 else { return nil }
        return policyFromCode(code)
    }

    static func block(_ facts: BitExactPlayFacts) -> BitExactPlayBlock? {
        let code = quantap_bit_exact_play_block(
            facts.ingestOn ? 1 : 0,
            facts.musicPlaying ? 1 : 0,
            policyCode(facts.holdCause),
            facts.isLocalDACMode ? 1 : 0,
            facts.localDACLive ? 1 : 0,
            facts.usbVolume ? 1 : 0,
            facts.integerClient ? 1 : 0,
            facts.integerDeclined ? 1 : 0
        )
        guard code >= 0 else { return nil }
        return policyFromCode(code)
    }

    static func block(
        ingestOn: Bool,
        musicPlaying: Bool,
        holdCause: LocalDACHoldCause,
        isLocalDACMode: Bool,
        localDACLive: Bool,
        usbVolume: Bool,
        integerClient: Bool,
        integerDeclined: Bool
    ) -> BitExactPlayBlock? {
        block(
            BitExactPlayFacts(
                ingestOn: ingestOn,
                musicPlaying: musicPlaying,
                holdCause: holdCause,
                isLocalDACMode: isLocalDACMode,
                localDACLive: localDACLive,
                usbVolume: usbVolume,
                integerClient: integerClient,
                integerDeclined: integerDeclined
            )
        )
    }

    static func mayBegin(_ facts: BitExactPlayFacts) -> Bool {
        block(facts) == nil
    }

    static func mayBegin(
        ingestOn: Bool,
        musicPlaying: Bool,
        holdCause: LocalDACHoldCause,
        isLocalDACMode: Bool,
        localDACLive: Bool,
        usbVolume: Bool,
        integerClient: Bool,
        integerDeclined: Bool
    ) -> Bool {
        mayBegin(
            BitExactPlayFacts(
                ingestOn: ingestOn,
                musicPlaying: musicPlaying,
                holdCause: holdCause,
                isLocalDACMode: isLocalDACMode,
                localDACLive: localDACLive,
                usbVolume: usbVolume,
                integerClient: integerClient,
                integerDeclined: integerDeclined
            )
        )
    }

    static func disabledReason(_ facts: BitExactPlayFacts) -> String {
        guard let block = block(facts) else { return "" }
        return reason(block)
    }

    static func disabledReason(
        ingestOn: Bool,
        musicPlaying: Bool,
        holdCause: LocalDACHoldCause,
        isLocalDACMode: Bool,
        localDACLive: Bool,
        usbVolume: Bool,
        integerClient: Bool,
        integerDeclined: Bool
    ) -> String {
        disabledReason(
            BitExactPlayFacts(
                ingestOn: ingestOn,
                musicPlaying: musicPlaying,
                holdCause: holdCause,
                isLocalDACMode: isLocalDACMode,
                localDACLive: localDACLive,
                usbVolume: usbVolume,
                integerClient: integerClient,
                integerDeclined: integerDeclined
            )
        )
    }

    static func reason(_ block: BitExactPlayBlock) -> String {
        switch block {
        case .ingestOff:
            "Start ingest first so the DAC can play the pattern."
        case .musicPlaying:
            BitExactMusicBanner.pauseBeforePlay
        case .localDACHoldWait:
            LocalDACHoldCause.mixHuntWait.playReason
        case .localDACHoldStartHog:
            LocalDACHoldCause.startHog.playReason
        case .localDACHoldExpired:
            LocalDACHoldCause.waitExpired.playReason
        case .localDACHoldKeepProve:
            LocalDACHoldCause.keepProve.playReason
        case .notLocalDACMode:
            "Play needs the Local DAC output so 0 dBFS reaches the chip."
        case .localDACNotLive:
            "Start ingest first so the DAC is hogged."
        case .softwareVolume:
            "Pick USB volume so PCM stays 1 (bit-perfect)."
        case .integerDeclined:
            "Integer AUHAL was declined — Play would be float32, not bit-perfect."
        case .notIntegerClient:
            "Wait for integer AUHAL — float32 is not a bit-perfect listen."
        }
    }
}

typealias BitExactMusicBanner = QuantapBitExactMusicBanner

extension QuantapBitExactMusicBanner: Equatable, Hashable, CaseIterable {
    public static let allCases: [QuantapBitExactMusicBanner] = [
        .pauseBeforePlay, .pauseBeforeStop, .doNotStart, .startIngestFirst,
    ]

    static let pauseBeforePlay = "Music is playing. Pause it in Music.app before Play — Stop restores Source packing and that track jumps onto the DAC."
    static let pauseBeforeStop = "Music is playing. Pause it in Music.app before Stop — the track will jump onto the DAC when packing restores."
    static let doNotStart = "Do not start Music until this ends — a playing track jumps onto the DAC on Stop."
    static let startIngestFirst = "Start ingest first"

    var text: String {
        switch self {
        case .pauseBeforePlay: Self.pauseBeforePlay
        case .pauseBeforeStop: Self.pauseBeforeStop
        case .doNotStart: Self.doNotStart
        case .startIngestFirst: Self.startIngestFirst
        default: ""
        }
    }

    var urgent: Bool {
        quantap_bit_exact_music_banner_urgent(Int32(rawValue)) != 0
    }

    static func mayBegin(ingestOn: Bool, musicPlaying: Bool) -> Bool {
        quantap_bit_exact_music_may_begin(ingestOn ? 1 : 0, musicPlaying ? 1 : 0) != 0
    }

    static func banner(active: Bool, ingestOn: Bool, musicPlaying: Bool) -> BitExactMusicBanner? {
        let code = quantap_bit_exact_music_banner(active ? 1 : 0, ingestOn ? 1 : 0, musicPlaying ? 1 : 0)
        guard code >= 0 else { return nil }
        return policyFromCode(code)
    }
}

enum BitExactPlayBlock: Equatable, Hashable, Sendable, CaseIterable {
    case ingestOff
    case musicPlaying
    case localDACHoldWait
    case localDACHoldStartHog
    case localDACHoldExpired
    case localDACHoldKeepProve
    case notLocalDACMode
    case localDACNotLive
    case softwareVolume
    case integerDeclined
    case notIntegerClient
}
