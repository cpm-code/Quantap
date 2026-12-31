import CoreAudio
import os
@testable import Quantap
import Testing

extension CaptureTCCTests {
    @Test func tapBufferLineStaysQueuedVersusLive() {
        let live = TapBufferLine.caption(holding: false, queuedSeconds: 0.18, targetSeconds: 0.05)
        #expect(live.contains("queued"), "\(live)")
        #expect(live.contains("live"), "\(live)")
        #expect(!(live.contains("8s cap")), "\(live)")
        #expect(!(live.contains("DSP")), "\(live)")
        let parked = TapBufferLine.caption(holding: true, queuedSeconds: 3.2, targetSeconds: 0.05)
        #expect(parked.contains("buffered"), "\(parked)")
        #expect(!(parked.contains("8s cap")), "\(parked)")
        #expect(!(parked.contains("queued")), "\(parked)")
        let filled = TapBufferLine.caption(holding: false, queuedSeconds: 0.24, targetSeconds: 0.24)
        #expect(filled.contains("queued"), "\(filled)")
        #expect(filled.contains("live"), "\(filled)")
    }

    @Test func tapCadenceSnapshotPacksThePairIntoOneWord() {
        let live = TapCadenceSnapshot(measuredHz: 44_100.25, lost: false)
        #expect(TapCadenceSnapshot(word: live.word) == live)
        let lost = TapCadenceSnapshot(measuredHz: 96_000, lost: true)
        #expect(TapCadenceSnapshot(word: lost.word) == lost)
        #expect(live.word != TapCadenceSnapshot(measuredHz: 44_100.25, lost: true).word)
        #expect(TapCadenceSnapshot.unknown == TapCadenceSnapshot(word: 0))
        #expect(TapCadenceSnapshot.unknown.word == 0)

        // Milli-Hz keeps sub-Hz cadence (the window compares within a tolerance).
        let fine = TapCadenceSnapshot(measuredHz: 48_000.0005, lost: false)
        #expect(abs((TapCadenceSnapshot(word: fine.word).measuredHz) - 48_000.001) <= 1e-9)

        // A non-finite rate is 0 Hz and lost. A finite rate keeps the lost flag it was given.
        #expect(TapCadenceSnapshot(measuredHz: .nan, lost: true).word == TapCadenceSnapshot.lostBit)
        #expect(TapCadenceSnapshot(measuredHz: .nan, lost: false).word == TapCadenceSnapshot.lostBit)
        #expect(TapCadenceSnapshot(measuredHz: .infinity, lost: false).word == TapCadenceSnapshot.lostBit)
        #expect(TapCadenceSnapshot(measuredHz: .infinity, lost: true).word == TapCadenceSnapshot.lostBit)
        #expect(TapCadenceSnapshot(measuredHz: -.infinity, lost: false).word == TapCadenceSnapshot.lostBit)
        #expect(TapCadenceSnapshot(measuredHz: -5, lost: false).word == 0)
        let huge = TapCadenceSnapshot(measuredHz: 1e12, lost: true)
        #expect(huge.word & TapCadenceSnapshot.milliHzMask == TapCadenceSnapshot.milliHzMask)
        #expect(TapCadenceSnapshot(word: huge.word).lost)
        #expect(TapCadenceSnapshot.lostBit & TapCadenceSnapshot.milliHzMask == 0, "lost bit is outside the Hz field")

        // `matches` uses the C++ cadence-window bridge.
        #expect(TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false).matches(StreamFormat.cdRate))
        #expect(!(TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: true).matches(StreamFormat.cdRate)))
        #expect(!(TapCadenceSnapshot(measuredHz: StreamFormat.dvdRate, lost: false).matches(StreamFormat.cdRate)))
        #expect(!(TapCadenceSnapshot.unknown.matches(StreamFormat.cdRate)), "unknown cadence is not TAP IO")
        #expect(!(TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false).matches(0)))
        #expect(!(TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false).matches(.nan)))
    }

    @Test func tapGridVoteParksHogNotJump() {
        for skipped in [false, true] {
            for lost in [false, true] {
                for hz in [0.0, 7_999.0, 8_000.0, StreamFormat.cdRate, StreamFormat.dvdRate, 96_000.0] {
                    let want = skipped && !lost && hz >= StreamFormat.minRate
                    #expect((quantap_tap_grid_should_park_confirm(
                        skipped ? 1 : 0,
                        lost ? 1 : 0,
                        hz
                    ) != 0) == want, "skip=\(skipped) lost=\(lost) hz=\(hz)")
                }
            }
        }
    }

    @Test func tapHuntGridVotesMixWithoutPackingOldPipe() {
        let huntPaths: [Int32] = [
            Int32(quantapTapHuntPathPackAndVote),
            Int32(quantapTapHuntPathHuntVoteOnly),
            Int32(quantapTapHuntPathSkip),
        ]
        #expect(huntPaths.count == 3)
        #expect(quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.cdRate, StreamFormat.cdRate, 0) == Int32(quantapTapHuntPathPackAndVote))
        #expect(quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.dvdRate, 0) == Int32(quantapTapHuntPathHuntVoteOnly), "48 TAP vs leftover 44.1 pack must vote hunt confirm")
        #expect(quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.cdRate, StreamFormat.dvdRate, 0) == Int32(quantapTapHuntPathSkip), "hog 48 vs file 44.1 must not vote")
        #expect(quantap_tap_hunt_grid_path(StreamFormat.dvdRate, StreamFormat.dvdRate, StreamFormat.dvdRate, 0) == Int32(quantapTapHuntPathPackAndVote))
        #expect(quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.cdRate, 0) == Int32(quantapTapHuntPathSkip), "TAP still at old pack Hz must mute/drop — no leftover 44.1 downstream")
        #expect(quantap_tap_hunt_pack_disagrees_mix(StreamFormat.cdRate, StreamFormat.dvdRate) != 0)
        #expect(!(quantap_tap_hunt_pack_disagrees_mix(StreamFormat.cdRate, StreamFormat.cdRate) != 0))
        #expect(quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.dvdRate, 1) == Int32(quantapTapHuntPathSkip))
        #expect(quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.dvdRate, 0, 0) == Int32(quantapTapHuntPathSkip), "unknown cadence may pack; it must not vote")
        #expect(quantap_tap_hunt_grid_path(StreamFormat.cdRate, 96_000, 88_200, 0) == Int32(quantapTapHuntPathHuntVoteOnly), "pack-lag settle: measured matches neither → early grid vote")
        #expect(quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.cdRate, 88_200, 0) == Int32(quantapTapHuntPathSkip), "pack==mix wrongHz is Start-hog style skip — not settle vote")
        for from in huntPaths {
            for to in huntPaths {
                let want = from != to && to == Int32(quantapTapHuntPathHuntVoteOnly)
                #expect((quantap_tap_hunt_should_reset_confirm(from, to) != 0) == want, "\(from) → \(to)")
            }
        }
    }
}

extension CaptureTCCTests {
    @Test func hALIOPeriodGrowsWithSampleRate() {
        #expect(HALIOPeriod.bufferFrames(for: StreamFormat.cdRate) == 512)
        #expect(HALIOPeriod.bufferFrames(for: StreamFormat.dvdRate) == 512)
        #expect(HALIOPeriod.bufferFrames(for: 88_200) == 1_024)
        #expect(HALIOPeriod.bufferFrames(for: 96_000) == 1_024)
        #expect(HALIOPeriod.bufferFrames(for: 176_400) == 2_048)
        #expect(HALIOPeriod.bufferFrames(for: 192_000) == 2_048)
        #expect(HALIOPeriod.bufferFrames(for: TapIOBuffer.pinRate) == TapIOBuffer.pinFrames)
        for hostile in [Double.nan, .infinity, -.infinity, 0, -StreamFormat.dvdRate] {
            #expect(HALIOPeriod.bufferFrames(for: hostile) == 512, "\(hostile) floors to minRate, never traps")
        }
        #expect(TapIOBuffer.readQuantum(liveHz: StreamFormat.cdRate) == 512)
        #expect(TapIOBuffer.readQuantum(liveHz: 8_000) == 512)
        #expect(TapIOBuffer.readQuantum(liveHz: 0) == TapIOBuffer.readQuantum(liveHz: 8_000))
        #expect(TapIOBuffer.readQuantum(liveHz: .nan) == TapIOBuffer.readQuantum(liveHz: 8_000))
        #expect(TapIOBuffer.readQuantum(liveHz: .infinity) == TapIOBuffer.readQuantum(liveHz: 8_000))
        #expect(TapIOBuffer.readQuantum(liveHz: -.infinity) == TapIOBuffer.readQuantum(liveHz: 8_000))
        #expect(!(TapIOBuffer.mayConsume(queuedFrames: 511, liveHz: .nan)))
        #expect(TapIOBuffer.mayConsume(queuedFrames: 512, liveHz: 0))
        #expect(HALIOPeriod.bufferFrames(for: 352_800) == 4_096)
        #expect(HALIOPeriod.bufferFrames(for: 384_000) == 4_096)
        #expect(HALIOPeriod.mixHopBufferRate(have: StreamFormat.cdRate, want: 192_000) == 192_000)
        #expect(HALIOPeriod.mixHopBufferRate(have: 192_000, want: StreamFormat.cdRate) == 192_000)
        #expect(HALIOPeriod.mixHopBufferRate(have: 0, want: 192_000) == 192_000)
        #expect(HALIOPeriod.bufferFrames(for: HALIOPeriod.mixHopBufferRate(have: StreamFormat.cdRate, want: 192_000)) == 2_048)
    }

    @Test func sameClockJoinAlreadyLiveDoesNotRepairStuckMixClock() {
        #expect(quantap_same_clock_join_should_idle(
            Int32(quantapNativeKindUnchanged),
            1,
            0,
            1,
            1
        ) != 0, "hand-skip mix Get 48 bounce must idle")
        #expect(NativeCommit.shouldReclockMix(
            kind: .unchanged,
            nativeRate: StreamFormat.cdRate,
            mixRate: StreamFormat.dvdRate
        ), "a genuine stuck NominalSampleRate is still a mix reclock")
        #expect(!(quantap_same_clock_join_should_idle(
            Int32(quantapNativeKindUnchanged),
            1,
            0,
            1,
            0
        ) != 0), "Start hog leftover mix 48 is not alreadyLive — commit may shouldReclockMix")
    }

    @Test func sameClockJoinIdlesUnchangedArmedTap() {
        #expect(!(quantap_same_clock_join_may_reset_grid_ramp() != 0))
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
                            #expect(idle == want, "kind=\(kind) armed=\(armed) mix=\(mixOK) packed=\(packed) live=\(alreadyLive)")
                            seen.insert(idle)
                        }
                    }
                }
            }
        }
        #expect(seen == [false, true])
        #expect(NativeCommitKind.allCases.count == 3)
        #expect(quantap_same_clock_join_should_idle(
            Int32(quantapNativeKindUnchanged),
            1,
            1,
            1,
            0
        ) != 0, "44.1/24 → 44.1/24 with TAP IO live must not push DSP")
        #expect(!(quantap_same_clock_join_should_idle(
            Int32(quantapNativeKindUnchanged),
            0,
            1,
            1,
            0
        ) != 0), "first native log still arms TAP")
        #expect(!(quantap_same_clock_join_should_idle(
            Int32(quantapNativeKindUnchanged),
            1,
            0,
            1,
            0
        ) != 0), "Start hog leftover mix 48 vs file 44.1 is still a mix reclock")
        #expect(quantap_same_clock_join_should_idle(
            Int32(quantapNativeKindUnchanged),
            1,
            0,
            1,
            1
        ) != 0, "hand skip at the same clock: mix Get 48 bounce must not mute-drain")
        #expect(quantap_same_clock_join_should_idle(
            Int32(quantapNativeKindDepthOnly),
            1,
            1,
            1,
            1
        ) != 0, "16↔24 at same Hz with held pipe must not Stop Local DAC")
        #expect(!(quantap_same_clock_join_should_idle(Int32(quantapNativeKindRateChanged), 1, 0, 0, 1) != 0))
        #expect(!(quantap_same_clock_join_should_idle(
            Int32(quantapNativeKindUnchanged),
            1,
            1,
            0,
            1
        ) != 0), "same clock with a packed-pipe miss still rebuilds handoff")
    }
}
