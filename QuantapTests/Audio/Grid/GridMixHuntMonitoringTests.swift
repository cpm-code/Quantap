@testable import Quantap
import Testing

extension GridMixHuntTests {
    @Test func monitoringStartPreservesLockBeforeSameRateSkipPop() {
        let locked = StreamFormat.cdRate
        let mix = locked
        #expect(GridSession.monitoringStartParkHz(
            state: .playing,
            lockedHz: locked,
            candidateHz: locked,
            mixHz: mix,
            followsMusic: true,
            armed: false,
            aliveWindows: 0
        ) == locked, "Heart field: locked 44.1 at mix must not pop past to 48k")
        #expect(GridSession.parkCandidateHz(
            preselectedHz: nil,
            forceColdStart: false,
            dbSeedHz: nil,
            tapNativeHz: 0
        ) == GridSession.huntOrderFirstHz, "nil-seed park follows gHuntOrder[0]")
        #expect(GridSession.parkSkip(.playing, park: locked, locked: locked, cand: locked, mix: mix, armed: false) == .preserveLock, "preserved parkHz must skip re-park")
    }

    @Test func monitoringStartParkHzNilWhenMixOffLock() {
        #expect(GridSession.monitoringStartParkHz(
            state: .playing,
            lockedHz: StreamFormat.cdRate,
            candidateHz: StreamFormat.cdRate,
            mixHz: StreamFormat.dvdRate,
            followsMusic: true,
            armed: false,
            aliveWindows: 0
        ) == nil, "mix not at lock must fall through to queue pop")
    }

    @Test func monitoringStartParkHzNilWhenIdleOrHeld() {
        for state in [GridMixHuntState.idle, .held] {
            #expect(GridSession.monitoringStartParkHz(
                state: state,
                lockedHz: StreamFormat.cdRate,
                candidateHz: StreamFormat.cdRate,
                mixHz: StreamFormat.cdRate,
                followsMusic: true,
                armed: false,
                aliveWindows: 0
            ) == nil, "\(state) must pop hunt queue")
        }
    }

    @Test func monitoringStartPreservesHuntCandidateBeforePop() {
        let candidate = StreamFormat.dvdRate
        #expect(GridSession.monitoringStartParkHz(
            state: .hunting,
            lockedHz: 0,
            candidateHz: candidate,
            mixHz: candidate,
            followsMusic: true,
            armed: true,
            aliveWindows: 2
        ) == candidate, "mid-hunt monitoring must preserve alive candidate")
    }

    @Test func preserveLockCartesianAllHuntRates() {
        for rate in GridHuntRate.allCases {
            let hz = rate.hz
            #expect(GridSession.parkSkip(.playing, park: hz, locked: hz, cand: hz, mix: hz, armed: false) == .preserveLock, "\(rate)")
            #expect(GridSession.parkSkip(.handingOff, park: hz, locked: hz, cand: hz, mix: hz, armed: false) == .preserveLock, "handingOff \(rate)")
        }
    }

    @Test func stopStartMonitoringHuntSkipsParkWhenArmedAlive() {
        let park = StreamFormat.dvdRate
        #expect(GridSession.preservesMonitoringHuntOnStop(state: .hunting))
        #expect(GridSession.parkSkip(park: park, cand: park, mix: park, alive: 2) == .preserveHunt, "Stop→Start must not re-arm when monitoring hunt still alive at candidate")
    }

    @Test func testHasTapData() {
        #expect(!(GridMixHunt.hasTapData(.unknown)))
        #expect(GridMixHunt.hasTapData(TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false)))
        #expect(GridMixHunt.hasTapData(TapCadenceSnapshot(measuredHz: 0, lost: true)), "dark counts as TAP activity for hunt entry after Start")
    }

    @Test func isDeliveringExcludesSilentAndLost() {
        let alive = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false)
        let lost = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: true)
        let dark = TapCadenceSnapshot(measuredHz: 0, lost: true)
        #expect(GridMixHunt.isDelivering(alive, silent: false))
        #expect(!(GridMixHunt.isDelivering(alive, silent: true)), "digital zero is not delivering")
        #expect(!(GridMixHunt.isDelivering(lost, silent: false)), "cadence.lost is not delivering")
        #expect(!(GridMixHunt.isDelivering(dark, silent: false)))
        #expect(!(GridMixHunt.isDelivering(.unknown, silent: false)))
    }

    @Test func missLeashRemovedContinuousHunt() {
        #expect(GridMixHunt.cadenceHopsPerWindow == 8)
        #expect(GridMixHunt.cadenceHopsPerWindow == Int(quantapDepthWindowIOProcs))
        #expect(TapIOBuffer.pinFrames == 2_048)
        #expect(Int(TapIOBuffer.pinFrames) == Int(quantapGridHuntPinFrames))
        for hz in [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200.0, 96_000.0, 176_400.0, 192_000.0] {
            let window = GridMixHunt.cadenceWindowSeconds(candidateHz: hz)
            #expect(abs(window - (Double(quantap_grid_depth_window_frames(hz)) / hz)) <= 1e-12, "\(hz)")
        }
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 9_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs, armCadenceSeq: 1, candidateBits: 16)
        let sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate, tapHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, nowNs: startNs + 50_000_000, cadenceSeq: 1)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(d.stepWindowBudget == 0, "miss leash removed — probe budget stays 0")
        #expect(d.action != Int32(quantapGridHuntActionHeld))
    }

    @Test func aliveWindowCountIgnoresSilentLostAndWrongHz() {
        let alive48 = TapCadenceSnapshot(measuredHz: StreamFormat.dvdRate, lost: false)
        let lost = TapCadenceSnapshot(measuredHz: StreamFormat.dvdRate, lost: true)
        let wrong = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false)
        #expect(GridMixHunt.isAliveWindow(cadence: alive48, candidateHz: StreamFormat.dvdRate, silent: false))
        #expect(!(GridMixHunt.isAliveWindow(cadence: alive48, candidateHz: StreamFormat.dvdRate, silent: true)), "digital zero must not count")
        #expect(!(GridMixHunt.isAliveWindow(cadence: lost, candidateHz: StreamFormat.dvdRate, silent: false)), "lost must not count")
        #expect(!(GridMixHunt.isAliveWindow(cadence: wrong, candidateHz: StreamFormat.dvdRate, silent: false)), "wrongHz must not count")
        #expect(GridMixHunt.nextAliveWindowCount(
            previous: 7, cadence: alive48, candidateHz: StreamFormat.dvdRate, silent: false
        ) == 8)
        #expect(GridMixHunt.nextAliveWindowCount(
            previous: 7, cadence: alive48, candidateHz: StreamFormat.dvdRate, silent: true
        ) == 7, "silent must not increment")
        #expect(GridMixHunt.nextAliveWindowCount(
            previous: 7, cadence: lost, candidateHz: StreamFormat.dvdRate, silent: false
        ) == 7)
        #expect(GridMixHunt.nextAliveWindowCount(
            previous: 7, cadence: wrong, candidateHz: StreamFormat.dvdRate, silent: false
        ) == 7)
        // Alive counter is diagnostic only — never a step budget.
        var n = 0
        for _ in 1...12 {
            n = GridMixHunt.nextAliveWindowCount(
                previous: n, cadence: alive48, candidateHz: StreamFormat.dvdRate, silent: false
            )
        }
        #expect(n == 12)
    }

    @Test func advanceAliveWindowRequiresCadenceSeqChange() {
        let alive = TapCadenceSnapshot(measuredHz: 96_000, lost: false)
        let first = GridMixHunt.advanceAliveWindow(
            previous: 0, lastSeenSeq: 0, cadenceSeq: 1,
            cadence: alive, candidateHz: 96_000, silent: false
        )
        #expect(first.count == 1)
        #expect(first.seenSeq == 1)
        let same = GridMixHunt.advanceAliveWindow(
            previous: first.count, lastSeenSeq: first.seenSeq, cadenceSeq: 1,
            cadence: alive, candidateHz: 96_000, silent: false
        )
        #expect(same.count == 1, "same seq must not chrome-tally")
        #expect(same.seenSeq == 1)
        let next = GridMixHunt.advanceAliveWindow(
            previous: same.count, lastSeenSeq: same.seenSeq, cadenceSeq: 2,
            cadence: alive, candidateHz: 96_000, silent: false
        )
        #expect(next.count == 2)
        let silent = GridMixHunt.advanceAliveWindow(
            previous: next.count, lastSeenSeq: next.seenSeq, cadenceSeq: 3,
            cadence: alive, candidateHz: 96_000, silent: true
        )
        #expect(silent.count == 2, "silent consumes seq without count")
        #expect(silent.seenSeq == 3)
    }

    /// Queen lock-lag: scaled-16 high pad + zero material → folded 16 unlocks mayPlay.
    @Test func queen16In24PipeMayLockWhenSlideOnWithFoldedDepth() {
        let cad = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false)
        #expect(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: cad,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 16
        ), "Queen: slide on + depthVerdict perfect16 must mayPlay")
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: cad,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 0
        )), "Queen: modified folded depth must not mayPlay")
    }
}

extension GridMixHuntTests {
    @Test func packPathNoteCadenceWakesHuntOnWindow() throws {
        let path = try #require(quantap_tap_path_create())
        guard let hunt = quantap_grid_hunt_create() else {
            quantap_tap_path_destroy(path)
            Issue.record("hunt create")
            return
        }
        defer {
            quantap_tap_path_set_grid_hunt(path, nil, nil, nil, nil)
            quantap_tap_path_wait_side(path)
            quantap_tap_path_destroy(path)
            quantap_grid_hunt_destroy(hunt)
        }

        var seq: UInt64 = 0
        quantap_tap_path_set_grid_hunt(path, hunt, &seq, nil, nil)

        var plan = QuantapTapPathPlan()
        plan.isFloat = 1
        plan.containerBytes = 4
        plan.channels = 2
        plan.bits = 32
        plan.ingestOn = 0
        plan.outRate = StreamFormat.cdRate
        plan.probeEager = 0
        quantap_tap_path_set_plan(path, &plan)

        // Short hops keep the 8-callback window under noteCadence's 500 ms reset.
        let frames = 2_048
        var samples = [Float](repeating: 0.1, count: frames * 2)
        func pushWindow() {
            let closes = (Int(quantap_grid_depth_window_frames(StreamFormat.cdRate)) + frames - 1) / frames
            for i in 0..<(closes + 1) {
                if i > 0 { Thread.sleep(forTimeInterval: 0.004) }
                samples.withUnsafeMutableBufferPointer { buf in
                    var io = AudioBufferList(
                        mNumberBuffers: 1,
                        mBuffers: AudioBuffer(
                            mNumberChannels: 2,
                            mDataByteSize: UInt32(buf.count * MemoryLayout<Float>.size),
                            mData: UnsafeMutableRawPointer(buf.baseAddress!)
                        )
                    )
                    withUnsafePointer(to: &io) { ptr in
                        quantap_tap_path_on_buffer(path, ptr, 0)
                    }
                }
            }
        }

        pushWindow()
        quantap_tap_path_wait_side(path)
        #expect(seq == 1, "closed window must bump cadenceWindowSeq")
        var park: Int32 = 0
        var apply: Int32 = 0
        quantap_tap_path_test_read_side_wakes(path, &park, &apply)
        #expect(park == 1, "unarmed closed window must park wake")
        #expect(apply == 0)

        let armNs = DispatchTime.now().uptimeNanoseconds
        quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), StreamFormat.cdRate, StreamFormat.cdRate, 0, armNs, seq, 0)
        quantap_tap_path_set_hunt_sensors(path, 0, 0, 0, 0, 1, 0, 0)

        pushWindow()
        quantap_tap_path_wait_side(path)
        #expect(seq == 2)
        let last = quantap_grid_hunt_last_decision(hunt)
        #expect(last.action == Int32(quantapGridHuntActionPlay)
            || last.action == Int32(quantapGridHuntActionWait)
            || last.action == Int32(quantapGridHuntActionStep), "armed pack-path window must vote (got action=\(last.action))")
        if last.action == Int32(quantapGridHuntActionPlay) {
            quantap_tap_path_test_read_side_wakes(path, &park, &apply)
            #expect(apply == 1, "lock must apply-wake")
            let decision = quantap_grid_hunt_take_apply(hunt)
            #expect(decision.apply != 0)
            #expect(abs((decision.candidateHz) - (StreamFormat.cdRate)) <= 0.5)
        } else {
            #expect(last.cadenceHz > 0, "on_window must stamp cadence")
        }
    }

    @Test func shapeOffGridCountsAsModifiedRespectsFloatPCMUnitDyadic() {
        #expect(quantap_tap_hunt_shape_off_grid_counts_as_modified(true ? 1 : 0, false ? 1 : 0) != 0)
        #expect(!(quantap_tap_hunt_shape_off_grid_counts_as_modified(true ? 1 : 0, true ? 1 : 0) != 0))
        #expect(!(quantap_tap_hunt_shape_off_grid_counts_as_modified(false ? 1 : 0, true ? 1 : 0) != 0))
    }

    @Test func floatPCMUnitDyadicOnGridDoesNotFuelModifiedStrikeWhenCadenceMatches() {
        let cadence = TapCadenceSnapshot(measuredHz: 192_000, lost: false)
        let snap = GridMixHunt.tickSnapshot(
            candidateHz: 192_000,
            cadence: cadence,
            silent: false,
            confirm16: 0,
            confirm24: gridFull,
            modified24: false,
            absorb: true,
            aliveWindows: gridFull,
            stepWindowBudget: 8,
            action: .play,
            packHz: 192_000,
            musicIO: true
        )
        #expect(!(snap.modified24))
        #expect(GridMixHunt.mayPlay(
            candidateHz: 192_000,
            cadence: cadence,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        ), "slidingOn + depth locks at 192k")
        #expect(!(snap.shouldReject))
    }

    @Test func leaveLockWalkReachesFileCadenceWithoutSrcBlock() {
        let jumps: [(locked: Double, file: Double, neighbor: Double)] = [
            (96_000, StreamFormat.cdRate, 176_400),
            (StreamFormat.cdRate, 176_400, StreamFormat.dvdRate),
        ]
        for jump in jumps {
            guard let fx = GridHuntFixture() else { return }
            let hunt = fx.hunt
            quantap_grid_hunt_set_proven_rate(hunt, jump.locked)
            var sensors = QuantapGridHuntSensors.fixture(measuredHz: jump.locked, packHz: jump.locked, tapHz: jump.locked, musicIO: 1, absorb: 1, nowNs: 50_000_000_000, tapPeak: 1)
            let stepped = feedLockedSlidingOffDwell(hunt, sensors: &sensors, lockedHz: jump.locked, startSeq: 1)
            #expect(abs((stepped.nextHz) - (jump.neighbor)) <= 0.5, "\(jump.locked) first leave-lock step is the neighbor")
            #expect(quantap_grid_hunt_pre_roll_open(hunt) == 0, "\(jump.locked) leave-lock cleared srcBlock")
            var hz = stepped.nextHz
            var hops = 0
            while abs(hz - jump.file) >= 1 {
                hops += 1
                #expect(hops < 6, "\(jump.locked) walk stuck at \(hz) before \(jump.file)")
                if hops >= 6 { return }
                _ = quantap_grid_hunt_take_apply(hunt)
                let mask = quantap_grid_hunt_tried_mask(hunt)
                let startNs = UInt64(60_000_000_000 + hops * 1_000_000_000)
                fx.arm(candidateHz: hz, triedMask: mask, startNs: startNs, candidateBits: 24)
                #expect(quantap_grid_hunt_pre_roll_open(hunt) == 0, "\(hz) re-arm left srcBlock clear")
                let seq = quantapArmHuntSettled(hunt, candidateHz: hz, startNs: startNs)
                let burned = quantapBurnHuntingOffGrace(hunt, candidateHz: hz, startNs: startNs, startSeq: seq)
                let (_, dirty) = quantapParkDirtyLiveStep(
                    hunt, candidateHz: hz, startNs: startNs, startSeq: burned
                )
                #expect(dirty.why == Int32(quantapGridHuntWhyGridOff), "\(hz) dirty window steps gridOff")
                #expect(quantap_grid_hunt_pre_roll_open(hunt) == 0)
                hz = dirty.nextHz
            }
            _ = quantap_grid_hunt_take_apply(hunt)
            let mask = quantap_grid_hunt_tried_mask(hunt)
            let playNs: UInt64 = 90_000_000_000
            fx.arm(candidateHz: jump.file, triedMask: mask, startNs: playNs, candidateBits: 24)
            #expect(quantap_grid_hunt_pre_roll_open(hunt) == 0)
            let playSeq = quantapArmHuntSettled(hunt, candidateHz: jump.file, startNs: playNs)
            var play = QuantapGridHuntSensors.fixture(measuredHz: jump.file, packHz: jump.file, tapHz: jump.file, musicIO: 1, absorb: 1, slidingOn: 1, slidingOff: 0, confirm24: Int32(gridFull), depthFoldedBits: 24, nowNs: playNs + 1_000_000, cadenceSeq: playSeq, tapPeak: 1)
            quantapFillCleanLock(&play, hz: jump.file)
            let locked = quantap_grid_hunt_on_window(hunt, play)
            #expect(locked.action == Int32(quantapGridHuntActionPlay), "\(jump.locked) → \(jump.file) plays at the file rate")
            #expect(locked.apply == 1)
        }
    }

    /// Play clears triedMask so Off leave-lock steps down from 192 instead of hitting Held.
    @Test func leaveLockAfterFullWalkTo192StepsDownTo176400() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 192_441_000_000
        var full: UInt32 = 0
        let walkCount = Int(quantap_grid_hunt_order_count())
        for i in 0..<walkCount {
            let hz = quantap_grid_hunt_order_hz(Int32(i))
            full = quantap_grid_hunt_mask_insert(full, hz)
        }
        #expect(full != 0, "hunt denylist must be non-empty")
        fx.arm(candidateHz: 192_000, triedMask: full, startNs: startNs, candidateBits: 24)
        #expect(quantap_grid_hunt_tried_mask(hunt) == full)
        quantap_grid_hunt_set_proven_rate(hunt, 192_000)
        #expect(quantap_grid_hunt_tried_mask(hunt) == 0, "Play must clear triedMask so leave-lock can hunt again")
        var seq = armHuntSettled(hunt, candidateHz: 192_000, startNs: startNs)
        let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
        let procs = max(1, (Int(quantapGridHuntCadenceWindowSamples) + max(0, Int(bad.first)) + Int(quantapTapIOProcFrames) - 1) / Int(quantapTapIOProcFrames))
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_000, packHz: 192_000, musicIO: 1, absorb: 1, modified24: 1, packBits: 24, candidateBits: 24, tapPeak: 1)
        // SRC case: TAP native stays at Mix lock — no wrongHz jump.
        sensors.tapHz = 192_000
        sensors.slidingOff = 1
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFrames = Int32(quantapGridHuntCadenceWindowSamples)
        sensors.ioprocFirstOff = bad.first
        sensors.nowNs = startNs
        var d = QuantapGridHuntDecision()
        for n in 1...(procs + 2) {
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(n) * 10_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            if d.action == Int32(quantapGridHuntActionStep) {
                break
            }
        }
        #expect(d.action == Int32(quantapGridHuntActionStep), "locked Off after full Speak hunt must leave-lock Step (not Held)")
        #expect(d.apply == 1)
        #expect(abs((d.nextHz) - 176_400) <= 0.5, "fresh hunt after Play → Step 192 → down to 176.4")
        #expect(d.action != Int32(quantapGridHuntActionHeld), "must not exhaust-walk Held with Mix stuck at 192")
    }
}
