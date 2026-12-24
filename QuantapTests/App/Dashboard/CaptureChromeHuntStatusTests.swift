@testable import Quantap
import Testing

extension CaptureChromeTests {
    @Test func tapHopChromeFollowsTapHuntWhenCannotLock() {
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
            #expect(row.snap.tapIsHunting == row.hunting, "\(row.label)")
            #expect(row.snap.tapHasGridLock == row.lock, "\(row.label)")
            #expect(MixHuntChrome.qualityLabel(row.snap) == row.label, "\(row.label)")
            #expect(MixHuntChrome.showsBitPerfect(row.snap) == row.perfect, "\(row.label)")
            if let idle = row.monitorIdle { #expect(row.snap.isMonitoringIdle == idle) }
            if let tone = row.tone {
                #expect(MixHuntChrome.qualityTone(row.snap) == tone)
            }
        }
    }

    @Test func tapHopChromeStartStopGateDownstreamFeedNotTapState() {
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
        #expect(MixHuntChrome.qualityLabel(ingestingLocked) == MixHuntChrome.qualityLabel(stopMonitoring), "Stop must not knock live TAP bit-perfect — only downstream feed stops")
        #expect(MixHuntChrome.showsBitPerfect(stopMonitoring))
        let startReHunt = TapHopChromeSnapshot(
            huntCadence: .inactive, streaming: true, gridPhase: .hunting,
            silent: liveSliding.silent, slidingOn: liveSliding.slidingOn,
            slidingOff: liveSliding.slidingOff, slidingBuilding: liveSliding.slidingBuilding
        )
        #expect(MixHuntChrome.qualityLabel(startReHunt) == "proving")
        #expect(!(MixHuntChrome.showsBitPerfect(startReHunt)))
        #expect(startReHunt.tapIsHunting)
        #expect(!(startReHunt.tapHasGridLock))
    }

    @Test func huntLabelEveryReclockPhaseStreamingAndHold() {
        struct Row { var stream: Bool; var hold: LocalDACHoldCause; var phase: ReclockPhase }
        var seen = Set<String?>()
        for row in [false, true].flatMap({ s in
            [LocalDACHoldCause.none, .mixHuntWait].flatMap { h in
                ReclockPhase.allCases.map { Row(stream: s, hold: h, phase: $0) }
            }
        }) {
            let got = CaptureChrome.huntLabel(streaming: row.stream, phase: row.phase, holdCause: row.hold)
            let want = TapCardHuntLabel.resolve(streaming: row.stream, phase: row.phase, holdCause: row.hold)?.rawValue
            #expect(got == want, "\(row)")
            #expect(TapCardHuntLabel.forcesYellow(streaming: row.stream, holdCause: row.hold) == (row.stream && row.hold.isHolding))
            #expect(TapCardHuntLabel.forcesOrange(streaming: row.stream, phase: row.phase, holdCause: row.hold) == (row.stream && !row.hold.isHolding && row.phase == .reclocking))
            seen.insert(got)
            if !row.stream { #expect(got == nil); continue }
            if row.hold.isHolding { #expect(got == "Waiting for Source"); continue }
            switch row.phase {
            case .reclocking: #expect(got == "Reclocking")
            case .matching: #expect(got == "Matching")
            case .pipeRebuild, .ready: #expect(got == nil)
            }
        }
        #expect(seen == ["Waiting for Source", "Reclocking", "Matching", nil])
    }

    @Test(arguments: AlbumBadgeHint.allCases)
    func albumBadgeHuntHintLineEveryHint(_ hint: AlbumBadgeHint) {
        let got = CaptureChrome.albumBadgeHuntHintLine(hint)
        switch hint {
        case .none: #expect(got == nil)
        case .lossless: #expect(got == "Lossless")
        case .hiResLossless: #expect(got == "Hi-Res Lossless")
        }
    }

    @Test func statusEveryStateHuntPressureStreamingAndTapAllowed() {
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
                                    #expect(got == hunt)
                                    continue
                                }
                                switch kind {
                                case .idle: #expect(got == "Waiting for Music")
                                case .running:
                                    if pressure {
                                        #expect(got == "Audio overload")
                                    } else if stream {
                                        #expect(got == "Ingest on")
                                    } else if allowed {
                                        #expect(got == "Monitoring")
                                    } else {
                                        #expect(got == "Idle")
                                    }
                                case .switching: #expect(got == "Rebuilding")
                                case .failed: #expect(got == "Failed")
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
        #expect(seen == expected)
        var snap = CaptureChrome.default
        snap.streaming = false
        snap.reclockPhase = .pipeRebuild
        snap.stateKind = .running
        #expect(snap.status == "Idle")
        snap.tapAllowed = true
        #expect(snap.status == "Monitoring")
        snap.streaming = true
        #expect(snap.status == "Ingest on")
        snap.halPressure = true
        #expect(snap.status == "Audio overload")
    }

    @Test func statusToneHuntMatchingIsNotForcedOrangeAndEveryToneReachable() {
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
                #expect(tone == .yellow, "\(phase) hold=\(holdCause)")
                return
            }
            if TapCardHuntLabel.forcesOrange(streaming: streaming, phase: phase, holdCause: holdCause) {
                #expect(tone == .orange, "\(phase) hold=\(holdCause)")
                return
            }
            switch kind {
            case .idle: #expect(tone == .gray)
            case .running:
                if pressure {
                    #expect(tone == .orange)
                } else if !streaming, allowed {
                    #expect(tone == .blue)
                } else if !streaming {
                    #expect(tone == .gray)
                } else if perfect {
                    #expect(tone == .green)
                } else {
                    #expect(tone == .blue)
                }
            case .switching: #expect(tone == .orange)
            case .failed: #expect(tone == .red)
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
        #expect(seen.union([
            CaptureChrome.qualityTone(
                silent: true, slidingOn: false, slidingOff: false, slidingBuilding: false
            ),
        ]) == Set(CaptureChrome.Tone.allCases))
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
            #expect(got == row.0)
        }
        #expect(CaptureChrome.status(
            streaming: true, phase: .matching, holdCause: .none, stateKind: .running,
            halPressure: true, tapAllowed: true
        ) == "Matching")
        #expect(CaptureChrome.status(
            streaming: true, phase: .matching, holdCause: .none, stateKind: .switching,
            halPressure: false, tapAllowed: true
        ) == "Matching")
        #expect(!(TapCardHuntLabel.forcesOrange(streaming: true, phase: .matching, holdCause: .none)))
        var snap = CaptureChrome.default
        snap.stateKind = .failed
        #expect(snap.statusTone(pipeBitPerfect: true) == .red)
    }
}

extension CaptureChromeTests {
    @Test func holdingLeftoverSnapshotKeepsTapGridOnHop() throws {
        let cadencePending = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: false)
        var snap = CaptureChrome.default
        snap.tapSampleRate = StreamFormat.cdRate
        snap.clockHz = StreamFormat.cdRate
        snap.inputFormat = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        snap.lastMusicFormat = try #require(snap.inputFormat)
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
        #expect(snap.qualityLabel == "proving")
        #expect(snap.huntLabel == "Waiting for Source")
        #expect(snap.status == "Waiting for Source")
        #expect(snap.statusTone(pipeBitPerfect: true) == .yellow)
        #expect(!(snap.showsBitPerfect))
        #expect(snap.qualityHelp(handoff24: false) == MixHuntChrome.qualityHelp(huntCadence: cadencePending))
        #expect(snap.statusHelp == LocalDACHoldCause.mixHuntWait.qualityHelp)
        snap.gridPhase = .playing
        snap.huntCadence = .inactive
        snap.holdCause = .none
        #expect(snap.qualityLabel == "bit-perfect")
        snap.holdCause = .startHog
        snap.gridPhase = .hunting
        snap.huntCadence = cadencePending
        #expect(snap.status == "Waiting for Source")
        #expect(snap.qualityLabel == "proving")
        snap.holdCause = .waitExpired
        snap.gridPhase = .held
        snap.huntCadence = .inactive
        #expect(snap.status == "Held")
        #expect(snap.huntLabel == "Held")
        #expect(snap.qualityLabel == "no data")
        #expect(snap.statusHelp == LocalDACHoldCause.waitExpired.qualityHelp)
        snap.streaming = false
        snap.gridPhase = .idle
        snap.holdCause = .none
        snap.huntCadence = .inactive
        #expect(snap.huntLabel == nil)
        #expect(snap.status == "Monitoring")
        #expect(snap.qualityLabel == "bit-perfect")
        #expect(snap.showsBitPerfect)
    }

    @Test func stopWhileMusicPlayingPreservesLiveBitPerfect() {
        var snap = CaptureChrome.default
        snap.stateKind = .running
        snap.streaming = false
        snap.musicPlaying = true
        snap.tapAllowed = true
        snap.gridPhase = .idle
        snap.slidingOn = true
        snap.slidingOff = false
        snap.payloadKind = .int24
        #expect(snap.qualityLabel == "bit-perfect")
        #expect(snap.showsBitPerfect)
        #expect(snap.qualityHelp(handoff24: false) == "Bit-perfect 24-bit PCM.")
        snap.gridPhase = .playing
        #expect(snap.showsBitPerfect)
        #expect(TapHopChromeSnapshot(
            huntCadence: .inactive, streaming: false, gridPhase: .playing,
            silent: false, slidingOn: true, slidingOff: false, slidingBuilding: false
        ).isMonitoringIdle)
    }

    @Test func stopStartRehuntStaleSlidingOnShowsCadenceNotBitPerfect() {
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
            #expect(snap.qualityLabel == "proving")
            #expect(!(snap.showsBitPerfect))
        }
    }

    @Test func stopStartRehuntInactiveCadenceStaleSlidingOnIsProvingNotBitPerfect() {
        var snap = CaptureChrome.default
        snap.streaming = true
        snap.gridPhase = .hunting
        snap.huntCadence = .inactive
        snap.slidingOn = true
        snap.holdCause = .mixHuntWait
        snap.reclockPhase = .reclocking
        #expect(snap.qualityLabel == "proving")
        #expect(!(snap.showsBitPerfect))
        #expect(snap.qualityTone == .secondary)
    }
}
