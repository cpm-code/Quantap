import CoreAudio
import os
@testable import Quantap
import Testing

extension CaptureTCCTests {
    @Test func tapCardHuntLabelDoesNotPaintTapReclocking() {
        // Label cartesian lives in CaptureChromeTests.testHuntLabel….
        // CaptureTCC owns beginPhase / digital-gain mute while phase is pipeRebuild.
        #expect(ReclockPhase.beginPipeRebuild(current: .ready) == .pipeRebuild)
        #expect(ReclockPhase.beginPipeRebuild(current: .matching) == .pipeRebuild)
        #expect(ReclockPhase.beginPipeRebuild(current: .reclocking) == .reclocking)
        #expect(ReclockPhase.pipeRebuild.mutesDigitalGain)
        #expect(ReclockPhase.reclocking.mutesDigitalGain)
        #expect(!(ReclockPhase.ready.mutesDigitalGain))
        for phase in ReclockPhase.allCases {
            #expect(ReclockPhase.beginPipeRebuild(current: phase) == (phase == .reclocking ? .reclocking : .pipeRebuild), "\(phase)")
            #expect(phase.mutesDigitalGain == (phase == .reclocking || phase == .pipeRebuild), "\(phase)")
        }
    }

    @Test func rateChangeStillReclocksMix() {
        let cd = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let hiRes = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        #expect(NativeCommit.kind(previous: cd, next: hiRes) == .rateChanged)
        #expect(NativeCommit.action(kind: .rateChanged, packedMatches: false, tapInstalled: true) == .reclockMix)
        #expect(NativeCommit.shouldReclockMix(kind: .unchanged, nativeRate: StreamFormat.cdRate, mixRate: StreamFormat.dvdRate), "Start hog at 48 while last log is still 44.1/16")
        #expect(!(NativeCommit.shouldReclockMix(kind: .depthOnly, nativeRate: StreamFormat.cdRate, mixRate: StreamFormat.cdRate)))
        #expect(!(NativeCommit.shouldReclockMix(kind: .unchanged, nativeRate: StreamFormat.cdRate, mixRate: 0)))
    }

    @Test func sixteenToTwentyFourSameRateIsNotAMixReclock() {
        let at16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let at24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        #expect(NativeCommit.kind(previous: at16, next: at24) == .depthOnly)
        #expect(NativeCommit.kind(previous: at24, next: at16) == .depthOnly)
        #expect(NativeCommit.action(kind: .depthOnly, packedMatches: true, tapInstalled: true) == .none)
        #expect(NativeCommit.action(kind: .depthOnly, packedMatches: false, tapInstalled: true) == .rebuildHandoff)
        #expect(NativeCommit.action(kind: .depthOnly, packedMatches: true, tapInstalled: true) != .reclockMix)
        #expect(NativeCommit.action(kind: .depthOnly, packedMatches: false, tapInstalled: true) != .reclockMix)
    }

    @Test func mixPackOKUsesPostStampSensorNotPreStampLag() {
        let mix = StreamFormat.cdRate
        let preStamp = StreamFormat.dvdRate
        #expect(!(LocalDACClock.rateMatches(preStamp, mix)))
        #expect(LocalDACClock.rateMatches(mix, mix))
    }

    @Test func postStampMixMatchSkipsAdoptAndRebuildWhenBridgeSaysSkipDone() {
        let mix = 96_000.0
        #expect(LocalDACClock.rateMatches(mix, mix))
        #expect(!(quantap_hunt_pack_should_adopt_dsp(1, 1) != 0))

        #expect(quantap_hunt_pack_rebuild_plan(1, 1, 1, 1, 0) == Int32(quantapHuntPackPlanSkipDone))
        #expect(quantap_hunt_pack_rebuild_plan(0, 1, 1, 0, 0) == Int32(quantapHuntPackPlanSkipDone))
    }

    @Test func postStampMixMatchStampOnlyStillAdoptsWithoutLiveFIR() {
        #expect(quantap_hunt_pack_should_adopt_dsp(
            (LocalDACClock.rateMatches(StreamFormat.cdRate, StreamFormat.cdRate)) ? 1 : 0,
            0
        ) != 0, "park stamp can match Mix ring with no interpolator thread")
        #expect(!(quantap_hunt_pack_should_adopt_dsp(
            (LocalDACClock.rateMatches(StreamFormat.cdRate, StreamFormat.cdRate)) ? 1 : 0,
            1
        ) != 0))
        #expect(quantap_hunt_pack_rebuild_plan(1, 1, 1, 0, 0) == Int32(quantapHuntPackPlanStampOnly))
    }

    @Test func preStampLagStillRebuildsWhenPostStampSensorStillLags() {
        #expect(quantap_hunt_pack_should_adopt_dsp(0, 0) != 0)
        #expect(quantap_hunt_pack_rebuild_plan(0, 0, 1, 0, 0) == Int32(quantapHuntPackPlanRebuild))
    }
}

extension CaptureTCCTests {
    @Test func stopStreamingDoesNotDestroyProcessTap() {
        let live = TapLifecycleSnapshot.afterAllow
        #expect(TapLifecycle.action(for: .stopIngest, snapshot: live) == .ingestOnly)
        #expect(!(AllowOnce.permits(.destroyProcessTap, during: .stopIngest, snapshot: live)))
        #expect(AllowOnce.permits(.destroyProcessTap, during: .processTeardown, snapshot: live))
    }

    @Test func musicProcessTapBindsLoopbackStreamWhenUIDExists() {
        #expect(musicProcessTapBind(hasLoopbackUID: true) == .deviceStream)
        #expect(musicProcessTapBind(hasLoopbackUID: false) == .none)
        #expect(MusicProcessTap.createLine(status: 0, tapID: 0) == "create-tap noErr tapID=0 (invalid description)")
    }
}

extension CaptureTCCTests {
    @Test func localDACStopPolicyKeepsTheUnitWhenPlayFollows() {
        #expect(LocalDACStopReason.allCases == [.soapStop, .sessionStopLocalDAC, .sessionStopRemoteRenderer, .loopbackReclock, .serverShutdown])
        #expect(LocalDACStopAction.allCases == [.stopIOKeepHog, .releaseAndDispose])
        for reason in LocalDACStopReason.allCases {
            let action = LocalDACStopPolicy.action(for: reason)
            switch reason {
            case .soapStop, .sessionStopLocalDAC:
                #expect(action == .stopIOKeepHog, "\(reason)")
            case .sessionStopRemoteRenderer, .loopbackReclock, .serverShutdown:
                #expect(action == .releaseAndDispose, "\(reason)")
            }
        }
        #expect(!(AllowOnce.permits(
            .localDACAudioComponentInstanceNew,
            during: .stopIngest,
            snapshot: TapLifecycleSnapshot(
                tapInstalled: true,
                ioRunning: false,
                tapHALBusy: false,
                micGranted: true,
                musicPIDLive: true,
                ioStartArmed: true,
                tccMinted: true
            )
        )), "the policy above exists because a fresh unit after Stop is not permitted")
    }

    @Test func lockedHandoffKeepsPackedContainerAcross16To24() {
        let pipe16 = PackedPipe.handoffDepth(nativeBits: 16, dspOn: false, lock24: true, rendererMax: 24)
        let pipe24 = PackedPipe.handoffDepth(nativeBits: 24, dspOn: false, lock24: true, rendererMax: 24)
        #expect(pipe16 == 32)
        #expect(pipe24 == 32)
        #expect(NativeCommit.action(kind: .depthOnly, packedMatches: true, tapInstalled: true) == .none)
    }
}

extension CaptureTCCTests {
    @Test func mixClockCadenceWaitBudgetIsProveWallNotTenSeconds() {
        // Pack-match prove wall / 50 ms, not 200×50 ms = 10 s.
        for hz in [StreamFormat.cdRate, 96_000.0, 176_400.0, 192_000.0] {
            let budget = quantap_mix_cadence_wait_budget_seconds(hz)
            let expect = GridMixHunt.proveWallSeconds(candidateHz: hz, packHz: hz)
            #expect(abs(budget - expect) <= 1e-9, "budget @\(Int(hz))")
            let polls = Int(quantap_mix_cadence_wait_max_polls(hz))
            #expect(polls >= 1, "polls @\(Int(hz))")
            #expect(polls < 200, "no 10s burn @\(Int(hz)) — polls=\(polls)")
            #expect(budget < 2.0, "prove wall under 2s @\(Int(hz))")
        }
        #expect(quantap_mix_cadence_wait_poll_nanoseconds() == 50_000_000)
    }

    @Test func mixClockCadenceWaitMissWhyAndLine() {
        #expect(quantap_mix_cadence_wait_miss_why(
            176_400,
            176_400,
            StreamFormat.cdRate,
            0,
            1,
            StreamFormat.cdRate
        ) == Int32(quantapMixCadenceMissTapBehind), "44.1 cadence vs 176.4 want")
        #expect(quantap_mix_cadence_wait_miss_why(96_000, 96_000, 0, 1, 1, 0) == Int32(quantapMixCadenceMissCadenceLost))
        #expect(quantap_mix_cadence_wait_miss_why(96_000, 96_000, 0, 0, 1, 0) == Int32(quantapMixCadenceMissCadenceUnset))
        #expect(quantap_mix_cadence_wait_miss_why(
            96_000,
            StreamFormat.cdRate,
            StreamFormat.cdRate,
            0,
            1,
            StreamFormat.cdRate
        ) == Int32(quantapMixCadenceMissMixNotAtWant))
        #expect(quantap_mix_cadence_wait_miss_why(
            96_000,
            96_000,
            StreamFormat.cdRate,
            0,
            0,
            0
        ) == Int32(quantapMixCadenceMissIONotArmed))
        #expect(quantap_mix_cadence_wait_miss_why(
            0,
            StreamFormat.cdRate,
            StreamFormat.cdRate,
            0,
            1,
            StreamFormat.cdRate
        ) == Int32(quantapMixCadenceMissCadenceMismatch), "want below the PCM floor")
        #expect(quantap_mix_cadence_wait_miss_why(
            StreamFormat.cdRate,
            StreamFormat.cdRate,
            StreamFormat.cdRate,
            0,
            1,
            StreamFormat.cdRate
        ) == Int32(quantapMixCadenceMissCadenceMismatch), "equal canonical rates")
        #expect(quantap_mix_cadence_wait_miss_why(96_000, 96_000, 192_000, 0, 1, 192_000) == Int32(quantapMixCadenceMissTapAhead))
    }

    @Test func mixClockCadenceWaitYieldsToHuntAndCompletesOnMatch() {
        #expect(quantap_mix_cadence_wait_poll(1, 1, 0, 1, 0) == Int32(quantapMixCadenceWaitAbort))
        #expect(quantap_mix_cadence_wait_poll(0, 0, 0, 1, 0) == Int32(quantapMixCadenceWaitAbort))
        #expect(quantap_mix_cadence_wait_poll(
            0,
            1,
            1,
            0,
            0
        ) == Int32(quantapMixCadenceWaitYieldToHunt), "hunt Cadence owns the hop — yield; do not waitExpired")
        #expect(quantap_mix_cadence_wait_poll(
            0,
            1,
            1,
            1,
            1
        ) == Int32(quantapMixCadenceWaitYieldToHunt), "hunt holds beat cadence match")
        #expect(quantap_mix_cadence_wait_poll(0, 1, 0, 1, 0) == Int32(quantapMixCadenceWaitComplete))
        #expect(quantap_mix_cadence_wait_poll(
            0,
            1,
            0,
            0,
            1
        ) == Int32(quantapMixCadenceWaitComplete), "Mix stamp trust completes like waitForTapRate")
        #expect(quantap_mix_cadence_wait_poll(0, 1, 0, 0, 0) == Int32(quantapMixCadenceWaitKeepWaiting))
    }

    @Test func mixClockLocalDACFactIsTheLogNamePlusSkip() {
        #expect(MixClockLocalDACFact.allCases.map(\.persistName) == ["keep", "level", "restamp", "hold", "skip"])
        #expect(MixClockLocalDACFact.allCases.count == MixSwitchPlaybackAction.allCases.count + 1)
        #expect(MixClockLocalDACFact(.keepPlaying, skipped: false) == .keep)
        #expect(MixClockLocalDACFact(.restoreLevel, skipped: false) == .level)
        #expect(MixClockLocalDACFact(.restampOutput, skipped: false) == .restamp)
        #expect(MixClockLocalDACFact(.holdMuted, skipped: false) == .hold)
        for action in MixSwitchPlaybackAction.allCases {
            #expect(MixClockLocalDACFact(action, skipped: true) == .skip, "\(action)")
            #expect(MixClockLocalDACFact(action, skipped: false).persistName == action.logName)
        }
        #expect(MixClockLocalDACFact(rawValue: "hold") == .hold)
        #expect(MixClockLocalDACFact(rawValue: "dummy") == nil)
        #expect(MixClockLocalDACFact(rawValue: "") == nil)
    }
}

extension CaptureTCCTests {
    @Test func cancelledWaitStopsOnCancelAndMainActorWaitsUseIt() async {
        #expect(CancelledWait.Step.allCases == [.proceed, .stop])
        #expect(CancelledWait.step(cancelled: false) == .proceed)
        #expect(CancelledWait.step(cancelled: true) == .stop)

        let slept = await CancelledWait.sleep(nanoseconds: 1_000_000)
        #expect(slept == .proceed)

        let task = Task {
            await CancelledWait.sleep(nanoseconds: 2_000_000_000)
        }
        task.cancel()
        let t0 = DispatchTime.now().uptimeNanoseconds
        let stopped = await task.value
        let elapsed = DispatchTime.now().uptimeNanoseconds &- t0
        #expect(stopped == .stop)
        #expect(elapsed < 200_000_000, "cancelled wait must not spin out the sleep")
    }

    @Test func fortyFourOneSixteenToFortyEightTwentyFourReclocksExistingTap() {
        let cd = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let fortyEight = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 24, channels: 2)
        #expect(NativeCommit.kind(previous: cd, next: fortyEight) == .rateChanged)
        #expect(NativeCommit.action(kind: .rateChanged, packedMatches: false, tapInstalled: true) == .reclockMix)
        #expect(TapLifecycle.action(
            for: .mixRateSwitch,
            snapshot: TapLifecycleSnapshot(
                tapInstalled: true,
                ioRunning: true,
                tapHALBusy: false,
                micGranted: true,
                musicPIDLive: true,
                ioStartArmed: true
            )
        ) == .reclockInPlace)
        #expect(TapLifecycle.action(
            for: .mixRateSwitch,
            snapshot: TapLifecycleSnapshot(
                tapInstalled: true,
                ioRunning: true,
                tapHALBusy: false,
                micGranted: true,
                musicPIDLive: true,
                ioStartArmed: true
            )
        ) != .create)
    }

    @Test func keepProveHoldCoversFadeOutPlusHeadroomInWholeIOProcs() {
        let pin = Int(quantapTapIOProcFrames)
        let headroom = Int(quantapKeepProveHeadroomTapIOProcs) * pin
        #expect(headroom >= 4_096, "headroom is at least one TAP read quantum")
        let rates: [Double] = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000, 705_600, 768_000]
        for rate in rates {
            let hold = Int(quantap_keep_prove_hold_samples())
            let fade = MixHuntFade.outFrames
            #expect(hold % pin == 0, "whole IOProcs at \(rate)")
            #expect(hold >= fade + headroom, "fade-out + headroom at \(rate)")
            #expect(hold - pin < fade + headroom, "smallest whole IOProc count at \(rate)")
            let play = ClockDomainPreRoll.holdFrames(sampleRate: rate)
            #expect(play >= max(Int(quantap_preroll_samples(rate)), hold), "\(rate)")
            let io = Int(TapIOBuffer.readQuantum(liveHz: rate))
            #expect(ClockDomainPreRoll.dacFrames(sampleRate: rate, ioProcFrames: io) >= hold, "DSP-off DAC ring at \(rate)")
        }
        // 44.1 default scrub=2 + fade IOProcs (+1 tick) meets the five-IOProc preroll floor.
        #expect(Int(quantap_play_hold_samples(StreamFormat.cdRate)) == 5 * pin, "scrub dial + fade tick at CD default")
        #expect(ClockDomainPreRoll.holdFrames(sampleRate: StreamFormat.cdRate) == Int(quantap_play_hold_samples(StreamFormat.cdRate)), "44.1 kHz lead covers scrub+fade")
    }
}

extension CaptureTCCTests {
    @Test func mixHuntChromeHoldingNotLeftoverBitPerfect() {
        // Hunt label / quality / showsBitPerfect combinations live in CaptureChromeTests.
        // PolicyTables owns park confirm for a stale slidingOn while Holding.
        #expect(quantap_tap_grid_should_park_confirm(1, 0, StreamFormat.dvdRate) != 0)
        #expect(!(quantap_tap_grid_should_park_confirm(0, 0, StreamFormat.dvdRate) != 0))
        #expect(!(quantap_tap_grid_should_park_confirm(1, 1, 96_000) != 0), "hand skip TAP gap must not dump leftover slidingOn")
    }

    @Test func mixHuntFadeFramesScaleWithEveryHuntRate() {
        #expect(!(GridSession.huntRates.isEmpty))
        #expect(MixHuntFade.inAfterHoldFrames == 2 * Int(quantapDSPSourceBlockFrames))
        #expect(ClockDomainUnderrun.fadeInHoldSeconds == 0, "underrun hold-in is zero; MixHunt uses two source blocks")
        for hz in GridSession.huntRates {
            let out = ClockDomainUnderrun.fadeOutFrames(sampleRate: hz)
            let inn = ClockDomainUnderrun.fadeInFrames(sampleRate: hz)
            #expect(out == MixHuntFade.outFrames, "out @\(hz)")
            #expect(inn == MixHuntFade.inFrames, "in @\(hz)")
            #expect(MixHuntFade.inAfterHoldFrames == MixHuntFade.fadeInFrames(heldLocalDAC: true), "hold-in @\(hz) (start blip / unmute after mute)")
            #expect(MixHuntFade.inAfterHoldFrames > inn, "hold unmute longer than live in @\(hz)")
        }
        #expect(MixHuntFade.fadeInFrames(heldLocalDAC: true) == MixHuntFade.inAfterHoldFrames)
    }

    @Test func mixHuntFadeIsRampNotCut() {
        #expect(MixHuntFade.outFrames == Int(quantapDSPSourceBlockFrames))
        #expect(MixHuntFade.inFrames == Int(quantapDSPSourceBlockFrames))
        #expect(MixHuntFade.inAfterHoldFrames == 2 * Int(quantapDSPSourceBlockFrames))
        #expect(MixHuntFade.fadeInFrames(heldLocalDAC: false) == MixHuntFade.inFrames)
        #expect(MixHuntFade.fadeInFrames(heldLocalDAC: true) == MixHuntFade.inAfterHoldFrames)
        #expect(MixHuntFade.outFrames > 0)
        #expect(MixHuntFade.inAfterHoldFrames > MixHuntFade.inFrames)
    }

    @Test func mixHuntPackedRebuildBlockedWhileHolding() {
        #expect(!(quantap_mix_hunt_packed_rebuild_may_run(
            ReclockPhase.ready.gateCode,
            0,
            LocalDACHoldCause.mixHuntWait.isHolding ? 1 : 0
        ) != 0), "depth log must not packed-rebuild while Local DAC waits for TAP cadence")
        #expect(!(quantap_mix_hunt_packed_rebuild_may_run(
            ReclockPhase.pipeRebuild.gateCode,
            0,
            LocalDACHoldCause.mixHuntWait.isHolding ? 1 : 0
        ) != 0))
        #expect(!(quantap_mix_hunt_packed_rebuild_may_run(ReclockPhase.ready.gateCode, 1, 0) != 0))
        #expect(!(quantap_mix_hunt_packed_rebuild_may_run(ReclockPhase.matching.gateCode, 0, 0) != 0))
        #expect(quantap_mix_hunt_packed_rebuild_may_run(ReclockPhase.ready.gateCode, 0, 0) != 0)
        #expect(quantap_mix_hunt_packed_rebuild_may_run(ReclockPhase.pipeRebuild.gateCode, 0, 0) != 0)
        for phase in ReclockPhase.allCases {
            for switching in [false, true] {
                for holding in [false, true] {
                    let want = !switching && !holding
                        && (phase == .ready || phase == .pipeRebuild)
                    #expect((quantap_mix_hunt_packed_rebuild_may_run(
                        phase.gateCode,
                        switching ? 1 : 0,
                        (holding ? LocalDACHoldCause.mixHuntWait : .none).isHolding ? 1 : 0
                    ) != 0) == want, "phase=\(phase) switch=\(switching) hold=\(holding)")
                }
            }
        }
    }

    @Test func mixHuntUnmuteRampsAfterHoldNotASlam() {
        #expect(MixHuntUnmute.action(.keepPlaying, heldLocalDAC: true) == .restoreLevel, "after Local DAC sat at zero, keepPlaying would slam full scale")
        #expect(MixHuntUnmute.action(.keepPlaying, heldLocalDAC: false) == .keepPlaying)
        #expect(MixHuntUnmute.action(.restoreLevel, heldLocalDAC: true) == .restoreLevel)
        #expect(MixHuntUnmute.action(.restoreLevel, heldLocalDAC: false) == .restoreLevel)
        #expect(MixHuntUnmute.action(.restampOutput, heldLocalDAC: true) == .restampOutput)
        #expect(MixHuntUnmute.action(.restampOutput, heldLocalDAC: false) == .restampOutput)
        #expect(MixHuntUnmute.action(.holdMuted, heldLocalDAC: true) == .holdMuted)
        #expect(MixHuntUnmute.action(.holdMuted, heldLocalDAC: false) == .holdMuted)
        let liveKeep = MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(
            tapCadenceMatches: true,
            cadenceLost: false,
            measuredHz: 96_000
        ))
        #expect(liveKeep == .keepPlaying)
        #expect(MixHuntUnmute.action(liveKeep, heldLocalDAC: true) == .restoreLevel)
        #expect(MixSwitchPlaybackAction.keepPlaying.logName == "keep")
        #expect(MixSwitchPlaybackAction.restoreLevel.logName == "level")
        #expect(MixSwitchPlaybackAction.restampOutput.logName == "restamp")
        #expect(MixSwitchPlaybackAction.holdMuted.logName == "hold")
    }
}
