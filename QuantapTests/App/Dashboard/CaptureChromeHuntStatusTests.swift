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

    @Test(arguments: AlbumBadgeHint.allCases)
    func albumBadgeHuntHintLineEveryHint(_ hint: AlbumBadgeHint) {
        let got = CaptureChrome.albumBadgeHuntHintLine(hint)
        switch hint {
        case .none: #expect(got == nil)
        case .lossless: #expect(got == "Lossless")
        case .hiResLossless: #expect(got == "Hi-Res Lossless")
        }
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
        snap.holdCause = .mixHuntWait
        #expect(snap.qualityLabel == "proving")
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
        #expect(snap.qualityLabel == "proving")
        snap.holdCause = .waitExpired
        snap.gridPhase = .held
        snap.huntCadence = .inactive
        #expect(snap.qualityLabel == "no data")
        #expect(snap.statusHelp == LocalDACHoldCause.waitExpired.qualityHelp)
        snap.streaming = false
        snap.gridPhase = .idle
        snap.holdCause = .none
        snap.huntCadence = .inactive
        #expect(snap.qualityLabel == "bit-perfect")
        #expect(snap.showsBitPerfect)
    }

    @Test func stopWhileMusicPlayingPreservesLiveBitPerfect() {
        var snap = CaptureChrome.default
        snap.stateKind = .running
        snap.streaming = false
        snap.musicPlaying = true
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
        struct Row { let cadence: MixHuntCadenceSnapshot; let hold: LocalDACHoldCause }
        for row in [
            Row(cadence: cadencePending, hold: .mixHuntWait),
            Row(cadence: MixHuntCadenceSnapshot(huntActive: true, cadenceReady: true),
                hold: .mixHuntWait),
        ] {
            var snap = CaptureChrome.default
            snap.stateKind = .running
            snap.streaming = true
            snap.gridPhase = .hunting
            snap.huntCadence = row.cadence
            snap.slidingOn = true
            snap.holdCause = row.hold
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
        #expect(snap.qualityLabel == "proving")
        #expect(!(snap.showsBitPerfect))
        #expect(snap.qualityTone == .secondary)
    }
}
