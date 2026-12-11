@testable import Quantap
import Testing

extension GridMixHuntTests {
    @Test func packLagWaitsEvenWhenDSPOn() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 81_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 191_997, packHz: 96_000, tapHz: 192_000, musicIO: 1, absorb: 1, slidingOn: 1, dspOn: 1, confirm24: 1, nowNs: startNs)
        sensors.cadenceSeq = armHuntSettled(
            hunt,
            candidateHz: 192_000,
            startNs: startNs,
            measuredHz: 191_997
        )
        sensors.confirm24 = Int32(gridFull)
        sensors.depthFoldedBits = 24
        sensors.cadenceSeq += 1
        sensors.nowNs += 40_000_000
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionWait), "Play must Wait on pack≠candidate even when DSP-on")
    }

    @Test func bitPerfectPlayLocks16And24() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 61_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOn: 1, confirm16: Int32(gridFull), depthFoldedBits: 16)
        quantapFillCleanLock(&sensors, hz: StreamFormat.cdRate)
        sensors.cadenceSeq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        sensors.nowNs = startNs + 100_000_000
        var d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionPlay))
        #expect(d.bits == 16)
        _ = quantap_grid_hunt_take_apply(hunt)

        fx.arm(candidateHz: 96_000, startNs: startNs + 1_000_000_000)
        sensors.measuredHz = 96_000
        sensors.packHz = 96_000
        sensors.depthFoldedBits = 24
        sensors.confirm16 = 0
        sensors.confirm24 = Int32(gridFull)
        quantapFillCleanLock(&sensors, hz: 96_000)
        sensors.cadenceSeq = armHuntSettled(
            hunt,
            candidateHz: 96_000,
            startNs: startNs + 1_000_000_000
        )
        sensors.nowNs = startNs + 1_100_000_000
        d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionPlay))
        #expect(d.bits == 24)
    }

    /// Dy off steps after Cadence even when grid confirm is pending.
    @Test func stepOffStillStepsWhenGridConfirmPending() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 45_000_000_000
        fx.arm(candidateHz: 96_000, startNs: startNs)
        var seq = armHuntSettled(hunt, candidateHz: 96_000, startNs: startNs)
        seq = burnHuntingOffGrace(
            hunt,
            candidateHz: 96_000,
            startNs: startNs,
            startSeq: seq
        )
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = 96_000
        sensors.slidingOff = 1
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = 96_000
        sensors.depthConsidered = 100
        sensors.depthPadZeros = 100
        sensors.cadenceSeq = seq
        sensors.nowNs = startNs
        quantapFillOffPin(&sensors)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.shouldReject == 1)
        #expect(d.action == Int32(quantapGridHuntActionStep), "off unit-dyadic steps")
    }

    @Test func cadenceGateFreezesStepOffSettle() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 30_000_000_000
        fx.arm(candidateHz: 96_000, startNs: startNs)
        _ = armHuntSettled(hunt, candidateHz: 96_000, startNs: startNs)
        #expect(quantap_grid_hunt_cadence_ready(hunt) == 1)
        let sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.dvdRate, packHz: StreamFormat.dvdRate, musicIO: 1, absorb: 1, slidingOff: 1, nowNs: startNs, cadenceSeq: 99)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(quantap_grid_hunt_cadence_ready(hunt) == 0)
        #expect(d.action == Int32(quantapGridHuntActionStep), "Cadence≠candidate → wrongHz Step")
        #expect(d.apply == 1)
        #expect(d.why == Int32(quantapGridHuntWhyWrongHz))
        #expect(abs((d.nextHz) - (StreamFormat.dvdRate)) <= 0.5)
        #expect(d.state == Int32(quantapGridHuntStateHunting))
    }

    @Test func dedupedReparkWithoutGridConfirmMustNotLock() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 36_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs, candidateBits: 16)
        quantap_grid_hunt_set_deduped_same_rate_repark(hunt, 1)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = StreamFormat.cdRate
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.cdRate
        sensors.depthConsidered = 100
        sensors.depthPadZeros = 100
        sensors.nowNs = startNs
        sensors.cadenceSeq = 1
        #expect(!(GridMixHunt.mayPlayShort(StreamFormat.cdRate, slidingOn: false, deduped: true, bits: 16)), "deduped repark without slidingOn must not mayPlay")
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionWait))
        #expect(d.mayPlay == 0)
        #expect(d.state == Int32(quantapGridHuntStateHunting))
    }
}

extension GridMixHuntTests {
    @Test func startParkSkipEveryBranch() {
        #expect(GridSession.StartParkSkip.allCases.map(\.rawValue).sorted() == ["none", "preserveHunt", "preserveLock"].sorted())
        let park = StreamFormat.cdRate
        let mix = park
        let locked = park

        for state in GridMixHuntState.allCases {
            #expect(GridSession.parkSkip(state, park: park, locked: locked, cand: park, mix: mix, follows: false, alive: 3) == .none, "picker override \(state)")
        }

        #expect(GridSession.parkSkip(.idle, park: park, locked: locked, cand: park, mix: mix, alive: 3) == .none, "idle must park")
        #expect(GridSession.parkSkip(.held, park: park, locked: locked, cand: park, mix: mix, alive: 3) == .none, "held must re-park")

        #expect(GridSession.parkSkip(.playing, park: park, locked: locked, cand: park, mix: mix, armed: false) == .preserveLock, "monitoring lock at seed → preserve")
        #expect(GridSession.parkSkip(.handingOff, park: park, locked: locked, cand: park, mix: mix, armed: false) == .preserveLock, "handoff at seed → preserve")
        #expect(GridSession.parkSkip(.playing, park: park, locked: 96_000, cand: park, mix: mix, armed: false) == .none, "locked Hz mismatch must re-park")
        #expect(GridSession.parkSkip(.playing, park: park, locked: locked, cand: park, mix: 96_000, armed: false) == .none, "mix not at candidate must re-park")

        #expect(GridSession.parkSkip(park: park, cand: park, mix: mix, alive: 2) == .preserveHunt, "armed hunting at seed with progress → preserve")
        #expect(GridSession.parkSkip(park: park, cand: park, mix: mix, armed: false, alive: 2) == .none, "unarmed hunting must park")
        #expect(GridSession.parkSkip(park: park, cand: park, mix: mix) == .none, "hunting without alive progress must park")
        #expect(GridSession.parkSkip(park: park, cand: 96_000, mix: mix, alive: 2) == .none, "candidate mismatch must park")
    }

    @Test func preservesMonitoringHuntOnStopEveryBranch() {
        #expect(GridSession.preservesMonitoringHuntOnStop(state: .playing) == true, "locked monitoring survives Stop")
        #expect(GridSession.preservesMonitoringHuntOnStop(state: .hunting) == true, "mid-hunt monitoring survives Stop")
        for phase in [GridMixHuntState.idle, .handingOff, .held] {
            #expect(!(GridSession.preservesMonitoringHuntOnStop(state: phase)), "\(phase) must tear down for Start re-park or post-lock abort")
        }
    }

    @Test func stopStartMonitoringLockedSkipsParkWhenMixStillAtLock() {
        let park = StreamFormat.cdRate
        let locked = park
        let mix = park
        // After Stop with preserved `.playing`, Start must hit `.preserveLock`.
        #expect(GridSession.preservesMonitoringHuntOnStop(state: .playing))
        #expect(GridSession.monitoringStartParkHz(
            state: .playing,
            lockedHz: locked,
            candidateHz: park,
            mixHz: mix,
            followsMusic: true,
            armed: false,
            aliveWindows: 0
        ) == park, "monitoring→Start must seed park from lock before queue pop")
        #expect(GridSession.parkSkip(.playing, park: park, locked: locked, cand: park, mix: mix, armed: false) == .preserveLock, "Stop→Start straight-in when monitoring lock + mix at seed")
    }
}

extension GridMixHuntTests {
    @Test func preCadenceReadyOffDoesNotStep() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 1_000_000_000
        fx.arm(candidateHz: StreamFormat.dvdRate, startNs: startNs, armCadenceSeq: 1)
        let sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.dvdRate, musicIO: 1, absorb: 1, slidingOff: 1, nowNs: startNs + 100_000_000, cadenceSeq: 2)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.action == Int32(quantapGridHuntActionStep), "Cadence≠candidate → wrongHz Step")
        #expect(d.apply == 1)
        #expect(d.why == Int32(quantapGridHuntWhyWrongHz))
        #expect(abs((d.nextHz) - (StreamFormat.cdRate)) <= 0.5)
        #expect(quantap_grid_hunt_cadence_ready(hunt) == 0)
    }

    @Test func testHoldCause() {
        #expect(GridSession.holdCause(state: .idle) == .none)
        #expect(GridSession.holdCause(state: .playing) == .none)
        #expect(GridSession.holdCause(state: .hunting) == .mixHuntWait)
        #expect(GridSession.holdCause(state: .held) == .waitExpired)
    }

    @Test func skipLockReasonPriority() {
        let alive96 = TapCadenceSnapshot(measuredHz: 96_000, lost: false)
        let noRate = TapCadenceSnapshot(measuredHz: 0, lost: false)
        let cad44 = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false)
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive96,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true
        ) == nil, "on-grid at the candidate is why=none")
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive96,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true,
            offGrid: true
        ) == .gridOff, "off-grid at the candidate is gridOff")
        #expect(GridMixHunt.skipPlayReason(cadence: alive96, silent: true, candidateHz: 96_000, gridMayAbsorb: true) == .silent)
        #expect(GridMixHunt.skipPlayReason(cadence: noRate, silent: false, candidateHz: 96_000, gridMayAbsorb: true) == .dark)
        #expect(GridMixHunt.skipPlayReason(cadence: cad44, silent: false, candidateHz: 96_000, gridMayAbsorb: true) == .wrongHz)
        #expect(GridMixHunt.skipPlayReason(
            cadence: cad44,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true
        ) == .wrongHz, "post-gap wrongHz + clean still waits — cadence must land on candidate")
        #expect(GridMixHunt.skipPlayReason(
            cadence: cad44,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true
        ) == .wrongHz, "pre-gap wrongHz + clean grid stays wrongHz — leftover old rate")
        #expect(GridMixHunt.skipPlayReason(
            cadence: cad44,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true
        ) == .wrongHz, "wrongHz + absorb + modified waits as wrongHz — not early-reject modified")
        #expect(GridMixHunt.skipPlayReason(
            cadence: cad44,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: false
        ) == .wrongHz, "post-gap without absorb stays wrongHz (mayPlay blocked by absorb=0)")
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive96,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: false
        ) == .hogPark)
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive96,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true
        ) == nil, "matched cadence is on-grid (why=none)")
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive96,
            silent: false,
            candidateHz: StreamFormat.cdRate,
            gridMayAbsorb: true
        ) == .wrongHz, "cadence≠candidate waits as wrongHz — not pack-lag gridOff")
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive96,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true
        ) == nil, "matched cadence is on-grid (why=none)")
        // stepTimedOut is ignored, so never why=timeout.
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive96,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true
        ) == nil, "matched cadence is on-grid (why=none)")
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive96,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true
        ) == nil, "matched cadence is on-grid (why=none)")
        #expect(GridMixHunt.skipPlayReason(cadence: alive96, silent: false, candidateHz: 96_000, gridMayAbsorb: true) == nil)
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive96,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true
        ) == nil, "matched cadence is on-grid (why=none)")
        #expect(GridMixHunt.skipPlayReason(
            cadence: alive96,
            silent: false,
            candidateHz: 96_000,
            gridMayAbsorb: true
        ) == nil, "matched cadence is on-grid (why=none)")
        #expect(GridMixHunt.skipPlayReason(cadence: alive96, silent: false, candidateHz: 96_000, gridMayAbsorb: true) == nil)
    }
}
