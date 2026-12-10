import CoreAudio
import os
@testable import Quantap
import XCTest

extension CaptureTCCTests {
    func testMusicVolumeForceGateEveryBranch() {
        XCTAssertEqual(MusicVolumeForce.targetVolume, 100)
        XCTAssertEqual(MusicVolumeForce.Action.allCases.map(\.rawValue), ["skipAllowOnce", "skipAutomation", "alreadyMax", "force"])
        XCTAssertEqual(
            MusicVolumeForce.Outcome.allCases.map(\.rawValue),
            [
                "allowOnceDenied", "automationDenied", "alreadyMax",
                "setConfirmed", "setUnconfirmed", "scriptFailed",
            ]
        )

        XCTAssertEqual(MusicVolumeForce.action(permitsTell: false, automation: .granted), .skipAllowOnce)
        XCTAssertEqual(MusicVolumeForce.outcome(for: .skipAllowOnce), .allowOnceDenied)
        for access in MusicAutomationAccess.allCases where access != .granted {
            XCTAssertEqual(
                MusicVolumeForce.action(permitsTell: true, automation: access),
                .skipAutomation,
                "\(access) must skip Automation"
            )
            XCTAssertEqual(MusicVolumeForce.outcome(for: .skipAutomation), .automationDenied)
            let denied = MusicVolumeForceScript.forceAndConfirm(automation: access)
            XCTAssertEqual(denied.outcome, .automationDenied)
            XCTAssertNil(denied.volume)
            XCTAssertFalse(denied.didWrite)
        }
        XCTAssertEqual(MusicVolumeForce.action(permitsTell: true, automation: .granted), .force)

        // Script parse: already-100%, set-then-confirm, set-unconfirmed, fail.
        let already = MusicVolumeForce.parseScriptValue("already|100")
        XCTAssertEqual(already.outcome, .alreadyMax)
        XCTAssertEqual(already.volume, 100)
        XCTAssertFalse(already.didWrite)

        let confirmed = MusicVolumeForce.parseScriptValue("set|100")
        XCTAssertEqual(confirmed.outcome, .setConfirmed)
        XCTAssertEqual(confirmed.volume, 100)
        XCTAssertTrue(confirmed.didWrite)

        let unconfirmed = MusicVolumeForce.parseScriptValue("set|80")
        XCTAssertEqual(unconfirmed.outcome, .setUnconfirmed)
        XCTAssertEqual(unconfirmed.volume, 80)
        XCTAssertTrue(unconfirmed.didWrite)

        let alreadyWrong = MusicVolumeForce.parseScriptValue("already|50")
        XCTAssertEqual(alreadyWrong.outcome, .setUnconfirmed)
        XCTAssertEqual(alreadyWrong.volume, 50)
        XCTAssertFalse(alreadyWrong.didWrite)

        for bad in [nil as String?, "", "fail", "fail|1", "bogus|100", "set|", "set|101", "set|-1", "set|abc"] {
            let parsed = MusicVolumeForce.parseScriptValue(bad)
            XCTAssertEqual(parsed.outcome, .scriptFailed, "\(String(describing: bad))")
            XCTAssertNil(parsed.volume)
            XCTAssertFalse(parsed.didWrite)
        }

        XCTAssertTrue(MusicVolumeForce.isMax(100))
        XCTAssertFalse(MusicVolumeForce.isMax(99))
        XCTAssertFalse(MusicVolumeForce.isMax(nil))

        // AllowOnce: musicVolumeForce permits tell; other Start-adjacent moments do not.
        let live = TapLifecycleSnapshot.afterAllow
        XCTAssertTrue(AllowOnce.permits(.tellApplicationMusic, during: .musicVolumeForce, snapshot: live))
        XCTAssertFalse(
            AllowOnce.permits(
                .tellApplicationMusic,
                during: .startIngest,
                snapshot: live
            ),
            "startIngest itself must not tell — use musicVolumeForce moment"
        )
        XCTAssertFalse(AllowOnce.permits(.tellApplicationMusic, during: .windowFocus, snapshot: live))
        XCTAssertFalse(AllowOnce.permits(.tellApplicationMusic, during: .musicLaunch, snapshot: live))

        // Live forceAndConfirm really sets Music to 100% — opt-in only, like the
        // BlackHole E2E slice. Every non-granted branch is covered above.
        guard ProcessInfo.processInfo.environment["QUANTAP_LIVE_MUSIC_E2E"] == "1" else { return }
        let access = MusicAutomationProbe.musicAutomationAccess(askUserIfNeeded: false)
        let liveResult = MusicVolumeForceScript.forceAndConfirm(automation: access)
        if access == .granted {
            XCTAssertTrue(
                [
                    MusicVolumeForce.Outcome.alreadyMax,
                    .setConfirmed,
                    .setUnconfirmed,
                    .scriptFailed,
                ].contains(liveResult.outcome),
                "granted Automation must return a script outcome"
            )
            if liveResult.outcome == .alreadyMax || liveResult.outcome == .setConfirmed {
                XCTAssertEqual(liveResult.volume, 100)
            }
        } else {
            XCTAssertEqual(liveResult.outcome, .automationDenied)
        }
    }

    func testPlayHoldCoversScrubAllowancePlusFadeAtEveryRate() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        let pin = Int(quantapTapIOProcFrames)
        let rates: [Double] = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000]
        func fadeProcs(_ rate: Double) -> Int {
            let fadeFrames = MixHuntFade.outFrames
            return (fadeFrames + pin - 1) / pin + 1
        }
        for rate in rates {
            let scrub = IOProcAllowance.count(hz: rate, dial: .scrub)
            let floor = IOProcAllowance.minimum(hz: rate, dial: .scrub)
            XCTAssertEqual(scrub, floor, "\(rate) floor (= default) after reset")
            let need = (scrub + fadeProcs(rate)) * pin
            let lead = Int(quantap_play_hold_samples(rate))
            XCTAssertEqual(lead % pin, 0, "whole IOProcs at \(rate)")
            XCTAssertGreaterThanOrEqual(lead, need, "default scrub+fade at \(rate)")
            XCTAssertGreaterThanOrEqual(lead, Int(quantap_preroll_samples(rate)), "\(rate)")
            XCTAssertGreaterThanOrEqual(lead, Int(quantap_keep_prove_hold_samples()), "\(rate)")
        }
        // Raise scrub one step above the floor at each family; lead must follow.
        for family in IOProcFamily.allCases {
            let rate = family.anchor
            let raised = IOProcAllowance.minimum(hz: rate, dial: .scrub) + 2
            IOProcAllowance.set(hz: rate, dial: .scrub, count: raised)
            XCTAssertEqual(IOProcAllowance.count(hz: rate, dial: .scrub), raised)
            let need = (raised + fadeProcs(rate)) * pin
            let lead = Int(quantap_play_hold_samples(rate))
            XCTAssertGreaterThanOrEqual(lead, need, "raised scrub+fade at \(rate)")
        }
        // Floor clamp: cannot set scrub under the family min.
        IOProcAllowance.set(hz: 96_000, dial: .scrub, count: 1)
        XCTAssertEqual(IOProcAllowance.count(hz: 96_000, dial: .scrub), IOProcAllowance.minimum(hz: 96_000, dial: .scrub))
    }

    /// Raising clean above scrub would make keep Release impossible (wall Leaves
    /// first). C++ set + Settings steppers enforce clean ≤ scrub per family.
    func testCleanLockCannotExceedScrub() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        for family in IOProcFamily.allCases {
            let hz = family.anchor
            let scrubFloor = IOProcAllowance.minimum(hz: hz, dial: .scrub)
            let cleanFloor = IOProcAllowance.minimum(hz: hz, dial: .cleanLock)
            XCTAssertLessThanOrEqual(cleanFloor, scrubFloor, "\(hz) defaults")
            // Cap: clean set above live scrub lands at scrub.
            IOProcAllowance.set(hz: hz, dial: .scrub, count: scrubFloor)
            IOProcAllowance.set(hz: hz, dial: .cleanLock, count: scrubFloor + 8)
            XCTAssertEqual(IOProcAllowance.count(hz: hz, dial: .cleanLock), scrubFloor, "\(hz) clean capped to scrub")
            // Raise scrub, then clean may follow up to scrub.
            let raised = scrubFloor + 4
            IOProcAllowance.set(hz: hz, dial: .scrub, count: raised)
            IOProcAllowance.set(hz: hz, dial: .cleanLock, count: raised - 1)
            XCTAssertEqual(IOProcAllowance.count(hz: hz, dial: .cleanLock), raised - 1)
            // Lowering scrub pulls clean down.
            IOProcAllowance.set(hz: hz, dial: .scrub, count: scrubFloor)
            XCTAssertEqual(IOProcAllowance.count(hz: hz, dial: .cleanLock), scrubFloor, "\(hz) scrub pull-down")
            XCTAssertEqual(
                IOProcAllowance.stepperRange(hz: hz, dial: .cleanLock).upperBound,
                IOProcAllowance.count(hz: hz, dial: .scrub),
                "\(hz) stepper clean max = scrub"
            )
        }
        // Persistence: stored clean > scrub clamps on load (scrub applied first).
        let junk: [String: Any] = [
            IOProcAllowance.key(family: .mid, dial: .scrub): 8,
            IOProcAllowance.key(family: .mid, dial: .cleanLock): 20,
        ]
        IOProcAllowance.applyStored(junk)
        XCTAssertEqual(IOProcAllowance.count(hz: 96_000, dial: .scrub), 8)
        XCTAssertEqual(IOProcAllowance.count(hz: 96_000, dial: .cleanLock), 8, "applyStored clamps clean to scrub")
    }
}

extension CaptureTCCTests {
    func testStartupSkipCycleIsNotHALPressure() {
        XCTAssertFalse(
            HALPressure.isPressed(usage: 0.9, callbacks: 3, tapOverloads: 4, lastEventAge: 0.1),
            "First TAP IOProcs / grid probe"
        )
        XCTAssertFalse(
            HALPressure.isPressed(usage: 0.2, callbacks: 80, tapOverloads: 1, lastEventAge: 0.2),
            "One skip at Local DAC Start"
        )
        XCTAssertTrue(HALPressure.isPressed(usage: 0.2, callbacks: 80, tapOverloads: 2, lastEventAge: 0.2))
        XCTAssertTrue(HALPressure.isPressed(usage: 0.7, callbacks: 80, tapOverloads: 0, lastEventAge: nil))
        XCTAssertFalse(HALPressure.isPressed(usage: 0.2, callbacks: 80, tapOverloads: 5, lastEventAge: 8))
        XCTAssertEqual(HALPressure.usageFloor, 0.55)
        XCTAssertEqual(HALPressure.quietCallbacks, 16)
        XCTAssertEqual(HALPressure.tapOverloadCount, 2)
        XCTAssertEqual(HALPressure.overloadWindow, 2)
        XCTAssertFalse(
            HALPressure.isPressed(
                usage: 0.9,
                callbacks: HALPressure.quietCallbacks - 1,
                tapOverloads: 8,
                lastEventAge: 0.1
            )
        )
        XCTAssertTrue(
            HALPressure.isPressed(
                usage: HALPressure.usageFloor,
                callbacks: HALPressure.quietCallbacks,
                tapOverloads: 0,
                lastEventAge: nil
            )
        )
        XCTAssertFalse(
            HALPressure.isPressed(
                usage: HALPressure.usageFloor - 0.01,
                callbacks: 80,
                tapOverloads: 2,
                lastEventAge: nil
            ),
            "overload age is required"
        )
        XCTAssertFalse(
            HALPressure.isPressed(
                usage: 0.2,
                callbacks: 80,
                tapOverloads: 2,
                lastEventAge: HALPressure.overloadWindow
            ),
            "age < 2 s, not <="
        )
        XCTAssertTrue(
            HALPressure.isPressed(
                usage: 0.2,
                callbacks: 80,
                tapOverloads: 2,
                lastEventAge: HALPressure.overloadWindow - 0.001
            )
        )
    }

    func testCaptureTCCRemovedPromptPeelsCoveredByDecisionMatrix() {
        let rows: [(String, CaptureRecordPermission, Bool, Bool, CaptureTCCDecision, String)] = [
            (
                "testDeniedNeverPrompts",
                .denied, false, true, .denied,
                "XCTAssertEqual(decide(permission: .denied, requestInFlight: false, allowPrompt: true), .denied)"
            ),
            (
                "testGrantedNeverPrompts",
                .granted, false, true, .proceed,
                "XCTAssertEqual(decide(permission: .granted, requestInFlight: false, allowPrompt: true), .proceed)"
            ),
            (
                "testGrantedNeverPrompts",
                .granted, true, false, .proceed,
                "XCTAssertEqual(decide(permission: .granted, requestInFlight: true, allowPrompt: false), .proceed)"
            ),
            (
                "testIdleMayPromptOnce",
                .undetermined, false, true, .prompt,
                "XCTAssertEqual(decide(permission: .undetermined, requestInFlight: false, allowPrompt: true), .prompt)"
            ),
            (
                "testSkipAndReclockDoNotPrompt",
                .undetermined, false, false, .skipPrompt,
                "XCTAssertEqual(decide(permission: .undetermined, requestInFlight: false, allowPrompt: false), .skipPrompt)"
            ),
            (
                "testUndeterminedWaitsForTheOneSheet",
                .undetermined, true, true, .waitInFlight,
                "XCTAssertEqual(decide(permission: .undetermined, requestInFlight: true, allowPrompt: true), .waitInFlight)"
            ),
            (
                "testUndeterminedWaitsForTheOneSheet",
                .undetermined, true, false, .waitInFlight,
                "XCTAssertEqual(decide(permission: .undetermined, requestInFlight: true, allowPrompt: false), .waitInFlight)"
            ),
        ]
        for (peel, permission, inFlight, allowPrompt, want, quote) in rows {
            XCTAssertEqual(
                CaptureTCC.decide(
                    permission: permission,
                    requestInFlight: inFlight,
                    allowPrompt: allowPrompt
                ),
                want,
                "\(peel): \(quote)"
            )
        }
    }

    func testCaptureTCCDecisionIsEveryPermissionTimesPrompt() {
        XCTAssertEqual(CaptureRecordPermission.allCases, [.granted, .denied, .undetermined])
        XCTAssertEqual(CaptureTCCDecision.allCases, [.proceed, .denied, .waitInFlight, .prompt, .skipPrompt])
        for permission in CaptureRecordPermission.allCases {
            for inFlight in [false, true] {
                for allowPrompt in [false, true] {
                    let want: CaptureTCCDecision = switch permission {
                    case .granted: .proceed
                    case .denied: .denied
                    case .undetermined:
                        inFlight ? .waitInFlight : (allowPrompt ? .prompt : .skipPrompt)
                    }
                    XCTAssertEqual(
                        CaptureTCC.decide(
                            permission: permission,
                            requestInFlight: inFlight,
                            allowPrompt: allowPrompt
                        ),
                        want,
                        "\(permission) inFlight=\(inFlight) prompt=\(allowPrompt)"
                    )
                }
            }
        }
    }

    func testLocalDACClockDiagEveryWriteBranch() {
        XCTAssertEqual(MixDumpHALWrite.allCases, [.usbInteger, .nominalAndKeepLayout, .nominalOnly])
        XCTAssertEqual(MixDumpHALWrite.usbInteger.logName, "usbInteger")
        XCTAssertEqual(MixDumpHALWrite.nominalAndKeepLayout.logName, "keepLayout")
        XCTAssertEqual(MixDumpHALWrite.nominalOnly.logName, "nominalOnly")
        XCTAssertEqual(
            LocalDACClockDiag.writeLine(
                rate: 96_000,
                wrote: true,
                already: false,
                isMusicMixDump: true
            ),
            "localDAC-clock skip mix-dump 96000 Hz"
        )
        XCTAssertEqual(
            LocalDACClockDiag.writeLine(
                rate: StreamFormat.cdRate,
                wrote: false,
                already: true,
                isMusicMixDump: false
            ),
            "localDAC-clock already 44100 Hz"
        )
        XCTAssertEqual(
            LocalDACClockDiag.writeLine(
                rate: StreamFormat.dvdRate,
                wrote: false,
                already: false,
                isMusicMixDump: false
            ),
            "localDAC-clock skip 48000 Hz"
        )
        XCTAssertEqual(
            LocalDACClockDiag.writeLine(
                rate: 192_000,
                wrote: true,
                already: true,
                isMusicMixDump: true
            ),
            "localDAC-clock skip mix-dump 192000 Hz",
            "mix dump wins over already"
        )
    }

    func testTapGridSkipResumeAndUILineEveryCadence() {
        XCTAssertEqual(
            TapGridSkip.uiLine(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, lost: true),
            "Source grid skip · cadence lost (was 44100 Hz)"
        )
        XCTAssertEqual(
            TapGridSkip.uiLine(measuredHz: 0, packHz: StreamFormat.cdRate, lost: false),
            "Source grid skip · waiting for cadence (pack 44100 Hz)"
        )
        XCTAssertEqual(
            TapGridSkip.resumeLine(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate),
            "grid-vote resume tap=44100 pack=44100"
        )
        XCTAssertEqual(
            TapGridSkip.resumeUILine(measuredHz: 96_000, packHz: 96_000),
            "Source grid vote · 96000 Hz callbacks match 96000 Hz pack"
        )
        XCTAssertEqual(MusicProcessTap.createLine(status: 0, tapID: 12), "create-tap status=0 tapID=12")
        XCTAssertEqual(MusicProcessTap.createLine(status: -1, tapID: 0), "create-tap status=-1 tapID=0")
    }
}
