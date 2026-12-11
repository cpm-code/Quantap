@testable import Quantap
import Testing

extension TapLifecycleTests {
    @Test func musicQuitDestroys() {
        #expect(TapLifecycle.action(for: .musicQuit, snapshot: snap(tap: true, io: true, music: true)) == .none)
        #expect(TapLifecycle.action(for: .musicQuit, snapshot: snap(tap: true, io: true, music: true, armed: true)) == .none)
        #expect(TapLifecycle.action(for: .musicQuit, snapshot: snap(tap: true, io: true, music: false)) == .destroy)
        #expect(TapLifecycle.action(for: .musicQuit, snapshot: snap(tap: true, io: true, music: false, armed: true)) == .none)
        var reclockBlip = snap(tap: true, io: true, music: false, armed: true)
        reclockBlip.reclocking = true
        #expect(TapLifecycle.action(for: .musicQuit, snapshot: reclockBlip) == .none)
        var mintedGone = snap(mic: true, music: true)
        mintedGone.tccMinted = true
        #expect(TapLifecycle.action(for: .install, snapshot: mintedGone) == .none)
        #expect(TapLifecycle.action(for: .install, snapshot: mintedGone) != .create)
        #expect(TapLifecycle.action(for: .processTeardown, snapshot: snap(tap: true)) == .destroy)
        #expect(TapLifecycle.action(for: .musicQuit, snapshot: snap()) == .none)
    }

    @Test func playingSourceBadgeStaysPlaying() {
        for phase in SessionPhase.allCases {
            #expect(SessionPhase.playingSourceBadge() == .playing, "play latch stays Playing from \(phase)")
        }
        #expect(SessionPhase.playingSourceBadge().badgeTitle == "Playing")
    }

    @Test func sessionPhaseRepairLeavesPreparingWhenNotStreaming() {
        for phase in SessionPhase.allCases {
            for streaming in [false, true] {
                for monitoring in [false, true] {
                    let target = SessionPhaseRepair.leavePreparingWhenNotStreaming(
                        isStreaming: streaming,
                        isMonitoring: monitoring,
                        phase: phase
                    )
                    guard phase == .preparing else {
                        #expect(target == nil, "non-preparing stays put phase=\(phase)")
                        continue
                    }
                    if streaming {
                        #expect(target == nil, "streaming keeps Preparing")
                    } else {
                        #expect(target == (monitoring ? .monitoring : .idle), "preparing clears when ingest off mon=\(monitoring)")
                    }
                }
            }
        }
    }

    @Test func sessionPhaseRepairMonitoringLockClearsPreparing() {
        #expect(SessionPhaseRepair.leavePreparingWhenNotStreaming(
            isStreaming: false,
            isMonitoring: true,
            phase: .preparing
        ) == .monitoring)
    }

    @Test func installedAndRunningInstallIsNoOp() {
        #expect(TapLifecycle.action(for: .install, snapshot: snap(tap: true, io: true)) == .none)
    }

    @Test func everyEventAndSnapshotIsALockedAction() {
        #expect(TapLifecycleEvent.allCases == [
            .install, .mixRateSwitch, .dspPipeChange, .bitExactDiagnostic, .nativeDepth,
            .startIngest, .stopIngest, .tapIOStopped, .musicQuit, .processTeardown,
        ])
        #expect(TapLifecycleAction.allCases == [
            .create, .waitSheet, .recoverIO, .reclockInPlace, .ingestOnly, .destroy, .none,
        ])
        #expect(MusicAutomationEvent.allCases == [.sessionStart, .mixRateSwitch, .becomeActive, .musicLaunch, .musicQuit])
        #expect(MusicAutomationAction.allCases == [.skip, .dropTap])

        let busy = snap(busy: true, mic: true, music: true)
        var mintedEmpty = snap(mic: true, music: true)
        mintedEmpty.tccMinted = true
        let quitUnarmed = snap(tap: true, io: true, music: false)
        let quitArmed = snap(tap: true, io: true, music: false, armed: true)
        var reclockUnarmed = snap(tap: true, music: false)
        reclockUnarmed.reclocking = true
        var reclockArmed = snap(tap: true, music: false, armed: true)
        reclockArmed.reclocking = true
        let unarmed = snap(tap: true, io: false, armed: false)
        let snapshots: [(String, TapLifecycleSnapshot)] = [
            ("idle", snap()),
            ("noMic", snap(mic: false, music: true)),
            ("noMusic", snap(mic: true, music: false)),
            ("busy", busy),
            ("installedDown", snap(tap: true, io: false)),
            ("installedRunning", snap(tap: true, io: true)),
            ("armedDown", snap(tap: true, io: false, armed: true)),
            ("live", snap(tap: true, io: true, armed: true)),
            ("unarmed", unarmed),
            ("mintedEmpty", mintedEmpty),
            ("quitUnarmed", quitUnarmed),
            ("quitArmed", quitArmed),
            ("reclockUnarmed", reclockUnarmed),
            ("reclockArmed", reclockArmed),
        ]
        for (label, snapshot) in snapshots {
            for event in TapLifecycleEvent.allCases {
                #expect(TapLifecycle.action(for: event, snapshot: snapshot) == expectedAction(for: event, snapshot: snapshot), "\(label) \(event)")
            }
        }

        for event in MusicAutomationEvent.allCases {
            for live in [false, true] {
                let snapshot = MusicAutomationSnapshot(musicAlreadyLive: live)
                let want: MusicAutomationAction = switch event {
                case .sessionStart, .mixRateSwitch, .becomeActive, .musicLaunch:
                    .skip
                case .musicQuit:
                    live ? .skip : .dropTap
                }
                #expect(MusicAutomation.action(for: event, snapshot: snapshot) == want, "\(event) live=\(live)")
            }
        }
    }

    func expectedAction(
        for event: TapLifecycleEvent,
        snapshot: TapLifecycleSnapshot
    ) -> TapLifecycleAction {
        switch event {
        case .musicQuit:
            if snapshot.musicPIDLive { return .none }
            if snapshot.tapInstalled, snapshot.ioStartArmed { return .none }
            if snapshot.reclocking, snapshot.tapInstalled { return .none }
            return snapshot.tapInstalled ? .destroy : .none
        case .processTeardown:
            return snapshot.tapInstalled ? .destroy : .none
        case .mixRateSwitch:
            if snapshot.tapHALBusy { return .waitSheet }
            return snapshot.tapInstalled ? .reclockInPlace : .none
        case .dspPipeChange, .nativeDepth:
            if snapshot.tapHALBusy { return .waitSheet }
            return snapshot.tapInstalled ? .ingestOnly : .none
        case .bitExactDiagnostic:
            if snapshot.tapHALBusy { return .waitSheet }
            return snapshot.tapInstalled ? .ingestOnly : .none
        case .tapIOStopped:
            if snapshot.tapHALBusy { return .waitSheet }
            guard snapshot.tapInstalled else { return .none }
            if snapshot.ioStartArmed { return .none }
            return .recoverIO
        case .startIngest:
            if snapshot.tapHALBusy { return .waitSheet }
            if !snapshot.tapInstalled { return expectedInstall(snapshot) }
            if snapshot.ioStartArmed { return .ingestOnly }
            return .recoverIO
        case .stopIngest:
            if snapshot.tapHALBusy { return .waitSheet }
            if snapshot.tapInstalled { return .ingestOnly }
            return expectedInstall(snapshot)
        case .install:
            return expectedInstall(snapshot)
        }
    }

    func expectedInstall(_ snapshot: TapLifecycleSnapshot) -> TapLifecycleAction {
        if snapshot.tapHALBusy { return .waitSheet }
        if snapshot.tapInstalled {
            if snapshot.ioRunning { return .none }
            if snapshot.ioStartArmed { return .none }
            return .recoverIO
        }
        if snapshot.tccMinted { return .none }
        if snapshot.micGranted, snapshot.musicPIDLive { return .create }
        if snapshot.musicPIDLive { return .waitSheet }
        return .none
    }
}
