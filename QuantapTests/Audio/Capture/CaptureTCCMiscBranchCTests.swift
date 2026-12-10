import CoreAudio
import os
@testable import Quantap
import XCTest

extension CaptureTCCTests {
    func testTapCardHuntLabelDoesNotPaintTapReclocking() {
        // Label cartesian lives in CaptureChromeTests.testHuntLabel….
        // CaptureTCC owns beginPhase / digital-gain mute while phase is pipeRebuild.
        XCTAssertEqual(ReclockPhase.beginPipeRebuild(current: .ready), .pipeRebuild)
        XCTAssertEqual(ReclockPhase.beginPipeRebuild(current: .matching), .pipeRebuild)
        XCTAssertEqual(ReclockPhase.beginPipeRebuild(current: .reclocking), .reclocking)
        XCTAssertTrue(ReclockPhase.pipeRebuild.mutesDigitalGain)
        XCTAssertTrue(ReclockPhase.reclocking.mutesDigitalGain)
        XCTAssertFalse(ReclockPhase.ready.mutesDigitalGain)
        for phase in ReclockPhase.allCases {
            XCTAssertEqual(
                ReclockPhase.beginPipeRebuild(current: phase),
                phase == .reclocking ? .reclocking : .pipeRebuild,
                "\(phase)"
            )
            XCTAssertEqual(phase.mutesDigitalGain, phase == .reclocking || phase == .pipeRebuild, "\(phase)")
        }
    }

    func testRateChangeStillReclocksMix() {
        let cd = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let hiRes = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        XCTAssertEqual(NativeCommit.kind(previous: cd, next: hiRes), .rateChanged)
        XCTAssertEqual(NativeCommit.action(kind: .rateChanged, packedMatches: false, tapInstalled: true), .reclockMix)
        XCTAssertTrue(
            NativeCommit.shouldReclockMix(kind: .unchanged, nativeRate: StreamFormat.cdRate, mixRate: StreamFormat.dvdRate),
            "Start hog at 48 while last log is still 44.1/16"
        )
        XCTAssertFalse(NativeCommit.shouldReclockMix(kind: .depthOnly, nativeRate: StreamFormat.cdRate, mixRate: StreamFormat.cdRate))
        XCTAssertFalse(NativeCommit.shouldReclockMix(kind: .unchanged, nativeRate: StreamFormat.cdRate, mixRate: 0))
    }

    func testSixteenToTwentyFourSameRateIsNotAMixReclock() {
        let at16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let at24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        XCTAssertEqual(NativeCommit.kind(previous: at16, next: at24), .depthOnly)
        XCTAssertEqual(NativeCommit.kind(previous: at24, next: at16), .depthOnly)
        XCTAssertEqual(NativeCommit.action(kind: .depthOnly, packedMatches: true, tapInstalled: true), .none)
        XCTAssertEqual(NativeCommit.action(kind: .depthOnly, packedMatches: false, tapInstalled: true), .rebuildHandoff)
        XCTAssertNotEqual(NativeCommit.action(kind: .depthOnly, packedMatches: true, tapInstalled: true), .reclockMix)
        XCTAssertNotEqual(NativeCommit.action(kind: .depthOnly, packedMatches: false, tapInstalled: true), .reclockMix)
    }

    func testMixPackOKUsesPostStampSensorNotPreStampLag() {
        let mix = StreamFormat.cdRate
        let preStamp = StreamFormat.dvdRate
        XCTAssertFalse(LocalDACClock.rateMatches(preStamp, mix))
        XCTAssertTrue(LocalDACClock.rateMatches(mix, mix))
    }

    func testPostStampMixMatchSkipsAdoptAndRebuildWhenDoorSaysSkipDone() {
        let mix = 96_000.0
        XCTAssertTrue(LocalDACClock.rateMatches(mix, mix))
        XCTAssertFalse(quantap_hunt_pack_should_adopt_dsp(1, 1) != 0)

        XCTAssertEqual(quantap_hunt_pack_rebuild_plan(1, 1, 1, 1, 0), Int32(quantapHuntPackPlanSkipDone))
        XCTAssertEqual(quantap_hunt_pack_rebuild_plan(0, 1, 1, 0, 0), Int32(quantapHuntPackPlanSkipDone))
    }

    func testPostStampMixMatchStampOnlyStillAdoptsWithoutLiveFIR() {
        XCTAssertTrue(
            quantap_hunt_pack_should_adopt_dsp(
                (LocalDACClock.rateMatches(StreamFormat.cdRate, StreamFormat.cdRate)) ? 1 : 0,
                0
            ) != 0,
            "park stamp can match Mix ring with no interpolator thread"
        )
        XCTAssertFalse(
            quantap_hunt_pack_should_adopt_dsp(
                (LocalDACClock.rateMatches(StreamFormat.cdRate, StreamFormat.cdRate)) ? 1 : 0,
                1
            ) != 0
        )
        XCTAssertEqual(quantap_hunt_pack_rebuild_plan(1, 1, 1, 0, 0), Int32(quantapHuntPackPlanStampOnly))
    }

    func testPreStampLagStillRebuildsWhenPostStampSensorStillLags() {
        XCTAssertTrue(quantap_hunt_pack_should_adopt_dsp(0, 0) != 0)
        XCTAssertEqual(quantap_hunt_pack_rebuild_plan(0, 0, 1, 0, 0), Int32(quantapHuntPackPlanRebuild))
    }
}

extension CaptureTCCTests {
    func testStopStreamingDoesNotDestroyProcessTap() {
        let live = TapLifecycleSnapshot.afterAllow
        XCTAssertEqual(TapLifecycle.action(for: .stopIngest, snapshot: live), .ingestOnly)
        XCTAssertFalse(AllowOnce.permits(.destroyProcessTap, during: .stopIngest, snapshot: live))
        XCTAssertTrue(AllowOnce.permits(.destroyProcessTap, during: .processTeardown, snapshot: live))
    }

    func testMusicProcessTapBindsLoopbackStreamWhenUIDExists() {
        XCTAssertEqual(musicProcessTapBind(hasLoopbackUID: true), .deviceStream)
        XCTAssertEqual(musicProcessTapBind(hasLoopbackUID: false), .none)
        XCTAssertEqual(MusicProcessTap.createLine(status: 0, tapID: 0), "create-tap noErr tapID=0 (invalid description)")
    }
}

extension CaptureTCCTests {
    func testLocalDACStopPolicyKeepsTheUnitWhenPlayFollows() {
        XCTAssertEqual(
            LocalDACStopReason.allCases,
            [.soapStop, .sessionStopLocalDAC, .sessionStopRemoteRenderer, .loopbackReclock, .serverShutdown]
        )
        XCTAssertEqual(LocalDACStopAction.allCases, [.stopIOKeepHog, .releaseAndDispose])
        for reason in LocalDACStopReason.allCases {
            let action = LocalDACStopPolicy.action(for: reason)
            switch reason {
            case .soapStop, .sessionStopLocalDAC:
                XCTAssertEqual(action, .stopIOKeepHog, "\(reason)")
            case .sessionStopRemoteRenderer, .loopbackReclock, .serverShutdown:
                XCTAssertEqual(action, .releaseAndDispose, "\(reason)")
            }
        }
        XCTAssertFalse(
            AllowOnce.permits(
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
            ),
            "the policy above exists because a fresh unit after Stop is not permitted"
        )
    }

    func testLockedHandoffKeepsPackedContainerAcross16To24() {
        let pipe16 = PackedPipe.handoffDepth(nativeBits: 16, dspOn: false, lock24: true, rendererMax: 24)
        let pipe24 = PackedPipe.handoffDepth(nativeBits: 24, dspOn: false, lock24: true, rendererMax: 24)
        XCTAssertEqual(pipe16, 32)
        XCTAssertEqual(pipe24, 32)
        XCTAssertEqual(NativeCommit.action(kind: .depthOnly, packedMatches: true, tapInstalled: true), .none)
    }
}

extension CaptureTCCTests {
    func testMixClockCadenceWaitBudgetIsProveWallNotTenSeconds() {
        // Pack-match prove wall / 50 ms, not 200×50 ms = 10 s.
        for hz in [StreamFormat.cdRate, 96_000.0, 176_400.0, 192_000.0] {
            let budget = quantap_mix_cadence_wait_budget_seconds(hz)
            let expect = GridMixHunt.proveWallSeconds(candidateHz: hz, packHz: hz)
            XCTAssertEqual(budget, expect, accuracy: 1e-9, "budget @\(Int(hz))")
            let polls = Int(quantap_mix_cadence_wait_max_polls(hz))
            XCTAssertGreaterThanOrEqual(polls, 1, "polls @\(Int(hz))")
            XCTAssertLessThan(polls, 200, "no 10s burn @\(Int(hz)) — polls=\(polls)")
            XCTAssertLessThan(budget, 2.0, "prove wall under 2s @\(Int(hz))")
        }
        XCTAssertEqual(quantap_mix_cadence_wait_poll_nanoseconds(), 50_000_000)
    }

    func testMixClockCadenceWaitMissWhyAndLine() {
        XCTAssertEqual(
            quantap_mix_cadence_wait_miss_why(
                176_400,
                176_400,
                StreamFormat.cdRate,
                0,
                1,
                StreamFormat.cdRate
            ),
            Int32(quantapMixCadenceMissTapBehind),
            "44.1 cadence vs 176.4 want"
        )
        XCTAssertEqual(quantap_mix_cadence_wait_miss_why(96_000, 96_000, 0, 1, 1, 0), Int32(quantapMixCadenceMissCadenceLost))
        XCTAssertEqual(quantap_mix_cadence_wait_miss_why(96_000, 96_000, 0, 0, 1, 0), Int32(quantapMixCadenceMissCadenceUnset))
        XCTAssertEqual(
            quantap_mix_cadence_wait_miss_why(
                96_000,
                StreamFormat.cdRate,
                StreamFormat.cdRate,
                0,
                1,
                StreamFormat.cdRate
            ),
            Int32(quantapMixCadenceMissMixNotAtWant)
        )
        XCTAssertEqual(
            quantap_mix_cadence_wait_miss_why(
                96_000,
                96_000,
                StreamFormat.cdRate,
                0,
                0,
                0
            ),
            Int32(quantapMixCadenceMissIONotArmed)
        )
        XCTAssertEqual(
            quantap_mix_cadence_wait_miss_why(
                0,
                StreamFormat.cdRate,
                StreamFormat.cdRate,
                0,
                1,
                StreamFormat.cdRate
            ),
            Int32(quantapMixCadenceMissCadenceMismatch),
            "want below the PCM floor"
        )
        XCTAssertEqual(
            quantap_mix_cadence_wait_miss_why(
                StreamFormat.cdRate,
                StreamFormat.cdRate,
                StreamFormat.cdRate,
                0,
                1,
                StreamFormat.cdRate
            ),
            Int32(quantapMixCadenceMissCadenceMismatch),
            "equal canonical rates"
        )
        XCTAssertEqual(quantap_mix_cadence_wait_miss_why(96_000, 96_000, 192_000, 0, 1, 192_000), Int32(quantapMixCadenceMissTapAhead))
    }

    func testMixClockCadenceWaitYieldsToHuntAndCompletesOnMatch() {
        XCTAssertEqual(quantap_mix_cadence_wait_poll(1, 1, 0, 1, 0), Int32(quantapMixCadenceWaitAbort))
        XCTAssertEqual(quantap_mix_cadence_wait_poll(0, 0, 0, 1, 0), Int32(quantapMixCadenceWaitAbort))
        XCTAssertEqual(
            quantap_mix_cadence_wait_poll(
                0,
                1,
                1,
                0,
                0
            ),
            Int32(quantapMixCadenceWaitYieldToHunt),
            "hunt Cadence owns the hop — yield; do not waitExpired"
        )
        XCTAssertEqual(
            quantap_mix_cadence_wait_poll(
                0,
                1,
                1,
                1,
                1
            ),
            Int32(quantapMixCadenceWaitYieldToHunt),
            "hunt holds beat cadence match"
        )
        XCTAssertEqual(quantap_mix_cadence_wait_poll(0, 1, 0, 1, 0), Int32(quantapMixCadenceWaitComplete))
        XCTAssertEqual(
            quantap_mix_cadence_wait_poll(
                0,
                1,
                0,
                0,
                1
            ),
            Int32(quantapMixCadenceWaitComplete),
            "Mix stamp trust completes like waitForTapRate"
        )
        XCTAssertEqual(quantap_mix_cadence_wait_poll(0, 1, 0, 0, 0), Int32(quantapMixCadenceWaitKeepWaiting))
    }

    func testMixClockLocalDACFactIsTheLogNamePlusSkip() {
        XCTAssertEqual(MixClockLocalDACFact.allCases.map(\.persistName), ["keep", "level", "restamp", "hold", "skip"])
        XCTAssertEqual(MixClockLocalDACFact.allCases.count, MixSwitchPlaybackAction.allCases.count + 1)
        XCTAssertEqual(MixClockLocalDACFact(.keepPlaying, skipped: false), .keep)
        XCTAssertEqual(MixClockLocalDACFact(.restoreLevel, skipped: false), .level)
        XCTAssertEqual(MixClockLocalDACFact(.restampOutput, skipped: false), .restamp)
        XCTAssertEqual(MixClockLocalDACFact(.holdMuted, skipped: false), .hold)
        for action in MixSwitchPlaybackAction.allCases {
            XCTAssertEqual(MixClockLocalDACFact(action, skipped: true), .skip, "\(action)")
            XCTAssertEqual(MixClockLocalDACFact(action, skipped: false).persistName, action.logName)
        }
        XCTAssertEqual(MixClockLocalDACFact(rawValue: "hold"), .hold)
        XCTAssertNil(MixClockLocalDACFact(rawValue: "dummy"))
        XCTAssertNil(MixClockLocalDACFact(rawValue: ""))
    }
}

extension CaptureTCCTests {
    func testCancelledWaitStopsOnCancelAndMainActorWaitsUseIt() async {
        XCTAssertEqual(CancelledWait.Step.allCases, [.proceed, .stop])
        XCTAssertEqual(CancelledWait.step(cancelled: false), .proceed)
        XCTAssertEqual(CancelledWait.step(cancelled: true), .stop)

        let slept = await CancelledWait.sleep(nanoseconds: 1_000_000)
        XCTAssertEqual(slept, .proceed)

        let task = Task {
            await CancelledWait.sleep(nanoseconds: 2_000_000_000)
        }
        task.cancel()
        let t0 = DispatchTime.now().uptimeNanoseconds
        let stopped = await task.value
        let elapsed = DispatchTime.now().uptimeNanoseconds &- t0
        XCTAssertEqual(stopped, .stop)
        XCTAssertLessThan(elapsed, 200_000_000, "cancelled wait must not spin out the sleep")
    }

    func testFortyFourOneSixteenToFortyEightTwentyFourReclocksExistingTap() {
        let cd = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let fortyEight = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 24, channels: 2)
        XCTAssertEqual(NativeCommit.kind(previous: cd, next: fortyEight), .rateChanged)
        XCTAssertEqual(NativeCommit.action(kind: .rateChanged, packedMatches: false, tapInstalled: true), .reclockMix)
        XCTAssertEqual(
            TapLifecycle.action(
                for: .mixRateSwitch,
                snapshot: TapLifecycleSnapshot(
                    tapInstalled: true,
                    ioRunning: true,
                    tapHALBusy: false,
                    micGranted: true,
                    musicPIDLive: true,
                    ioStartArmed: true
                )
            ),
            .reclockInPlace
        )
        XCTAssertNotEqual(
            TapLifecycle.action(
                for: .mixRateSwitch,
                snapshot: TapLifecycleSnapshot(
                    tapInstalled: true,
                    ioRunning: true,
                    tapHALBusy: false,
                    micGranted: true,
                    musicPIDLive: true,
                    ioStartArmed: true
                )
            ),
            .create
        )
    }

    func testKeepProveHoldCoversFadeOutPlusHeadroomInWholeIOProcs() {
        let pin = Int(quantapTapIOProcFrames)
        let headroom = Int(quantapKeepProveHeadroomTapIOProcs) * pin
        XCTAssertGreaterThanOrEqual(headroom, 4_096, "headroom is at least one TAP read quantum")
        let rates: [Double] = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000, 705_600, 768_000]
        for rate in rates {
            let hold = Int(quantap_keep_prove_hold_samples())
            let fade = MixHuntFade.outFrames
            XCTAssertEqual(hold % pin, 0, "whole IOProcs at \(rate)")
            XCTAssertGreaterThanOrEqual(hold, fade + headroom, "fade-out + headroom at \(rate)")
            XCTAssertLessThan(hold - pin, fade + headroom, "smallest whole IOProc count at \(rate)")
            let play = ClockDomainPreRoll.holdFrames(sampleRate: rate)
            XCTAssertGreaterThanOrEqual(play, max(Int(quantap_preroll_samples(rate)), hold), "\(rate)")
            let io = Int(TapIOBuffer.readQuantum(liveHz: rate))
            XCTAssertGreaterThanOrEqual(ClockDomainPreRoll.dacFrames(sampleRate: rate, ioProcFrames: io), hold, "DSP-off DAC ring at \(rate)")
        }
        // 44.1 default scrub=2 + fade IOProcs (+1 tick) meets the five-IOProc preroll floor.
        XCTAssertEqual(Int(quantap_play_hold_samples(StreamFormat.cdRate)), 5 * pin, "scrub dial + fade tick at CD default")
        XCTAssertEqual(
            ClockDomainPreRoll.holdFrames(sampleRate: StreamFormat.cdRate),
            Int(quantap_play_hold_samples(StreamFormat.cdRate)),
            "44.1 kHz lead covers scrub+fade"
        )
    }
}

extension CaptureTCCTests {
    func testMixHuntChromeHoldingNotLeftoverBitPerfect() {
        // Hunt label / quality / showsBitPerfect combinations live in CaptureChromeTests.
        // PolicyTables owns park confirm for a stale slidingOn while Holding.
        XCTAssertTrue(quantap_tap_grid_should_park_confirm(1, 0, StreamFormat.dvdRate) != 0)
        XCTAssertFalse(quantap_tap_grid_should_park_confirm(0, 0, StreamFormat.dvdRate) != 0)
        XCTAssertFalse(quantap_tap_grid_should_park_confirm(1, 1, 96_000) != 0, "hand skip TAP gap must not dump leftover slidingOn")
    }

    func testMixHuntFadeFramesScaleWithEveryHuntRate() {
        XCTAssertFalse(GridSession.huntRates.isEmpty)
        XCTAssertEqual(MixHuntFade.inAfterHoldFrames, 2 * Int(quantapDSPSourceBlockFrames))
        XCTAssertEqual(ClockDomainUnderrun.fadeInHoldSeconds, 0, "underrun hold-in is zero; MixHunt uses two source blocks")
        for hz in GridSession.huntRates {
            let out = ClockDomainUnderrun.fadeOutFrames(sampleRate: hz)
            let inn = ClockDomainUnderrun.fadeInFrames(sampleRate: hz)
            XCTAssertEqual(out, MixHuntFade.outFrames, "out @\(hz)")
            XCTAssertEqual(inn, MixHuntFade.inFrames, "in @\(hz)")
            XCTAssertEqual(
                MixHuntFade.inAfterHoldFrames,
                MixHuntFade.fadeInFrames(heldLocalDAC: true),
                "hold-in @\(hz) (start blip / unmute after mute)"
            )
            XCTAssertGreaterThan(MixHuntFade.inAfterHoldFrames, inn, "hold unmute longer than live in @\(hz)")
        }
        XCTAssertEqual(MixHuntFade.fadeInFrames(heldLocalDAC: true), MixHuntFade.inAfterHoldFrames)
    }

    func testMixHuntFadeIsRampNotCut() {
        XCTAssertEqual(MixHuntFade.outFrames, Int(quantapDSPSourceBlockFrames))
        XCTAssertEqual(MixHuntFade.inFrames, Int(quantapDSPSourceBlockFrames))
        XCTAssertEqual(MixHuntFade.inAfterHoldFrames, 2 * Int(quantapDSPSourceBlockFrames))
        XCTAssertEqual(MixHuntFade.fadeInFrames(heldLocalDAC: false), MixHuntFade.inFrames)
        XCTAssertEqual(MixHuntFade.fadeInFrames(heldLocalDAC: true), MixHuntFade.inAfterHoldFrames)
        XCTAssertGreaterThan(MixHuntFade.outFrames, 0)
        XCTAssertGreaterThan(MixHuntFade.inAfterHoldFrames, MixHuntFade.inFrames)
    }

    func testMixHuntPackedRebuildBlockedWhileHolding() {
        XCTAssertFalse(
            quantap_mix_hunt_packed_rebuild_may_run(
                ReclockPhase.ready.gateCode,
                0,
                LocalDACHoldCause.mixHuntWait.isHolding ? 1 : 0
            ) != 0,
            "depth log must not packed-rebuild while Local DAC waits for TAP cadence"
        )
        XCTAssertFalse(
            quantap_mix_hunt_packed_rebuild_may_run(
                ReclockPhase.pipeRebuild.gateCode,
                0,
                LocalDACHoldCause.mixHuntWait.isHolding ? 1 : 0
            ) != 0
        )
        XCTAssertFalse(quantap_mix_hunt_packed_rebuild_may_run(ReclockPhase.ready.gateCode, 1, 0) != 0)
        XCTAssertFalse(quantap_mix_hunt_packed_rebuild_may_run(ReclockPhase.matching.gateCode, 0, 0) != 0)
        XCTAssertTrue(quantap_mix_hunt_packed_rebuild_may_run(ReclockPhase.ready.gateCode, 0, 0) != 0)
        XCTAssertTrue(quantap_mix_hunt_packed_rebuild_may_run(ReclockPhase.pipeRebuild.gateCode, 0, 0) != 0)
        for phase in ReclockPhase.allCases {
            for switching in [false, true] {
                for holding in [false, true] {
                    let want = !switching && !holding
                        && (phase == .ready || phase == .pipeRebuild)
                    XCTAssertEqual(
                        quantap_mix_hunt_packed_rebuild_may_run(
                            phase.gateCode,
                            switching ? 1 : 0,
                            (holding ? LocalDACHoldCause.mixHuntWait : .none).isHolding ? 1 : 0
                        ) != 0,
                        want,
                        "phase=\(phase) switch=\(switching) hold=\(holding)"
                    )
                }
            }
        }
    }

    func testMixHuntUnmuteRampsAfterHoldNotASlam() {
        XCTAssertEqual(
            MixHuntUnmute.action(.keepPlaying, heldLocalDAC: true),
            .restoreLevel,
            "after Local DAC sat at zero, keepPlaying would slam full scale"
        )
        XCTAssertEqual(MixHuntUnmute.action(.keepPlaying, heldLocalDAC: false), .keepPlaying)
        XCTAssertEqual(MixHuntUnmute.action(.restoreLevel, heldLocalDAC: true), .restoreLevel)
        XCTAssertEqual(MixHuntUnmute.action(.restoreLevel, heldLocalDAC: false), .restoreLevel)
        XCTAssertEqual(MixHuntUnmute.action(.restampOutput, heldLocalDAC: true), .restampOutput)
        XCTAssertEqual(MixHuntUnmute.action(.restampOutput, heldLocalDAC: false), .restampOutput)
        XCTAssertEqual(MixHuntUnmute.action(.holdMuted, heldLocalDAC: true), .holdMuted)
        XCTAssertEqual(MixHuntUnmute.action(.holdMuted, heldLocalDAC: false), .holdMuted)
        let liveKeep = MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(
            tapCadenceMatches: true,
            cadenceLost: false,
            measuredHz: 96_000
        ))
        XCTAssertEqual(liveKeep, .keepPlaying)
        XCTAssertEqual(MixHuntUnmute.action(liveKeep, heldLocalDAC: true), .restoreLevel)
        XCTAssertEqual(MixSwitchPlaybackAction.keepPlaying.logName, "keep")
        XCTAssertEqual(MixSwitchPlaybackAction.restoreLevel.logName, "level")
        XCTAssertEqual(MixSwitchPlaybackAction.restampOutput.logName, "restamp")
        XCTAssertEqual(MixSwitchPlaybackAction.holdMuted.logName, "hold")
    }
}
