@testable import Quantap
import Testing

extension SignalPathSnapshotTests {
    @Test func egressDetailDashWhenPhysicalDisagreesOrNilDuringProgram() {
        let mix = StreamFormat.rateLabel(for: StreamFormat.cdRate)
        let os = StreamFormat.rateLabel(for: 705_600)
        #expect(mix != "—")
        #expect(os != mix)

        #expect(StreamFormat.egressDetail(
            hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: 705_600,
            phase: .ready, targetHz: StreamFormat.cdRate, fallbackFormatHz: StreamFormat.cdRate
        ) == os, "ready device rate is the egress even when it is Mix×L")
        #expect(StreamFormat.egressDetail(
            hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: nil,
            phase: .ready, targetHz: 0, fallbackFormatHz: StreamFormat.cdRate
        ) == "—", "nil snapshot + target 0")
        #expect(StreamFormat.egressDetail(
            hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: nil,
            phase: .settling, targetHz: StreamFormat.cdRate, fallbackFormatHz: StreamFormat.cdRate
        ) == "—", "nil snapshot while settling")
        #expect(StreamFormat.egressDetail(
            hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: nil,
            phase: .reopening, targetHz: StreamFormat.cdRate, fallbackFormatHz: 96_000
        ) == "—", "nil snapshot while reopening — no pack fallback")
        #expect(StreamFormat.egressDetail(
            hunting: false, logicalHz: 0, physicalHz: nil,
            phase: .settling, targetHz: StreamFormat.cdRate, fallbackFormatHz: StreamFormat.cdRate
        ) == "—", "in-flight does not paint fallback format")
        #expect(StreamFormat.egressDetail(
            hunting: true, logicalHz: StreamFormat.cdRate, physicalHz: 705_600,
            phase: .ready, targetHz: StreamFormat.cdRate, fallbackFormatHz: StreamFormat.cdRate
        ) == os, "a ready device rate stays visible while the grid is marked hunting")
        #expect(StreamFormat.egressDetail(
            hunting: true, logicalHz: 96_000, physicalHz: 768_000,
            phase: .ready, targetHz: 0, fallbackFormatHz: 96_000
        ) == StreamFormat.rateLabel(for: 768_000), "ready speaker rate shows when the grid is still hunting and no program target was latched")
        #expect(StreamFormat.egressDetail(
            hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: StreamFormat.cdRate,
            phase: .ready, targetHz: StreamFormat.cdRate, fallbackFormatHz: 96_000
        ) == mix, "phys matches logical")
        #expect(StreamFormat.egressDetail(
            hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: nil,
            phase: .ready, targetHz: StreamFormat.cdRate, fallbackFormatHz: 96_000
        ) == mix, "nil snapshot while Ready with owned target may paint logical")
        #expect(StreamFormat.egressDetail(
            hunting: false, logicalHz: 0, physicalHz: nil,
            phase: .ready, targetHz: StreamFormat.cdRate, fallbackFormatHz: StreamFormat.cdRate
        ) == mix, "Ready owned target uses fallback when logical is unset")
        #expect(StreamFormat.egressDetail(
            hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: 0,
            phase: .ready, targetHz: 0, fallbackFormatHz: StreamFormat.cdRate
        ) == "—", "physical 0 is unknown during target 0")

        #expect(StreamFormat.dacHeroHz(physicalHz: 0) == nil, "unknown physical does not paint the packed pipe rate")
        #expect(StreamFormat.dacHeroHz(physicalHz: StreamFormat.cdRate) == StreamFormat.cdRate, "the card clock is the programmed physical rate")
        #expect(StreamFormat.dacHeroHz(physicalHz: 705_600) == 705_600, "a programmed Mix×L physical rate stays on the card")
        #expect(!(StreamFormat.programInFlight(phase: .ready, targetHz: StreamFormat.cdRate)))
        #expect(StreamFormat.programInFlight(phase: .ready, targetHz: 0))
        #expect(StreamFormat.programInFlight(phase: .settling, targetHz: StreamFormat.cdRate))
        #expect(StreamFormat.programInFlight(phase: .reopening, targetHz: 96_000))
    }

    @Test func colorContractHopFlags() {
        let green = SignalPathHop(id: .mix, detail: "96 kHz", tone: Int32(quantapSignalPathToneGreen))
        let blue = SignalPathHop(id: .dsp, detail: "×4 MQT", tone: Int32(quantapSignalPathToneBlue))
        let amber = SignalPathHop(id: .volume, detail: "Software", tone: Int32(quantapSignalPathToneAmber))
        let red = SignalPathHop(id: .music, detail: "Sound Check", tone: Int32(quantapSignalPathToneRed))
        let grey = SignalPathHop(id: .source, detail: "—", tone: Int32(quantapSignalPathToneNeutral))

        #expect(green.isGood)
        #expect(!(green.isDegraded))
        #expect(!(green.isUnknown))

        #expect(blue.isGood, "blue DSP = user-chosen, arrows healthy")
        #expect(!(blue.isDegraded), "blue is not integrity-fault orange")
        #expect(!(blue.isUnknown), "blue is not grey unknown")

        #expect(!(amber.isGood))
        #expect(amber.isDegraded)
        #expect(!(amber.isUnknown))

        #expect(!(red.isGood))
        #expect(red.isDegraded)

        #expect(!(grey.isGood))
        #expect(!(grey.isDegraded))
        #expect(grey.isUnknown)
    }

    @Test func parkedKnownPathIsGreenNotUnknown() {
        let snap = SignalPathSnapshot.make(
            generation: 9,
            hunting: false,
            musicConflicts: [],
            musicSnapshot: MusicPlaybackSnapshot(
                losslessEnabled: true,
                streamQuality: .lossless,
                downloadQuality: .lossless,
                atmos: .off,
                soundCheck: false,
                eqEnabled: false,
                soundVolume: 100
            ),
            mixDetail: "44.1 kHz",
            sourceDetail: "ready",
            sourceProven: true,
            dspOn: false,
            dspMultiplier: 1,
            dspFilterName: "",
            egressDetail: "44.1 kHz",
            sinkDetail: "DAC · KA3",
            sinkArmed: true,
            volumeIsDAC: true
        )
        for hop in snap.hopsList {
            #expect(hop.tone == Int32(quantapSignalPathToneGreen), "\(hop.label)")
            #expect(hop.isGood, "\(hop.label)")
            #expect(!(hop.isUnknown), "\(hop.label)")
        }
        #expect(snap.hopsList[2].detailText == "ready")
    }

    @Test func trulyUnknownPathStaysNeutral() {
        let snap = SignalPathSnapshot.make(
            generation: 10,
            hunting: false,
            musicConflicts: [],
            musicSnapshot: nil,
            mixDetail: "—",
            sourceDetail: "—",
            sourceProven: false,
            dspOn: false,
            dspMultiplier: 1,
            dspFilterName: "",
            egressDetail: "—",
            sinkDetail: "—",
            sinkArmed: false,
            volumeIsDAC: true
        )
        for hop in snap.hopsList where hop.hopID != .music {
            #expect(hop.tone == Int32(quantapSignalPathToneNeutral), "\(hop.label)")
            #expect(hop.isUnknown, "\(hop.label)")
            #expect(!(hop.isDegraded), "\(hop.label)")
        }
    }

    @Test func musicHygieneCollapsesWhenConfirmedLossless() {
        let clean = MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .lossless,
            downloadQuality: .lossless,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100
        )
        #expect(clean.looksConfirmedLossless)
        #expect(SignalPathSnapshot.musicHygieneDetail(clean) == "", "looksConfirmedLossless → no Lossless · 100% subtitle")
        let lossy = MusicPlaybackSnapshot(
            losslessEnabled: false,
            streamQuality: .highQuality,
            downloadQuality: .highQuality,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100
        )
        #expect(SignalPathSnapshot.musicHygieneDetail(lossy) == "Lossy · 100%")
        let quiet = MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .lossless,
            downloadQuality: .lossless,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 80
        )
        #expect(SignalPathSnapshot.musicHygieneDetail(quiet) == "Lossless · 80%")
        #expect(SignalPathSnapshot.musicHygieneDetail(nil) == "")
    }

    @Test func signalPathDSPHonestyRequiresLivePipeline() {
        #expect(QuantapSignalPathPresentation.paintsOn(sessionEnabled: true, livePipelineAttached: true))
        #expect(!(QuantapSignalPathPresentation.paintsOn(sessionEnabled: true, livePipelineAttached: false)), "session enable without a live pipeline is requested-only")
        #expect(!(QuantapSignalPathPresentation.paintsOn(sessionEnabled: false, livePipelineAttached: true)))
        #expect(!(QuantapSignalPathPresentation.paintsOn(sessionEnabled: false, livePipelineAttached: false)))
    }
}
