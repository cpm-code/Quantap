@testable import Quantap
import XCTest

extension GridProveMaskTests {
    func testSoftKeepStuckMailboxDoesNotRelease() {
        let hz = StreamFormat.cdRate
        let clean = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialClean)))
        let pin = Int32(quantapTapIOProcFrames)
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, hz)
        quantap_grid_hunt_keep_arm(hunt, hz, 16)
        for n in 1...(clean + 2) {
            var s = QuantapGridHuntSensors()
            s.measuredHz = hz
            s.lost = 0
            s.silent = 0
            s.musicIO = 1
            s.absorb = 0
            s.softFeed = 1
            s.slidingOn = 0
            s.slidingOff = 1
            s.packHz = hz
            s.packBits = 16
            s.depthFoldedBits = 16
            s.cadenceSeq = UInt64(n)
            s.nowNs = 100_000_000_000 + UInt64(n) * 20_000_000
            let held = quantap_grid_hunt_on_window(hunt, s)
            XCTAssertEqual(held.action, Int32(quantapGridHuntActionWait), "hogPark Hold \(n)")
            _ = quantap_grid_hunt_keep_note(hunt, pin, 16, hz, hz, 0, 0, 1, 0, 0)
            XCTAssertEqual(
                quantap_grid_hunt_keep_peek(hunt),
                Int32(quantapKeepProveHold),
                "stuck mailbox must not Release on pack+cadence alone \(n)"
            )
        }
        quantap_grid_hunt_disarm(hunt)
    }

    /// Soft outside-band Hz tests grace@lock cadence flap without triggering catalog Drop.
    func testSoftKeepStartHogCadenceOutGraceHoldDoesNotLeave() {
        let hz = StreamFormat.cdRate
        let outside = hz * 0.72
        let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
        let pin = Int32(quantapTapIOProcFrames)
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_set_proven_rate(hunt, hz)
        quantap_grid_hunt_keep_arm(hunt, hz, 16)
        for n in 1...(scrub + 2) {
            let code = quantap_grid_hunt_keep_note(hunt, pin, 16, hz, outside, 0, 0, 1, 0, 0)
            XCTAssertEqual(code, Int32(quantapKeepProveHold), "grace@lock cadence flap must not Leave at off \(n)/\(scrub)")
            XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveHold), "peek Hold \(n)")
        }
        quantap_grid_hunt_disarm(hunt)
    }

    func testSoftKeepPackNotReadyStillLeavesWhenHogPark() {
        let hz = StreamFormat.cdRate
        let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
        let pin = Int32(quantapTapIOProcFrames)
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_keep_arm(hunt, hz, 24)
        for n in 1..<scrub {
            XCTAssertEqual(
                quantap_grid_hunt_keep_note(hunt, pin, 16, hz, hz, 0, 0, 1, 0, 0),
                Int32(quantapKeepProveHold),
                "wrongDepthPoison — inside allowance \(n)"
            )
        }
        XCTAssertEqual(
            quantap_grid_hunt_keep_note(hunt, pin, 16, hz, hz, 0, 0, 1, 0, 0),
            Int32(quantapKeepProveLeave),
            "wrongDepthPoison must still hit keep-unproven at scrub dial"
        )
    }

    func testSoftKeepTransientHigherDepthGraceHoldDoesNotLeave() {
        let hz = StreamFormat.cdRate
        let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
        let pin = Int32(quantapTapIOProcFrames)
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_keep_arm(hunt, hz, 16)
        for n in 1...(scrub + 2) {
            let code = quantap_grid_hunt_keep_note(hunt, pin, 24, hz, hz, 0, 0, 1, 0, 0)
            XCTAssertEqual(code, Int32(quantapKeepProveHold), "transient c24 while want 16 must not Leave at off \(n)/\(scrub)")
            XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveHold), "peek Hold \(n)")
        }
    }

    func testSoftRideRideAtLockHopConfirmDoesNotLeave() {
        let hz = StreamFormat.cdRate
        let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
        let pin = Int32(quantapTapIOProcFrames)
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_keep_arm_ride(hunt, hz, 16, 1, 0.0, 0)
        for n in 1...(scrub + 2) {
            let code = quantap_grid_hunt_keep_note(hunt, pin, 0, hz, hz, 0, 0, 1, 1, 1)
            XCTAssertEqual(code, Int32(quantapKeepProveHold), "ride@lock must not Leave at off \(n)/\(scrub)")
            XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveHold), "peek Hold \(n)")
        }
    }

    func testSoftRidePlayReadyCadenceOutStillLeaves() {
        let hz = StreamFormat.cdRate
        let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
        let pin = Int32(quantapTapIOProcFrames)
        let outside = hz * 1.05
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_keep_arm_ride(hunt, hz, 16, 1, 0.0, 0)
        var code = Int32(quantapKeepProveHold)
        var ticks = 0
        while code == Int32(quantapKeepProveHold), ticks < scrub * 2 {
            code = quantap_grid_hunt_keep_note(hunt, pin, 16, hz, outside, 0, 0, 1, 1, 1)
            ticks += 1
        }
        XCTAssertEqual(code, Int32(quantapKeepProveLeave), "soft-ride cadence-out must Leave")
        XCTAssertEqual(ticks, scrub, "Leave at scrub off dial")
    }

    func testSoftKeepPackBitsZeroGraceHoldDoesNotLeave() {
        let hz = StreamFormat.cdRate
        let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
        let pin = Int32(quantapTapIOProcFrames)
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_keep_arm(hunt, hz, 16)
        for n in 1...(scrub + 2) {
            let code = quantap_grid_hunt_keep_note(hunt, pin, 0, hz, hz, 0, 0, 1, 0, 0)
            XCTAssertEqual(code, Int32(quantapKeepProveHold), "packBits=0 depth rebuild must not Leave at off \(n)/\(scrub)")
            XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveHold), "peek Hold \(n)")
        }
    }

    func testSoftKeepPlayReadyShapeResidualDoesNotLeaveViaKeepWall() {
        let hz = StreamFormat.cdRate
        let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
        let pin = Int32(quantapTapIOProcFrames)
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_keep_arm(hunt, hz, 16)
        for n in 1...(scrub + 2) {
            let code = quantap_grid_hunt_keep_note(hunt, pin, 16, hz, hz, 0, 0, 0, 1, 1)
            XCTAssertEqual(code, Int32(quantapKeepProveHold), "shape residual at lock must not Leave at since \(n)/\(scrub)")
            XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveHold), "peek Hold \(n)")
        }
    }

    func testSoftKeepPlayReadyCadenceOutStillLeaves() {
        let hz = StreamFormat.cdRate
        let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
        let pin = Int32(quantapTapIOProcFrames)
        let outside = hz * 1.05
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        quantap_grid_hunt_keep_arm_ride(hunt, hz, 16, 1, 0.0, 0)
        var code = Int32(quantapKeepProveHold)
        var ticks = 0
        while code == Int32(quantapKeepProveHold), ticks < scrub * 2 {
            code = quantap_grid_hunt_keep_note(hunt, pin, 16, hz, outside, 0, 0, 1, 1, 1)
            ticks += 1
        }
        XCTAssertEqual(code, Int32(quantapKeepProveLeave), "playReady cadence-out must Leave")
        XCTAssertEqual(ticks, scrub, "Leave at scrub off dial")
    }

    @MainActor
    func testSoftRideKeepWallModifiedDoesNotHardLeave() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        let hz = StreamFormat.cdRate
        let outside = hz * 1.05
        let pin = Int32(quantapTapIOProcFrames)
        let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
        let session = StreamSession(preview: .idle)
        session.mixClockFollowsMusic = false
        defer {
            session.gridHunt.gridHuntTask?.cancel()
            session.gridHunt.gridHuntTask = nil
            session.captureModel.tapIOStartArmed = false
            session.http.stop()
            session.isStreaming = false
        }
        guard let hunt = quantap_grid_hunt_create() else {
            return XCTFail("session hunt")
        }
        session.captureModel.tapIOStartArmed = true
        session.gridHuntState = .playing
        session.gridLockedHz = hz
        session.inputFormat = StreamFormat(sampleRate: hz, bitDepth: 24, channels: 2)
        session.telemetry.tapModified24 = false
        session.gridProveKind = Int32(quantapGridProveKindKeep)
        quantap_grid_hunt_keep_arm(hunt, hz, 24)
        for n in 1...scrub {
            if n == scrub {
                quantap_grid_hunt_keep_sync_modified(hunt, 1)
            }
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, hz, outside, 0, 0, 0, 1, 1)
            if n < scrub {
                XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveHold), "cadence-out run \(n)/\(scrub)")
            }
        }
        XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveLeave))
        XCTAssertEqual(quantap_grid_hunt_keep_last_leave_was_wall(hunt), 0, "cadence-out playReady Leave is off-based, not since-wall")
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0, "since-arm keep-wall + modified must not arm hard_leave")
    }

    @MainActor
    func testSoftRideHopModifiedAfterArmDoesNotColdLeave() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        let lockHz = StreamFormat.cdRate
        let pin = Int32(quantapTapIOProcFrames)
        let scrub = Int(quantap_grid_ioproc_count(lockHz, Int32(quantapIOProcDialScrub)))
        let session = StreamSession(preview: .idle)
        session.mixClockFollowsMusic = false
        defer {
            session.gridHunt.gridHuntTask?.cancel()
            session.gridHunt.gridHuntTask = nil
            session.captureModel.tapIOStartArmed = false
            session.http.stop()
            session.isStreaming = false
        }
        guard let hunt = quantap_grid_hunt_create() else {
            return XCTFail("session hunt")
        }
        session.captureModel.tapIOStartArmed = true
        session.gridHuntState = .playing
        session.gridLockedHz = lockHz
        session.inputFormat = StreamFormat(sampleRate: lockHz, bitDepth: 24, channels: 2)
        session.telemetry.tapModified24 = false
        session.gridProveKind = Int32(quantapGridProveKindKeep)
        quantap_grid_hunt_keep_arm(hunt, lockHz, 24)
        for i in 1...scrub {
            if i == scrub {
                session.telemetry.tapModified24 = true
                quantap_grid_hunt_keep_sync_modified(hunt, 1)
            }
            _ = quantap_grid_hunt_keep_note(hunt, pin, 24, lockHz, lockHz * 1.05, 0, 0, 0, 1, 1)
        }
        XCTAssertEqual(quantap_grid_hunt_keep_peek(hunt), Int32(quantapKeepProveLeave))
        XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0, "mid-keep hop modified must not cold hard_leave")
    }
}

extension GridProveMaskTests {
    @MainActor
    func testStaleWrongHzStepDropsWhenScrubReleasesOnAHealthyLock() {
        let session = StreamSession(preview: .idle)
        defer {
            session.gridHunt.gridHuntTask?.cancel()
            session.gridHunt.gridHuntTask = nil
            session.captureModel.tapIOStartArmed = false
            session.http.stop()
            session.isStreaming = false
        }
        guard let hunt = quantap_grid_hunt_create() else {
            return XCTFail("hunt")
        }
        session.captureModel.tapIOStartArmed = true
        session.gridHuntState = .playing
        session.gridLockedHz = StreamFormat.cdRate
        quantap_grid_hunt_set_proven_rate(hunt, StreamFormat.cdRate)
        let scrubNeed = Int(quantap_grid_ioproc_count(StreamFormat.cdRate, Int32(quantapIOProcDialScrub)))
        var sensors = QuantapGridHuntSensors()
        sensors.measuredHz = 46_975
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.cdRate
        sensors.tapHz = StreamFormat.cdRate
        sensors.nowNs = 50_000_000_000
        sensors.cadenceSeq = 1
        let blip = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(blip.action, Int32(quantapGridHuntActionWait), "one locked Cadence miss Waits")
        XCTAssertEqual(quantap_grid_hunt_apply_pending(hunt), 0)

        var queued = QuantapGridHuntDecision()
        for n in 2...(scrubNeed + 1) {
            sensors.cadenceSeq = UInt64(n)
            sensors.nowNs = 50_000_000_000 + UInt64(n) * 20_000_000
            queued = quantap_grid_hunt_on_window(hunt, sensors)
            if queued.action == Int32(quantapGridHuntActionStep) { break }
        }
        XCTAssertEqual(queued.action, Int32(quantapGridHuntActionStep))
        XCTAssertEqual(queued.why, Int32(quantapGridHuntWhyWrongHz))
        XCTAssertEqual(quantap_grid_hunt_apply_pending(hunt), 1)

        session.gridProveState = Int32(quantapGridProveStateIdle)
        session.gridProveKind = Int32(quantapGridProveKindNone)

        XCTAssertNil(session.gridHunt.gridHuntTask, "stale Step must not run after a healthy release")
        XCTAssertEqual(session.gridHuntState, .playing)
        XCTAssertEqual(quantap_grid_hunt_apply_pending(hunt), 1, "Swift no longer drains the queued Step")
        XCTAssertEqual(quantap_audio_locked_hz(), StreamFormat.cdRate, accuracy: 0.5)
        XCTAssertEqual(quantap_grid_hunt_candidate_hz(hunt), StreamFormat.cdRate, accuracy: 0.5)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "stale Step stays pending; Swift no longer drains to reopen")
    }

    func testSessionExecutionRunYieldsEffectsThenFinishes() {
        let run = SessionExecutionRun()
        var plan = QuantapGridHuntApplyWakePlan()
        plan.count = 1
        plan.ops.0 = Int32(quantapGridHuntApplyWakeOpTickProveRelease)
        XCTAssertTrue(run.begin(kind: Int32(quantapSessionExecutionPlanGridHuntApplyWake), plan: plan))
        XCTAssertEqual(run.step(), Int32(quantapSessionExecRunFinished))
        XCTAssertEqual(run.shared.pointee.pipeModeEffect.pendingStep, -1)
        XCTAssertEqual(run.step(), Int32(quantapSessionExecRunStopped), "a finished run stays finished")
    }

    func testHoldCauseKeepProveChrome() throws {
        XCTAssertTrue(LocalDACHoldCause.allCases.contains(.keepProve))
        XCTAssertTrue(LocalDACHoldCause.keepProve.isHolding)
        XCTAssertEqual(LocalDACHoldCause.keepProve.tapCardLabel, "Waiting for Source")
        XCTAssertTrue(try XCTUnwrap(LocalDACHoldCause.keepProve.qualityHelp?.contains("Wrong rate never reaches")))
    }

    func testField192CadenceTwitchSoftKeepSkipsWipeAndGridReset() throws {
        let speak = try XCTUnwrap(TrackRateIdentity.make(
            persistentID: nil, trackKey: "Pink Floyd\u{1e}Speak to Me"
        ))
        let breathe = try XCTUnwrap(TrackRateIdentity.make(
            persistentID: nil, trackKey: "Pink Floyd\u{1e}Breathe"
        ))
        let lockedHz = 192_000.0

        let dark = TapCadenceSnapshot(measuredHz: 0, lost: true)
        XCTAssertFalse(GridMixHunt.isAliveAtCandidate(cadence: dark, candidateHz: lockedHz), "dark Cadence is not alive at 192 lock")
        let softWhileDarkHunt = TrackRateRace.softKeep(bitPerfect: false, locked: lockedHz, prev: speak, next: breathe, albumUnchanged: true)
        XCTAssertFalse(softWhileDarkHunt, "hunt: dark + dirty → no soft keep")
        XCTAssertTrue(
            quantap_keep_notify_wipes_ring(softWhileDarkHunt ? 1 : 0) != 0,
            "hard keep must wipe play path (ring clear / barrier path)"
        )

        XCTAssertTrue(GridSession.softAlbumKeepIgnoresCadence(phase: .playing))
        let softWhileDarkLocked = TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: lockedHz, prev: speak, next: breathe, albumUnchanged: true)
        XCTAssertTrue(softWhileDarkLocked, "lock owned: Cadence blink soft-keeps")
        XCTAssertFalse(quantap_keep_notify_wipes_ring(softWhileDarkLocked ? 1 : 0) != 0, "locked blink must not flush")
        XCTAssertTrue(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: softWhileDarkLocked), "locked soft keep skips grid reset")

        let alive = TapCadenceSnapshot(measuredHz: lockedHz, lost: false)
        XCTAssertTrue(GridMixHunt.isAliveAtCandidate(cadence: alive, candidateHz: lockedHz), "Cadence back at 192 lock")
        let softAlive = TrackRateRace.maySoftCrossTrackKeepLock(
            bitPerfectAtNotify: false, // full BP dipped (join twitch)
            gridCleanAtNotify: false,
            cadenceAliveAtLock: true,
            sessionOwnsLockRate: true,
            lockedHz: lockedHz,
            nextSeedHz: nil,
            previous: speak,
            next: breathe,
            albumUnchanged: true
        )
        XCTAssertTrue(softAlive, "Cadence alive earns album soft keep without full BP")
        XCTAssertFalse(
            quantap_keep_notify_wipes_ring(softAlive ? 1 : 0) != 0,
            "#544: soft keep must NOT wipePlayPathWithBarrier / ring wipe"
        )
        XCTAssertTrue(
            GridProveMask.maySkipGridResetOnArm(gaplessPreFence: softAlive),
            "soft keep skips grid reset — keep packing continuum"
        )
        XCTAssertTrue(
            GridProveMask.mayUseGaplessPreFence(gaplessPreFence: softAlive),
            "soft keep earns pre-fence (no soft-gap re-prove fail)"
        )
        XCTAssertEqual(GridProveMask.action(state: .idle, kind: .none, event: .trackNotifyKeep), .armKeep)
        XCTAssertNotEqual(
            GridProveMask.action(
                state: .proving, kind: .keep, event: .trackNotifyKeep
            ),
            .wipeAndClear,
            "keep notify never wipes — only drop→hunt does"
        )
    }

    func testFieldCadenceTwitchSoftKeepEveryHuntLockRate() throws {
        let speak = try XCTUnwrap(TrackRateIdentity.make(
            persistentID: nil, trackKey: "Pink Floyd\u{1e}Speak to Me"
        ))
        let breathe = try XCTUnwrap(TrackRateIdentity.make(
            persistentID: nil, trackKey: "Pink Floyd\u{1e}Breathe"
        ))
        XCTAssertTrue(GridSession.softAlbumKeepIgnoresCadence(phase: .playing))
        XCTAssertFalse(GridSession.cadenceMayDecideKeepWipe(phase: .playing))
        for lockedHz in GridSession.huntRates {
            let softDark = TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: lockedHz, prev: speak, next: breathe, albumUnchanged: true)
            XCTAssertTrue(softDark, "lock owned @\(lockedHz): Cadence dark still soft-keeps")
            XCTAssertFalse(quantap_keep_notify_wipes_ring(softDark ? 1 : 0) != 0, "lock owned @\(lockedHz): dark blink must not flush")
            XCTAssertTrue(
                GridProveMask.maySkipGridResetOnArm(gaplessPreFence: softDark),
                "lock owned @\(lockedHz): soft keep skips grid reset"
            )
            let softAlive = TrackRateRace.softKeep(bitPerfect: false, cadenceAlive: true, ownsLock: true, locked: lockedHz, prev: speak, next: breathe, albumUnchanged: true)
            XCTAssertTrue(softAlive, "lock owned @\(lockedHz): Cadence alive soft-keeps")
            XCTAssertFalse(
                quantap_keep_notify_wipes_ring(softAlive ? 1 : 0) != 0,
                "lock owned @\(lockedHz): alive soft keep must not flush"
            )
            let hardHunt = TrackRateRace.softKeep(bitPerfect: false, locked: lockedHz, prev: speak, next: breathe, albumUnchanged: true)
            XCTAssertFalse(hardHunt, "hunt @\(lockedHz): dark + dirty → no soft keep")
            XCTAssertTrue(quantap_keep_notify_wipes_ring(hardHunt ? 1 : 0) != 0, "hunt @\(lockedHz): hard keep must flush")
        }
    }
}
