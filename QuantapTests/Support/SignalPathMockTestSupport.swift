import Foundation
@testable import Quantap

extension MusicPlaybackSnapshot {
    static var mockLossless100: MusicPlaybackSnapshot {
        MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .lossless,
            downloadQuality: .lossless,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100,
            soundEnhancer: false,
            transitions: false
        )
    }
}

extension QuantapSignalPathPresentation {
    private static func mock(
        generation: UInt64,
        hunting: Bool = false,
        musicConflicts: [MusicPlaybackConflict] = [],
        musicSnapshot: MusicPlaybackSnapshot? = .mockLossless100,
        mixDetail: String = "96 kHz",
        sourceDetail: String = "bit-perfect",
        sourceProven: Bool = true,
        dspOn: Bool = false,
        dspMultiplier: Int = 1,
        dspFilterName: String = "",
        egressDetail: String = "96 kHz",
        volumeIsDAC: Bool = true
    ) -> QuantapSignalPathPresentation {
        make(
            generation: generation,
            hunting: hunting,
            musicConflicts: musicConflicts,
            musicSnapshot: musicSnapshot,
            mixDetail: mixDetail,
            sourceDetail: sourceDetail,
            sourceProven: sourceProven,
            dspOn: dspOn,
            dspMultiplier: dspMultiplier,
            dspFilterName: dspFilterName,
            egressDetail: egressDetail,
            sinkDetail: "DAC · KA3",
            sinkArmed: true,
            volumeIsDAC: volumeIsDAC
        )
    }

    static func mockL(generation: UInt64 = 1) -> QuantapSignalPathPresentation {
        mock(generation: generation)
    }

    static func mockM(generation: UInt64 = 2) -> QuantapSignalPathPresentation {
        mock(
            generation: generation,
            hunting: true,
            mixDetail: "Cadence",
            sourceDetail: "muted · hunting",
            sourceProven: false,
            egressDetail: "—"
        )
    }

    static func mockN(generation: UInt64 = 3) -> QuantapSignalPathPresentation {
        mock(
            generation: generation,
            sourceDetail: "24-bit lock",
            dspOn: true,
            dspMultiplier: 4,
            dspFilterName: "MQT half-band",
            egressDetail: "384 kHz"
        )
    }

    static func mockO(generation: UInt64 = 4) -> QuantapSignalPathPresentation {
        mock(generation: generation, volumeIsDAC: false)
    }

    static func mockP(generation: UInt64 = 5) -> QuantapSignalPathPresentation {
        mock(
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
            sourceDetail: "—",
            sourceProven: false,
            egressDetail: "—"
        )
    }
}
