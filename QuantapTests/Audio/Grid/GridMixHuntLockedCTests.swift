@testable import Quantap
import Testing

@MainActor
extension GridMixHuntTests {
    /// pending reopen policy stays Music-feeding under lock.
    /// C++ Control owns hold→open_egress→accepting; Swift does not sequence it.
    @Test func hardPendingReopenRestoresDACAccepting() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: 192_000) else {
            Issue.record("playingLocked")
            return
        }
        defer { GridHardLeaveHarness.release(session) }
        session.gridKeepEgressPendingOpen = true
        session.telemetry.tapSilent = false
        // No published play path → Swift hold is a no-op (Control publishes first).
        let accepting = session.output.sourceToSinkEgressAccepting
        session.holdDownstreamPlayPath()
        #expect(session.output.sourceToSinkEgressAccepting == accepting, "hold leaves accepting alone")
        #expect(session.gridKeepEgressPendingOpen)
        #expect(GridSession.mayOpenKeepEgress(musicIO: true, silent: session.telemetry.tapSilent))
        #expect(GridSession.ownsLockRate(session.gridHuntState))
        #expect(GridSession.mayArmPendingKeepEgress(phase: session.gridHuntState))
    }

    /// keep-open play reopen is C++ Control after hold.
    /// Swift hold without a published path leaves accepting alone.
    @Test func keepOpenPlayRestoresDACAcceptingAfterHoldDownstream() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: StreamFormat.cdRate) else {
            Issue.record("playingLocked")
            return
        }
        defer { GridHardLeaveHarness.release(session) }
        session.mixLocalDACHoldCause = .none
        let accepting = session.output.sourceToSinkEgressAccepting
        session.holdDownstreamPlayPath()
        #expect(session.output.sourceToSinkEgressAccepting == accepting, "hold leaves accepting alone")
        #expect(session.mixLocalDACHoldCause == .none)
        #expect(GridSession.ownsLockRate(session.gridHuntState))
    }

    /// keep-open clears mixHuntWait in C++ open plan — not Swift.
    /// Hold without a published path does not invent a hold cause clear.
    @Test func keepOpenPlayClearsMixHuntWaitBeforeReopen() {
        guard let session = GridHardLeaveHarness.playingLocked(lockedHz: StreamFormat.cdRate) else {
            Issue.record("playingLocked")
            return
        }
        defer { GridHardLeaveHarness.release(session) }
        session.mixLocalDACHoldCause = .mixHuntWait
        let accepting = session.output.sourceToSinkEgressAccepting
        session.holdDownstreamPlayPath()
        #expect(session.output.sourceToSinkEgressAccepting == accepting, "hold leaves accepting alone")
        #expect(session.mixLocalDACHoldCause == .mixHuntWait)
        #expect(GridSession.ownsLockRate(session.gridHuntState))
    }

    @Test func lockedProveShieldBlocksTapNativeLeave() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = 96_000
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = 96_000
        sensors.tapHz = StreamFormat.cdRate
        sensors.prove = 1
        sensors.nowNs = 31_000_000_000
        sensors.cadenceSeq = 1
        let a = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(a.apply == 0, "prove blocks leave")
        sensors.cadenceSeq = 2
        sensors.nowNs = 31_050_000_000
        let b = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(b.apply == 0, "prove still blocks on second away")
        #expect(abs(quantap_audio_locked_hz() - 96_000) <= 0.5)
    }

    @Test func scrubProveHoldsWrongHzUntilTheShieldDrops() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let locked = StreamFormat.cdRate
        let scrubNeed = Int(quantap_grid_ioproc_count(locked, Int32(quantapIOProcDialScrub)))
        #expect(scrubNeed >= 2, "scrub dial absorbs one-tick blips")
        quantap_grid_hunt_set_proven_rate(hunt, locked)
        let edge = locked * quantap_grid_hunt_cadence_tight_tol()
        var inside = QuantapGridHuntSensors()
        inside.measuredHz = locked + edge
        inside.lost = 0
        inside.silent = 0
        inside.musicIO = 1
        inside.absorb = 1
        inside.packHz = locked
        inside.tapHz = locked
        inside.prove = 1
        inside.hardResidual = 0
        inside.nowNs = 40_000_000_000
        inside.cadenceSeq = 1
        let held = quantap_grid_hunt_on_window(hunt, inside)
        #expect(held.apply == 0, "in-band scrub shape must not Step")
        #expect(held.action == Int32(quantapGridHuntActionWait))

        var outside = inside
        outside.measuredHz = 46_975
        outside.cadenceSeq = 2
        outside.nowNs = 40_050_000_000
        let blip = quantap_grid_hunt_on_window(hunt, outside)
        #expect(blip.action == Int32(quantapGridHuntActionWait), "non-catalog blip waits under prove")
        #expect(blip.apply == 0)
        #expect(quantap_grid_hunt_apply_pending(hunt) == 0, "blip must not queue a Step")
        #expect(quantap_grid_hunt_tried_mask(hunt) == 0)
        #expect(abs(quantap_audio_locked_hz() - locked) <= 0.5)

        // Shield down: one outside window is still meter-only (not leave-lock).
        outside.prove = 0
        outside.cadenceSeq = 3
        outside.nowNs = 40_080_000_000
        let oneTick = quantap_grid_hunt_on_window(hunt, outside)
        #expect(oneTick.action == Int32(quantapGridHuntActionWait), "locked Cadence one-tick miss is meter-only after shield drop")
        #expect(oneTick.apply == 0)
        #expect(abs(quantap_audio_locked_hz() - locked) <= 0.5)

        // Sustained outside for the scrub dial → leave-lock Step.
        var left = QuantapGridHuntDecision()
        for n in 4...(3 + scrubNeed) {
            outside.cadenceSeq = UInt64(n)
            outside.nowNs = 40_080_000_000 + UInt64(n) * 20_000_000
            left = quantap_grid_hunt_on_window(hunt, outside)
            if left.action == Int32(quantapGridHuntActionStep) { break }
        }
        #expect(left.action == Int32(quantapGridHuntActionStep), "sustained outside Steps")
        #expect(left.apply == 1)
        #expect(left.why == Int32(quantapGridHuntWhyWrongHz))
        #expect(abs((left.nextHz) - (StreamFormat.dvdRate)) <= 0.5)
        _ = quantap_grid_hunt_take_apply(hunt)

        quantap_grid_hunt_set_proven_rate(hunt, locked)
        var catalog = outside
        catalog.prove = 1
        catalog.measuredHz = StreamFormat.dvdRate
        catalog.cadenceSeq = 100
        catalog.nowNs = 41_000_000_000
        let heldCatalog = quantap_grid_hunt_on_window(hunt, catalog)
        #expect(heldCatalog.apply == 0, "catalog miss waits under prove")
        #expect(quantap_grid_hunt_apply_pending(hunt) == 0)

        catalog.prove = 0
        catalog.cadenceSeq = 101
        catalog.nowNs = 41_020_000_000
        let jumped = quantap_grid_hunt_on_window(hunt, catalog)
        #expect(jumped.action == Int32(quantapGridHuntActionStep))
        #expect(abs((jumped.nextHz) - (StreamFormat.dvdRate)) <= 0.5, "catalog rate-change punches immediately")
        _ = quantap_grid_hunt_take_apply(hunt)

        quantap_grid_hunt_set_proven_rate(hunt, 192_000)
        var hi = catalog
        hi.prove = 0
        hi.hardResidual = 0
        hi.measuredHz = 139_228
        hi.packHz = 192_000
        hi.tapHz = 192_000
        hi.cadenceSeq = 200
        hi.nowNs = 42_000_000_000
        let hiBlip = quantap_grid_hunt_on_window(hunt, hi)
        #expect(hiBlip.apply == 0, "field 192 HAL cad blip must not Step to 176.4")
        #expect(hiBlip.action == Int32(quantapGridHuntActionWait))
        #expect(abs(quantap_audio_locked_hz() - 192_000) <= 0.5)
        #expect(quantap_grid_hunt_tried_mask(hunt) == 0)

        hi.measuredHz = 192_000
        hi.cadenceSeq = 201
        hi.nowNs = 42_050_000_000
        let recovered = quantap_grid_hunt_on_window(hunt, hi)
        #expect(recovered.apply == 0)
        #expect(abs(quantap_audio_locked_hz() - 192_000) <= 0.5)

        hi.measuredHz = 159_282
        hi.hardResidual = 1
        hi.cadenceSeq = 202
        hi.nowNs = 42_100_000_000
        let hard = quantap_grid_hunt_on_window(hunt, hi)
        #expect(hard.action == Int32(quantapGridHuntActionStep), "hard residual punches immediately")
        #expect(hard.apply == 1)
        #expect(hard.why == Int32(quantapGridHuntWhyWrongHz))
    }

    @Test func scrubProveLeavesOnHardResidualNotOnSoftShape() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let locked = 96_000.0
        let pin = Int(quantapTapIOProcFrames)
        quantap_grid_hunt_set_proven_rate(hunt, locked)
        quantap_grid_hunt_open_egress(hunt)
        let startNs: UInt64 = 42_000_000_000
        var seq = quantapArmHuntSettled(hunt, candidateHz: locked, startNs: startNs)
        let scrubProcs = max(1, Int(quantap_grid_ioproc_count(locked, Int32(quantapIOProcDialScrub))))
        var sensors = QuantapGridHuntSensors()
        sensors.tapPeak = 1
        sensors.measuredHz = locked
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = locked
        sensors.tapHz = locked
        sensors.prove = 1
        sensors.ioprocBudget = 64
        sensors.ioprocBadCount = Int32(pin)
        sensors.ioprocFrames = Int32(pin)
        sensors.slidingOff = 1
        sensors.nowNs = startNs
        var shape = QuantapGridHuntDecision()
        for n in 1..<scrubProcs {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 30_000_000
            shape = quantap_grid_hunt_on_window(hunt, sensors)
            #expect(shape.apply == 0, "soft shape Off inside scrub dial")
            #expect(shape.action == Int32(quantapGridHuntActionWait))
        }
        #expect(shape.apply == 0, "soft shape Off under scrub must not Step")
        #expect(shape.action == Int32(quantapGridHuntActionWait))

        quantap_grid_hunt_set_proven_rate(hunt, locked)
        quantap_grid_hunt_open_egress(hunt)
        seq = quantapArmHuntSettled(hunt, candidateHz: locked, startNs: startNs + 5_000_000_000)
        sensors.prove = 1
        sensors.hardResidual = 1
        var hard = QuantapGridHuntDecision()
        let depthProcs = max(1, (Int(quantap_grid_depth_window_frames(locked)) + pin - 1) / pin)
        for n in 1...depthProcs {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + 5_000_000_000 + UInt64(n) * 30_000_000
            hard = quantap_grid_hunt_on_window(hunt, sensors)
            if hard.action == Int32(quantapGridHuntActionStep) { break }
        }
        #expect(hard.action == Int32(quantapGridHuntActionStep), "hard residual leaves")
        #expect(hard.apply == 1)
    }

    @Test func rateAtCandidateGateBranches() {
        #expect(quantap_tap_hunt_hz(176_400, 192_000) == 176_400, "stream-0 physical wins while SRC is still on")
        #expect(quantap_tap_hunt_hz(0, 192_000) == 192_000, "ASBD fills in when physical is unread")
        #expect(quantap_tap_hunt_hz(0, 0) == 0)

        #expect(quantap_tap_hunt_is_behind(176_400, 192_000) != 0)
        #expect(!(quantap_tap_hunt_is_behind(192_000, 192_000) != 0))
        #expect(quantap_tap_hunt_is_ahead(192_000, StreamFormat.cdRate) != 0)
        #expect(quantap_tap_hunt_hz_keeping_unset_until_match(176_400, 192_000, 192_000) == 0, "behind phys must not re-poison unset after Mix hop clear")
        #expect(quantap_tap_hunt_hz_keeping_unset_until_match(192_000, 192_000, 192_000) == 192_000, "match stamps")
        #expect(quantap_tap_hunt_hz_keeping_unset_until_match(192_000, StreamFormat.cdRate, StreamFormat.cdRate) == 0, "ahead phys stays unset after Mix hop (down-step lag)")
        // Sort ascending because huntRates order is a preset.
        let walk = GridSession.huntRates.sorted()
        for i in 0..<walk.count {
            let hz = walk[i]
            #expect(quantap_tap_hunt_hz_keeping_unset_until_match(hz, hz, hz) == hz, "match stamps @\(Int(hz))")
            if i + 1 < walk.count {
                let higher = walk[i + 1]
                #expect(quantap_tap_hunt_hz_keeping_unset_until_match(hz, hz, higher) == 0, "up-edge behind \(Int(hz))→\(Int(higher)) stays unset")
                #expect(quantap_tap_hunt_hz_keeping_unset_until_match(higher, higher, hz) == 0, "down-edge ahead \(Int(higher))→\(Int(hz)) stays unset")
            }
        }
        #expect(quantap_tap_hunt_hz_keeping_unset_until_match(0, 134_000, 192_000) == 0, "mid-hop ASBD stays unset")
    }
}
