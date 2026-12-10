@testable import Quantap
import XCTest

extension SignalPathSnapshotTests {
    func testEgressDetailDashWhenPhysicalDisagreesOrNilDuringProgram() {
        let mix = StreamFormat.rateLabel(for: StreamFormat.cdRate)
        let os = StreamFormat.rateLabel(for: 705_600)
        XCTAssertNotEqual(mix, "—")
        XCTAssertNotEqual(os, mix)

        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: 705_600,
                phase: .ready, targetHz: StreamFormat.cdRate, fallbackFormatHz: StreamFormat.cdRate
            ),
            os,
            "ready device rate is the egress even when it is Mix×L"
        )
        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: nil,
                phase: .ready, targetHz: 0, fallbackFormatHz: StreamFormat.cdRate
            ),
            "—",
            "nil snapshot + target 0"
        )
        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: nil,
                phase: .settling, targetHz: StreamFormat.cdRate, fallbackFormatHz: StreamFormat.cdRate
            ),
            "—",
            "nil snapshot while settling"
        )
        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: nil,
                phase: .reopening, targetHz: StreamFormat.cdRate, fallbackFormatHz: 96_000
            ),
            "—",
            "nil snapshot while reopening — no pack fallback"
        )
        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: false, logicalHz: 0, physicalHz: nil,
                phase: .settling, targetHz: StreamFormat.cdRate, fallbackFormatHz: StreamFormat.cdRate
            ),
            "—",
            "in-flight does not paint fallback format"
        )
        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: true, logicalHz: StreamFormat.cdRate, physicalHz: 705_600,
                phase: .ready, targetHz: StreamFormat.cdRate, fallbackFormatHz: StreamFormat.cdRate
            ),
            os,
            "a ready device rate stays visible while the grid is marked hunting"
        )
        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: true, logicalHz: 96_000, physicalHz: 768_000,
                phase: .ready, targetHz: 0, fallbackFormatHz: 96_000
            ),
            StreamFormat.rateLabel(for: 768_000),
            "ready speaker rate shows when the grid is still hunting and no program target was latched"
        )
        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: StreamFormat.cdRate,
                phase: .ready, targetHz: StreamFormat.cdRate, fallbackFormatHz: 96_000
            ),
            mix,
            "phys matches logical"
        )
        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: nil,
                phase: .ready, targetHz: StreamFormat.cdRate, fallbackFormatHz: 96_000
            ),
            mix,
            "nil snapshot while Ready with owned target may paint logical"
        )
        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: false, logicalHz: 0, physicalHz: nil,
                phase: .ready, targetHz: StreamFormat.cdRate, fallbackFormatHz: StreamFormat.cdRate
            ),
            mix,
            "Ready owned target uses fallback when logical is unset"
        )
        XCTAssertEqual(
            StreamFormat.egressDetail(
                hunting: false, logicalHz: StreamFormat.cdRate, physicalHz: 0,
                phase: .ready, targetHz: 0, fallbackFormatHz: StreamFormat.cdRate
            ),
            "—",
            "physical 0 is unknown during target 0"
        )

        XCTAssertNil(StreamFormat.dacHeroHz(physicalHz: 0), "unknown physical does not paint the packed pipe rate")
        XCTAssertEqual(
            StreamFormat.dacHeroHz(physicalHz: StreamFormat.cdRate),
            StreamFormat.cdRate,
            "the card clock is the programmed physical rate"
        )
        XCTAssertEqual(StreamFormat.dacHeroHz(physicalHz: 705_600), 705_600, "a programmed Mix×L physical rate stays on the card")
        XCTAssertFalse(StreamFormat.programInFlight(phase: .ready, targetHz: StreamFormat.cdRate))
        XCTAssertTrue(StreamFormat.programInFlight(phase: .ready, targetHz: 0))
        XCTAssertTrue(StreamFormat.programInFlight(phase: .settling, targetHz: StreamFormat.cdRate))
        XCTAssertTrue(StreamFormat.programInFlight(phase: .reopening, targetHz: 96_000))
    }

    func testColorContractHopFlags() {
        let green = SignalPathHop(id: .mix, detail: "96 kHz", tone: Int32(quantapSignalPathToneGreen))
        let blue = SignalPathHop(id: .dsp, detail: "×4 MQT", tone: Int32(quantapSignalPathToneBlue))
        let amber = SignalPathHop(id: .volume, detail: "Software", tone: Int32(quantapSignalPathToneAmber))
        let red = SignalPathHop(id: .music, detail: "Sound Check", tone: Int32(quantapSignalPathToneRed))
        let grey = SignalPathHop(id: .source, detail: "—", tone: Int32(quantapSignalPathToneNeutral))

        XCTAssertTrue(green.isGood)
        XCTAssertFalse(green.isDegraded)
        XCTAssertFalse(green.isUnknown)

        XCTAssertTrue(blue.isGood, "blue DSP = user-chosen, arrows healthy")
        XCTAssertFalse(blue.isDegraded, "blue is not integrity-fault orange")
        XCTAssertFalse(blue.isUnknown, "blue is not grey unknown")

        XCTAssertFalse(amber.isGood)
        XCTAssertTrue(amber.isDegraded)
        XCTAssertFalse(amber.isUnknown)

        XCTAssertFalse(red.isGood)
        XCTAssertTrue(red.isDegraded)

        XCTAssertFalse(grey.isGood)
        XCTAssertFalse(grey.isDegraded)
        XCTAssertTrue(grey.isUnknown)
    }

    func testParkedKnownPathIsGreenNotUnknown() {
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
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneGreen), hop.label)
            XCTAssertTrue(hop.isGood, hop.label)
            XCTAssertFalse(hop.isUnknown, hop.label)
        }
        XCTAssertEqual(snap.hopsList[2].detailText, "ready")
    }

    func testTrulyUnknownPathStaysNeutral() {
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
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneNeutral), hop.label)
            XCTAssertTrue(hop.isUnknown, hop.label)
            XCTAssertFalse(hop.isDegraded, hop.label)
        }
    }

    func testMusicHygieneCollapsesWhenConfirmedLossless() {
        let clean = MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .lossless,
            downloadQuality: .lossless,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100
        )
        XCTAssertTrue(clean.looksConfirmedLossless)
        XCTAssertEqual(SignalPathSnapshot.musicHygieneDetail(clean), "", "looksConfirmedLossless → no Lossless · 100% subtitle")
        let lossy = MusicPlaybackSnapshot(
            losslessEnabled: false,
            streamQuality: .highQuality,
            downloadQuality: .highQuality,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100
        )
        XCTAssertEqual(SignalPathSnapshot.musicHygieneDetail(lossy), "Lossy · 100%")
        let quiet = MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .lossless,
            downloadQuality: .lossless,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 80
        )
        XCTAssertEqual(SignalPathSnapshot.musicHygieneDetail(quiet), "Lossless · 80%")
        XCTAssertEqual(SignalPathSnapshot.musicHygieneDetail(nil), "")
    }

    func testSignalPathDSPHonestyRequiresLivePipeline() {
        XCTAssertTrue(QuantapSignalPathPaint.paintsOn(sessionEnabled: true, livePipelineAttached: true))
        XCTAssertFalse(
            QuantapSignalPathPaint.paintsOn(sessionEnabled: true, livePipelineAttached: false),
            "session enable without a live pipeline is requested-only"
        )
        XCTAssertFalse(QuantapSignalPathPaint.paintsOn(sessionEnabled: false, livePipelineAttached: true))
        XCTAssertFalse(QuantapSignalPathPaint.paintsOn(sessionEnabled: false, livePipelineAttached: false))
    }
}
