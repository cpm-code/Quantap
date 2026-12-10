@testable import Quantap
import XCTest

extension CaptureChromeTests {
    func testQualityLabelCadenceReadyPrecedenceOverSliding() {
        let cadence = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: false)
        XCTAssertEqual(CaptureChrome.qLabel(cadence: cadence, on: true), "proving", "hunting suppresses stale bit-perfect until lock")
        XCTAssertEqual(
            CaptureChrome.qLabel(cadence: cadence, silent: true, on: true),
            "silent",
            "all-zero data stays silent even while hunting"
        )
        let tight = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: true)
        XCTAssertEqual(
            CaptureChrome.qLabel(cadence: tight, on: true, off: true),
            "off-grid",
            "off-grid data shows off-grid even while hunting"
        )
        let fed = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: true)
        XCTAssertEqual(
            CaptureChrome.qLabel(cadence: fed, on: true),
            "proving",
            "leftover slidingOn must not paint bit-perfect until lock"
        )
        XCTAssertEqual(
            CaptureChrome.qLabel(cadence: cadence, on: true, off: true, noData: true),
            "no data",
            "noData overrides silent/off-grid/proving"
        )
    }

    func testQualityHelpCadenceBranches() {
        let cadence = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: false)
        XCTAssertEqual(
            CaptureChrome.qualityHelp(
                huntCadence: cadence,
                silent: true,
                slidingOn: true,
                slidingOff: false,
                slidingBuilding: false,
                floatPCMUnitDyadic: false,
                payloadKind: .int24,
                handoff24: false
            ),
            "Digital silence — Source floats are 0."
        )
        let tight = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: true)
        XCTAssertEqual(
            CaptureChrome.qualityHelp(
                huntCadence: tight,
                silent: false,
                slidingOn: false,
                slidingOff: false,
                slidingBuilding: false,
                floatPCMUnitDyadic: false,
                payloadKind: .int24,
                handoff24: false
            ),
            MixHuntChrome.qualityHelp(huntCadence: tight)
        )
        XCTAssertEqual(
            CaptureChrome.qualityHelp(
                huntCadence: tight,
                silent: false,
                slidingOn: false,
                slidingOff: false,
                slidingBuilding: false,
                floatPCMUnitDyadic: false,
                payloadKind: .int24,
                handoff24: false,
                noData: true
            ),
            MixHuntChrome.noDataHelp
        )
        XCTAssertEqual(
            MixHuntChrome.qualityHelp(huntCadence: cadence),
            MixHuntChrome.qualityHelp(huntCadence: tight),
            "Prove help identical before/after tight"
        )
        XCTAssertNil(MixHuntChrome.qualityHelp(huntCadence: .inactive))
    }

    func testQualityToneCadenceIsSecondary() {
        let cadence = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: false)
        XCTAssertEqual(
            CaptureChrome.qualityTone(
                huntCadence: cadence,
                silent: false,
                slidingOn: true,
                slidingOff: false,
                slidingBuilding: false
            ),
            .secondary
        )
        let tight = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: true)
        XCTAssertEqual(
            CaptureChrome.qualityTone(
                huntCadence: tight,
                silent: false,
                slidingOn: true,
                slidingOff: false,
                slidingBuilding: false
            ),
            .secondary
        )
    }

    func testHuntCadenceSnapshotCohesionOnCaptureChrome() {
        var snap = CaptureChrome.default
        snap.huntCadence = MixHuntCadenceSnapshot(
            huntActive: true,
            cadenceReady: false
        )
        snap.holdCause = .mixHuntWait
        snap.streaming = true
        snap.musicPlaying = true
        XCTAssertEqual(snap.qualityLabel, "proving")
        XCTAssertEqual(snap.qualityTone, .secondary)
        XCTAssertEqual(snap.status, "Waiting for Source", "hold stays on card status")
        snap.huntCadence.cadenceReady = true
        XCTAssertEqual(snap.qualityLabel, "proving", "prove owns wait until lock")
        snap.huntCadence = .inactive
        snap.gridPhase = .playing
        snap.slidingOn = true
        XCTAssertEqual(snap.qualityLabel, "bit-perfect")
    }

    func testQualityLabelPriorityAndWrapsMixHuntChrome() {
        struct Row { var play: Bool; var silent: Bool; var on: Bool; var off: Bool; var build: Bool }
        for row in (0..<32).map({ i in
            Row(play: i & 16 != 0, silent: i & 8 != 0, on: i & 4 != 0, off: i & 2 != 0, build: i & 1 != 0)
        }) {
            let got = CaptureChrome.qLabel(music: row.play, silent: row.silent, on: row.on, off: row.off, building: row.build)
            let want = MixHuntChrome.qualityLabel(
                huntCadence: .inactive, musicPlaying: row.play, silent: row.silent,
                slidingOn: row.on, slidingOff: row.off, slidingBuilding: row.build
            )
            XCTAssertEqual(got, want, "play=\(row.play) silent=\(row.silent) on=\(row.on) off=\(row.off) build=\(row.build)")
        }
        XCTAssertEqual(CaptureChrome.qLabel(silent: true, on: true, off: true, building: true), "silent")
        XCTAssertEqual(CaptureChrome.qLabel(on: true, off: true), "off-grid", "off-grid sample data reports off-grid")
        XCTAssertEqual(CaptureChrome.qLabel(building: true), "proving")
        XCTAssertEqual(CaptureChrome.qLabel(), "no data")
        XCTAssertEqual(CaptureChrome.qLabel(phase: .playing, on: true), "bit-perfect")
        var snap = CaptureChrome.default
        snap.streaming = true
        snap.gridPhase = .playing
        snap.holdCause = .mixHuntWait
        snap.silent = true
        snap.slidingOn = true
        XCTAssertEqual(snap.qualityLabel, "bit-perfect", "locked mid-track silence keeps bit-perfect")
        snap.silent = false
        snap.modified24 = true
        snap.slidingOn = true
        XCTAssertEqual(snap.qualityLabel, "bit-perfect", "sticky tapModified24 is not hop signal")
    }

    func testSourceIoprocRowShowsTakenOverBudgetAndCadencePercentOff() {
        XCTAssertEqual(SourceIoprocRow.label, "IOProc")
        XCTAssertEqual(
            SourceIoprocRow.help,
            "Off-grid IOProc streak / pre-roll used / budget · measured IOProc cadence % off expected sample rate (±2% band)."
        )
        XCTAssertEqual(SourceIoprocRow.value(taken: 0, used: 0, budget: 0), "0/0/0 · cadence —")
        XCTAssertEqual(SourceIoprocRow.value(taken: 4, used: 2, budget: 21), "4/2/21 · cadence —")
        XCTAssertEqual(SourceIoprocRow.value(taken: 27, used: 5, budget: 5), "27/5/5 · cadence —")
        XCTAssertEqual(SourceIoprocRow.value(taken: -1, used: 2, budget: 21), "0/2/21 · cadence —")
        XCTAssertEqual(SourceIoprocRow.value(taken: 4, used: -3, budget: 5), "4/0/5 · cadence —")
        XCTAssertEqual(SourceIoprocRow.value(taken: 4, used: 1, budget: -3), "4/1/0 · cadence —")
        XCTAssertEqual(
            SourceIoprocRow.value(taken: 0, used: 0, budget: 21, measuredHz: StreamFormat.cdRate, expectedHz: StreamFormat.cdRate),
            "0/0/21 · cadence 0.0% off"
        )
        XCTAssertEqual(
            SourceIoprocRow.value(taken: 0, used: 0, budget: 21, measuredHz: 44_090, expectedHz: StreamFormat.cdRate),
            "0/0/21 · cadence 0.0% off"
        )
        XCTAssertEqual(
            SourceIoprocRow.value(taken: 4, used: 2, budget: 21, measuredHz: StreamFormat.dvdRate, expectedHz: StreamFormat.cdRate),
            "4/2/21 · cadence +8.8% off"
        )
        XCTAssertEqual(
            SourceIoprocRow.value(taken: 4, used: 2, budget: 21, measuredHz: StreamFormat.dvdRate, expectedHz: 96_000),
            "4/2/21 · cadence -50.0% off"
        )
        XCTAssertEqual(
            SourceIoprocRow.value(taken: 1, used: 0, budget: 21, measuredHz: StreamFormat.cdRate, expectedHz: StreamFormat.cdRate, lost: true),
            "1/0/21 · cadence lost"
        )
        XCTAssertEqual(
            SourceIoprocRow.value(taken: 0, used: 0, budget: 4, measuredHz: .nan, expectedHz: StreamFormat.cdRate),
            "0/0/4 · cadence —"
        )
        XCTAssertEqual(
            SourceIoprocRow.value(taken: 0, used: 0, budget: 4, measuredHz: StreamFormat.cdRate, expectedHz: 22_050),
            "0/0/4 · cadence —"
        )
        XCTAssertEqual(Int(quantap_hunt_preroll_samples(192_000)) / Int(quantapTapIOProcFrames), 17)
        XCTAssertEqual(Int(quantap_hunt_preroll_samples(StreamFormat.cdRate)) / Int(quantapTapIOProcFrames), 4)
        XCTAssertEqual(
            Int(quantap_preroll_samples(192_000)) / Int(quantapTapIOProcFrames),
            Int(quantapPrerollTapIOProcs),
            "the five-IOProc floor is fixed; live play hold may grow with scrub"
        )
    }

    func testCleanGridHopWordFollowsPayloadDepth() {
        for kind in TapPayloadKind.allCases {
            let word = kind.cleanHopWord
            switch kind {
            case .int16, .unknown, .float32:
                XCTAssertEqual(word, "bit-perfect", "\(kind)")
            case .int24, .float24, .modified24:
                XCTAssertEqual(word, "bit-direct", "\(kind)")
            }
            var snap = CaptureChrome.default
            snap.streaming = true
            snap.gridPhase = .playing
            snap.musicPlaying = true
            snap.slidingOn = true
            snap.payloadKind = kind
            XCTAssertEqual(snap.qualityLabel, word, "\(kind)")
            XCTAssertEqual(snap.qualityTone, .green, "\(kind)")
            snap.musicPlaying = false
            XCTAssertEqual(snap.qualityLabel, word, "pause \(kind)")
            XCTAssertEqual(snap.qualityTone, .green, "pause \(kind)")
            snap.musicPlaying = true
            snap.gridPhase = .hunting
            snap.huntCadence = MixHuntCadenceSnapshot(
                huntActive: true,
                cadenceReady: false
            )
            XCTAssertEqual(snap.qualityLabel, "proving", "hunt suppresses \(kind) until lock")
            XCTAssertEqual(snap.qualityTone, .secondary, "hunt tone \(kind)")
        }
    }
}

extension CaptureChromeTests {
    func testPausedMusicHopQualityDoesNotPaintModified() {
        XCTAssertEqual(CaptureChrome.qLabel(phase: .playing, music: false, off: true), "paused", "pause class beats slidingOff → SRC")
        XCTAssertEqual(
            CaptureChrome.qualityTone(
                huntCadence: .inactive,
                streaming: true,
                gridPhase: .playing,
                musicPlaying: false,
                silent: false,
                slidingOn: false,
                slidingOff: true,
                slidingBuilding: false
            ),
            .secondary
        )
        XCTAssertEqual(
            CaptureChrome.qualityHelp(
                huntCadence: .inactive,
                streaming: true,
                gridPhase: .playing,
                musicPlaying: false,
                silent: false,
                slidingOn: false,
                slidingOff: true,
                slidingBuilding: false,
                floatPCMUnitDyadic: false,
                payloadKind: .int24,
                handoff24: false
            ),
            TapPCMTraceWaiting.paused.line()
        )
        XCTAssertEqual(
            CaptureChrome.qLabel(phase: .playing, music: false, on: true),
            "bit-perfect",
            "locked pause-hold preserves clean slidingOn"
        )
        XCTAssertEqual(
            CaptureChrome.qualityTone(
                huntCadence: .inactive,
                streaming: true,
                gridPhase: .playing,
                musicPlaying: false,
                silent: false,
                slidingOn: true,
                slidingOff: false,
                slidingBuilding: false
            ),
            .green
        )
        XCTAssertTrue(
            CaptureChrome.showsBitPerfect(
                huntCadence: .inactive,
                streaming: true,
                gridPhase: .playing,
                musicPlaying: false,
                silent: false,
                slidingOn: true,
                slidingOff: false
            )
        )
        XCTAssertEqual(CaptureChrome.qLabel(phase: .playing, off: true), "off-grid", "locked slidingOff paints off-grid data")
        XCTAssertEqual(
            CaptureChrome.qLabel(phase: .playing, music: false, silent: true, on: true, off: true),
            "silent",
            "tapSilent still wins over pause + slidingOff"
        )
        var snap = CaptureChrome.default
        snap.streaming = true
        snap.gridPhase = .playing
        snap.musicPlaying = false
        snap.slidingOff = true
        snap.modified24 = true
        XCTAssertEqual(snap.qualityLabel, "paused", "sticky tapModified24 is not hop signal while paused")
        snap.slidingOn = true
        snap.slidingOff = false
        XCTAssertEqual(snap.qualityLabel, "bit-perfect")
    }

    func testShowsBitPerfectWrapsMixHuntChromeEveryBranch() {
        struct Row { var silent: Bool; var on: Bool; var off: Bool; var phase: GridSessionPhase }
        for row in (0..<8).flatMap({ i in
            GridSessionPhase.allCases.map { phase in
                Row(silent: i & 4 != 0, on: i & 2 != 0, off: i & 1 != 0, phase: phase)
            }
        }) {
            let got = CaptureChrome.showsBitPerfect(
                huntCadence: .inactive, streaming: true, gridPhase: row.phase,
                silent: row.silent, slidingOn: row.on, slidingOff: row.off
            )
            let want = MixHuntChrome.showsBitPerfect(
                huntCadence: .inactive, streaming: true, gridPhase: row.phase,
                silent: row.silent, slidingOn: row.on, slidingOff: row.off
            )
            XCTAssertEqual(got, want, "silent=\(row.silent) on=\(row.on) off=\(row.off) phase=\(row.phase)")
        }
        XCTAssertFalse(CaptureChrome.showsScrubWitness(sawOffUnitDyadic: false))
        XCTAssertTrue(
            CaptureChrome.showsScrubWitness(sawOffUnitDyadic: true),
            "one off-unit-dyadic sample lights the witness even when the hop is not bit-perfect"
        )
        XCTAssertFalse(CaptureChrome.default.showsBitPerfect)
        var snap = CaptureChrome.default
        snap.streaming = true
        snap.gridPhase = .playing
        snap.musicPlaying = true
        snap.slidingOn = true
        XCTAssertTrue(snap.showsBitPerfect)
        snap.holdCause = .mixHuntWait
        XCTAssertTrue(snap.showsBitPerfect, "hold does not suppress locked slidingOn bit-perfect")
        snap.modified24 = true
        XCTAssertTrue(snap.showsBitPerfect, "sticky tapModified24 does not clear slidingOn")
        snap.gridPhase = .hunting
        XCTAssertFalse(snap.showsBitPerfect, "hunting without cadence feed must not paint bit-perfect")
        snap.slidingOff = true
        XCTAssertFalse(snap.showsBitPerfect)
    }

    func testQualityHelpEveryPriorityIncludingInt16Handoff24() {
        struct Row {
            var silent: Bool; var on: Bool; var off: Bool; var build: Bool
            var floatPCM: Bool; var handoff24: Bool; var kind: TapPayloadKind; var want: String
        }
        let rows: [Row] = [
            Row(silent: true, on: true, off: true, build: true, floatPCM: true, handoff24: true, kind: .int24,
                want: "Digital silence — Source floats are 0."),
            Row(silent: false, on: false, off: true, build: false, floatPCM: false, handoff24: false, kind: .int24,
                want: "Off-grid in the sliding unit-dyadic window. Not a clean integer handoff."),
            Row(silent: false, on: true, off: false, build: false, floatPCM: false, handoff24: false, kind: .int16,
                want: "Bit-perfect 16-bit. Pack L16."),
            Row(silent: false, on: true, off: false, build: false, floatPCM: false, handoff24: true, kind: .int16,
                want: "Bit-perfect 16-bit. Always-24 widens at renderer egress."),
            Row(silent: false, on: true, off: false, build: false, floatPCM: true, handoff24: false, kind: .int24,
                want: "Float PCM Hi-Res · bit-direct on sliding grid."),
            Row(silent: false, on: true, off: false, build: false, floatPCM: false, handoff24: false, kind: .int24,
                want: "Bit-direct on-grid. Pack raw i24."),
            Row(silent: false, on: false, off: false, build: true, floatPCM: false, handoff24: false, kind: .int24,
                want: "Proving sliding grid for bit-perfect."),
            Row(silent: false, on: false, off: false, build: false, floatPCM: false, handoff24: false, kind: .int24,
                want: "No Source PCM callbacks arriving."),
        ]
        var seen = Set<String>()
        for row in rows {
            let got = CaptureChrome.qualityHelp(
                huntCadence: .inactive, streaming: true, gridPhase: .playing,
                silent: row.silent, slidingOn: row.on, slidingOff: row.off,
                slidingBuilding: row.build, floatPCMUnitDyadic: row.floatPCM,
                payloadKind: row.kind, handoff24: row.handoff24
            )
            seen.insert(got)
            XCTAssertEqual(got, row.want, "\(row.kind)")
        }
        for kind in TapPayloadKind.allCases where kind != .int16 {
            let got = CaptureChrome.qualityHelp(
                huntCadence: .inactive, streaming: true, gridPhase: .playing,
                silent: false, slidingOn: true, slidingOff: false, slidingBuilding: false,
                floatPCMUnitDyadic: false, payloadKind: kind, handoff24: false
            )
            XCTAssertEqual(got, "Bit-direct on-grid. Pack raw i24.", "\(kind)")
        }
        XCTAssertEqual(seen.count, 8, "silent + slidingOff + int16×2 + floatPCM + bit-direct + proving + noData")
        var snap = CaptureChrome.default
        snap.streaming = true
        snap.gridPhase = .playing
        snap.musicPlaying = true
        snap.payloadKind = .int16
        snap.slidingOn = true
        XCTAssertEqual(snap.qualityHelp(handoff24: false), "Bit-perfect 16-bit. Pack L16.")
        XCTAssertEqual(snap.qualityHelp(handoff24: true), "Bit-perfect 16-bit. Always-24 widens at renderer egress.")
        snap.modified24 = true
        snap.slidingOff = true
        XCTAssertTrue(
            snap.qualityHelp(handoff24: false).contains("sliding unit-dyadic window"),
            "slidingOff hop help, not sticky tapModified24"
        )
    }

    func testQualityToneEveryPriority() {
        struct Row { var silent: Bool; var on: Bool; var off: Bool; var build: Bool; var phase: GridSessionPhase }
        var seen = Set<CaptureChrome.Tone>()
        for row in (0..<32).flatMap({ i in
            [GridSessionPhase.idle, .playing].map { phase in
                Row(silent: i & 16 != 0, on: i & 8 != 0, off: i & 4 != 0, build: i & 2 != 0, phase: phase)
            }
        }) {
            let tone = CaptureChrome.qualityTone(
                huntCadence: .inactive, streaming: true, gridPhase: row.phase,
                silent: row.silent, slidingOn: row.on, slidingOff: row.off, slidingBuilding: row.build
            )
            let want = MixHuntChrome.qualityTone(
                huntCadence: .inactive, streaming: true, gridPhase: row.phase,
                silent: row.silent, slidingOn: row.on, slidingOff: row.off, slidingBuilding: row.build
            )
            XCTAssertEqual(tone, want, "phase=\(row.phase)")
            seen.insert(tone)
        }
        seen.insert(
            CaptureChrome.qualityTone(
                huntCadence: .inactive,
                streaming: true,
                gridPhase: .playing,
                silent: false,
                slidingOn: true,
                slidingOff: false,
                slidingBuilding: false,
                endpointLimited: true
            )
        )
        XCTAssertEqual(seen, [.orange, .secondary, .green])
        var snap = CaptureChrome.default
        snap.streaming = true
        snap.gridPhase = .playing
        snap.musicPlaying = true
        snap.slidingOn = true
        XCTAssertEqual(snap.qualityTone, .green)
        snap.holdCause = .mixHuntWait
        XCTAssertEqual(snap.qualityTone, .green, "hold does not yellow locked slidingOn hop")
        snap.gridPhase = .hunting
        snap.huntCadence = MixHuntCadenceSnapshot(
            huntActive: true,
            cadenceReady: false
        )
        XCTAssertEqual(snap.qualityTone, .secondary, "cadence beats stale slidingOn tone")
        snap.gridPhase = .playing
        snap.huntCadence = .inactive
        snap.modified24 = true
        XCTAssertEqual(snap.qualityTone, .green, "sticky tapModified24 does not orange hop")
        snap.slidingOff = true
        XCTAssertEqual(snap.qualityTone, .orange, "off-grid data highlights orange")
        snap.endpointLimited = true
        XCTAssertEqual(snap.qualityLabel, "SRC", "endpoint max below the file rate is SRC")
        XCTAssertEqual(snap.qualityTone, .orange)
        snap.slidingOff = false
        snap.silent = true
        XCTAssertEqual(snap.qualityTone, .secondary)
    }

    func testStatusHelpMapsHoldCauseOnly() {
        XCTAssertNil(CaptureChrome.statusHelp(holdCause: .none))
        for cause in LocalDACHoldCause.allCases where cause.isHolding {
            XCTAssertEqual(CaptureChrome.statusHelp(holdCause: cause), cause.qualityHelp, cause.rawValue)
        }
        var snap = CaptureChrome.default
        snap.holdCause = .mixHuntWait
        XCTAssertEqual(snap.statusHelp, LocalDACHoldCause.mixHuntWait.qualityHelp)
        snap.holdCause = .none
        XCTAssertNil(snap.statusHelp)
    }

    private func silenceCode(_ kind: Int32, sub: Int32 = 0, skip: Int32 = 0, tone: Int32) -> Int32 {
        let card = quantap_silence_card(kind, sub)
        return quantap_silence_pack(QuantapSilenceVerdict(kind: kind, card: card, sub: sub, skip: skip, tone: tone))
    }

    func testSilenceDoorPaintsEachKindOnItsCardOnly() {
        let orange = Int32(quantapSilenceToneOrange)
        let rows: [(Int32, Int32, Int32, String, CaptureChrome.Tone)] = [
            (Int32(quantapSilenceKindMuted), 0, Int32(quantapSilenceCardDAC), "muted", .secondary),
            (Int32(quantapSilenceKindSwitching), 0, Int32(quantapSilenceCardDAC), "switching", .secondary),
            (Int32(quantapSilenceKindNoInput), 0, Int32(quantapSilenceCardSource), "no input", .orange),
            (Int32(quantapSilenceKindLost), Int32(quantapSilenceSubSource), Int32(quantapSilenceCardSource), "dropped", .orange),
            (Int32(quantapSilenceKindLost), Int32(quantapSilenceSubDSPNoInput), Int32(quantapSilenceCardDSP), "stalled", .orange),
            (Int32(quantapSilenceKindLost), Int32(quantapSilenceSubDSPIdle), Int32(quantapSilenceCardDSP), "stalled", .orange),
            (Int32(quantapSilenceKindLost), Int32(quantapSilenceSubDAC), Int32(quantapSilenceCardDAC), "starved", .orange),
            (Int32(quantapSilenceKindZeros), 0, Int32(quantapSilenceCardSource), "silent", .secondary),
        ]
        for (kind, sub, card, label, tone) in rows {
            let quiet = kind == Int32(quantapSilenceKindMuted) || kind == Int32(quantapSilenceKindSwitching)
                || kind == Int32(quantapSilenceKindZeros)
            let code = silenceCode(kind, sub: sub, skip: 1, tone: quiet ? 0 : orange)
            let got = MixHuntChrome.silencePaint(code, card: card)
            XCTAssertEqual(got?.label, label, "kind=\(kind) sub=\(sub)")
            XCTAssertEqual(got?.tone, tone, "kind=\(kind) sub=\(sub)")
            XCTAssertFalse(got?.help.isEmpty ?? true, "kind=\(kind) sub=\(sub)")
            for other in [quantapSilenceCardSource, quantapSilenceCardDSP, quantapSilenceCardDAC].map(Int32.init) where other != card {
                XCTAssertNil(MixHuntChrome.silencePaint(code, card: other), "kind=\(kind) on card \(other)")
            }
        }
        let red = silenceCode(Int32(quantapSilenceKindNoInput), tone: Int32(quantapSilenceToneRed))
        XCTAssertEqual(MixHuntChrome.silencePaint(red, card: Int32(quantapSilenceCardSource))?.tone, .red)
        // Paused keeps the Music path's own label; none paints nothing.
        let paused = silenceCode(Int32(quantapSilenceKindPaused), tone: 0)
        XCTAssertNil(MixHuntChrome.silencePaint(paused, card: Int32(quantapSilenceCardSource)))
        XCTAssertNil(MixHuntChrome.silencePaint(0, card: Int32(quantapSilenceCardSource)))
    }

    func testSourceCardShowsSilenceDoorWhilePlaying() {
        var snap = CaptureChrome.default
        snap.streaming = true
        snap.gridPhase = .playing
        snap.musicPlaying = true
        snap.slidingOn = true
        XCTAssertEqual(snap.qualityLabel, "bit-perfect")
        snap.silence = silenceCode(Int32(quantapSilenceKindNoInput), tone: Int32(quantapSilenceToneOrange))
        XCTAssertEqual(snap.qualityLabel, "no data")
        XCTAssertEqual(snap.qualityTone, .orange)
        XCTAssertTrue(snap.qualityHelp(handoff24: false).hasPrefix("Music is playing but no Source audio"))
        snap.silence = silenceCode(Int32(quantapSilenceKindNoInput), tone: Int32(quantapSilenceToneRed))
        XCTAssertEqual(snap.qualityTone, .red)
        // A DAC-card kind leaves the Source card alone.
        snap.silence = silenceCode(Int32(quantapSilenceKindMuted), tone: 0)
        XCTAssertEqual(snap.qualityLabel, "bit-perfect")
        // Music paused and the dead silent bit keep their own words.
        snap.silence = silenceCode(Int32(quantapSilenceKindNoInput), tone: Int32(quantapSilenceToneOrange))
        snap.musicPlaying = false
        snap.slidingOn = false
        XCTAssertEqual(snap.qualityLabel, "paused")
        snap.musicPlaying = true
        snap.silent = true
        XCTAssertEqual(snap.qualityLabel, "bit-perfect", "locked mid-track silence keeps bit-perfect")
    }
}
