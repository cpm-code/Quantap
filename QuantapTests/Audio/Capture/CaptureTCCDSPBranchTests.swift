import CoreAudio
import os
@testable import Quantap
import XCTest

extension CaptureTCCTests {
    func testDSPLoopAttachWaitEveryPollAndDeadline() {
        XCTAssertEqual(DSPLoopAttach.Wait.allCases.count, 3)
        XCTAssertEqual(DSPLoopAttach.Wait.allCases, [.live, .abandoned, .timeout])
        XCTAssertEqual(DSPLoopAttach.designJoinSeconds, 180)
        XCTAssertEqual(DSPLoopAttach.designJoinPollNs, 40_000_000)
        XCTAssertTrue(DSPLoopAttach.joinRetainsPipelineUntilAfterRunJoin, "DSP Off must retain pipeline across run join (smooth OOB)")
        XCTAssertEqual(DSPLoopAttach.waitAtDeadline(), .timeout)
        var seen: Set<DSPLoopAttach.Wait?> = []
        for match in [false, true] {
            for thread in [false, true] {
                for inFlight in [false, true] {
                    let got = DSPLoopAttach.waitPoll(kernelsMatch: match, threadActive: thread, designInFlight: inFlight)
                    seen.insert(got)
                    let want: DSPLoopAttach.Wait? = if match {
                        thread ? .live : nil
                    } else {
                        inFlight ? nil : .abandoned
                    }
                    XCTAssertEqual(got, want, "match=\(match) thread=\(thread) inFlight=\(inFlight)")
                }
            }
        }
        XCTAssertEqual(seen, [nil, .live, .abandoned])
        XCTAssertEqual(
            Set(DSPLoopAttach.Wait.allCases),
            Set(seen.compactMap { $0 } + [DSPLoopAttach.waitAtDeadline()])
        )
    }

    func testDSPLoopDoesNotReuseStaleIdentityWithoutAThread() {
        XCTAssertTrue(DSPLoopAttach.mayReuse(threadActive: true, designInFlight: false))
        XCTAssertTrue(DSPLoopAttach.mayReuse(threadActive: false, designInFlight: true))
        XCTAssertFalse(DSPLoopAttach.mayReuse(threadActive: false, designInFlight: false))
        XCTAssertFalse(DSPLoopAttach.mustBuildAfterWait(threadActive: true, dspEnabled: true))
        XCTAssertTrue(DSPLoopAttach.mustBuildAfterWait(threadActive: false, dspEnabled: true))
        XCTAssertFalse(DSPLoopAttach.mustBuildAfterWait(threadActive: false, dspEnabled: false))
        XCTAssertTrue(DSPLoopAttach.liveSatisfies(threadActive: true, kernelsMatch: true))
        XCTAssertFalse(
            DSPLoopAttach.liveSatisfies(threadActive: true, kernelsMatch: false),
            "96×8 still running is not 44.1×16 attached"
        )
        XCTAssertTrue(
            DSPLoopAttach.mustBuildAfterWait(
                threadActive: true,
                dspEnabled: true,
                kernelsMatch: false
            ),
            "TAP-format restamp must not skip the L rebuild"
        )
    }

    func testDSPMustAdoptTapClockWhenPackedPipeHzStaysPut() {
        // 44.1×4 and 88.2×2 are both 176.4 kHz packed — still retune TAP ring / L.
        // Mix switch mutes then restoreLevel (pipe already 176.4); fade-in must
        // wait for that adopt, not Task it after the DAC is already open.
        XCTAssertEqual(
            MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(
                tapCadenceMatches: true,
                cadenceLost: false,
                measuredHz: 88_200
            ), silent: true),
            .restoreLevel
        )
        XCTAssertTrue(DSPLoopAttach.mustAdopt(tapHz: 88_200, ringHz: StreamFormat.cdRate, wantL: 2))
        XCTAssertTrue(DSPLoopAttach.mustAdopt(tapHz: 96_000, ringHz: StreamFormat.cdRate))
        XCTAssertTrue(DSPLoopAttach.mustAdopt(tapHz: StreamFormat.cdRate, ringHz: 0, liveL: 0))
        XCTAssertTrue(
            DSPLoopAttach.mustAdopt(tapHz: StreamFormat.cdRate, ringHz: StreamFormat.cdRate, liveL: 0, wantL: 16),
            "ring match without live L still needs adopt/build"
        )
        XCTAssertFalse(DSPLoopAttach.mustAdopt(tapHz: 88_200, ringHz: 88_200, liveL: 2, wantL: 2))
        XCTAssertFalse(DSPLoopAttach.mustAdopt(dsp: false, tapHz: 88_200, ringHz: StreamFormat.cdRate, wantL: 2))
        XCTAssertFalse(DSPLoopAttach.mustAdopt(tapHz: 7_999, ringHz: 0, liveL: 0), "below 44.1 kHz is not TAP IO")
        XCTAssertFalse(DSPLoopAttach.mustAdopt(tapHz: 8_000, ringHz: 0, liveL: 0), "8 kHz is not TAP IO")
        XCTAssertTrue(DSPLoopAttach.mustAdopt(tapHz: StreamFormat.minRate, ringHz: 0, liveL: 0), "44.1 kHz floor is inclusive")
        XCTAssertFalse(DSPLoopAttach.mustAdopt(tapHz: StreamFormat.minRate, ringHz: StreamFormat.minRate, liveL: 2, wantL: 2))
    }

    func testTapBufferLineStaysQueuedVersusLive() {
        let live = TapBufferLine.caption(holding: false, queuedSeconds: 0.18, targetSeconds: 0.05)
        XCTAssertTrue(live.contains("queued"), live)
        XCTAssertTrue(live.contains("live"), live)
        XCTAssertFalse(live.contains("8s cap"), live)
        XCTAssertFalse(live.contains("DSP"), live)
        let parked = TapBufferLine.caption(holding: true, queuedSeconds: 3.2, targetSeconds: 0.05)
        XCTAssertTrue(parked.contains("parked"), parked)
        XCTAssertFalse(parked.contains("8s cap"), parked)
        XCTAssertFalse(parked.contains("queued"), parked)
        let filled = TapBufferLine.caption(holding: false, queuedSeconds: 0.24, targetSeconds: 0.24)
        XCTAssertTrue(filled.contains("queued"), filled)
        XCTAssertTrue(filled.contains("live"), filled)
    }

    func testTapCadenceSnapshotPacksThePairIntoOneWord() {
        let live = TapCadenceSnapshot(measuredHz: 44_100.25, lost: false)
        XCTAssertEqual(TapCadenceSnapshot(word: live.word), live)
        let lost = TapCadenceSnapshot(measuredHz: 96_000, lost: true)
        XCTAssertEqual(TapCadenceSnapshot(word: lost.word), lost)
        XCTAssertNotEqual(live.word, TapCadenceSnapshot(measuredHz: 44_100.25, lost: true).word)
        XCTAssertEqual(TapCadenceSnapshot.unknown, TapCadenceSnapshot(word: 0))
        XCTAssertEqual(TapCadenceSnapshot.unknown.word, 0)

        // Milli-Hz keeps sub-Hz cadence (the window compares within a tolerance).
        let fine = TapCadenceSnapshot(measuredHz: 48_000.0005, lost: false)
        XCTAssertEqual(TapCadenceSnapshot(word: fine.word).measuredHz, 48_000.001, accuracy: 1e-9)

        // A non-finite rate is 0 Hz and lost. A finite rate keeps the lost flag it was given.
        XCTAssertEqual(TapCadenceSnapshot(measuredHz: .nan, lost: true).word, TapCadenceSnapshot.lostBit)
        XCTAssertEqual(TapCadenceSnapshot(measuredHz: .nan, lost: false).word, TapCadenceSnapshot.lostBit)
        XCTAssertEqual(TapCadenceSnapshot(measuredHz: .infinity, lost: false).word, TapCadenceSnapshot.lostBit)
        XCTAssertEqual(TapCadenceSnapshot(measuredHz: .infinity, lost: true).word, TapCadenceSnapshot.lostBit)
        XCTAssertEqual(TapCadenceSnapshot(measuredHz: -.infinity, lost: false).word, TapCadenceSnapshot.lostBit)
        XCTAssertEqual(TapCadenceSnapshot(measuredHz: -5, lost: false).word, 0)
        let huge = TapCadenceSnapshot(measuredHz: 1e12, lost: true)
        XCTAssertEqual(huge.word & TapCadenceSnapshot.milliHzMask, TapCadenceSnapshot.milliHzMask)
        XCTAssertTrue(TapCadenceSnapshot(word: huge.word).lost)
        XCTAssertEqual(TapCadenceSnapshot.lostBit & TapCadenceSnapshot.milliHzMask, 0, "lost bit is outside the Hz field")

        // `matches` uses the C++ cadence-window door.
        XCTAssertTrue(TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false).matches(StreamFormat.cdRate))
        XCTAssertFalse(TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: true).matches(StreamFormat.cdRate))
        XCTAssertFalse(TapCadenceSnapshot(measuredHz: StreamFormat.dvdRate, lost: false).matches(StreamFormat.cdRate))
        XCTAssertFalse(TapCadenceSnapshot.unknown.matches(StreamFormat.cdRate), "unknown cadence is not TAP IO")
        XCTAssertFalse(TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false).matches(0))
        XCTAssertFalse(TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false).matches(.nan))
    }

    func testTapGridVoteParksHogNotJump() {
        for skipped in [false, true] {
            for lost in [false, true] {
                for hz in [0.0, 7_999.0, 8_000.0, StreamFormat.cdRate, StreamFormat.dvdRate, 96_000.0] {
                    let want = skipped && !lost && hz >= StreamFormat.minRate
                    XCTAssertEqual(
                        quantap_tap_grid_should_park_confirm(
                            skipped ? 1 : 0,
                            lost ? 1 : 0,
                            hz
                        ) != 0,
                        want,
                        "skip=\(skipped) lost=\(lost) hz=\(hz)"
                    )
                }
            }
        }
    }

    func testTapHuntGridVotesMixWithoutPackingOldPipe() {
        let huntPaths: [Int32] = [
            Int32(quantapTapHuntPathPackAndVote),
            Int32(quantapTapHuntPathHuntVoteOnly),
            Int32(quantapTapHuntPathSkip),
        ]
        XCTAssertEqual(huntPaths.count, 3)
        XCTAssertEqual(
            quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.cdRate, StreamFormat.cdRate, 0),
            Int32(quantapTapHuntPathPackAndVote)
        )
        XCTAssertEqual(
            quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.dvdRate, 0),
            Int32(quantapTapHuntPathHuntVoteOnly),
            "48 TAP vs leftover 44.1 pack must vote hunt confirm"
        )
        XCTAssertEqual(
            quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.cdRate, StreamFormat.dvdRate, 0),
            Int32(quantapTapHuntPathSkip),
            "hog 48 vs file 44.1 must not vote"
        )
        XCTAssertEqual(
            quantap_tap_hunt_grid_path(StreamFormat.dvdRate, StreamFormat.dvdRate, StreamFormat.dvdRate, 0),
            Int32(quantapTapHuntPathPackAndVote)
        )
        XCTAssertEqual(
            quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.cdRate, 0),
            Int32(quantapTapHuntPathSkip),
            "TAP still at old pack Hz must mute/drop — no leftover 44.1 downstream"
        )
        XCTAssertTrue(quantap_tap_hunt_pack_disagrees_mix(StreamFormat.cdRate, StreamFormat.dvdRate) != 0)
        XCTAssertFalse(quantap_tap_hunt_pack_disagrees_mix(StreamFormat.cdRate, StreamFormat.cdRate) != 0)
        XCTAssertEqual(
            quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.dvdRate, 1),
            Int32(quantapTapHuntPathSkip)
        )
        XCTAssertEqual(
            quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.dvdRate, 0, 0),
            Int32(quantapTapHuntPathSkip),
            "unknown cadence may pack; it must not vote"
        )
        XCTAssertEqual(
            quantap_tap_hunt_grid_path(StreamFormat.cdRate, 96_000, 88_200, 0),
            Int32(quantapTapHuntPathHuntVoteOnly),
            "pack-lag settle: measured matches neither → early grid vote"
        )
        XCTAssertEqual(
            quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.cdRate, 88_200, 0),
            Int32(quantapTapHuntPathSkip),
            "pack==mix wrongHz is Start-hog style skip — not settle vote"
        )
        XCTAssertNotEqual(quantap_tap_hunt_should_pack(Int32(quantapTapHuntPathPackAndVote)), 0)
        XCTAssertEqual(quantap_tap_hunt_should_pack(Int32(quantapTapHuntPathHuntVoteOnly)), 0)
        XCTAssertEqual(quantap_tap_hunt_should_pack(Int32(quantapTapHuntPathSkip)), 0)
        for from in huntPaths {
            for to in huntPaths {
                let want = from != to && to == Int32(quantapTapHuntPathHuntVoteOnly)
                XCTAssertEqual(quantap_tap_hunt_should_reset_confirm(from, to) != 0, want, "\(from) → \(to)")
                XCTAssertEqual(quantap_tap_hunt_should_clear_sticky_modified(from, to) != 0, want, "clear sticky \(from) → \(to)")
            }
        }
        for path in huntPaths {
            XCTAssertEqual(
                quantap_tap_hunt_sticky_modified(path) != 0,
                path != Int32(quantapTapHuntPathSkip),
                "stickyModified \(path) — vote-only dirty fuels rate-scaled modified streak"
            )
        }
        XCTAssertTrue(
            quantap_tap_hunt_should_clear_sticky_modified_on_hunt_arm() != 0,
            "park/step arm must clear leftover sticky modified"
        )
    }
}

extension CaptureTCCTests {
    func testHALBufferProbeLine() {
        XCTAssertEqual(
            HALBufferProbe.line(
                side: "tap",
                rate: 192_000,
                requested: 2_048,
                granted: 2_048,
                minimum: 128,
                maximum: 4_096,
                status: "0"
            ),
            "hal-buf tap rate=192000 req=2048 granted=2048 range=[128,4096] status=0"
        )
        XCTAssertEqual(
            HALBufferProbe.line(
                side: "dac",
                rate: 44_100.4,
                requested: 512,
                granted: 256,
                minimum: 14,
                maximum: 512,
                status: "-10863"
            ),
            "hal-buf dac rate=44100 req=512 granted=256 range=[14,512] status=-10863"
        )
        XCTAssertEqual(
            HALBufferProbe.line(
                side: "dac",
                rate: 44_100.5,
                requested: 512,
                granted: 512,
                minimum: 14,
                maximum: 4_096,
                status: "0"
            ),
            "hal-buf dac rate=44101 req=512 granted=512 range=[14,4096] status=0"
        )
        XCTAssertEqual(
            HALBufferProbe.line(
                side: "tap",
                rate: .nan,
                requested: 0,
                granted: 0,
                minimum: 0,
                maximum: 0,
                status: "noset"
            ),
            "hal-buf tap rate=0 req=0 granted=0 range=[0,0] status=noset"
        )
        XCTAssertEqual(
            HALBufferProbe.line(
                side: "dac",
                rate: .infinity,
                requested: 512,
                granted: 512,
                minimum: 1,
                maximum: 4_096,
                status: "0"
            ),
            "hal-buf dac rate=0 req=512 granted=512 range=[1,4096] status=0"
        )
        XCTAssertEqual(
            HALBufferProbe.line(
                side: "dac",
                rate: -.infinity,
                requested: 512,
                granted: 512,
                minimum: 0,
                maximum: 0,
                status: "1852797029"
            ),
            "hal-buf dac rate=0 req=512 granted=512 range=[0,0] status=1852797029"
        )
        XCTAssertEqual(
            HALBufferProbe.line(
                side: "tap",
                rate: -StreamFormat.cdRate,
                requested: 512,
                granted: 1_024,
                minimum: 0,
                maximum: 0,
                status: "0"
            ),
            "hal-buf tap rate=0 req=512 granted=1024 range=[0,0] status=0"
        )
        XCTAssertEqual(
            HALBufferProbe.line(
                side: "dac",
                rate: 1e20,
                requested: 4_096,
                granted: 4_096,
                minimum: 128,
                maximum: 4_096,
                status: "0"
            ),
            "hal-buf dac rate=0 req=4096 granted=4096 range=[128,4096] status=0"
        )
    }

    func testHALIOPeriodGrowsWithSampleRate() {
        XCTAssertEqual(HALIOPeriod.bufferFrames(for: StreamFormat.cdRate), 512)
        XCTAssertEqual(HALIOPeriod.bufferFrames(for: StreamFormat.dvdRate), 512)
        XCTAssertEqual(HALIOPeriod.bufferFrames(for: 88_200), 1_024)
        XCTAssertEqual(HALIOPeriod.bufferFrames(for: 96_000), 1_024)
        XCTAssertEqual(HALIOPeriod.bufferFrames(for: 176_400), 2_048)
        XCTAssertEqual(HALIOPeriod.bufferFrames(for: 192_000), 2_048)
        XCTAssertEqual(HALIOPeriod.bufferFrames(for: TapIOBuffer.pinRate), TapIOBuffer.pinFrames)
        for hostile in [Double.nan, .infinity, -.infinity, 0, -StreamFormat.dvdRate] {
            XCTAssertEqual(HALIOPeriod.bufferFrames(for: hostile), 512, "\(hostile) floors to minRate, never traps")
        }
        XCTAssertEqual(TapIOBuffer.readQuantum(liveHz: StreamFormat.cdRate), 512)
        XCTAssertEqual(TapIOBuffer.readQuantum(liveHz: 8_000), 512)
        XCTAssertEqual(TapIOBuffer.readQuantum(liveHz: 0), TapIOBuffer.readQuantum(liveHz: 8_000))
        XCTAssertEqual(TapIOBuffer.readQuantum(liveHz: .nan), TapIOBuffer.readQuantum(liveHz: 8_000))
        XCTAssertEqual(TapIOBuffer.readQuantum(liveHz: .infinity), TapIOBuffer.readQuantum(liveHz: 8_000))
        XCTAssertEqual(TapIOBuffer.readQuantum(liveHz: -.infinity), TapIOBuffer.readQuantum(liveHz: 8_000))
        XCTAssertFalse(TapIOBuffer.mayConsume(queuedFrames: 511, liveHz: .nan))
        XCTAssertTrue(TapIOBuffer.mayConsume(queuedFrames: 512, liveHz: 0))
        XCTAssertEqual(HALIOPeriod.bufferFrames(for: 352_800), 4_096)
        XCTAssertEqual(HALIOPeriod.bufferFrames(for: 384_000), 4_096)
        XCTAssertEqual(HALIOPeriod.mixHopBufferRate(have: StreamFormat.cdRate, want: 192_000), 192_000)
        XCTAssertEqual(HALIOPeriod.mixHopBufferRate(have: 192_000, want: StreamFormat.cdRate), 192_000)
        XCTAssertEqual(HALIOPeriod.mixHopBufferRate(have: 0, want: 192_000), 192_000)
        XCTAssertEqual(HALIOPeriod.bufferFrames(for: HALIOPeriod.mixHopBufferRate(have: StreamFormat.cdRate, want: 192_000)), 2_048)
    }

    func testSameClockJoinAlreadyLiveDoesNotRepairStuckMixClock() {
        XCTAssertTrue(
            quantap_same_clock_join_should_idle(
                Int32(quantapNativeKindUnchanged),
                1,
                0,
                1,
                1
            ) != 0,
            "hand-skip mix Get 48 bounce must idle"
        )
        XCTAssertTrue(
            NativeCommit.shouldReclockMix(
                kind: .unchanged,
                nativeRate: StreamFormat.cdRate,
                mixRate: StreamFormat.dvdRate
            ),
            "a genuine stuck NominalSampleRate is still a mix reclock"
        )
        XCTAssertFalse(
            quantap_same_clock_join_should_idle(
                Int32(quantapNativeKindUnchanged),
                1,
                0,
                1,
                0
            ) != 0,
            "Start hog leftover mix 48 is not alreadyLive — commit may shouldReclockMix"
        )
    }

    func testSameClockJoinIdlesUnchangedArmedTap() {
        XCTAssertFalse(quantap_same_clock_join_may_reset_grid_ramp() != 0)
        var seen: Set<Bool> = []
        for kind in NativeCommitKind.allCases {
            for armed in [false, true] {
                for mixOK in [false, true] {
                    for packed in [false, true] {
                        for alreadyLive in [false, true] {
                            let idle = quantap_same_clock_join_should_idle(
                                policyCode(kind),
                                armed ? 1 : 0,
                                mixOK ? 1 : 0,
                                packed ? 1 : 0,
                                alreadyLive ? 1 : 0
                            ) != 0
                            let want = kind != .rateChanged && armed && packed
                                && (mixOK || alreadyLive)
                            XCTAssertEqual(idle, want, "kind=\(kind) armed=\(armed) mix=\(mixOK) packed=\(packed) live=\(alreadyLive)")
                            seen.insert(idle)
                        }
                    }
                }
            }
        }
        XCTAssertEqual(seen, [false, true])
        XCTAssertEqual(NativeCommitKind.allCases.count, 3)
        XCTAssertTrue(
            quantap_same_clock_join_should_idle(
                Int32(quantapNativeKindUnchanged),
                1,
                1,
                1,
                0
            ) != 0,
            "44.1/24 → 44.1/24 with TAP IO live must not push DSP"
        )
        XCTAssertFalse(
            quantap_same_clock_join_should_idle(
                Int32(quantapNativeKindUnchanged),
                0,
                1,
                1,
                0
            ) != 0,
            "first native log still arms TAP"
        )
        XCTAssertFalse(
            quantap_same_clock_join_should_idle(
                Int32(quantapNativeKindUnchanged),
                1,
                0,
                1,
                0
            ) != 0,
            "Start hog leftover mix 48 vs file 44.1 is still a mix reclock"
        )
        XCTAssertTrue(
            quantap_same_clock_join_should_idle(
                Int32(quantapNativeKindUnchanged),
                1,
                0,
                1,
                1
            ) != 0,
            "hand skip at the same clock: mix Get 48 bounce must not mute-drain"
        )
        XCTAssertTrue(
            quantap_same_clock_join_should_idle(
                Int32(quantapNativeKindDepthOnly),
                1,
                1,
                1,
                1
            ) != 0,
            "16↔24 at same Hz with held pipe must not Stop Local DAC"
        )
        XCTAssertFalse(quantap_same_clock_join_should_idle(Int32(quantapNativeKindRateChanged), 1, 0, 0, 1) != 0)
        XCTAssertFalse(
            quantap_same_clock_join_should_idle(
                Int32(quantapNativeKindUnchanged),
                1,
                1,
                0,
                1
            ) != 0,
            "same clock with a packed-pipe miss still rebuilds handoff"
        )
    }
}
