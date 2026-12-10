import CoreAudio
import os
@testable import Quantap
import XCTest

extension CaptureTCCTests {
    func testClockDomainUnderrunFadesSameClockGap() {
        XCTAssertEqual(ClockDomainUnderrunAction.allCases.count, 2)
        XCTAssertEqual(ClockDomainUnderrunAction.allCases, [.none, .fadeToZero])
        XCTAssertEqual(ClockDomainUnderrun.outFrames, MixHuntFade.outFrames)
        XCTAssertEqual(ClockDomainUnderrun.inFrames, MixHuntFade.inFrames)
        XCTAssertEqual(ClockDomainUnderrun.fadeOutFrames(sampleRate: StreamFormat.cdRate), MixHuntFade.outFrames)
        XCTAssertEqual(ClockDomainUnderrun.fadeOutFrames(sampleRate: 192_000), MixHuntFade.outFrames)
        XCTAssertEqual(ClockDomainUnderrun.fadeInFrames(sampleRate: StreamFormat.cdRate), MixHuntFade.inFrames)
        XCTAssertEqual(ClockDomainUnderrun.fadeInFrames(sampleRate: 192_000), MixHuntFade.inFrames)
        XCTAssertEqual(
            ClockDomainUnderrun.fadeFrames(seconds: 0.06, sampleRate: 7_999),
            ClockDomainUnderrun.fadeFrames(seconds: 0.06, sampleRate: StreamFormat.minRate),
            "sub-floor still sizes a fade"
        )
        XCTAssertEqual(
            ClockDomainUnderrun.fadeFrames(seconds: 0.06, sampleRate: .nan),
            ClockDomainUnderrun.fadeFrames(seconds: 0.06, sampleRate: StreamFormat.minRate)
        )
        XCTAssertEqual(
            ClockDomainUnderrun.fadeFrames(seconds: 0, sampleRate: StreamFormat.cdRate),
            1,
            "zero seconds is one frame, not a divide-by-zero"
        )
        XCTAssertEqual(ClockDomainUnderrun.fadeFrames(seconds: .nan, sampleRate: StreamFormat.cdRate), 1)
        var seen: Set<ClockDomainUnderrunAction> = []
        for preRoll in [false, true] {
            for want in [0, 512] {
                for got in [-1, 0, 100, 255, 256, 511, 512] {
                    for streak in [0, 2, 3] {
                        let action = ClockDomainUnderrun.action(gotFrames: got, wantFrames: want, streak: streak, preRollMet: preRoll)
                        seen.insert(action)
                        let expected: ClockDomainUnderrunAction = {
                            guard preRoll, want > 0, got < want, streak >= ClockDomainPreRoll.underrunStreakBeforeRebuffer else {
                                return .none
                            }
                            return .fadeToZero
                        }()
                        XCTAssertEqual(action, expected, "got=\(got) want=\(want) streak=\(streak) pre=\(preRoll)")
                    }
                }
            }
        }
        XCTAssertEqual(seen, Set(ClockDomainUnderrunAction.allCases))
        XCTAssertTrue(ClockDomainUnderrun.shouldTaperLeftover(gotFrames: 500, wantFrames: 512, preRollMet: true))
        XCTAssertEqual(
            ClockDomainUnderrun.action(
                gotFrames: 500,
                wantFrames: 512,
                streak: 0,
                preRollMet: true
            ),
            .none,
            "live hitch leftover must not duck"
        )
        XCTAssertEqual(
            ClockDomainUnderrun.action(
                gotFrames: 511,
                wantFrames: 512,
                streak: 0,
                preRollMet: true
            ),
            .none,
            "almost-full hitch must not fade live play"
        )
        XCTAssertEqual(
            ClockDomainUnderrun.action(
                gotFrames: 0,
                wantFrames: 512,
                streak: 0,
                preRollMet: true
            ),
            .none,
            "first empty hitch must not fade"
        )
        XCTAssertTrue(
            ClockDomainUnderrun.shouldTaperLeftover(gotFrames: 100, wantFrames: 512, preRollMet: true),
            "ring drain leftover is the hard end"
        )
        XCTAssertTrue(ClockDomainUnderrun.shouldTaperLeftover(gotFrames: 256, wantFrames: 512, preRollMet: true))
        XCTAssertTrue(ClockDomainUnderrun.shouldTaperLeftover(gotFrames: 511, wantFrames: 512, preRollMet: true))
        XCTAssertFalse(ClockDomainUnderrun.shouldTaperLeftover(gotFrames: 0, wantFrames: 512, preRollMet: true))
        XCTAssertFalse(ClockDomainUnderrun.shouldTaperLeftover(gotFrames: 512, wantFrames: 512, preRollMet: true))
        XCTAssertFalse(ClockDomainUnderrun.shouldTaperLeftover(gotFrames: 100, wantFrames: 512, preRollMet: false))
        XCTAssertEqual(
            ClockDomainUnderrun.action(
                gotFrames: 512,
                wantFrames: 512,
                streak: 0,
                preRollMet: true
            ),
            .none,
            "full slice is live play — TAP zeros are not a skip"
        )
        XCTAssertEqual(ClockDomainUnderrun.fadeApplyFrames(gotFrames: 100, wantFrames: 512), 100)
        XCTAssertEqual(ClockDomainUnderrun.fadeApplyFrames(gotFrames: 500, wantFrames: 512), 500)
        XCTAssertEqual(ClockDomainUnderrun.fadeApplyFrames(gotFrames: 512, wantFrames: 512), 512)
        XCTAssertFalse(ClockDomainUnderrun.isPackedSilence(bytes: nil, count: 4))
        XCTAssertFalse(ClockDomainUnderrun.isPackedSilence(bytes: nil, count: 0))
        let zeros: [UInt8] = [0, 0, 0, 0]
        zeros.withUnsafeBytes { buf in
            XCTAssertTrue(ClockDomainUnderrun.isPackedSilence(bytes: buf.baseAddress, count: 4))
            XCTAssertFalse(ClockDomainUnderrun.isPackedSilence(bytes: buf.baseAddress, count: 0))
        }
        let click: [UInt8] = [0, 0, 1, 0]
        click.withUnsafeBytes { buf in
            XCTAssertFalse(ClockDomainUnderrun.isPackedSilence(bytes: buf.baseAddress, count: 4))
        }
        let fadeFrames = ClockDomainUnderrun.fadeOutFrames(sampleRate: StreamFormat.cdRate)
        XCTAssertEqual(quantap_dac_gain_at(1, 0, Int32(fadeFrames), Int32(fadeFrames - 1)), 0, accuracy: 1e-15)
        XCTAssertGreaterThan(quantap_dac_gain_at(1, 0, Int32(fadeFrames), 0), 0)
        let fadeInFrames = ClockDomainUnderrun.fadeInFrames(sampleRate: StreamFormat.cdRate)
        XCTAssertEqual(quantap_dac_gain_at(0, 1, Int32(fadeInFrames), Int32(fadeInFrames - 1)), 1, accuracy: 1e-15)
        XCTAssertEqual(ClockDomainUnderrun.fadeInHoldSeconds, 0)
        XCTAssertLessThan(
            ClockDomainUnderrun.fadeInHoldFrames(sampleRate: StreamFormat.cdRate),
            MixHuntFade.inAfterHoldFrames,
            "new-file mute hold is stop/start"
        )
        XCTAssertEqual(
            ClockDomainUnderrun.fadeInHoldFrames(sampleRate: StreamFormat.cdRate),
            1,
            "0 s still sizes one frame so the first full slice may fade in"
        )
        XCTAssertEqual(
            ClockDomainUnderrun.fadeInHoldFrames(sampleRate: .nan),
            ClockDomainUnderrun.fadeInHoldFrames(sampleRate: StreamFormat.minRate)
        )
        XCTAssertEqual(
            ClockDomainUnderrun.lockMissGainEnd(action: .fadeToZero, gainStart: 1),
            0,
            "AppKit lock miss must still ramp this slice to zero"
        )
        XCTAssertEqual(ClockDomainUnderrun.lockMissGainEnd(action: .none, gainStart: 0.5), 0.5)
        let hold = ClockDomainUnderrun.fadeInHoldFrames(sampleRate: StreamFormat.cdRate)
        for full in [false, true] {
            for silent in [false, true] {
                for egressAccepting in [false, true] {
                    for fading in [false, true] {
                        for discarding in [false, true] {
                            for frames in [0, hold - 1, hold, hold + 1] {
                                XCTAssertEqual(
                                    ClockDomainUnderrun.mayFadeInAfterGap(
                                        gotFullSlice: full,
                                        packedSilent: silent,
                                        egressAccepting: egressAccepting,
                                        gapFading: fading,
                                        fullFrames: frames,
                                        sampleRate: StreamFormat.cdRate,
                                        discardingLeftover: discarding
                                    ),
                                    full && !silent && egressAccepting && fading && !discarding && frames >= hold,
                                    "full=\(full) silent=\(silent) acc=\(egressAccepting) fade=\(fading) drop=\(discarding) frames=\(frames)"
                                )
                            }
                        }
                    }
                }
            }
        }
        XCTAssertEqual(ClockDomainLeftoverDropAction.allCases.count, 2)
        XCTAssertEqual(ClockDomainLeftoverDropAction.allCases, [.none, .discard])
        let resumeNeed = ClockDomainUnderrun.leftoverDiscardAfterResumeFrames(sampleRate: StreamFormat.cdRate)
        // Frozen 44.1 kHz count from quantap_clock_domain_leftover_frames.
        XCTAssertEqual(resumeNeed, 10_397)
        XCTAssertGreaterThan(
            ClockDomainUnderrun.leftoverDiscardAfterResumeSeconds(sampleRate: StreamFormat.cdRate),
            Double(DSPLive.blockFrames) / StreamFormat.cdRate,
            "one DSP block still left leftover in the play ring"
        )
        XCTAssertEqual(
            ClockDomainUnderrun.leftoverDiscardAfterResumeFrames(sampleRate: .nan),
            ClockDomainUnderrun.leftoverDiscardAfterResumeFrames(sampleRate: StreamFormat.minRate)
        )
        var dropSeen: Set<ClockDomainLeftoverDropAction> = []
        for fading in [false, true] {
            for discarded in [-1, 0, resumeNeed - 1, resumeNeed, resumeNeed + 1] {
                for gain in [-1, 0, 0.0004, 0.0005, 0.001, 1, Float.nan] as [Float] {
                    let drop = ClockDomainUnderrun.leftoverDrop(
                        gapFading: fading,
                        gain: gain,
                        discardedAfterResumeFrames: discarded,
                        sampleRate: StreamFormat.cdRate
                    )
                    dropSeen.insert(drop)
                    let quiet = !gain.isFinite || gain < 0.0005
                    let expected: ClockDomainLeftoverDropAction = {
                        guard fading, quiet, discarded < resumeNeed else { return .none }
                        return .discard
                    }()
                    XCTAssertEqual(drop, expected, "fading=\(fading) discarded=\(discarded) gain=\(gain)")
                }
            }
        }
        XCTAssertEqual(dropSeen, Set(ClockDomainLeftoverDropAction.allCases))
        XCTAssertEqual(
            ClockDomainUnderrun.leftoverDrop(
                gapFading: true,
                gain: 0,
                discardedAfterResumeFrames: 0,
                sampleRate: StreamFormat.cdRate
            ),
            .discard,
            "after TAP starve fade, leftover old PCM must not sit in the play ring"
        )
        XCTAssertEqual(
            ClockDomainUnderrun.leftoverDrop(
                gapFading: true,
                gain: 1,
                discardedAfterResumeFrames: 0,
                sampleRate: StreamFormat.cdRate
            ),
            .none,
            "leftover still fading out must play through the ramp"
        )
        XCTAssertFalse(
            ClockDomainUnderrun.mayFadeInAfterGap(
                gotFullSlice: true,
                packedSilent: false,
                egressAccepting: true,
                gapFading: true,
                fullFrames: hold,
                sampleRate: StreamFormat.cdRate,
                discardingLeftover: true
            ),
            "leftover at gain 0 is not TAP resume"
        )
        XCTAssertTrue(
            ClockDomainUnderrun.mayFadeInAfterGap(
                gotFullSlice: true,
                packedSilent: false,
                egressAccepting: true,
                gapFading: true,
                fullFrames: hold,
                sampleRate: StreamFormat.cdRate,
                discardingLeftover: false
            ),
            "first full slice after leftover drop may fade in"
        )
    }
}

extension CaptureTCCTests {
    func testClockDomainFillSplitsDACFromLANLead() {
        let live = 0.05
        let slack = live + PCMRingBuffer.liveSlackSeconds
        let lan = HTTPStreamPace.lanLeadSeconds
        XCTAssertEqual(lan, 2.0)
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: live,
                lanLeadSeconds: lan,
                usesRemoteHTTP: true,
                forDAC: true
            ),
            slack,
            "LAN 2 s is not DAC latency"
        )
        XCTAssertEqual(ClockDomainFill.ceilingSeconds(liveTarget: live, lanLeadSeconds: lan, usesRemoteHTTP: true, forDAC: false), lan)
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: live,
                lanLeadSeconds: lan,
                usesRemoteHTTP: false,
                forDAC: false
            ),
            slack
        )
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: live,
                lanLeadSeconds: lan,
                usesRemoteHTTP: false,
                forDAC: true
            ),
            slack
        )
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: 0.05,
                lanLeadSeconds: lan,
                usesRemoteHTTP: true,
                forDAC: true
            ),
            ClockDomainFill.ceilingSeconds(
                liveTarget: 0.05,
                lanLeadSeconds: 99,
                usesRemoteHTTP: true,
                forDAC: true
            ),
            "DAC ceiling ignores LAN lead"
        )
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: 100,
                lanLeadSeconds: lan,
                usesRemoteHTTP: true,
                forDAC: false
            ),
            PCMRingBuffer.holdSeconds
        )
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: 0,
                lanLeadSeconds: lan,
                usesRemoteHTTP: false,
                forDAC: true
            ),
            PCMRingBuffer.minLiveSeconds + PCMRingBuffer.liveSlackSeconds
        )
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: -4,
                lanLeadSeconds: lan,
                usesRemoteHTTP: false,
                forDAC: true
            ),
            PCMRingBuffer.minLiveSeconds + PCMRingBuffer.liveSlackSeconds
        )
        XCTAssertEqual(ClockDomainFill.ceilingSeconds(liveTarget: .nan, lanLeadSeconds: lan, usesRemoteHTTP: true, forDAC: false), lan)
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: .infinity,
                lanLeadSeconds: lan,
                usesRemoteHTTP: true,
                forDAC: false
            ),
            lan
        )
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: live,
                lanLeadSeconds: .nan,
                usesRemoteHTTP: true,
                forDAC: false
            ),
            slack
        )
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: -.infinity,
                lanLeadSeconds: lan,
                usesRemoteHTTP: true,
                forDAC: false
            ),
            lan
        )
        XCTAssertEqual(ClockDomainFill.ceilingSeconds(liveTarget: live, lanLeadSeconds: 0, usesRemoteHTTP: true, forDAC: false), slack)
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: live,
                lanLeadSeconds: 0.1,
                usesRemoteHTTP: true,
                forDAC: false
            ),
            slack,
            "LAN lead below live slack is not a smaller HTTP ceiling"
        )
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: live,
                lanLeadSeconds: .infinity,
                usesRemoteHTTP: true,
                forDAC: false
            ),
            slack,
            "non-finite LAN lead is not a ceiling"
        )
        XCTAssertEqual(
            ClockDomainFill.ceilingSeconds(
                liveTarget: live,
                lanLeadSeconds: -.infinity,
                usesRemoteHTTP: true,
                forDAC: false
            ),
            slack
        )
        for http in [false, true] {
            for dac in [false, true] {
                let got = ClockDomainFill.ceilingSeconds(liveTarget: live, lanLeadSeconds: lan, usesRemoteHTTP: http, forDAC: dac)
                if dac {
                    XCTAssertEqual(got, slack, "http=\(http) dac=\(dac)")
                } else if http {
                    XCTAssertEqual(got, lan, "http=\(http) dac=\(dac)")
                } else {
                    XCTAssertEqual(got, slack, "http=\(http) dac=\(dac)")
                }
            }
        }
    }

    func testClockDomainPreRollMatchesLocalDACAndRejectsNonFinite() {
        XCTAssertEqual(KeepProveDelay.fadeFrames, MixHuntFade.inAfterHoldFrames)
        XCTAssertEqual(KeepProveDelay.fadeFrames, 2 * Int(quantapDSPSourceBlockFrames))
        XCTAssertEqual(
            KeepProveDelay.frames(sampleRate: StreamFormat.cdRate),
            Int(quantap_play_hold_samples(StreamFormat.cdRate)),
            "KeepProveDelay.frames = live play_hold"
        )
        XCTAssertEqual(ClockDomainPreRoll.waitPollSeconds, 0.008)
        XCTAssertEqual(ClockDomainPreRoll.waitPollSeconds * 1_000, 8, accuracy: 1e-9, "prose: 8 ms")
        XCTAssertEqual(FanoutPump.emptyPollFloorSeconds * 1_000, 2, accuracy: 1e-9, "prose: 2 ms")
        XCTAssertEqual(ClockDomainPreRoll.underrunStreakBeforeRebuffer, 3)
        XCTAssertEqual(ClockDomainPreRoll.clockRate(StreamFormat.cdRate), StreamFormat.cdRate)
        XCTAssertEqual(ClockDomainPreRoll.clockRate(7_999), StreamFormat.minRate)
        XCTAssertEqual(ClockDomainPreRoll.clockRate(.nan), StreamFormat.minRate)
        XCTAssertEqual(FanoutPump.maxChunkFrames, 1_024)
        XCTAssertEqual(FanoutPump.emptyPollFloorSeconds, 0.002)

        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512),
            Int(quantap_play_hold_samples(StreamFormat.cdRate)),
            "44.1 kHz DAC ring follows play hold (scrub+fade), above 4 × 512"
        )
        XCTAssertEqual(Int(quantap_preroll_samples(StreamFormat.cdRate)), 5 * 2_048)
        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(sampleRate: 8_000, ioProcFrames: 512),
            Int(quantap_play_hold_samples(StreamFormat.cdRate)),
            "sub-floor clocks size play hold at 44.1 kHz"
        )
        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(sampleRate: 7_999, ioProcFrames: 512),
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512),
            "below 44.1 kHz is not TAP IO"
        )
        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(sampleRate: 32_000, ioProcFrames: 512),
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512)
        )
        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(sampleRate: 0, ioProcFrames: 512),
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512)
        )
        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(sampleRate: .nan, ioProcFrames: 512),
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512)
        )
        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(sampleRate: -1, ioProcFrames: 512),
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512)
        )
        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(sampleRate: -.infinity, ioProcFrames: 512),
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512)
        )
        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: -8),
            Int(quantap_play_hold_samples(StreamFormat.cdRate))
        )
        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: 0),
            Int(quantap_play_hold_samples(StreamFormat.cdRate))
        )
        XCTAssertEqual(ClockDomainPreRoll.dacFrames(sampleRate: 192_000, ioProcFrames: 2_048), Int(quantap_play_hold_samples(192_000)))
        XCTAssertEqual(Int(quantap_preroll_samples(192_000)), 5 * 2_048)
        XCTAssertEqual(
            ClockDomainPreRoll.dacBytes(sampleRate: StreamFormat.cdRate, bytesPerFrame: 4, ioProcFrames: 512),
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512) * 4
        )
        XCTAssertEqual(
            ClockDomainPreRoll.dacBytes(sampleRate: StreamFormat.cdRate, bytesPerFrame: 0, ioProcFrames: 512),
            ClockDomainPreRoll.dacFrames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512)
        )

        XCTAssertEqual(
            ClockDomainPreRoll.waitAttempts(),
            max(40, Int((Double(MixHuntFade.inAfterHoldFrames) / StreamFormat.minRate * 3 / ClockDomainPreRoll.waitPollSeconds).rounded(.up)))
        )
        XCTAssertEqual(ClockDomainPreRoll.waitAttempts(pollSeconds: 0.008), ClockDomainPreRoll.waitAttempts())
        XCTAssertEqual(
            ClockDomainPreRoll.waitAttempts(pollSeconds: 0.001),
            max(40, Int((Double(MixHuntFade.inAfterHoldFrames) / StreamFormat.minRate * 3 / 0.001).rounded(.up)))
        )
        XCTAssertEqual(ClockDomainPreRoll.waitAttempts(pollSeconds: 0), ClockDomainPreRoll.waitAttempts())
        XCTAssertEqual(ClockDomainPreRoll.waitAttempts(pollSeconds: -1), ClockDomainPreRoll.waitAttempts())
        XCTAssertEqual(ClockDomainPreRoll.waitAttempts(pollSeconds: .nan), ClockDomainPreRoll.waitAttempts())
        XCTAssertEqual(ClockDomainPreRoll.waitAttempts(pollSeconds: .infinity), ClockDomainPreRoll.waitAttempts())
        XCTAssertEqual(ClockDomainPreRoll.waitAttempts(pollSeconds: -.infinity), ClockDomainPreRoll.waitAttempts())

        let rates: [Double] = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000]
        for rate in rates {
            let io = Int(HALIOPeriod.bufferFrames(for: rate))
            let frames = ClockDomainPreRoll.dacFrames(sampleRate: rate, ioProcFrames: io)
            XCTAssertGreaterThanOrEqual(frames, io * 4, "rate=\(rate)")
            XCTAssertGreaterThanOrEqual(frames, ClockDomainPreRoll.holdFrames(sampleRate: rate), "rate=\(rate)")
            XCTAssertEqual(frames % Int(quantapTapIOProcFrames), 0, "whole TAP IOProcs at \(rate)")
            let poll = FanoutPump.emptyPollSeconds(sampleRate: rate)
            XCTAssertEqual(poll, Double(io) / rate, accuracy: 0.000_000_1, "fanout empty is live-rate quantum at \(rate)")
            XCTAssertGreaterThanOrEqual(poll, FanoutPump.emptyPollFloorSeconds)
            XCTAssertEqual(io, Int(TapIOBuffer.readQuantum(liveHz: rate)))
            let liveQuantum = TapIOBuffer.readQuantum(liveHz: rate)
            if liveQuantum < TapIOBuffer.pinFrames {
                XCTAssertLessThan(poll, Double(TapIOBuffer.pinFrames) / rate, "must not wait for TAP pin fill at \(rate)")
            }
        }
        XCTAssertEqual(
            ClockDomainPreRoll.dacFrames(
                sampleRate: 8_000,
                ioProcFrames: Int(TapIOBuffer.readQuantum(liveHz: 8_000))
            ),
            ClockDomainPreRoll.dacFrames(
                sampleRate: StreamFormat.cdRate,
                ioProcFrames: Int(TapIOBuffer.readQuantum(liveHz: StreamFormat.cdRate))
            ),
            "sub-floor preroll is the 44.1 kHz lead"
        )
        XCTAssertEqual(FanoutPump.emptyPollSeconds(sampleRate: 0), FanoutPump.emptyPollSeconds(sampleRate: StreamFormat.cdRate))
        XCTAssertEqual(FanoutPump.emptyPollSeconds(sampleRate: 8_000), FanoutPump.emptyPollSeconds(sampleRate: StreamFormat.cdRate))
        XCTAssertEqual(FanoutPump.emptyPollSeconds(sampleRate: 32_000), FanoutPump.emptyPollSeconds(sampleRate: StreamFormat.cdRate))
        XCTAssertEqual(FanoutPump.emptyPollSeconds(sampleRate: .nan), FanoutPump.emptyPollSeconds(sampleRate: StreamFormat.cdRate))
        XCTAssertEqual(FanoutPump.emptyPollSeconds(sampleRate: -1), FanoutPump.emptyPollSeconds(sampleRate: StreamFormat.cdRate))
        XCTAssertEqual(
            FanoutPump.emptyPollSeconds(sampleRate: .infinity),
            FanoutPump.emptyPollSeconds(sampleRate: StreamFormat.cdRate)
        )
        XCTAssertEqual(
            FanoutPump.emptyPollSeconds(sampleRate: -.infinity),
            FanoutPump.emptyPollSeconds(sampleRate: StreamFormat.cdRate)
        )
    }
}
