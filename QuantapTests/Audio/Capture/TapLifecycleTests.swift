@testable import Quantap
import XCTest

final class TapLifecycleTests: XCTestCase {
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

    func testTapLifecycleActionMatchesCPolicyCartesian() {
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
                XCTAssertEqual(swift, c, "\(event) \(s)")
            }
        }
    }

    func testTapLifecycleCCodeBridgeRoundTrip() {
        for event in TapLifecycleEvent.allCases {
            XCTAssertEqual(event, TapLifecycleEvent(cCode: policyCode(event)))
        }
        for action in TapLifecycleAction.allCases {
            XCTAssertEqual(action, TapLifecycleAction(cCode: policyCode(action)))
        }
        XCTAssertEqual(TapLifecycleEvent(cCode: -1), .install)
        XCTAssertEqual(TapLifecycleEvent(cCode: Int32.max), .install)
        XCTAssertEqual(TapLifecycleAction(cCode: Int32(TapLifecycleAction.allCases.count)), .none)
    }

    func testIdleCreateOnceMicGranted() {
        XCTAssertEqual(TapLifecycle.action(for: .install, snapshot: snap(mic: true, music: true)), .create)
    }

    func testNoCreateUntilMicGranted() {
        XCTAssertEqual(TapLifecycle.action(for: .install, snapshot: snap(mic: false, music: true)), .waitSheet)
    }

    func testInstalledIODownRecoversNeverCreates() {
        let installedDown = snap(tap: true, io: false)
        XCTAssertEqual(TapLifecycle.action(for: .install, snapshot: installedDown), .recoverIO)
        XCTAssertEqual(TapLifecycle.action(for: .tapIOStopped, snapshot: installedDown), .recoverIO)
        XCTAssertNotEqual(TapLifecycle.action(for: .install, snapshot: installedDown), .create)
    }

    func testMix96000To44100ReclocksInPlace() {
        XCTAssertEqual(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap(tap: true, io: true, armed: true)), .reclockInPlace)
        XCTAssertEqual(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap(tap: true, io: false, armed: true)), .reclockInPlace)
        XCTAssertNotEqual(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap(tap: true, io: false, armed: true)), .recoverIO)
        XCTAssertNotEqual(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap(tap: true, io: true)), .create)
        XCTAssertEqual(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap()), .none)
        XCTAssertEqual(MusicAutomation.action(for: .mixRateSwitch, snapshot: MusicAutomationSnapshot(musicAlreadyLive: true)), .skip)
    }

    func testNativeDepthNeverCreatesOrReclocksTap() {
        XCTAssertEqual(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, io: true, armed: true)), .ingestOnly)
        XCTAssertEqual(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, io: false, armed: true)), .ingestOnly)
        XCTAssertEqual(TapLifecycle.action(for: .nativeDepth, snapshot: snap(mic: true, music: true)), .none)
        XCTAssertNotEqual(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, io: true, armed: true)), .create)
        XCTAssertNotEqual(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, io: true, armed: true)), .reclockInPlace)
        XCTAssertNotEqual(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, io: false, armed: true)), .recoverIO)
        XCTAssertEqual(TapLifecycle.action(for: .nativeDepth, snapshot: snap(tap: true, busy: true, armed: true)), .waitSheet)
    }

    func testDSPPipeChangeNeverCreatesOrStartsTap() {
        XCTAssertEqual(TapLifecycle.action(for: .dspPipeChange, snapshot: snap(tap: true, io: true, armed: true)), .ingestOnly)
        XCTAssertEqual(TapLifecycle.action(for: .dspPipeChange, snapshot: snap(tap: true, io: false, armed: true)), .ingestOnly)
        XCTAssertEqual(TapLifecycle.action(for: .dspPipeChange, snapshot: snap(mic: true, music: true)), .none)
        XCTAssertNotEqual(TapLifecycle.action(for: .dspPipeChange, snapshot: snap(mic: true, music: true)), .create)
        XCTAssertEqual(TapLifecycle.action(for: .dspPipeChange, snapshot: snap(tap: true, busy: true, armed: true)), .waitSheet)
    }

    func testBitExactDiagnosticNeverCreatesOrDestroysTap() {
        let live = snap(tap: true, io: true, armed: true)
        XCTAssertEqual(TapLifecycle.action(for: .bitExactDiagnostic, snapshot: live), .ingestOnly)
        XCTAssertNotEqual(TapLifecycle.action(for: .bitExactDiagnostic, snapshot: live), .destroy)
        XCTAssertNotEqual(TapLifecycle.action(for: .bitExactDiagnostic, snapshot: live), .recoverIO)
        XCTAssertNotEqual(TapLifecycle.action(for: .bitExactDiagnostic, snapshot: live), .reclockInPlace)
        XCTAssertNotEqual(TapLifecycle.action(for: .bitExactDiagnostic, snapshot: snap(mic: true, music: true)), .create)
        XCTAssertEqual(
            TapLifecycle.action(
                for: .bitExactDiagnostic,
                snapshot: snap(mic: true, music: true)
            ),
            .none,
            "no tap yet — ingest only after mint, never Create from Play"
        )
        XCTAssertEqual(
            TapLifecycle.action(
                for: .bitExactDiagnostic,
                snapshot: snap(tap: true, io: true, busy: true, armed: true)
            ),
            .waitSheet
        )
    }

    func testArmedIOStopDoesNotStartAgain() {
        let armedDown = snap(tap: true, io: false, armed: true)
        XCTAssertEqual(TapLifecycle.action(for: .tapIOStopped, snapshot: armedDown), .none)
        XCTAssertEqual(TapLifecycle.action(for: .install, snapshot: armedDown), .none)
    }

    func testStartAndStopIngestBranches() {
        let armed = snap(tap: true, io: true, armed: true)
        XCTAssertEqual(TapLifecycle.action(for: .startIngest, snapshot: armed), .ingestOnly)
        XCTAssertEqual(TapLifecycle.action(for: .stopIngest, snapshot: armed), .ingestOnly)
        // Create-only tap → first AudioDeviceStart (Allow-once); grid hunt owns Nominal, so no Music play-log is needed.
        XCTAssertEqual(TapLifecycle.action(for: .startIngest, snapshot: snap(tap: true, io: false, armed: false)), .recoverIO)
        XCTAssertEqual(TapLifecycle.action(for: .startIngest, snapshot: snap(tap: true, io: false, armed: false)), .recoverIO)
        // Stop stays ingest-only even when unarmed (never Destroy).
        XCTAssertEqual(TapLifecycle.action(for: .stopIngest, snapshot: snap(tap: true, io: false, armed: false)), .ingestOnly)
        XCTAssertEqual(
            TapLifecycle.action(
                for: .startIngest,
                snapshot: snap(tap: true, io: false, busy: true, armed: false)
            ),
            .waitSheet
        )
    }

    func testStartIngestUnarmedCartesian() {
        for armed in [false, true] {
            for installed in [false, true] {
                let snapshot = snap(tap: installed, io: armed, armed: armed)
                let got = TapLifecycle.action(for: .startIngest, snapshot: snapshot)
                let want = expectedAction(for: .startIngest, snapshot: snapshot)
                XCTAssertEqual(got, want, "installed=\(installed) armed=\(armed)")
            }
        }
    }

    func testSheetInFlightNeverCreates() {
        let busy = snap(busy: true, mic: true, music: true)
        XCTAssertEqual(TapLifecycle.action(for: .install, snapshot: busy), .waitSheet)
        XCTAssertEqual(TapLifecycle.action(for: .mixRateSwitch, snapshot: snap(tap: true, busy: true)), .waitSheet)
        XCTAssertEqual(TapLifecycle.action(for: .startIngest, snapshot: snap(tap: true, io: true, busy: true)), .waitSheet)
        XCTAssertEqual(TapLifecycle.action(for: .tapIOStopped, snapshot: snap(tap: true, busy: true)), .waitSheet)
    }
}
