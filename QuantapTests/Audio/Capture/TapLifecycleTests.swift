@testable import Quantap
import Testing

struct TapLifecycleTests {
    func snap(
        tap: Bool = false,
        io: Bool = false,
        busy: Bool = false,
        mic: Bool = true,
        music: Bool = true,
        armed: Bool = false
    ) -> TapLifecycleSnapshot {
        TapLifecycleSnapshot(
            tapInstalled: tap,
            ioRunning: io,
            tapHALBusy: busy,
            micGranted: mic,
            musicPIDLive: music,
            ioStartArmed: armed
        )
    }

    @Test func tapLifecycleActionMatchesCPolicyCartesian() {
        let snapshots: [TapLifecycleSnapshot] = [
            snap(),
            snap(mic: false, music: true),
            snap(tap: true, io: false),
            snap(tap: true, io: true, armed: true),
            snap(busy: true, mic: true, music: true),
        ]
        for event in TapLifecycleEvent.allCases {
            for snapshot in snapshots {
                var s = snapshot
                s.tccMinted = true
                let swift = TapLifecycle.action(for: event, snapshot: s)
                let c = TapLifecycleAction(cCode: quantap_tap_lifecycle_action(policyCode(event), quantapSnap(s)))
                #expect(swift == c, "\(event) \(s)")
            }
        }
    }

    @Test func tapLifecycleCCodeBridgeRoundTrip() {
        for event in TapLifecycleEvent.allCases {
            #expect(event == TapLifecycleEvent(cCode: policyCode(event)))
        }
        for action in TapLifecycleAction.allCases {
            #expect(action == TapLifecycleAction(cCode: policyCode(action)))
        }
        #expect(TapLifecycleEvent(cCode: -1) == .install)
        #expect(TapLifecycleEvent(cCode: Int32.max) == .install)
        #expect(TapLifecycleAction(cCode: Int32(TapLifecycleAction.allCases.count)) == .none)
    }

    @Test func idleCreateOnceMicGranted() {
        #expect(TapLifecycle.action(for: .install, snapshot: snap(mic: true, music: true)) == .create)
    }

    @Test func noCreateUntilMicGranted() {
        #expect(TapLifecycle.action(for: .install, snapshot: snap(mic: false, music: true)) == .waitSheet)
    }

    @Test func installedIODownRecoversNeverCreates() {
        let installedDown = snap(tap: true, io: false)
        #expect(TapLifecycle.action(for: .install, snapshot: installedDown) == .recoverIO)
        #expect(TapLifecycle.action(for: .tapIOStopped, snapshot: installedDown) == .recoverIO)
        #expect(TapLifecycle.action(for: .install, snapshot: installedDown) != .create)
    }

    @Test func mix96000To44100ReclocksInPlace() {
        #expect(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap(tap: true, io: true, armed: true)) == .reclockInPlace)
        #expect(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap(tap: true, io: false, armed: true)) == .reclockInPlace)
        #expect(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap(tap: true, io: false, armed: true)) != .recoverIO)
        #expect(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap(tap: true, io: true)) != .create)
        #expect(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap()) == .none)
        #expect(MusicAutomation.action(for: .mixRateSwitch, snapshot: MusicAutomationSnapshot(musicAlreadyLive: true)) == .skip)
    }

    @Test func nativeDepthNeverCreatesOrReclocksTap() {
        #expect(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, io: true, armed: true)) == .ingestOnly)
        #expect(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, io: false, armed: true)) == .ingestOnly)
        #expect(TapLifecycle.action(for: .nativeDepth, snapshot: snap(mic: true, music: true)) == .none)
        #expect(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, io: true, armed: true)) != .create)
        #expect(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, io: true, armed: true)) != .reclockInPlace)
        #expect(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, io: false, armed: true)) != .recoverIO)
        #expect(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, busy: true, armed: true)) == .waitSheet)
    }

    @Test func dSPPipeChangeNeverCreatesOrStartsTap() {
        #expect(TapLifecycle.action(for: .dspPipeChange, snapshot: snap(tap: true, io: true, armed: true)) == .ingestOnly)
        #expect(TapLifecycle.action(for: .dspPipeChange, snapshot: snap(tap: true, io: false, armed: true)) == .ingestOnly)
        #expect(TapLifecycle.action(for: .dspPipeChange, snapshot: snap(mic: true, music: true)) == .none)
        #expect(TapLifecycle.action(for: .dspPipeChange, snapshot: snap(mic: true, music: true)) != .create)
        #expect(TapLifecycle.action(for: .dspPipeChange, snapshot: snap(tap: true, busy: true, armed: true)) == .waitSheet)
    }

    @Test func bitExactDiagnosticNeverCreatesOrDestroysTap() {
        let live = snap(tap: true, io: true, armed: true)
        #expect(TapLifecycle.action(for: .bitExactDiagnostic, snapshot: live) == .ingestOnly)
        #expect(TapLifecycle.action(for: .bitExactDiagnostic, snapshot: live) != .destroy)
        #expect(TapLifecycle.action(for: .bitExactDiagnostic, snapshot: live) != .recoverIO)
        #expect(TapLifecycle.action(for: .bitExactDiagnostic, snapshot: live) != .reclockInPlace)
        #expect(TapLifecycle.action(for: .bitExactDiagnostic, snapshot: snap(mic: true, music: true)) != .create)
        #expect(TapLifecycle.action(
            for: .bitExactDiagnostic,
            snapshot: snap(mic: true, music: true)
        ) == .none, "no tap yet — ingest only after mint, never Create from Play")
        #expect(TapLifecycle.action(
            for: .bitExactDiagnostic,
            snapshot: snap(tap: true, io: true, busy: true, armed: true)
        ) == .waitSheet)
    }

    @Test func armedIOStopDoesNotStartAgain() {
        let armedDown = snap(tap: true, io: false, armed: true)
        #expect(TapLifecycle.action(for: .tapIOStopped, snapshot: armedDown) == .none)
        #expect(TapLifecycle.action(for: .install, snapshot: armedDown) == .none)
    }

    @Test func startAndStopIngestBranches() {
        let armed = snap(tap: true, io: true, armed: true)
        #expect(TapLifecycle.action(for: .startIngest, snapshot: armed) == .ingestOnly)
        #expect(TapLifecycle.action(for: .stopIngest, snapshot: armed) == .ingestOnly)
        // Create-only tap → first AudioDeviceStart (Allow-once); grid hunt owns Nominal, so no Music play-log is needed.
        #expect(TapLifecycle.action(for: .startIngest, snapshot: snap(tap: true, io: false, armed: false)) == .recoverIO)
        #expect(TapLifecycle.action(for: .startIngest, snapshot: snap(tap: true, io: false, armed: false)) == .recoverIO)
        // Stop stays ingest-only even when unarmed (never Destroy).
        #expect(TapLifecycle.action(for: .stopIngest, snapshot: snap(tap: true, io: false, armed: false)) == .ingestOnly)
        #expect(TapLifecycle.action(
            for: .startIngest,
            snapshot: snap(tap: true, io: false, busy: true, armed: false)
        ) == .waitSheet)
    }

    @Test func startIngestUnarmedCartesian() {
        for armed in [false, true] {
            for installed in [false, true] {
                let snapshot = snap(tap: installed, io: armed, armed: armed)
                let got = TapLifecycle.action(for: .startIngest, snapshot: snapshot)
                let want = expectedAction(for: .startIngest, snapshot: snapshot)
                #expect(got == want, "installed=\(installed) armed=\(armed)")
            }
        }
    }

    @Test func sheetInFlightNeverCreates() {
        let busy = snap(busy: true, mic: true, music: true)
        #expect(TapLifecycle.action(for: .install, snapshot: busy) == .waitSheet)
        #expect(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap(tap: true, busy: true)) == .waitSheet)
        #expect(TapLifecycle.action(for: .startIngest, snapshot: snap(tap: true, io: true, busy: true)) == .waitSheet)
        #expect(TapLifecycle.action(for: .tapIOStopped, snapshot: snap(tap: true, busy: true)) == .waitSheet)
    }
}
