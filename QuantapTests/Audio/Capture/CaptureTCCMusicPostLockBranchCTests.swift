import CoreAudio
import os
@testable import Quantap
import Testing

extension CaptureTCCTests {
    @Test func musicVolumeForceGateEveryBranch() {
        #expect(MusicVolumeForce.targetVolume == 100)
        #expect(MusicVolumeForce.Action.allCases.map(\.rawValue) == ["skipAllowOnce", "skipAutomation", "alreadyMax", "force"])
        #expect(MusicVolumeForce.Outcome.allCases.map(\.rawValue) == [
            "allowOnceDenied", "automationDenied", "alreadyMax",
            "setConfirmed", "setUnconfirmed", "scriptFailed",
        ])

        #expect(MusicVolumeForce.action(permitsTell: false, automation: .granted) == .skipAllowOnce)
        #expect(MusicVolumeForce.outcome(for: .skipAllowOnce) == .allowOnceDenied)
        for access in MusicAutomationAccess.allCases where access != .granted {
            #expect(MusicVolumeForce.action(permitsTell: true, automation: access) == .skipAutomation, "\(access) must skip Automation")
            #expect(MusicVolumeForce.outcome(for: .skipAutomation) == .automationDenied)
            let denied = MusicVolumeForceScript.forceAndConfirm(automation: access)
            #expect(denied.outcome == .automationDenied)
            #expect(denied.volume == nil)
            #expect(!(denied.didWrite))
        }
        #expect(MusicVolumeForce.action(permitsTell: true, automation: .granted) == .force)

        // Script parse: already-100%, set-then-confirm, set-unconfirmed, fail.
        let already = MusicVolumeForce.parseScriptValue("already|100")
        #expect(already.outcome == .alreadyMax)
        #expect(already.volume == 100)
        #expect(!(already.didWrite))

        let confirmed = MusicVolumeForce.parseScriptValue("set|100")
        #expect(confirmed.outcome == .setConfirmed)
        #expect(confirmed.volume == 100)
        #expect(confirmed.didWrite)

        let unconfirmed = MusicVolumeForce.parseScriptValue("set|80")
        #expect(unconfirmed.outcome == .setUnconfirmed)
        #expect(unconfirmed.volume == 80)
        #expect(unconfirmed.didWrite)

        let alreadyWrong = MusicVolumeForce.parseScriptValue("already|50")
        #expect(alreadyWrong.outcome == .setUnconfirmed)
        #expect(alreadyWrong.volume == 50)
        #expect(!(alreadyWrong.didWrite))

        for bad in [nil as String?, "", "fail", "fail|1", "bogus|100", "set|", "set|101", "set|-1", "set|abc"] {
            let parsed = MusicVolumeForce.parseScriptValue(bad)
            #expect(parsed.outcome == .scriptFailed, "\(String(describing: bad))")
            #expect(parsed.volume == nil)
            #expect(!(parsed.didWrite))
        }

        #expect(MusicVolumeForce.isMax(100))
        #expect(!(MusicVolumeForce.isMax(99)))
        #expect(!(MusicVolumeForce.isMax(nil)))

        // AllowOnce: musicVolumeForce permits tell; other Start-adjacent moments do not.
        let live = TapLifecycleSnapshot.afterAllow
        #expect(AllowOnce.permits(.tellApplicationMusic, during: .musicVolumeForce, snapshot: live))
        #expect(!(AllowOnce.permits(
            .tellApplicationMusic,
            during: .startIngest,
            snapshot: live
        )), "startIngest itself must not tell — use musicVolumeForce moment")
        #expect(!(AllowOnce.permits(.tellApplicationMusic, during: .windowFocus, snapshot: live)))
        #expect(!(AllowOnce.permits(.tellApplicationMusic, during: .musicLaunch, snapshot: live)))

        // Live forceAndConfirm really sets Music to 100% — opt-in only, like the
        // BlackHole E2E slice. Every non-granted branch is covered above.
        guard ProcessInfo.processInfo.environment["QUANTAP_LIVE_MUSIC_E2E"] == "1" else { return }
        let access = MusicAutomationProbe.musicAutomationAccess(askUserIfNeeded: false)
        let liveResult = MusicVolumeForceScript.forceAndConfirm(automation: access)
        if access == .granted {
            #expect([
                MusicVolumeForce.Outcome.alreadyMax,
                .setConfirmed,
                .setUnconfirmed,
                .scriptFailed,
            ].contains(liveResult.outcome), "granted Automation must return a script outcome")
            if liveResult.outcome == .alreadyMax || liveResult.outcome == .setConfirmed {
                #expect(liveResult.volume == 100)
            }
        } else {
            #expect(liveResult.outcome == .automationDenied)
        }
    }

    @Test func playHoldCoversScrubAllowancePlusFadeAtEveryRate() {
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
            #expect(scrub == floor, "\(rate) floor (= default) after reset")
            let need = (scrub + fadeProcs(rate)) * pin
            let lead = Int(quantap_play_hold_samples(rate))
            #expect(lead % pin == 0, "whole IOProcs at \(rate)")
            #expect(lead >= need, "default scrub+fade at \(rate)")
            #expect(lead >= Int(quantap_preroll_samples(rate)), "\(rate)")
            #expect(lead >= Int(quantap_keep_prove_hold_samples()), "\(rate)")
        }
        // Raise scrub one step above the floor at each family; lead must follow.
        for family in IOProcFamily.allCases {
            let rate = family.anchor
            let raised = IOProcAllowance.minimum(hz: rate, dial: .scrub) + 2
            IOProcAllowance.set(hz: rate, dial: .scrub, count: raised)
            #expect(IOProcAllowance.count(hz: rate, dial: .scrub) == raised)
            let need = (raised + fadeProcs(rate)) * pin
            let lead = Int(quantap_play_hold_samples(rate))
            #expect(lead >= need, "raised scrub+fade at \(rate)")
        }
        // Floor clamp: cannot set scrub under the family min.
        IOProcAllowance.set(hz: 96_000, dial: .scrub, count: 1)
        #expect(IOProcAllowance.count(hz: 96_000, dial: .scrub) == IOProcAllowance.minimum(hz: 96_000, dial: .scrub))
    }

    /// Raising clean above scrub would make keep Release impossible (wall Leaves
    /// first). C++ set + Settings steppers enforce clean ≤ scrub per family.
    @Test func cleanLockCannotExceedScrub() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        for family in IOProcFamily.allCases {
            let hz = family.anchor
            let scrubFloor = IOProcAllowance.minimum(hz: hz, dial: .scrub)
            let cleanFloor = IOProcAllowance.minimum(hz: hz, dial: .cleanLock)
            #expect(cleanFloor <= scrubFloor, "\(hz) defaults")
            // Cap: clean set above live scrub lands at scrub.
            IOProcAllowance.set(hz: hz, dial: .scrub, count: scrubFloor)
            IOProcAllowance.set(hz: hz, dial: .cleanLock, count: scrubFloor + 8)
            #expect(IOProcAllowance.count(hz: hz, dial: .cleanLock) == scrubFloor, "\(hz) clean capped to scrub")
            // Raise scrub, then clean may follow up to scrub.
            let raised = scrubFloor + 4
            IOProcAllowance.set(hz: hz, dial: .scrub, count: raised)
            IOProcAllowance.set(hz: hz, dial: .cleanLock, count: raised - 1)
            #expect(IOProcAllowance.count(hz: hz, dial: .cleanLock) == raised - 1)
            // Lowering scrub pulls clean down.
            IOProcAllowance.set(hz: hz, dial: .scrub, count: scrubFloor)
            #expect(IOProcAllowance.count(hz: hz, dial: .cleanLock) == scrubFloor, "\(hz) scrub pull-down")
            #expect(IOProcAllowance.stepperRange(hz: hz, dial: .cleanLock).upperBound == IOProcAllowance.count(hz: hz, dial: .scrub), "\(hz) stepper clean max = scrub")
        }
        // Persistence: stored clean > scrub clamps on load (scrub applied first).
        let junk: [String: Any] = [
            IOProcAllowance.key(family: .mid, dial: .scrub): 8,
            IOProcAllowance.key(family: .mid, dial: .cleanLock): 20,
        ]
        IOProcAllowance.applyStored(junk)
        #expect(IOProcAllowance.count(hz: 96_000, dial: .scrub) == 8)
        #expect(IOProcAllowance.count(hz: 96_000, dial: .cleanLock) == 8, "applyStored clamps clean to scrub")
    }
}

extension CaptureTCCTests {
    @Test func startupSkipCycleIsNotHALPressure() {
        #expect(!(HALPressure.isPressed(usage: 0.9, callbacks: 3, tapOverloads: 4, lastEventAge: 0.1)), "First TAP IOProcs / grid probe")
        #expect(!(HALPressure.isPressed(usage: 0.2, callbacks: 80, tapOverloads: 1, lastEventAge: 0.2)), "One skip at Local DAC Start")
        #expect(HALPressure.isPressed(usage: 0.2, callbacks: 80, tapOverloads: 2, lastEventAge: 0.2))
        #expect(HALPressure.isPressed(usage: 0.7, callbacks: 80, tapOverloads: 0, lastEventAge: nil))
        #expect(!(HALPressure.isPressed(usage: 0.2, callbacks: 80, tapOverloads: 5, lastEventAge: 8)))
        #expect(HALPressure.usageFloor == 0.55)
        #expect(HALPressure.quietCallbacks == 16)
        #expect(HALPressure.tapOverloadCount == 2)
        #expect(HALPressure.overloadWindow == 2)
        #expect(!(HALPressure.isPressed(
            usage: 0.9,
            callbacks: HALPressure.quietCallbacks - 1,
            tapOverloads: 8,
            lastEventAge: 0.1
        )))
        #expect(HALPressure.isPressed(
            usage: HALPressure.usageFloor,
            callbacks: HALPressure.quietCallbacks,
            tapOverloads: 0,
            lastEventAge: nil
        ))
        #expect(!(HALPressure.isPressed(
            usage: HALPressure.usageFloor - 0.01,
            callbacks: 80,
            tapOverloads: 2,
            lastEventAge: nil
        )), "overload age is required")
        #expect(!(HALPressure.isPressed(
            usage: 0.2,
            callbacks: 80,
            tapOverloads: 2,
            lastEventAge: HALPressure.overloadWindow
        )), "age < 2 s, not <=")
        #expect(HALPressure.isPressed(
            usage: 0.2,
            callbacks: 80,
            tapOverloads: 2,
            lastEventAge: HALPressure.overloadWindow - 0.001
        ))
    }

    @Test func captureTCCRemovedPromptPeelsCoveredByDecisionMatrix() {
        let rows: [(String, CaptureRecordPermission, Bool, Bool, CaptureTCCDecision, String)] = [
            (
                "testDeniedNeverPrompts",
                .denied, false, true, .denied,
                "#expect(decide(permission: .denied, requestInFlight: false, allowPrompt: true) == .denied)"
            ),
            (
                "testGrantedNeverPrompts",
                .granted, false, true, .proceed,
                "#expect(decide(permission: .granted, requestInFlight: false, allowPrompt: true) == .proceed)"
            ),
            (
                "testGrantedNeverPrompts",
                .granted, true, false, .proceed,
                "#expect(decide(permission: .granted, requestInFlight: true, allowPrompt: false) == .proceed)"
            ),
            (
                "testIdleMayPromptOnce",
                .undetermined, false, true, .prompt,
                "#expect(decide(permission: .undetermined, requestInFlight: false, allowPrompt: true) == .prompt)"
            ),
            (
                "testSkipAndReclockDoNotPrompt",
                .undetermined, false, false, .skipPrompt,
                "#expect(decide(permission: .undetermined, requestInFlight: false, allowPrompt: false) == .skipPrompt)"
            ),
            (
                "testUndeterminedWaitsForTheOneSheet",
                .undetermined, true, true, .waitInFlight,
                "#expect(decide(permission: .undetermined, requestInFlight: true, allowPrompt: true) == .waitInFlight)"
            ),
            (
                "testUndeterminedWaitsForTheOneSheet",
                .undetermined, true, false, .waitInFlight,
                "#expect(decide(permission: .undetermined, requestInFlight: true, allowPrompt: false) == .waitInFlight)"
            ),
        ]
        for (peel, permission, inFlight, allowPrompt, want, quote) in rows {
            #expect(CaptureTCC.decide(
                permission: permission,
                requestInFlight: inFlight,
                allowPrompt: allowPrompt
            ) == want, "\(peel): \(quote)")
        }
    }

    @Test func captureTCCDecisionIsEveryPermissionTimesPrompt() {
        #expect(CaptureRecordPermission.allCases == [.granted, .denied, .undetermined])
        #expect(CaptureTCCDecision.allCases == [.proceed, .denied, .waitInFlight, .prompt, .skipPrompt])
        for permission in CaptureRecordPermission.allCases {
            for inFlight in [false, true] {
                for allowPrompt in [false, true] {
                    let want: CaptureTCCDecision = switch permission {
                    case .granted: .proceed
                    case .denied: .denied
                    case .undetermined:
                        inFlight ? .waitInFlight : (allowPrompt ? .prompt : .skipPrompt)
                    }
                    #expect(CaptureTCC.decide(
                        permission: permission,
                        requestInFlight: inFlight,
                        allowPrompt: allowPrompt
                    ) == want, "\(permission) inFlight=\(inFlight) prompt=\(allowPrompt)")
                }
            }
        }
    }

    @Test func localDACClockDiagEveryWriteBranch() {
        #expect(MixDumpHALWrite.allCases == [.usbInteger, .nominalAndKeepLayout, .nominalOnly])
        #expect(MixDumpHALWrite.usbInteger.logName == "usbInteger")
        #expect(MixDumpHALWrite.nominalAndKeepLayout.logName == "keepLayout")
        #expect(MixDumpHALWrite.nominalOnly.logName == "nominalOnly")
        #expect(LocalDACClockDiag.writeLine(
            rate: 96_000,
            wrote: true,
            already: false,
            isMusicMixDump: true
        ) == "localDAC-clock skip mix-dump 96000 Hz")
        #expect(LocalDACClockDiag.writeLine(
            rate: StreamFormat.cdRate,
            wrote: false,
            already: true,
            isMusicMixDump: false
        ) == "localDAC-clock already 44100 Hz")
        #expect(LocalDACClockDiag.writeLine(
            rate: StreamFormat.dvdRate,
            wrote: false,
            already: false,
            isMusicMixDump: false
        ) == "localDAC-clock skip 48000 Hz")
        #expect(LocalDACClockDiag.writeLine(
            rate: 192_000,
            wrote: true,
            already: true,
            isMusicMixDump: true
        ) == "localDAC-clock skip mix-dump 192000 Hz", "mix dump wins over already")
    }

    @Test func tapGridSkipResumeAndUILineEveryCadence() {
        #expect(TapGridSkip.uiLine(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, lost: true) == "Source grid skip · cadence lost (was 44100 Hz)")
        #expect(TapGridSkip.uiLine(measuredHz: 0, packHz: StreamFormat.cdRate, lost: false) == "Source grid skip · waiting for cadence (pack 44100 Hz)")
        #expect(TapGridSkip.resumeLine(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate) == "grid-vote resume tap=44100 pack=44100")
        #expect(TapGridSkip.resumeUILine(measuredHz: 96_000, packHz: 96_000) == "Source grid vote · 96000 Hz callbacks match 96000 Hz pack")
        #expect(MusicProcessTap.createLine(status: 0, tapID: 12) == "create-tap status=0 tapID=12")
        #expect(MusicProcessTap.createLine(status: -1, tapID: 0) == "create-tap status=-1 tapID=0")
    }
}
