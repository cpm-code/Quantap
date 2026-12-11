@testable import Quantap
import Testing

extension GridMixHuntTests {
    @Test func mayLockRequiresSlidingOnAndDepthAtCandidate() {
        let alive = TapCadenceSnapshot(measuredHz: StreamFormat.dvdRate, lost: false)
        #expect(GridMixHunt.lockConfirmNeeded(packHz: StreamFormat.dvdRate, candidateHz: StreamFormat.dvdRate) == Int(quantap_grid_ioproc_count(StreamFormat.dvdRate, Int32(quantapIOProcDialHuntWait))), "pack already at 48k: hunt-wait IOProcs")
        #expect(GridMixHunt.packMatchLockConfirmNeeded(candidateHz: StreamFormat.dvdRate) == Int(quantap_grid_ioproc_count(StreamFormat.dvdRate, Int32(quantapIOProcDialHuntWait))))
        #expect(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.dvdRate,
            cadence: alive,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        ), "slidingOn + depth24 at candidate may lock")
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.dvdRate,
            cadence: alive,
            slidingOn: false,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        )), "slidingOff must not lock")
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.dvdRate,
            cadence: alive,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 0
        )), "unresolved depth must not lock")
        let alive44 = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false)
        #expect(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: alive44,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        ), "mod+confirm0 no longer blocks mayPlay — slidingOn + depth only")
        #expect(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: alive44,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        ), "clean grid may lock")
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive,
            silent: false,
            candidateHz: StreamFormat.dvdRate,
            gridMayAbsorb: true
        ) == nil, "matched cadence is why=none until the window is off")
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive,
            silent: false,
            candidateHz: StreamFormat.dvdRate,
            gridMayAbsorb: true
        ) == nil, "matched cadence stays why=none")
    }

    @Test func downRateParkMayLockWithSlidingOnDespitePackLag() {
        let queenCad = TapCadenceSnapshot(measuredHz: 44_095, lost: false)
        #expect(GridMixHunt.isAliveAtCandidate(cadence: queenCad, candidateHz: StreamFormat.cdRate), "Queen: cadence at 44.1 candidate")
        #expect(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: queenCad,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 16
        ), "Queen: slidingOn + depth may lock while pack still 96k")
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: queenCad,
            slidingOn: false,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 16
        )), "Queen: slidingOff waits for grid or dwell step")
        let preCad = TapCadenceSnapshot(measuredHz: 96_000, lost: false)
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: preCad,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        )), "cadence mismatch must not lock even with slidingOn")
        #expect(GridMixHunt.skipPlayReason(
            cadence: preCad,
            silent: false,
            candidateHz: StreamFormat.cdRate,
            gridMayAbsorb: true
        ) == .wrongHz, "pre-cadence park is wrongHz — dwell does not run")
        let speakCad = TapCadenceSnapshot(measuredHz: 44_094, lost: false)
        #expect(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: speakCad,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        ), "Speak: 192→44.1 lock does not wait on pack rebuild")
        #expect(!huntShouldRejectAfterAlive(
            cadence: speakCad,
            candidateHz: StreamFormat.cdRate,
            silent: false,
            gridMayAbsorb: true
        ), "shouldRejectAfterAlive is hog park only — step is slidingOff dwell")
    }

    @Test func lockConfirmNeededRaisesFloorWhenPackLags() {
        let hunt96 = Int(quantap_grid_ioproc_count(96_000, Int32(quantapIOProcDialHuntWait)))
        #expect(GridMixHunt.lockConfirmNeeded(packHz: 0, candidateHz: 96_000) == hunt96, "unset pack uses the hunt-wait dial")
        #expect(GridMixHunt.lockConfirmNeeded(packHz: 7_999, candidateHz: 96_000) == hunt96, "sub-floor pack still reads the hunt-wait dial")
        #expect(GridMixHunt.lockConfirmNeeded(packHz: 96_000, candidateHz: 96_000) == hunt96)
        #expect(GridMixHunt.lockConfirmNeeded(packHz: StreamFormat.cdRate, candidateHz: 96_000) == hunt96, "pack lag uses the same hunt-wait dial")
        #expect(GridMixHunt.lockConfirmNeeded(packHz: 96_000, candidateHz: StreamFormat.cdRate) == Int(quantap_grid_ioproc_count(StreamFormat.cdRate, Int32(quantapIOProcDialHuntWait))), "down-rate seed uses the candidate family dial")
        #expect(GridMixHunt.lockConfirmNeeded(
            packHz: StreamFormat.cdRate, packBits: 16, candidateHz: StreamFormat.cdRate, candidateBits: 32
        ) == Int(quantap_grid_ioproc_count(StreamFormat.cdRate, Int32(quantapIOProcDialHuntWait))), "depth lag uses the same hunt-wait dial")
        #expect(Set(GridSession.huntRates).count == 6)
        for cand in GridSession.huntRates {
            let matchNeed = Int(quantap_grid_ioproc_count(cand, Int32(quantapIOProcDialHuntWait)))
            #expect(GridMixHunt.packMatchLockConfirmNeeded(candidateHz: cand) == matchNeed, "packMatchLockConfirmNeeded cand=\(cand)")
            for pack in GridSession.huntRates {
                #expect(GridMixHunt.lockConfirmNeeded(packHz: pack, candidateHz: cand) == matchNeed, "pack=\(pack) cand=\(cand) shares the hunt-wait dial")
            }
            #expect(GridMixHunt.lockConfirmNeeded(packHz: 0, candidateHz: cand) == matchNeed, "unset pack cand=\(cand)")
        }
        // Chrome / pack-lag confirmWindows stays 2; slidingOff dwell bar is rate-banded.
        #expect(AudioFormatAnalyzer.confirmWindows == 2)
        #expect(GridMixHunt.packLagLockConfirmNeeded == 2)
        #expect(GridMixHunt.slidingOffDwellWindows(candidateHz: StreamFormat.cdRate) == 2)
        #expect(GridMixHunt.slidingOffDwellWindows(candidateHz: 192_000) == 4)

        let alive = TapCadenceSnapshot(measuredHz: 96_000, lost: false)
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: 96_000,
            cadence: alive,
            slidingOn: false,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        )), "slidingOff must not lock even with pack lag")
        #expect(GridMixHunt.mayPlay(
            candidateHz: 96_000,
            cadence: alive,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        ), "slidingOn + depth locks at candidate — pack lag is post-lock gate")
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: 96_000,
            cadence: alive,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 0
        )), "unresolved depth must not lock")
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true,
            offGrid: true
        ) == .gridOff, "an off window at the candidate is gridOff")
    }

    @Test func packMatchLockConfirmIsFlatFourAtEveryRate() {
        #expect(AudioFormatAnalyzer.confirmWindows == 2)
        #expect(quantap_grid_hunt_play_windows(24) == 1)
        #expect(quantap_grid_hunt_play_windows(16) == 2)
        #expect(GridMixHunt.slidingOffDwellWindows(candidateHz: StreamFormat.cdRate) == 2)
        #expect(GridMixHunt.slidingOffDwellWindows(candidateHz: 96_000) == 3)
        #expect(GridMixHunt.slidingOffDwellWindows(candidateHz: 176_400) == 4)
        for cand in GridSession.huntRates {
            let need = Int(quantap_grid_ioproc_count(cand, Int32(quantapIOProcDialHuntWait)))
            #expect(GridMixHunt.lockConfirmNeeded(packHz: cand, candidateHz: cand) == need, "pack≈cand \(cand) → \(need)")
            #expect(GridMixHunt.lockConfirmNeeded(packHz: 0, candidateHz: cand) == need, "unset \(cand) → \(need)")
            #expect(need >= AudioFormatAnalyzer.confirmWindows, "\(cand) hunt-wait covers the grid confirm cap")
            let cadence = TapCadenceSnapshot(measuredHz: cand, lost: false)
            #expect(!(GridMixHunt.mayPlay(
                candidateHz: cand,
                cadence: cadence,
                slidingOn: false,
                silent: false,
                gridMayAbsorb: true,
                depthFoldedBits: 24
            )), "\(cand) slidingOff must not lock")
            #expect(GridMixHunt.mayPlay(
                candidateHz: cand,
                cadence: cadence,
                slidingOn: true,
                silent: false,
                gridMayAbsorb: true,
                depthFoldedBits: 24
            ), "\(cand) slidingOn + depth locks at candidate")
            #expect(GridMixHunt.lockConfirmNeeded(
                packHz: cand == StreamFormat.cdRate ? StreamFormat.dvdRate : StreamFormat.cdRate,
                candidateHz: cand
            ) == need, "\(cand) pack lag uses the hunt-wait dial")
        }
        let highCadence = TapCadenceSnapshot(measuredHz: 176_400, lost: false)
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: 176_400,
            cadence: highCadence,
            slidingOn: false,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        )), "176.4 slidingOff waits")
        #expect(GridMixHunt.mayPlay(
            candidateHz: 176_400,
            cadence: highCadence,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        ), "176.4 slidingOn + depth locks")

        // Split: early-go is hunting-only; locked states never apply it.
        #expect(GridMixHunt.packMatchEarlyGoApplies(state: .hunting))
        for locked in [GridMixHuntState.handingOff, .playing] {
            #expect(!(GridMixHunt.packMatchEarlyGoApplies(state: locked)), "\(locked) is keepLock territory — early-go N/A")
        }
        for other in [GridMixHuntState.idle, .held] {
            #expect(!(GridMixHunt.packMatchEarlyGoApplies(state: other)), "\(other) is not hunting — early-go N/A")
        }
    }
}

extension GridMixHuntTests {
    @Test func measuredAwayFromCandidateStepsWithoutCadenceAlive() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 91_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs)
        var sensors = QuantapGridHuntSensors()
        // Mix IOProc wall-clock already at file rate — Cadence≠cand.
        sensors.measuredHz = 192_000
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.cdRate
        sensors.slidingOff = 1
        sensors.modified24 = 1
        sensors.cadenceSeq = 1
        sensors.nowNs = startNs + 700_000_000
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionStep))
        #expect(d.apply == 1)
        #expect(abs((d.nextHz) - 192_000) <= 0.5)
        #expect(abs((d.candidateHz) - (StreamFormat.cdRate)) <= 0.5)
        #expect(d.why == Int32(quantapGridHuntWhyWrongHz))
    }

    /// Cadence (wall-clock) at candidate is truth — TAP-claimed ahead rate
    /// must not Step. Dirty after Cadence → Step (Off path); clean → settle.
    @Test func tapClaimedAheadDoesNotStepWhenCadenceMatchesCandidate() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 90_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs)
        let sensors = QuantapGridHuntSensors.fixture(measuredHz: 44_099, packHz: StreamFormat.cdRate, tapHz: 192_000, musicIO: 1, absorb: 1, slidingOn: 1, modified24: 1, nowNs: startNs + 700_000_000, cadenceSeq: 1)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.apply == 0, "TAP-claimed 192 must not Step while Cadence@44.1")
        #expect(d.action != Int32(quantapGridHuntActionStep), "only Mix measure / dirty-after-Cadence Step")
        #expect(abs((d.candidateHz) - (StreamFormat.cdRate)) <= 0.5)
    }

    @Test func packLagWaitsBeforeSettleThenPlays() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 80_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_026, packHz: 96_000, tapHz: 192_000, musicIO: 1, absorb: 1, slidingOff: 1, modified24: 1, nowNs: startNs + 640_000_000)
        let settleN = Int(quantap_grid_hunt_cadence_tight_windows())
        for i in 0..<(settleN - 1) {
            sensors.cadenceSeq = UInt64(i + 1)
            let d = quantap_grid_hunt_on_window(hunt, sensors)
            #expect(d.action == Int32(quantapGridHuntActionWait), "IOProc off waits until cadence is at the mix (window \(i))")
            #expect(d.apply == 0)
            #expect(abs((d.packHz) - 96_000) <= 0.5)
        }
        sensors.cadenceSeq = UInt64(settleN)
        let settledOff = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(settledOff.action == Int32(quantapGridHuntActionWait), "Cadence-open + Off Waits hunting Off grace (pack lag must not freeze later Step)")
        #expect(settledOff.apply == 0)
        #expect(quantap_grid_hunt_cadence_ready(hunt) == 1)
        let seq = burnHuntingOffGrace(hunt, candidateHz: 192_000, startNs: startNs, startSeq: UInt64(settleN) + 1, measuredHz: 192_026)
        sensors.cadenceSeq = seq
        sensors.slidingOff = 1
        sensors.slidingOn = 0
        sensors.modified24 = 1
        sensors.packHz = 96_000
        quantapFillOffPin(&sensors)
        let afterGrace = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(afterGrace.action == Int32(quantapGridHuntActionStep), "Off after grace Steps even while pack lags (Money walk must not freeze)")
        #expect(afterGrace.apply == 1)

        fx.arm(candidateHz: 192_000, startNs: startNs + 1_000_000_000, candidateBits: 24)
        sensors.packHz = 192_000
        sensors.modified24 = 0
        sensors.slidingOff = 0
        sensors.slidingOn = 1
        sensors.confirm24 = 1
        sensors.cadenceSeq = armHuntSettled(
            hunt,
            candidateHz: 192_000,
            startNs: startNs,
            startSeq: sensors.cadenceSeq + 1,
            measuredHz: 192_026
        )
        quantapFillCleanLock(&sensors, hz: 192_000)
        sensors.nowNs = startNs + 900_000_000
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionPlay), "pack 192 after Cadence Plays on c24=1")
        #expect(d.apply == 1)
        #expect(d.bits == 24)
        #expect(abs((d.packHz) - 192_000) <= 0.5)
    }

    @Test func dSPOnPlayWhenMixSidePackMatches() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 82_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 191_997, packHz: 192_000, tapHz: 192_000, musicIO: 1, absorb: 1, slidingOn: 1, dspOn: 1, confirm24: 1, nowNs: startNs)
        sensors.cadenceSeq = armHuntSettled(
            hunt,
            candidateHz: 192_000,
            startNs: startNs,
            measuredHz: 191_997
        )
        sensors.confirm24 = Int32(gridFull)
        sensors.depthFoldedBits = 24
        quantapFillCleanLock(&sensors, hz: 192_000)
        sensors.cadenceSeq += 1
        sensors.nowNs += 40_000_000
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionPlay), "Mix-side pack==cand + 24 bit-perfect Plays with DSP-on")
        #expect(d.bits == 24)
        #expect(abs((d.packHz) - 192_000) <= 0.5)
    }

    @Test func triedBehindCadenceLagAt192StepsToward88200() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 92_000_000_000
        var tried: UInt32 = 0
        tried = quantap_grid_hunt_mask_insert(tried, 96_000)
        tried = quantap_grid_hunt_mask_insert(tried, 176_400)
        tried = quantap_grid_hunt_mask_insert(tried, 192_000)
        fx.arm(candidateHz: 192_000, triedMask: tried, startNs: startNs)
        let sensors = QuantapGridHuntSensors.fixture(measuredHz: 176_400, packHz: 192_000, musicIO: 1, absorb: 1, slidingOff: 1, modified24: 1, nowNs: startNs + 700_000_000, cadenceSeq: 1)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionStep))
        #expect(d.apply == 1)
        #expect(abs((d.nextHz) - 88_200) <= 0.5)
        #expect(d.why == Int32(quantapGridHuntWhyWrongHz))
    }
}
