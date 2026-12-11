import CoreAudio
import os
@testable import Quantap
import Testing

extension CaptureTCCTests {
    @Test func allowOnceEveryMomentIsPartitioned() {
        let mintCapable: Set<AllowOnce.Moment> = [
            .idleInstall, .dacFirstPin, .tapIORecover,
            .musicLaunch, .musicAppQuit, .processTeardown,
            // May mint Music Automation once; kept out of afterAllowLive.
            .postLockRestart,
            .musicVolumeForce,
        ]
        #expect(AllowOnce.Grant.allCases.count == 3)
        #expect(Set(AllowOnce.afterAllowLive).isDisjoint(with: mintCapable))
        for moment in AllowOnce.Moment.allCases {
            #expect(AllowOnce.afterAllowLive.contains(moment) || mintCapable.contains(moment), "\(moment.rawValue) missing from afterAllowLive and mintCapable")
            #expect(!(AllowOnce.afterAllowLive.contains(moment) && mintCapable.contains(moment)), "\(moment.rawValue) must not be both afterAllowLive and mintCapable")
        }
        #expect(AllowOnce.permits(.localDACAudioComponentInstanceNew, during: .dacFirstPin, snapshot: .beforeMint))
        #expect(AllowOnce.permits(
            .localDACAudioComponentInstanceNew,
            during: .dacFirstPin,
            snapshot: .afterAllow
        ), "first DAC pin is Microphone, not System Audio")
        #expect(!(AllowOnce.permits(.localDACAudioComponentInstanceNew, during: .idleInstall, snapshot: .beforeMint)))
        #expect(AllowOnce.permits(.audioDeviceStart, during: .tapIORecover, snapshot: .beforeMint))
        #expect(!(AllowOnce.permits(
            .audioDeviceStart,
            during: .tapIORecover,
            snapshot: .afterAllow
        )), "recover must not second-Start")
        #expect(AllowOnce.grant(mintedBy: .localDACAudioComponentInstanceNew) == .microphone)
        #expect(AllowOnce.grant(mintedBy: .createProcessTap) == .systemAudio)
        #expect(AllowOnce.grant(mintedBy: .tellApplicationMusic) == .musicAutomation)
        #expect(AllowOnce.grant(mintedBy: .mixNominalSampleRate) == nil)
        for op in AllowOnce.Op.allCases {
            if let grant = AllowOnce.grant(mintedBy: op) {
                #expect(AllowOnce.Grant.allCases.contains(grant), "\(op)")
            }
        }
    }

    @Test func allowOncePermitsRequiresAndGrantAreCartesian() {
        #expect(AllowOnce.Grant.allCases == [.microphone, .systemAudio, .musicAutomation])
        #expect(AllowOnce.Op.allCases == [
            .createProcessTap, .destroyProcessTap, .audioDeviceStart, .tapBufferFrameSize,
            .tapPropertyFormatSet, .mixNominalSampleRate, .mixPhysicalKeepLayout,
            .mixPhysicalInteger, .moveSystemDefault, .bindTapToLoopbackStream,
            .requestRecordPermission, .localDACInputEnableIO,
            .localDACAudioComponentInstanceNew, .tellApplicationMusic,
        ])
        let grant: [AllowOnce.Op: AllowOnce.Grant?] = [
            .requestRecordPermission: .microphone,
            .localDACInputEnableIO: .microphone,
            .localDACAudioComponentInstanceNew: .microphone,
            .createProcessTap: .systemAudio,
            .destroyProcessTap: .systemAudio,
            .audioDeviceStart: .systemAudio,
            .tapBufferFrameSize: .systemAudio,
            .tapPropertyFormatSet: .systemAudio,
            .mixPhysicalKeepLayout: .systemAudio,
            .mixPhysicalInteger: .systemAudio,
            .moveSystemDefault: .systemAudio,
            .bindTapToLoopbackStream: .systemAudio,
            .tellApplicationMusic: .musicAutomation,
            .mixNominalSampleRate: nil,
        ]
        #expect(Set(grant.keys) == Set(AllowOnce.Op.allCases))
        for op in AllowOnce.Op.allCases {
            #expect(AllowOnce.grant(mintedBy: op) == grant[op] ?? nil, "\(op)")
        }

        for moment in AllowOnce.Moment.allCases {
            for op in AllowOnce.Op.allCases {
                let need = (moment == .mixRateSwitch
                    || moment == .mixClockWrite
                    || moment == .gridHunt)
                    && op == .mixNominalSampleRate
                #expect(AllowOnce.requires(op, during: moment) == need, "requires \(moment) \(op)")
            }
        }

        for (label, snapshot) in Self.allowOnceSnapshots {
            for moment in AllowOnce.Moment.allCases {
                for op in AllowOnce.Op.allCases {
                    #expect(AllowOnce.permits(op, during: moment, snapshot: snapshot) == Self.expectedPermit(op, during: moment, snapshot: snapshot), "\(label) \(moment) \(op)")
                    #expect((quantap_allow_once_permits(
                        policyCode(op),
                        policyCode(moment),
                        quantapSnap(snapshot)
                    ) != 0) == Self.expectedPermit(op, during: moment, snapshot: snapshot), "C table \(label) \(moment) \(op)")
                }
            }
        }
        #expect(AllowOnce.permits(.requestRecordPermission, during: .idleInstall, snapshot: .beforeMint))
        #expect(!(AllowOnce.permits(.requestRecordPermission, during: .idleInstall, snapshot: .afterAllow)))
        var busy = TapLifecycleSnapshot.beforeMint
        busy.tapHALBusy = true
        #expect(!(AllowOnce.permits(.requestRecordPermission, during: .idleInstall, snapshot: busy)))
        #expect(!(AllowOnce.permits(.createProcessTap, during: .idleInstall, snapshot: busy)))
        var mintedEmpty = TapLifecycleSnapshot.beforeMint
        mintedEmpty.tccMinted = true
        #expect(!(AllowOnce.permits(.createProcessTap, during: .idleInstall, snapshot: mintedEmpty)))
        #expect(AllowOnce.permits(
            .audioDeviceStart,
            during: .idleInstall,
            snapshot: .flags(tapMinted: true, ioStartArmed: false)
        ))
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
        #expect(AllowOnce.permits(.destroyProcessTap, during: .musicAppQuit, snapshot: quitDestroyable))
        #expect(TapLifecycle.action(for: .musicQuit, snapshot: quitDestroyable) == .destroy)
        #expect(!(AllowOnce.permits(.destroyProcessTap, during: .processTeardown, snapshot: .beforeMint)))
    }
}

extension CaptureTCCTests {
    @Test func musicPostLockScriptAutomationAccessEveryBranch() async {
        #expect(MusicAutomationAccess.allCases.map(\.name) == ["granted", "denied", "needsPrompt", "queryFailed"])
        #expect(MusicAutomationProbe.musicBundleID == "com.apple.Music")

        for access in MusicAutomationAccess.allCases where access != .granted {
            let probe = MusicAutomationProbe.probe(automation: access)
            #expect(!(probe.available), "\(access) must not mark scripting available")
            #expect(probe.unavailableReason == access.name)
            #expect(probe.positionSeconds == nil)
            #expect(!(probe.isPlaying))
        }

        let deniedFactory = MusicAutomationProbe.unavailable(MusicAutomationAccess.denied.name)
        #expect(!(deniedFactory.available))
        #expect(deniedFactory.unavailableReason == "denied")

        // AEDeterminePermissionToAutomateTarget must run off-main (consent prompt can block).
        let accessExp = testingExpectation(description: "musicAutomationAccess off-main")
        let accessBox = OSAllocatedUnfairLock(initialState: MusicAutomationAccess.queryFailed)
        Thread {
            let got = MusicAutomationProbe.musicAutomationAccess(askUserIfNeeded: false)
            accessBox.withLock { $0 = got }
            accessExp.fulfill()
        }.start()
        await testingWait(for: [accessExp], timeout: 5)
        let access = accessBox.withLock { $0 }
        #expect(MusicAutomationAccess.allCases.contains(access), "silent Automation query must return a CaseIterable case")
        let probeExp = testingExpectation(description: "musicPostLockProbe off-main")
        let probeBox = OSAllocatedUnfairLock(initialState: MusicAutomationProbe.unavailable("queryFailed"))
        Thread {
            let got = MusicAutomationProbe.probe(automation: access)
            probeBox.withLock { $0 = got }
            probeExp.fulfill()
        }.start()
        await testingWait(for: [probeExp], timeout: 5)
        let probe = probeBox.withLock { $0 }
        if access == .granted {
            #expect(probe.available)
            #expect(probe.unavailableReason.isEmpty)
        } else {
            #expect(!(probe.available))
            #expect(probe.unavailableReason == access.name)
        }
    }
}

extension CaptureTCCTests {
    @Test func allowOnceContractP1() {
        #expect(policyCode(AllowOnce.Op.createProcessTap) == Int32(quantapAllowOpCreateProcessTap))
        #expect(policyCode(AllowOnce.Op.tellApplicationMusic) == Int32(quantapAllowOpTellApplicationMusic))
        #expect(policyCode(AllowOnce.Moment.idleInstall) == Int32(quantapAllowMomentIdleInstall))
        #expect(policyCode(AllowOnce.Moment.windowFocus) == Int32(quantapAllowMomentWindowFocus))
        #expect(AllowOnce.Grant(cCode: -1) == .microphone)
        #expect(AllowOnce.Grant(cCode: Int32.max) == .microphone)
        #expect(AllowOnce.Moment(cCode: Int32(AllowOnce.Moment.allCases.count)) == .idleInstall)
        #expect(AllowOnce.Op(cCode: Int32.min) == .createProcessTap)
        for grant in AllowOnce.Grant.allCases {
            #expect(grant == AllowOnce.Grant(cCode: policyCode(grant)))
        }
        for moment in AllowOnce.Moment.allCases {
            #expect(moment == AllowOnce.Moment(cCode: policyCode(moment)))
        }
        for op in AllowOnce.Op.allCases {
            #expect(op == AllowOnce.Op(cCode: policyCode(op)))
        }
        #expect(AllowOnce.Op.allCases.count == 14)
        #expect(AllowOnce.Moment.allCases.count == 20)
        #expect(policyCode(AllowOnce.Moment.gridHunt) == Int32(quantapAllowMomentGridHunt))
        #expect(policyCode(AllowOnce.Moment.postLockRestart) == Int32(quantapAllowMomentPostLockRestart))
        #expect(policyCode(AllowOnce.Moment.musicVolumeForce) == Int32(quantapAllowMomentMusicVolumeForce))
        #expect(AllowOnce.requires(.mixNominalSampleRate, during: .gridHunt))
        #expect(!(AllowOnce.requires(.tellApplicationMusic, during: .postLockRestart)))
        #expect(!(AllowOnce.requires(.tellApplicationMusic, during: .musicVolumeForce)))
        #expect(AllowOnce.permits(
            .tellApplicationMusic,
            during: .postLockRestart,
            snapshot: TapLifecycleSnapshot.afterAllow
        ), "post-lock restart may tell Music")
        #expect(AllowOnce.permits(
            .tellApplicationMusic,
            during: .musicVolumeForce,
            snapshot: TapLifecycleSnapshot.afterAllow
        ), "Start volume force may tell Music")
        #expect(!(AllowOnce.permits(
            .mixNominalSampleRate,
            during: .postLockRestart,
            snapshot: TapLifecycleSnapshot.afterAllow
        )), "post-lock restart must not Set mix Nominal")
        #expect(!(AllowOnce.permits(
            .mixNominalSampleRate,
            during: .musicVolumeForce,
            snapshot: TapLifecycleSnapshot.afterAllow
        )), "volume force must not Set mix Nominal")
        #expect(!(AllowOnce.afterAllowLive.contains(.postLockRestart)), "post-lock may mint Music Automation once; keep it out of afterAllowLive mint ban")
        #expect(!(AllowOnce.afterAllowLive.contains(.musicVolumeForce)), "Start volume force may mint Music Automation once; keep it out of afterAllowLive mint ban")
        let live = TapLifecycleSnapshot.afterAllow
        let minting = AllowOnce.Op.allCases.filter { AllowOnce.grant(mintedBy: $0) != nil }

        for moment in AllowOnce.afterAllowLive {
            for op in AllowOnce.Op.allCases {
                if AllowOnce.requires(op, during: moment) {
                    #expect(AllowOnce.permits(op, during: moment, snapshot: live), "required \(op) during \(moment)")
                    #expect(AllowOnce.grant(mintedBy: op) == nil, "required \(op) must not mint TCC")
                }
            }
            for op in minting {
                #expect(!(AllowOnce.permits(op, during: moment, snapshot: live)), "\(moment) must not \(op) after Allow")
            }
            let needMix = moment == .mixRateSwitch
                || moment == .mixClockWrite
                || moment == .gridHunt
            #expect(AllowOnce.permits(.mixNominalSampleRate, during: moment, snapshot: live) == needMix, "\(moment) mix NominalSampleRate")
        }

        // tellApplicationMusic is permitted only at postLockRestart + musicVolumeForce
        // (neither is in afterAllowLive). PipeMode Ready Play-0 reuses postLockRestart.
        let tellMoments: Set<AllowOnce.Moment> = [.postLockRestart, .musicVolumeForce]
        for moment in AllowOnce.Moment.allCases where !tellMoments.contains(moment) {
            #expect(!(AllowOnce.permits(.tellApplicationMusic, during: moment, snapshot: live)), "\(moment) must not tell Music")
        }

        #expect(AllowOnce.requires(.mixNominalSampleRate, during: .mixRateSwitch))
        #expect(!(AllowOnce.requires(.mixNominalSampleRate, during: .nativeDepth)))
        #expect(!(AllowOnce.permits(.mixNominalSampleRate, during: .nativeDepth, snapshot: live)), "16↔24 same rate is not mix HAL")
        #expect(AllowOnce.permits(.bindTapToLoopbackStream, during: .idleInstall, snapshot: .beforeMint), "first Create binds Music process tap to dump stream 0 (236 mixdown=0)")
        #expect(!(AllowOnce.permits(.bindTapToLoopbackStream, during: .idleInstall, snapshot: live)))
        // tccd mints at the first AudioDeviceStart, not Create — there is no
        // format to mint on, so no pre-Create physical pin at any moment.
        for moment in AllowOnce.Moment.allCases {
            for (label, snapshot) in Self.allowOnceSnapshots {
                #expect(!(AllowOnce.permits(.mixPhysicalInteger, during: moment, snapshot: snapshot)), "\(label) \(moment): integer physical on the mix dump is never the mint")
            }
        }
        #expect(!(AllowOnce.permits(.mixNominalSampleRate, during: .idleInstall, snapshot: .beforeMint)), "every mix Set is requestMixClock (.mixClockWrite)")
        #expect(!(AllowOnce.permits(.mixNominalSampleRate, during: .idleInstall, snapshot: live)))
        #expect(AllowOnce.permits(
            .mixNominalSampleRate,
            during: .mixClockWrite,
            snapshot: .flags(tapMinted: true, ioStartArmed: true)
        ), "mix NominalSampleRate after the mint is requestMixClock")
        #expect(AllowOnce.permits(
            .audioDeviceStart,
            during: .idleInstall,
            snapshot: TapLifecycleSnapshot(
                tapInstalled: true,
                ioRunning: false,
                tapHALBusy: false,
                micGranted: true,
                musicPIDLive: true,
                ioStartArmed: false,
                tccMinted: false
            )
        ), "Created, not yet minted — the first Start is the mint")
        #expect(musicProcessTapBind(hasLoopbackUID: true) == .deviceStream)
        #expect(musicProcessTapBind(hasLoopbackUID: false) == .none)
        #expect(MusicProcessTap.createLine(status: 0, tapID: 0) == "create-tap noErr tapID=0 (invalid description)")
        #expect(!(AllowOnce.permits(.localDACAudioComponentInstanceNew, during: .volumeModeSwitch, snapshot: live)))
        #expect(!(AllowOnce.permits(.localDACAudioComponentInstanceNew, during: .dspPipeChange, snapshot: live)))
        #expect(!(AllowOnce.permits(.localDACInputEnableIO, during: .dspPipeChange, snapshot: live)))
        #expect(!(AllowOnce.permits(.createProcessTap, during: .bitExactDiagnostic, snapshot: live)))
        #expect(!(AllowOnce.permits(.destroyProcessTap, during: .bitExactDiagnostic, snapshot: live)))
        #expect(!(AllowOnce.permits(.audioDeviceStart, during: .bitExactDiagnostic, snapshot: live)))
        #expect(!(AllowOnce.permits(.mixNominalSampleRate, during: .bitExactDiagnostic, snapshot: live)))
        #expect(!(AllowOnce.permits(.bindTapToLoopbackStream, during: .bitExactDiagnostic, snapshot: live)))
        #expect(!(AllowOnce.permits(.tellApplicationMusic, during: .windowFocus, snapshot: live)))
        #expect(!(AllowOnce.permits(.tellApplicationMusic, during: .idleInstall, snapshot: .beforeMint)), "any tell Music is Automation + Media Library")
        #expect(!(AllowOnce.permits(.destroyProcessTap, during: .musicHelperRelaunch, snapshot: live)))
        var helperGone = live
        helperGone.musicPIDLive = false
        #expect(!(AllowOnce.permits(.destroyProcessTap, during: .musicAppQuit, snapshot: helperGone)), "armed tap survives helper relaunch")
        #expect(AllowOnce.permits(.createProcessTap, during: .idleInstall, snapshot: .beforeMint))
        #expect(AllowOnce.permits(.mixPhysicalKeepLayout, during: .mixClockWrite, snapshot: .beforeMint))
        #expect(!(AllowOnce.permits(.mixPhysicalKeepLayout, during: .mixClockWrite, snapshot: live)))
        #expect(AllowOnce.grant(mintedBy: .tapBufferFrameSize) == .systemAudio)
        #expect(AllowOnce.permits(
            .tapBufferFrameSize,
            during: .idleInstall,
            snapshot: .flags(tapMinted: true, ioStartArmed: false)
        ), "pin TAP IO buffer before the first AudioDeviceStart")
        #expect(!(AllowOnce.permits(.tapBufferFrameSize, during: .idleInstall, snapshot: live)), "BufferFrameSize after Allow is an implicit second Start")
        #expect(!(AllowOnce.permits(.tapBufferFrameSize, during: .mixClockWrite, snapshot: live)))
        #expect(!(AllowOnce.permits(.tapBufferFrameSize, during: .mixRateSwitch, snapshot: live)))
        #expect(TapIOBuffer.maySet(ioStartArmed: false))
        #expect(!(TapIOBuffer.maySet(ioStartArmed: true)))
        #expect(TapIOBuffer.pinRate == 192_000)
        #expect(TapIOBuffer.pinFrames == 2_048)
        #expect(TapIOBuffer.readQuantum(liveHz: StreamFormat.cdRate) == 512)
        #expect(TapIOBuffer.readQuantum(liveHz: 192_000) == 2_048)
        #expect(TapIOBuffer.mayConsume(queuedFrames: 512, liveHz: StreamFormat.cdRate))
        #expect(!(TapIOBuffer.mayConsume(queuedFrames: 511, liveHz: StreamFormat.cdRate)), "44.1 must not wait for the 192 kHz pin quantum")
        #expect(!(TapIOBuffer.mayConsume(queuedFrames: 512, liveHz: 192_000)))
        #expect(TapIOBuffer.mayConsume(queuedFrames: 2_048, liveHz: 192_000))
        #expect(!(TapIOBuffer.mayConsume(queuedFrames: 0, liveHz: StreamFormat.cdRate)))
        #expect(!(TapIOBuffer.mayConsume(queuedFrames: -1, liveHz: StreamFormat.cdRate)))
        #expect(TapIOBuffer.readQuantum(liveHz: StreamFormat.cdRate) < TapIOBuffer.pinFrames, "44.1 fanout/preroll must drain before the 192 kHz pin fills")
        #expect(MixDumpHAL.write(isMixDumpDevice: true, tapMinted: true, ioStartArmed: true) == .nominalOnly)
        #expect(quantap_tap_io_start_gate_may_arm(0) != 0, "Music play-log retired — first Start may arm without a native log")
        #expect(!(quantap_tap_io_start_gate_may_arm(1) != 0))
        #expect(!(MixHuntReady.localDACMayUnmute(tapCadenceMatches: true, cadenceLost: true, measuredHz: StreamFormat.cdRate)))
        #expect(!(MixHuntReady.localDACMayUnmute(
            tapCadenceMatches: true,
            cadenceLost: false,
            measuredHz: 0
        )), "Start hog unmeasured cadence is not TAP IO")
        #expect(quantap_listen_start_action(1, 1, StreamFormat.cdRate, 1, 1) == Int32(quantapListenHoldMuted))
        #expect(quantap_listen_start_action(
            0,
            0,
            StreamFormat.dvdRate,
            1,
            1
        ) == Int32(quantapListenHoldMuted), "Start hog 48 vs file 44.1 must hold, not USB restamp")
        #expect(!(quantap_bit_exact_diagnostic_may_follow_music_clock(1) != 0))
        #expect(quantap_bit_exact_diagnostic_may_follow_music_clock(0) != 0)
        for op in AllowOnce.Op.allCases {
            #expect(!(AllowOnce.permits(op, during: .bitExactDiagnostic, snapshot: live)), "bitExactDiagnostic after Allow must not \(op)")
        }
        #expect(!(AllowOnce.requires(.mixNominalSampleRate, during: .bitExactDiagnostic)))
        #expect(!(AllowOnce.requires(.tellApplicationMusic, during: .bitExactDiagnostic)))
    }

    @Test func tapTeardownAdmit() async {
        #expect(!(CaptureHALWorker.isCurrent))
        #expect(!(TapTeardownAdmit.admits(caller: TapTeardownAdmit.worker)))
        #expect(TapTeardownAdmit.admits(caller: TapTeardownAdmit.terminate))
        #expect(!(TapTeardownAdmit.admits(caller: -1)))
        #expect(!(TapTeardownAdmit.admits(caller: 2)))
        let onWorker = await withCheckedContinuation { continuation in
            CaptureHALWorker.async {
                continuation.resume(returning: (
                    TapTeardownAdmit.admits(caller: TapTeardownAdmit.worker),
                    TapTeardownAdmit.admits(caller: TapTeardownAdmit.terminate),
                    TapTeardownAdmit.admits(caller: -1)
                ))
            }
        }
        #expect(onWorker.0 == true)
        #expect(onWorker.1 == true)
        #expect(onWorker.2 == false)
    }

    @Test func allowOnceContractP2() {
        // The rest of the AllowOnce contract is in testAllowOnceContractP1, keeping this file under 400 lines.
    }
}
