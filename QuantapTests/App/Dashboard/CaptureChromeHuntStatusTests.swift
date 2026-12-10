@testable import Quantap
import XCTest

extension CaptureChromeTests {
    func testTapHopChromeFollowsTapHuntWhenCannotLock() {
        struct Row {
            let snap: TapHopChromeSnapshot
            let hunting: Bool
            let lock: Bool
            let label: String
            let perfect: Bool
            let monitorIdle: Bool?
            let tone: CaptureChrome.Tone?
        }
        let live = (silent: false, slidingOn: true, slidingOff: false, slidingBuilding: false)
        let rows: [Row] = [
            Row(
                snap: .init(
                    huntCadence: .inactive, streaming: true, gridPhase: .hunting,
                    silent: live.silent, slidingOn: live.slidingOn, slidingOff: live.slidingOff,
                    slidingBuilding: live.slidingBuilding
                ),
                hunting: true, lock: false, label: "proving", perfect: false,
                monitorIdle: nil, tone: nil
            ),
            Row(
                snap: .init(
                    huntCadence: .inactive, streaming: true, gridPhase: .playing,
                    silent: live.silent, slidingOn: live.slidingOn, slidingOff: live.slidingOff,
                    slidingBuilding: live.slidingBuilding
                ),
                hunting: false, lock: true, label: "bit-perfect", perfect: true,
                monitorIdle: nil, tone: nil
            ),
            Row(
                snap: .init(
                    huntCadence: .inactive, streaming: false, gridPhase: .idle,
                    silent: live.silent, slidingOn: live.slidingOn, slidingOff: live.slidingOff,
                    slidingBuilding: live.slidingBuilding
                ),
                hunting: false, lock: false, label: "bit-perfect", perfect: true,
                monitorIdle: true, tone: nil
            ),
            Row(
                snap: .init(
                    huntCadence: .inactive, streaming: false, gridPhase: .playing,
                    silent: live.silent, slidingOn: live.slidingOn, slidingOff: live.slidingOff,
                    slidingBuilding: live.slidingBuilding
                ),
                hunting: false, lock: true, label: "bit-perfect", perfect: true,
                monitorIdle: true, tone: .green
            ),
            Row(
                snap: .init(
                    huntCadence: .inactive, streaming: true, gridPhase: .hunting,
                    silent: live.silent, slidingOn: false, slidingOff: false, slidingBuilding: true
                ),
                hunting: true, lock: false, label: "proving", perfect: false,
                monitorIdle: nil, tone: nil
            ),
        ]
        for row in rows {
            XCTAssertEqual(row.snap.tapIsHunting, row.hunting, "\(row.label)")
            XCTAssertEqual(row.snap.tapHasGridLock, row.lock, "\(row.label)")
            XCTAssertEqual(MixHuntChrome.qualityLabel(row.snap), row.label, "\(row.label)")
            XCTAssertEqual(MixHuntChrome.showsBitPerfect(row.snap), row.perfect, "\(row.label)")
            if let idle = row.monitorIdle { XCTAssertEqual(row.snap.isMonitoringIdle, idle) }
            if let tone = row.tone {
                XCTAssertEqual(MixHuntChrome.qualityTone(row.snap), tone)
            }
        }
    }

    func testTapHopChromeStartStopGateDownstreamFeedNotTapState() {
        let liveSliding = (
            silent: false, slidingOn: true, slidingOff: false, slidingBuilding: false
        )
        let ingestingLocked = TapHopChromeSnapshot(
            huntCadence: .inactive, streaming: true, gridPhase: .playing,
            silent: liveSliding.silent, slidingOn: liveSliding.slidingOn,
            slidingOff: liveSliding.slidingOff, slidingBuilding: liveSliding.slidingBuilding
        )
        let stopMonitoring = TapHopChromeSnapshot(
            huntCadence: .inactive, streaming: false, gridPhase: .idle,
            silent: liveSliding.silent, slidingOn: liveSliding.slidingOn,
            slidingOff: liveSliding.slidingOff, slidingBuilding: liveSliding.slidingBuilding
        )
        XCTAssertEqual(
            MixHuntChrome.qualityLabel(ingestingLocked),
            MixHuntChrome.qualityLabel(stopMonitoring),
            "Stop must not knock live TAP bit-perfect — only downstream feed stops"
        )
        XCTAssertTrue(MixHuntChrome.showsBitPerfect(stopMonitoring))
        let startReHunt = TapHopChromeSnapshot(
            huntCadence: .inactive, streaming: true, gridPhase: .hunting,
            silent: liveSliding.silent, slidingOn: liveSliding.slidingOn,
            slidingOff: liveSliding.slidingOff, slidingBuilding: liveSliding.slidingBuilding
        )
        XCTAssertEqual(MixHuntChrome.qualityLabel(startReHunt), "proving")
        XCTAssertFalse(MixHuntChrome.showsBitPerfect(startReHunt))
        XCTAssertTrue(startReHunt.tapIsHunting)
        XCTAssertFalse(startReHunt.tapHasGridLock)
    }

    func testHuntLabelEveryReclockPhaseStreamingAndHold() {
        struct Row { var stream: Bool; var hold: LocalDACHoldCause; var phase: ReclockPhase }
        var seen = Set<String?>()
        for row in [false, true].flatMap({ s in
            [LocalDACHoldCause.none, .mixHuntWait].flatMap { h in
                ReclockPhase.allCases.map { Row(stream: s, hold: h, phase: $0) }
            }
        }) {
            let got = CaptureChrome.huntLabel(streaming: row.stream, phase: row.phase, holdCause: row.hold)
            let want = TapCardHuntLabel.resolve(streaming: row.stream, phase: row.phase, holdCause: row.hold)?.rawValue
            XCTAssertEqual(got, want, "\(row)")
            XCTAssertEqual(TapCardHuntLabel.forcesYellow(streaming: row.stream, holdCause: row.hold), row.stream && row.hold.isHolding)
            XCTAssertEqual(
                TapCardHuntLabel.forcesOrange(streaming: row.stream, phase: row.phase, holdCause: row.hold),
                row.stream && !row.hold.isHolding && row.phase == .reclocking
            )
            seen.insert(got)
            if !row.stream { XCTAssertNil(got); continue }
            if row.hold.isHolding { XCTAssertEqual(got, "Waiting for Source"); continue }
            switch row.phase {
            case .reclocking: XCTAssertEqual(got, "Reclocking")
            case .matching: XCTAssertEqual(got, "Matching")
            case .pipeRebuild, .ready: XCTAssertNil(got)
            }
        }
        XCTAssertEqual(seen, ["Waiting for Source", "Reclocking", "Matching", nil])
    }

    func testStatusEveryStateHuntPressureStreamingAndTapAllowed() {
        var seen = Set<String>()
        for stream in [false, true] {
            for hold in [LocalDACHoldCause.none, .mixHuntWait] {
                for phase in ReclockPhase.allCases {
                    for kind in CaptureChrome.StateKind.allCases {
                        for pressure in [false, true] {
                            for allowed in [false, true] {
                                let got = CaptureChrome.status(
                                    streaming: stream, phase: phase, holdCause: hold,
                                    stateKind: kind, halPressure: pressure, tapAllowed: allowed
                                )
                                seen.insert(got)
                                if let hunt = CaptureChrome.huntLabel(streaming: stream, phase: phase, holdCause: hold) {
                                    XCTAssertEqual(got, hunt)
                                    continue
                                }
                                switch kind {
                                case .idle: XCTAssertEqual(got, "Waiting for Music")
                                case .running:
                                    if pressure {
                                        XCTAssertEqual(got, "Audio overload")
                                    } else if stream {
                                        XCTAssertEqual(got, "Ingest on")
                                    } else if allowed {
                                        XCTAssertEqual(got, "Monitoring")
                                    } else {
                                        XCTAssertEqual(got, "Idle")
                                    }
                                case .switching: XCTAssertEqual(got, "Rebuilding")
                                case .failed: XCTAssertEqual(got, "Failed")
                                }
                            }
                        }
                    }
                }
            }
        }
        let expected: Set = [
            "Waiting for Source", "Reclocking", "Matching",
            "Waiting for Music", "Audio overload", "Ingest on", "Monitoring", "Idle",
            "Rebuilding", "Failed",
        ]
        XCTAssertEqual(seen, expected)
        var snap = CaptureChrome.default
        snap.streaming = false
        snap.reclockPhase = .pipeRebuild
        snap.stateKind = .running
        XCTAssertEqual(snap.status, "Idle")
        snap.tapAllowed = true
        XCTAssertEqual(snap.status, "Monitoring")
        snap.streaming = true
        XCTAssertEqual(snap.status, "Ingest on")
        snap.halPressure = true
        XCTAssertEqual(snap.status, "Audio overload")
    }

    func testStatusToneHuntMatchingIsNotForcedOrangeAndEveryToneReachable() {
        var seen = Set<CaptureChrome.Tone>()
        func check(
            streaming: Bool, holdCause: LocalDACHoldCause, phase: ReclockPhase,
            kind: CaptureChrome.StateKind, pressure: Bool, allowed: Bool, perfect: Bool
        ) {
            let tone = CaptureChrome.statusTone(
                streaming: streaming, phase: phase, holdCause: holdCause,
                stateKind: kind, halPressure: pressure, tapAllowed: allowed, pipeBitPerfect: perfect
            )
            seen.insert(tone)
            if TapCardHuntLabel.forcesYellow(streaming: streaming, holdCause: holdCause) {
                XCTAssertEqual(tone, .yellow, "\(phase) hold=\(holdCause)")
                return
            }
            if TapCardHuntLabel.forcesOrange(streaming: streaming, phase: phase, holdCause: holdCause) {
                XCTAssertEqual(tone, .orange, "\(phase) hold=\(holdCause)")
                return
            }
            switch kind {
            case .idle: XCTAssertEqual(tone, .gray)
            case .running:
                if pressure {
                    XCTAssertEqual(tone, .orange)
                } else if !streaming, allowed {
                    XCTAssertEqual(tone, .blue)
                } else if !streaming {
                    XCTAssertEqual(tone, .gray)
                } else if perfect {
                    XCTAssertEqual(tone, .green)
                } else {
                    XCTAssertEqual(tone, .blue)
                }
            case .switching: XCTAssertEqual(tone, .orange)
            case .failed: XCTAssertEqual(tone, .red)
            }
        }
        for streaming in [false, true] {
            for holdCause in [LocalDACHoldCause.none, .mixHuntWait] {
                for phase in ReclockPhase.allCases {
                    for kind in CaptureChrome.StateKind.allCases {
                        for pressure in [false, true] {
                            for allowed in [false, true] {
                                for perfect in [false, true] {
                                    check(
                                        streaming: streaming, holdCause: holdCause, phase: phase,
                                        kind: kind, pressure: pressure, allowed: allowed, perfect: perfect
                                    )
                                }
                            }
                        }
                    }
                }
            }
        }
        XCTAssertEqual(
            seen.union([
                CaptureChrome.qualityTone(
                    silent: true, slidingOn: false, slidingOff: false, slidingBuilding: false
                ),
            ]),
            Set(CaptureChrome.Tone.allCases)
        )
        typealias Edge = (
            CaptureChrome.Tone, Bool, ReclockPhase, LocalDACHoldCause,
            CaptureChrome.StateKind, Bool, Bool
        )
        for row in [
            (CaptureChrome.Tone.green, true, ReclockPhase.matching, LocalDACHoldCause.none,
             CaptureChrome.StateKind.running, false, true),
            (.yellow, true, .ready, .mixHuntWait, .running, false, true),
            (.orange, true, .reclocking, .none, .running, false, true),
            (.blue, false, .reclocking, .mixHuntWait, .running, false, true),
            (.green, true, .pipeRebuild, .none, .running, false, true),
            (.orange, true, .matching, .none, .running, true, true),
            (.orange, true, .matching, .none, .switching, false, true),
            (.yellow, true, .ready, .mixHuntWait, .failed, false, true),
        ] as [Edge] {
            let got = CaptureChrome.statusTone(
                streaming: row.1, phase: row.2, holdCause: row.3,
                stateKind: row.4, halPressure: row.5, tapAllowed: true, pipeBitPerfect: row.6
            )
            XCTAssertEqual(got, row.0)
        }
        XCTAssertEqual(CaptureChrome.status(
            streaming: true, phase: .matching, holdCause: .none, stateKind: .running,
            halPressure: true, tapAllowed: true
        ), "Matching")
        XCTAssertEqual(CaptureChrome.status(
            streaming: true, phase: .matching, holdCause: .none, stateKind: .switching,
            halPressure: false, tapAllowed: true
        ), "Matching")
        XCTAssertFalse(TapCardHuntLabel.forcesOrange(streaming: true, phase: .matching, holdCause: .none))
        var snap = CaptureChrome.default
        snap.stateKind = .failed
        XCTAssertEqual(snap.statusTone(pipeBitPerfect: true), .red)
    }
}

extension CaptureChromeTests {
    func testHoldingLeftoverSnapshotKeepsTapGridOnHop() throws {
        let cadencePending = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: false)
        var snap = CaptureChrome.default
        snap.tapSampleRate = StreamFormat.cdRate
        snap.clockHz = StreamFormat.cdRate
        snap.inputFormat = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        snap.lastMusicFormat = try XCTUnwrap(snap.inputFormat)
        snap.payloadKind = .int24
        snap.slidingOn = true
        snap.depthConfirmed = true
        snap.stateKind = .running
        snap.streaming = true
        snap.musicPlaying = true
        snap.gridPhase = .hunting
        snap.huntCadence = cadencePending
        snap.reclockPhase = .ready
        snap.tapAllowed = true
        snap.holdCause = .mixHuntWait
        XCTAssertEqual(snap.qualityLabel, "proving")
        XCTAssertEqual(snap.huntLabel, "Waiting for Source")
        XCTAssertEqual(snap.status, "Waiting for Source")
        XCTAssertEqual(snap.statusTone(pipeBitPerfect: true), .yellow)
        XCTAssertFalse(snap.showsBitPerfect)
        XCTAssertEqual(snap.qualityHelp(handoff24: false), MixHuntChrome.qualityHelp(huntCadence: cadencePending))
        XCTAssertEqual(snap.statusHelp, LocalDACHoldCause.mixHuntWait.qualityHelp)
        snap.gridPhase = .playing
        snap.huntCadence = .inactive
        snap.holdCause = .none
        XCTAssertEqual(snap.qualityLabel, "bit-direct")
        snap.holdCause = .startHog
        snap.gridPhase = .hunting
        snap.huntCadence = cadencePending
        XCTAssertEqual(snap.status, "Waiting for Source")
        XCTAssertEqual(snap.qualityLabel, "proving")
        snap.holdCause = .waitExpired
        snap.gridPhase = .held
        snap.huntCadence = .inactive
        XCTAssertEqual(snap.status, "Held")
        XCTAssertEqual(snap.huntLabel, "Held")
        XCTAssertEqual(snap.qualityLabel, "no data")
        XCTAssertEqual(snap.statusHelp, LocalDACHoldCause.waitExpired.qualityHelp)
        snap.streaming = false
        snap.gridPhase = .idle
        snap.holdCause = .none
        snap.huntCadence = .inactive
        XCTAssertNil(snap.huntLabel)
        XCTAssertEqual(snap.status, "Monitoring")
        XCTAssertEqual(snap.qualityLabel, "bit-direct")
        XCTAssertTrue(snap.showsBitPerfect)
    }

    func testStopWhileMusicPlayingPreservesLiveBitPerfect() {
        var snap = CaptureChrome.default
        snap.stateKind = .running
        snap.streaming = false
        snap.musicPlaying = true
        snap.tapAllowed = true
        snap.gridPhase = .idle
        snap.slidingOn = true
        snap.slidingOff = false
        snap.payloadKind = .int24
        XCTAssertEqual(snap.qualityLabel, "bit-direct")
        XCTAssertTrue(snap.showsBitPerfect)
        XCTAssertEqual(snap.qualityHelp(handoff24: false), "Bit-direct on-grid. Pack raw i24.")
        snap.gridPhase = .playing
        XCTAssertTrue(snap.showsBitPerfect)
        XCTAssertTrue(
            TapHopChromeSnapshot(
                huntCadence: .inactive, streaming: false, gridPhase: .playing,
                silent: false, slidingOn: true, slidingOff: false, slidingBuilding: false
            ).isMonitoringIdle
        )
    }

    func testStopStartRehuntStaleSlidingOnShowsCadenceNotBitPerfect() {
        let cadencePending = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: false)
        struct Row { let cadence: MixHuntCadenceSnapshot; let hold: LocalDACHoldCause; let phase: ReclockPhase }
        for row in [
            Row(cadence: cadencePending, hold: .mixHuntWait, phase: .reclocking),
            Row(cadence: MixHuntCadenceSnapshot(huntActive: true, cadenceReady: true),
                hold: .mixHuntWait, phase: .reclocking),
        ] {
            var snap = CaptureChrome.default
            snap.stateKind = .running
            snap.streaming = true
            snap.gridPhase = .hunting
            snap.huntCadence = row.cadence
            snap.slidingOn = true
            snap.holdCause = row.hold
            snap.reclockPhase = row.phase
            XCTAssertEqual(snap.qualityLabel, "proving")
            XCTAssertFalse(snap.showsBitPerfect)
        }
    }

    func testStopStartRehuntInactiveCadenceStaleSlidingOnIsProvingNotBitPerfect() {
        var snap = CaptureChrome.default
        snap.streaming = true
        snap.gridPhase = .hunting
        snap.huntCadence = .inactive
        snap.slidingOn = true
        snap.holdCause = .mixHuntWait
        snap.reclockPhase = .reclocking
        XCTAssertEqual(snap.qualityLabel, "proving")
        XCTAssertFalse(snap.showsBitPerfect)
        XCTAssertEqual(snap.qualityTone, .secondary)
    }
}
