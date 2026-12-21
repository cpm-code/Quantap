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

    static func mayBegin(_ facts: BitExactPlayFacts) -> Bool {
        block(facts) == nil
    }

    static func disabledReason(_ facts: BitExactPlayFacts) -> String {
        guard let block = block(facts) else { return "" }
        return reason(block)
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
            "Start playback first so Quantap has exclusive DAC access."
        case .softwareVolume:
            "Switch to USB hardware volume so audio stays at full scale (bit-perfect)."
        case .integerDeclined:
            "Your DAC declined integer mode — output would be 32-bit float, not bit-perfect."
        case .notIntegerClient:
            "Waiting for integer mode — 32-bit float is not a bit-perfect listen."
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
