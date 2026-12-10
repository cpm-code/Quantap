import Foundation

enum SourceIoprocRow {
    static let label = "IOProc"
    static let help =
        "Off-grid IOProc streak / pre-roll used / budget · measured IOProc cadence % off expected sample rate (±2% band)."

    static func value(
        taken: Int,
        used: Int,
        budget: Int,
        measuredHz: Double = 0,
        expectedHz: Double = 0,
        lost: Bool = false
    ) -> String {
        paint(
            taken: Int32(clamping: taken),
            used: Int32(clamping: used),
            budget: Int32(clamping: budget),
            measuredHz: measuredHz,
            expectedHz: expectedHz,
            lost: lost ? 1 : 0
        )
    }

    private static func paint(
        taken: Int32,
        used: Int32,
        budget: Int32,
        measuredHz: Double,
        expectedHz: Double,
        lost: Int32
    ) -> String {
        CaptureChromePaint.cString(cap: 64) { buf, cap in
            _ = quantap_source_ioproc_row_paint(taken, used, budget, measuredHz, expectedHz, lost, buf, cap)
        }
    }
}

struct CaptureChrome: Equatable, Sendable {
    var usesLoopback: Bool
    var tapIOFormat: StreamFormat?
    var tapSampleRate: Double
    var loopbackSampleRate: Double
    var inputFormat: StreamFormat?
    var lastMusicFormat: StreamFormat
    var clockHz: Double
    var payloadKind: TapPayloadKind
    var silent: Bool
    var modified24: Bool
    var floatPCMUnitDyadic: Bool
    var slidingOn: Bool
    var slidingOff: Bool
    var slidingBuilding: Bool
    var endpointLimited: Bool = false
    var depthConfirmed: Bool
    var holdCause: LocalDACHoldCause
    var stateKind: StateKind
    var streaming: Bool
    var reclockPhase: ReclockPhase
    var halPressure: Bool
    var tapAllowed: Bool
    var musicSource: Bool
    var musicPlaying: Bool
    var musicTrackKnown: Bool
    var outputWarning: String?
    var rateOrigin: RateOrigin?
    var huntCadence: MixHuntCadenceSnapshot
    var gridPhase: GridSessionPhase
    var scrubProving: Bool = false
    var silence: Int32 = 0
    var noData: Bool = false
    var localDACHolding: Bool {
        holdCause.isHolding
    }

    enum StateKind: String, Equatable, Sendable, CaseIterable {
        case idle
        case running
        case switching
        case failed
    }

    enum Tone: String, Equatable, Sendable, CaseIterable {
        case secondary
        case orange
        case yellow
        case green
        case gray
        case blue
        case red
    }

    enum Match: String, Equatable, Sendable, CaseIterable {
        case match
        case src
        case mismatch

        var badge: String {
            switch self {
            case .match: "Match"
            case .src: "Resampled"
            case .mismatch: "Mismatch"
            }
        }

        static var badges: [String] {
            allCases.map(\.badge)
        }
    }

    static let `default` = CaptureChrome(
        usesLoopback: false,
        tapIOFormat: nil,
        tapSampleRate: 0,
        loopbackSampleRate: 0,
        inputFormat: nil,
        lastMusicFormat: .fallback,
        clockHz: 0,
        payloadKind: .unknown,
        silent: false,
        modified24: false,
        floatPCMUnitDyadic: false,
        slidingOn: false,
        slidingOff: false,
        slidingBuilding: false,
        depthConfirmed: false,
        holdCause: .none,
        stateKind: .idle,
        streaming: false,
        reclockPhase: .matching,
        halPressure: false,
        tapAllowed: false,
        musicSource: true,
        musicPlaying: false,
        musicTrackKnown: false,
        outputWarning: nil,
        rateOrigin: nil,
        huntCadence: .inactive,
        gridPhase: .idle
    )

    static func isDepthConfirmed(gridConfirm: Int) -> Bool {
        gridConfirm >= AudioFormatAnalyzer.confirmWindows
    }

    static func isSlidingOnGrid(slidingOn: Bool) -> Bool {
        slidingOn
    }

    var isSlidingOnGrid: Bool {
        Self.isSlidingOnGrid(slidingOn: slidingOn)
    }

    static func stateKind(_ state: CaptureState) -> StateKind {
        switch state {
        case .idle: .idle
        case .running: .running
        case .switching: .switching
        case .failed: .failed
        }
    }

    static func audioFormat(
        usesLoopback: Bool,
        tapIOFormat: StreamFormat?,
        tapSampleRate: Double,
        loopbackSampleRate: Double,
        inputFormat: StreamFormat?,
        lastMusicFormat: StreamFormat,
        payloadKind: TapPayloadKind
    ) -> StreamFormat? {
        if usesLoopback { return tapIOFormat }
        let rate: Double = if tapSampleRate >= StreamFormat.minRate {
            tapSampleRate
        } else if loopbackSampleRate >= StreamFormat.minRate {
            loopbackSampleRate
        } else {
            inputFormat?.sampleRate ?? lastMusicFormat.sampleRate
        }
        guard rate >= StreamFormat.minRate else { return nil }
        let depth = payloadKind.nativeBitDepth(fallback: lastMusicFormat.bitDepth)
        return StreamFormat(sampleRate: rate, bitDepth: depth, channels: 2)
    }

    var audioFormat: StreamFormat? {
        Self.audioFormat(
            usesLoopback: usesLoopback,
            tapIOFormat: tapIOFormat,
            tapSampleRate: tapSampleRate,
            loopbackSampleRate: loopbackSampleRate,
            inputFormat: inputFormat,
            lastMusicFormat: lastMusicFormat,
            payloadKind: payloadKind
        )
    }

    static func showsScrubWitness(sawOffUnitDyadic: Bool) -> Bool {
        sawOffUnitDyadic
    }
}

func policyCode<T: CaseIterable & Equatable>(_ value: T) -> Int32 {
    var index: Int32 = 0
    for item in T.allCases {
        if item == value { return index }
        index += 1
    }
    return policyCodeTrapUnknown(T.self, value: value)
}

func policyFromCode<T: CaseIterable>(_ code: Int32) -> T? {
    guard let index = Int(exactly: code), index >= 0 else { return nil }
    var i = 0
    for item in T.allCases {
        if i == index { return item }
        i += 1
    }
    return nil
}

func policyFromCode<T: CaseIterable>(_ code: Int32, unknown: T) -> T {
    if let value: T = policyFromCode(code) { return value }
    QuantapLog.mixClock(.general, "unknown policy code for \(T.self): \(code)", component: .settings)
    return unknown
}

private func policyCodeTrapUnknown<T>(_ type: T.Type, value: T) -> Int32 {
    #if DEBUG
    preconditionFailure("unknown policy case for \(type): \(value)")
    #else
    assertionFailure("unknown policy case for \(type): \(value)")
    QuantapLog.mixClock(.general, "unknown policy case for \(type): \(value)", component: .settings)
    return 0
    #endif
}

enum CaptureChromePaint {
    static func cString(cap: Int, body: (UnsafeMutablePointer<CChar>, Int32) -> Void) -> String {
        QuantapCString.fill(cap, body)
    }
}

enum CaptureState: Equatable {
    case idle
    case running(StreamFormat)
    case switching(from: StreamFormat, to: StreamFormat)
    case failed(String)
}

enum CaptureError: LocalizedError {
    case musicNotRunning
    case osStatus(String, OSStatus)
    case tapSilent
    case notBitPerfect(String)
    case noLoopback
    case noMonitor
    case noExclusiveDump
    case sourceNotRunning(String)
    case microphoneDenied

    var errorDescription: String? {
        switch self {
        case .musicNotRunning:
            "Music.app is not running — open Apple Music, then start the stream."
        case .osStatus(let what, let status):
            "\(what) failed (\(status))"
        case .tapSilent:
            "Source capture installed but no PCM arrived — the source graph was not live."
        case .notBitPerfect(let detail):
            detail
        case .noLoopback:
            "No loopback device found. Install a 2-channel loopback driver."
        case .noMonitor:
            "No playback device. Pick speakers, the DAC, or another output under Local DAC."
        case .noExclusiveDump:
            "Apple Music only needs a second output for everything else. Install a 2-channel loopback driver, or keep Mac speakers available so the DAC can be exclusive."
        case .sourceNotRunning(let name):
            "\(name) is not running — open it, then start the stream."
        case .microphoneDenied:
            "Allow Quantap in System Settings → Privacy & Security → Microphone."
        }
    }
}
