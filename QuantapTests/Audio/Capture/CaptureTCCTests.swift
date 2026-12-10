import CoreAudio
import os
@testable import Quantap
import XCTest

final class CaptureTCCTests: XCTestCase {
    func testAllowOnceContract() {
        testAllowOnceContractP1()
        testAllowOnceContractP2()
    }

    func testTapIORunningWaitDoesNotGetDeviceIsRunning() {
        XCTAssertFalse(TapIORunningWait.isLive(armed: false, tapPresent: false))
        XCTAssertFalse(TapIORunningWait.isLive(armed: false, tapPresent: true))
        XCTAssertFalse(TapIORunningWait.isLive(armed: true, tapPresent: false))
        XCTAssertTrue(TapIORunningWait.isLive(armed: true, tapPresent: true))
    }

    func testBecomeActiveNeverQueriesMusic() {
        let idle = MusicAutomationSnapshot(musicAlreadyLive: false)
        XCTAssertEqual(MusicAutomation.action(for: .becomeActive, snapshot: idle), .skip)
        XCTAssertEqual(MusicAutomation.action(for: .mixRateSwitch, snapshot: idle), .skip)
    }

    func testHelperRelaunchDuring441SwitchDoesNotQueryMusic() {
        let live = MusicAutomationSnapshot(musicAlreadyLive: true)
        XCTAssertEqual(MusicAutomation.action(for: .musicLaunch, snapshot: live), .skip)
        XCTAssertEqual(MusicAutomation.action(for: .mixRateSwitch, snapshot: live), .skip)
        XCTAssertEqual(MusicAutomation.action(for: .becomeActive, snapshot: live), .skip)
        XCTAssertEqual(MusicAutomation.action(for: .musicQuit, snapshot: live), .skip)
    }

    func testMusicSettingsQueryOnlyAtLaunch() {
        let idle = MusicAutomationSnapshot(musicAlreadyLive: false)
        XCTAssertEqual(MusicAutomation.action(for: .sessionStart, snapshot: idle), .skip)
        XCTAssertEqual(MusicAutomation.action(for: .musicLaunch, snapshot: idle), .skip)

        let settled = MusicAutomationSnapshot(musicAlreadyLive: true)
        XCTAssertEqual(MusicAutomation.action(for: .sessionStart, snapshot: settled), .skip)
        XCTAssertEqual(MusicAutomation.action(for: .mixRateSwitch, snapshot: settled), .skip)
        XCTAssertEqual(MusicAutomation.action(for: .becomeActive, snapshot: settled), .skip)
        XCTAssertEqual(MusicAutomation.action(for: .musicLaunch, snapshot: settled), .skip)
        XCTAssertEqual(MusicAutomation.action(for: .musicQuit, snapshot: settled), .skip)
        let musicGone = MusicAutomationSnapshot(musicAlreadyLive: false)
        XCTAssertEqual(MusicAutomation.action(for: .musicQuit, snapshot: musicGone), .dropTap)
    }

    func testNativeCommitEveryKindActionAndSubFloor() {
        XCTAssertEqual(NativeCommitKind.allCases.count, 3)
        XCTAssertEqual(NativeCommitAction.allCases.count, 3)
        XCTAssertEqual(NativeCommitAction.allCases, [.none, .rebuildHandoff, .reclockMix])
        XCTAssertEqual(MixSwitchPlaybackAction.allCases.count, 4)
        let names: [MixSwitchPlaybackAction: String] = [
            .keepPlaying: "keep",
            .restoreLevel: "level",
            .restampOutput: "restamp",
            .holdMuted: "hold",
        ]
        for action in MixSwitchPlaybackAction.allCases {
            XCTAssertEqual(action.logName, names[action], "\(action)")
        }

        let cd = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        XCTAssertEqual(NativeCommit.kind(previous: cd, next: cd), .unchanged)
        var subNext = cd
        subNext.sampleRate = 7_999
        XCTAssertEqual(NativeCommit.kind(previous: cd, next: subNext), .unchanged, "next below 44.1 kHz is not a Music commit")
        subNext.sampleRate = 8_000
        XCTAssertEqual(NativeCommit.kind(previous: cd, next: subNext), .unchanged)
        subNext.sampleRate = 32_000
        XCTAssertEqual(NativeCommit.kind(previous: cd, next: subNext), .unchanged)
        var subPrev = cd
        subPrev.sampleRate = 0
        XCTAssertEqual(
            NativeCommit.kind(previous: subPrev, next: cd),
            .rateChanged,
            "first valid log after a sub-floor previous is a rate change"
        )
        subPrev.sampleRate = .nan
        XCTAssertEqual(NativeCommit.kind(previous: subPrev, next: cd), .rateChanged)

        for kind in NativeCommitKind.allCases {
            for packed in [false, true] {
                for tapInstalled in [false, true] {
                    let got = NativeCommit.action(kind: kind, packedMatches: packed, tapInstalled: tapInstalled)
                    let want: NativeCommitAction = switch kind {
                    case .unchanged: packed ? .none : .rebuildHandoff
                    case .depthOnly: packed ? .none : .rebuildHandoff
                    case .rateChanged: .reclockMix
                    }
                    XCTAssertEqual(got, want, "kind=\(kind) packed=\(packed) tap=\(tapInstalled)")
                }
            }
        }

        XCTAssertTrue(NativeCommit.shouldReclockMix(kind: .rateChanged, nativeRate: 0, mixRate: 0))
        XCTAssertTrue(NativeCommit.shouldReclockMix(kind: .rateChanged, nativeRate: .nan, mixRate: StreamFormat.cdRate))
        XCTAssertFalse(NativeCommit.shouldReclockMix(kind: .unchanged, nativeRate: 7_999, mixRate: StreamFormat.cdRate))
        XCTAssertFalse(NativeCommit.shouldReclockMix(kind: .depthOnly, nativeRate: StreamFormat.cdRate, mixRate: 7_999))
        XCTAssertFalse(NativeCommit.shouldReclockMix(kind: .unchanged, nativeRate: .nan, mixRate: StreamFormat.cdRate))
        XCTAssertTrue(NativeCommit.shouldReclockMix(kind: .unchanged, nativeRate: StreamFormat.cdRate, mixRate: 44_101))
        XCTAssertFalse(NativeCommit.shouldReclockMix(kind: .unchanged, nativeRate: StreamFormat.cdRate, mixRate: 44_100.4))
    }
}

extension CaptureTCCTests {
    func testMixSwitchPlaybackCartesianIncludingSubFloor() {
        XCTAssertEqual(MixSwitchPlaybackAction.allCases, [.keepPlaying, .restoreLevel, .restampOutput, .holdMuted])
        let rates: [Double] = [0, 7_999, 8_000, StreamFormat.cdRate, .nan, .infinity]
        for outputLive in [false, true] {
            for pipeMatches in [false, true] {
                for clockMatches in [false, true] {
                    for tapCadenceMatches in [false, true] {
                        for dacRendering in [false, true] {
                            for digitallySilent in [false, true] {
                                for cadenceLost in [false, true] {
                                    for packMatches in [false, true] {
                                        for hz in rates {
                                            let unmute = MixHuntReady.localDACMayUnmute(
                                                tapCadenceMatches: tapCadenceMatches,
                                                cadenceLost: cadenceLost,
                                                measuredHz: hz
                                            )
                                            let want: MixSwitchPlaybackAction = if !unmute || !packMatches {
                                                .holdMuted
                                            } else if !outputLive || !pipeMatches || !clockMatches {
                                                .restampOutput
                                            } else if dacRendering, !digitallySilent {
                                                .keepPlaying
                                            } else if dacRendering {
                                                .restoreLevel
                                            } else {
                                                .restampOutput
                                            }
                                            XCTAssertEqual(
                                                MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(
                                                    tapCadenceMatches: tapCadenceMatches,
                                                    cadenceLost: cadenceLost,
                                                    measuredHz: hz
                                                ), packMatch: packMatches, outputLive: outputLive, pipeMatch: pipeMatches, clockMatch: clockMatches, dacRendering: dacRendering, silent: digitallySilent),
                                                want,
                                                "live=\(outputLive) pipe=\(pipeMatches) clock=\(clockMatches) tap=\(tapCadenceMatches) dac=\(dacRendering) silent=\(digitallySilent) lost=\(cadenceLost) pack=\(packMatches) hz=\(hz)"
                                            )
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    static var allowOnceSnapshots: [(String, TapLifecycleSnapshot)] {
        var busy = TapLifecycleSnapshot.beforeMint
        busy.tapHALBusy = true
        var mintedEmpty = TapLifecycleSnapshot.beforeMint
        mintedEmpty.tccMinted = true
        var helperArmed = TapLifecycleSnapshot.afterAllow
        helperArmed.musicPIDLive = false
        let quitDestroyable = TapLifecycleSnapshot(
            tapInstalled: true,
            ioRunning: false,
            tapHALBusy: false,
            micGranted: true,
            musicPIDLive: false,
            ioStartArmed: false,
            tccMinted: true,
            reclocking: false
        )
        var reclockUnarmed = quitDestroyable
        reclockUnarmed.reclocking = true
        // Create ran, first Start (the mint) has not.
        let createdUnminted = TapLifecycleSnapshot(
            tapInstalled: true,
            ioRunning: false,
            tapHALBusy: false,
            micGranted: true,
            musicPIDLive: true,
            ioStartArmed: false,
            tccMinted: false
        )
        return [
            ("beforeMint", .beforeMint),
            ("afterAllow", .afterAllow),
            ("busy", busy),
            ("mintedEmpty", mintedEmpty),
            ("installedUnarmed", .flags(tapMinted: true, ioStartArmed: false)),
            ("createdUnminted", createdUnminted),
            ("quitDestroyable", quitDestroyable),
            ("helperArmed", helperArmed),
            ("reclockUnarmed", reclockUnarmed),
        ]
    }

    static func expectedPermit(
        _ op: AllowOnce.Op,
        during moment: AllowOnce.Moment,
        snapshot: TapLifecycleSnapshot
    ) -> Bool {
        if AllowOnce.requires(op, during: moment) { return true }
        let minted = snapshot.tccMinted || snapshot.ioStartArmed
        let preCreate = moment == .idleInstall
            && !snapshot.tapInstalled
            && !snapshot.tccMinted
            && !snapshot.ioStartArmed
            && !snapshot.tapHALBusy
        switch op {
        case .tapPropertyFormatSet, .localDACInputEnableIO, .mixPhysicalInteger:
            return false
        case .bindTapToLoopbackStream:
            return preCreate
        case .mixNominalSampleRate:
            return moment == .mixClockWrite
                || moment == .mixRateSwitch
                || moment == .gridHunt
        case .mixPhysicalKeepLayout, .moveSystemDefault:
            return !minted
        case .audioDeviceStart:
            if snapshot.ioStartArmed { return false }
            return moment == .idleInstall || moment == .tapIORecover
        case .tapBufferFrameSize:
            return !snapshot.ioStartArmed && moment == .idleInstall
        case .createProcessTap:
            return moment == .idleInstall
                && !snapshot.tapInstalled
                && !snapshot.tccMinted
                && !snapshot.tapHALBusy
        case .destroyProcessTap:
            switch moment {
            case .processTeardown:
                return snapshot.tapInstalled
            case .musicAppQuit:
                return TapLifecycle.action(for: .musicQuit, snapshot: snapshot) == .destroy
            default:
                return false
            }
        case .requestRecordPermission:
            return moment == .idleInstall && !minted && !snapshot.tapHALBusy
        case .localDACAudioComponentInstanceNew:
            return moment == .dacFirstPin
        case .tellApplicationMusic:
            return moment == .postLockRestart || moment == .musicVolumeForce
        }
    }
}
