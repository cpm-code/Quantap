import Foundation

enum SignalPathHopID: String, Equatable, Sendable, CaseIterable {
    case music
    case mix
    case source
    case dsp
    case egress
    case sink
    case volume

    var title: String {
        switch self {
        case .music: "Music"
        case .mix: "Mix"
        case .source: "Source"
        case .dsp: "DSP"
        case .egress: "Egress"
        case .sink: "Sink"
        case .volume: "Volume"
        }
    }

    var policyCode: Int32 {
        switch self {
        case .music: Int32(quantapSignalPathHopMusic)
        case .mix: Int32(quantapSignalPathHopMix)
        case .source: Int32(quantapSignalPathHopSource)
        case .dsp: Int32(quantapSignalPathHopDSP)
        case .egress: Int32(quantapSignalPathHopEgress)
        case .sink: Int32(quantapSignalPathHopSink)
        case .volume: Int32(quantapSignalPathHopVolume)
        }
    }

    init(policyCode: Int32) {
        switch policyCode {
        case Int32(quantapSignalPathHopMix): self = .mix
        case Int32(quantapSignalPathHopSource): self = .source
        case Int32(quantapSignalPathHopDSP): self = .dsp
        case Int32(quantapSignalPathHopEgress): self = .egress
        case Int32(quantapSignalPathHopSink): self = .sink
        case Int32(quantapSignalPathHopVolume): self = .volume
        default: self = .music
        }
    }
}

extension QuantapSignalPathHopPaint {
    init(id: SignalPathHopID, detail: String, tone: Int32) {
        self.init()
        self.id = id.policyCode
        self.tone = tone
        quantapBridgedCopyFixedCString(&self.detail, detail)
    }

    var hopID: SignalPathHopID {
        SignalPathHopID(policyCode: id)
    }

    var detailText: String {
        quantapBridgedFixedCString(detail)
    }

    var showsTick: Bool {
        tone == Int32(quantapSignalPathToneGreen) || tone == Int32(quantapSignalPathToneBlue)
    }

    var showsQuietMark: Bool {
        tone == Int32(quantapSignalPathToneAmber)
    }

    var isGood: Bool {
        tone == Int32(quantapSignalPathToneGreen) || tone == Int32(quantapSignalPathToneBlue)
    }

    var isDegraded: Bool {
        tone == Int32(quantapSignalPathToneAmber) || tone == Int32(quantapSignalPathToneRed)
    }

    var isUnknown: Bool {
        tone == Int32(quantapSignalPathToneNeutral)
    }

    var label: String {
        let d = detailText.trimmingCharacters(in: .whitespacesAndNewlines)
        return d.isEmpty ? hopID.title : "\(hopID.title) · \(d)"
    }
}

extension QuantapSignalPathPaint: Equatable {
    public static func == (lhs: QuantapSignalPathPaint, rhs: QuantapSignalPathPaint) -> Bool {
        guard lhs.generation == rhs.generation, lhs.hopCount == rhs.hopCount else { return false }
        return lhs.hopsList == rhs.hopsList
    }

    var hopsList: [QuantapSignalPathHopPaint] {
        (0..<Int(hopCount)).map { index in
            withUnsafePointer(to: hops) { ptr in
                ptr.withMemoryRebound(to: QuantapSignalPathHopPaint.self, capacity: 8) { $0[index] }
            }
        }
    }
}

extension QuantapSignalPathHopPaint: Equatable {
    public static func == (lhs: QuantapSignalPathHopPaint, rhs: QuantapSignalPathHopPaint) -> Bool {
        lhs.id == rhs.id && lhs.tone == rhs.tone && lhs.detailText == rhs.detailText
    }
}

typealias SignalPathSnapshot = QuantapSignalPathPaint
typealias SignalPathHop = QuantapSignalPathHopPaint

extension QuantapSignalPathPaint {
    static var idle: QuantapSignalPathPaint {
        var out = QuantapSignalPathPaint()
        quantap_signal_path_idle(&out)
        return out
    }

    static func paintsOn(sessionEnabled: Bool, livePipelineAttached: Bool) -> Bool {
        quantap_signal_path_paints_on(sessionEnabled ? 1 : 0, livePipelineAttached ? 1 : 0) != 0
    }

    static func sinkDetail(deviceName: String) -> String {
        QuantapCString.fill(80) { dst, cap in
            deviceName.withCString { name in
                quantap_signal_path_sink_detail(name, dst, cap)
            }
        }
    }

    static func dspFilterName(
        matchedPreset: String?,
        convolve: DSPConvolve,
        phase: DSPPhase,
        multiplier: Int
    ) -> String {
        QuantapCString.fill(80) { dst, cap in
            (matchedPreset ?? "").withCString { name in
                quantap_signal_path_dsp_filter_name(name, Int32(convolve.doorCode), Int32(phase.doorCode), Int32(multiplier), dst, cap)
            }
        }
    }

    static func dspStatusFilterShort(_ filterName: String) -> String {
        QuantapCString.fill(80) { dst, cap in
            filterName.withCString { name in
                quantap_signal_path_dsp_status_filter_short(name, dst, cap)
            }
        }
    }

    static func musicHygieneDetail(_ snapshot: MusicPlaybackSnapshot?) -> String {
        QuantapCString.fill(80) { dst, cap in
            quantap_signal_path_music_hygiene_detail(
                snapshot != nil ? 1 : 0,
                (snapshot?.looksConfirmedLossless ?? false) ? 1 : 0,
                (snapshot?.conflicts.isEmpty == false) ? 1 : 0,
                snapshot?.streamQuality == .hiResLossless ? 1 : 0,
                snapshot?.losslessEnabled == nil ? -1 : (snapshot?.losslessEnabled == true ? 1 : 0),
                snapshot?.soundVolume.map { Int32($0) } ?? -1,
                dst,
                cap
            )
        }
    }

    static func make(
        generation: UInt64,
        hunting: Bool,
        musicConflicts: [MusicPlaybackConflict],
        musicSnapshot: MusicPlaybackSnapshot?,
        mixDetail: String,
        sourceDetail: String,
        sourceProven: Bool,
        dspOn: Bool,
        dspMultiplier: Int,
        dspFilterName: String,
        convolutionName: String? = nil,
        egressDetail: String,
        sinkDetail: String,
        sinkArmed: Bool,
        volumeIsDAC: Bool
    ) -> QuantapSignalPathPaint {
        var facts = QuantapSignalPathFacts()
        facts.generation = generation
        facts.hunting = hunting ? 1 : 0
        facts.musicUnsafe = musicConflicts.isEmpty ? 0 : 1
        if let first = musicConflicts.first {
            quantapBridgedCopyFixedCString(&facts.musicConflictDetail, first.kind.chrome(found: first.found))
        }
        facts.hasMusicSnapshot = musicSnapshot != nil ? 1 : 0
        facts.looksConfirmedLossless = (musicSnapshot?.looksConfirmedLossless ?? false) ? 1 : 0
        facts.musicHasConflicts = (musicSnapshot?.conflicts.isEmpty == false) ? 1 : 0
        facts.streamQualityIsHiRes = musicSnapshot?.streamQuality == .hiResLossless ? 1 : 0
        facts.losslessEnabled = musicSnapshot?.losslessEnabled.map { $0 ? 1 : 0 } ?? -1
        facts.soundVolume = musicSnapshot?.soundVolume.map { Int32($0) } ?? -1
        quantapBridgedCopyFixedCString(&facts.mixDetail, mixDetail)
        quantapBridgedCopyFixedCString(&facts.sourceDetail, sourceDetail)
        facts.sourceProven = sourceProven ? 1 : 0
        facts.dspOn = dspOn ? 1 : 0
        facts.dspMultiplier = Int32(dspMultiplier)
        quantapBridgedCopyFixedCString(&facts.dspFilterName, dspFilterName)
        quantapBridgedCopyFixedCString(&facts.convolutionName, convolutionName ?? "")
        quantapBridgedCopyFixedCString(&facts.egressDetail, egressDetail)
        quantapBridgedCopyFixedCString(&facts.sinkDetail, sinkDetail)
        facts.sinkArmed = sinkArmed ? 1 : 0
        facts.volumeIsDAC = volumeIsDAC ? 1 : 0
        var paint = QuantapSignalPathPaint()
        quantap_signal_path_paint(&facts, &paint)
        return paint
    }

    static func mockL(generation: UInt64 = 1) -> QuantapSignalPathPaint {
        make(
            generation: generation,
            hunting: false,
            musicConflicts: [],
            musicSnapshot: .mockLossless100,
            mixDetail: "96 kHz",
            sourceDetail: "bit-perfect",
            sourceProven: true,
            dspOn: false,
            dspMultiplier: 1,
            dspFilterName: "",
            egressDetail: "96 kHz",
            sinkDetail: "DAC · KA3",
            sinkArmed: true,
            volumeIsDAC: true
        )
    }

    static func mockM(generation: UInt64 = 2) -> QuantapSignalPathPaint {
        make(
            generation: generation,
            hunting: true,
            musicConflicts: [],
            musicSnapshot: .mockLossless100,
            mixDetail: "Cadence",
            sourceDetail: "muted · hunting",
            sourceProven: false,
            dspOn: false,
            dspMultiplier: 1,
            dspFilterName: "",
            egressDetail: "—",
            sinkDetail: "DAC · KA3",
            sinkArmed: true,
            volumeIsDAC: true
        )
    }

    static func mockN(generation: UInt64 = 3) -> QuantapSignalPathPaint {
        make(
            generation: generation,
            hunting: false,
            musicConflicts: [],
            musicSnapshot: .mockLossless100,
            mixDetail: "96 kHz",
            sourceDetail: "24-bit lock",
            sourceProven: true,
            dspOn: true,
            dspMultiplier: 4,
            dspFilterName: "MQT half-band",
            egressDetail: "384 kHz",
            sinkDetail: "DAC · KA3",
            sinkArmed: true,
            volumeIsDAC: true
        )
    }

    static func mockO(generation: UInt64 = 4) -> QuantapSignalPathPaint {
        make(
            generation: generation,
            hunting: false,
            musicConflicts: [],
            musicSnapshot: .mockLossless100,
            mixDetail: "96 kHz",
            sourceDetail: "bit-perfect",
            sourceProven: true,
            dspOn: false,
            dspMultiplier: 1,
            dspFilterName: "",
            egressDetail: "96 kHz",
            sinkDetail: "DAC · KA3",
            sinkArmed: true,
            volumeIsDAC: false
        )
    }

    static func mockP(generation: UInt64 = 5) -> QuantapSignalPathPaint {
        make(
            generation: generation,
            hunting: true,
            musicConflicts: [
                MusicPlaybackConflict(
                    kind: .soundCheck,
                    found: "on",
                    want: "off",
                    logLine: "Music settings: Sound Check is on"
                ),
            ],
            musicSnapshot: nil,
            mixDetail: "96 kHz",
            sourceDetail: "—",
            sourceProven: false,
            dspOn: false,
            dspMultiplier: 1,
            dspFilterName: "",
            egressDetail: "—",
            sinkDetail: "DAC · KA3",
            sinkArmed: true,
            volumeIsDAC: true
        )
    }
}
