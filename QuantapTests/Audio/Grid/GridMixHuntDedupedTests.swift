@testable import Quantap
import XCTest

extension GridMixHuntTests {
    func testDedupedSameRateReparkMayLockWithoutSlidingOn() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 35_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, startNs: startNs, candidateBits: 16)
        quantap_grid_hunt_set_deduped_same_rate_repark(hunt, 1)
        var sensors = QuantapGridHuntSensors()
        sensors.tapPeak = 1
        sensors.measuredHz = StreamFormat.cdRate
        sensors.confirm16 = Int32(gridFull)
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = StreamFormat.cdRate
        sensors.depthConsidered = 100
        sensors.depthPadZeros = 100
        sensors.nowNs = startNs
        sensors.cadenceSeq = 1
        XCTAssertFalse(
            GridMixHunt.mayPlayShort(StreamFormat.cdRate, slidingOn: false, bits: 16),
            "without deduped repark slidingOff must not lock"
        )
        XCTAssertFalse(
            GridMixHunt.mayPlayShort(StreamFormat.cdRate, slidingOn: false, deduped: true, bits: 16),
            "deduped repark still requires slidingOn"
        )
        sensors.slidingOff = 0
        sensors.slidingOn = 0
        sensors.cadenceSeq = 1
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = 0
        sensors.ioprocFrames = quantapCleanLockFrames(StreamFormat.cdRate) + Int32(quantapTapIOProcFrames)
        sensors.ioprocFirstOff = -1
        var d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay), "look-back clean count with a 16 confirm plays")
        XCTAssertTrue(d.mayPlay != 0)
        XCTAssertEqual(d.bits, 16)
        _ = quantap_grid_hunt_take_apply(hunt)
        let seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs, startSeq: 2)
        sensors.slidingOn = 1
        sensors.slidingOff = 0
        sensors.depthFoldedBits = 16
        sensors.confirm16 = Int32(gridFull)
        quantapFillCleanLock(&sensors, hz: StreamFormat.cdRate)
        sensors.cadenceSeq = seq
        d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionPlay))
        XCTAssertTrue(d.mayPlay != 0)
        XCTAssertEqual(d.bits, 16)
    }

    func test192kSlidingOnWithoutConfirmDoesNotLockOnPackLag() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 40_000_000_000
        fx.arm(candidateHz: 192_000, packHz: StreamFormat.cdRate, startNs: startNs, candidateBits: 24)
        let seq = armHuntSettled(hunt, candidateHz: 192_000, startNs: startNs, measuredHz: 192_000)
        let sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_000, packHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOn: 1, modified24: 1, depthFoldedBits: 24, nowNs: startNs + 500_000_000, cadenceSeq: seq)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionWait))
        XCTAssertEqual(d.apply, 0, "pack lag waits — leftover slidingOn must not lock 192")
        XCTAssertEqual(d.mayPlay, 0)
        XCTAssertEqual(d.bits, 0)
    }

    /// Pack still at 44.1 while hunting 192: wait (settle must run on new PCM).
    func test192kSlidingOffWaitsOnUpRatePackLag() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 41_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs)
        var seq = armHuntSettled(hunt, candidateHz: 192_000, startNs: startNs)
        seq = burnHuntingOffGrace(
            hunt,
            candidateHz: 192_000,
            startNs: startNs,
            startSeq: seq
        )
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_083, packHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOff: 1, modified24: 1, nowNs: startNs + 500_000_000, cadenceSeq: seq)
        quantapFillOffPin(&sensors)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "pack lag must not freeze Off→Step after cadence settle")
        XCTAssertEqual(d.apply, 1)
        XCTAssertEqual(d.shouldReject, 1)
    }

    /// Post-settle unit-dyadic off steps when pack already matches candidate (no up-rate lag).
    func test192kSlidingOffStepsWhenPackMatchesCandidate() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 42_000_000_000
        fx.arm(candidateHz: 192_000, startNs: startNs)
        var seq = armHuntSettled(hunt, candidateHz: 192_000, startNs: startNs)
        seq = burnHuntingOffGrace(
            hunt,
            candidateHz: 192_000,
            startNs: startNs,
            startSeq: seq
        )
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_083, packHz: 192_000, musicIO: 1, absorb: 1, slidingOff: 1, modified24: 1, nowNs: startNs + 500_000_000, cadenceSeq: seq)
        quantapFillOffPin(&sensors)
        let d = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "off unit-dyadic steps")
        XCTAssertEqual(d.apply, 1, "unit-dyadic off at the file rate steps")
        XCTAssertEqual(d.shouldReject, 1)
    }

    func testOffIoprocPreRollStepsWhilePackLags() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 91_000_000_000
        fx.arm(candidateHz: 192_000, packHz: StreamFormat.cdRate, startNs: startNs)
        var seq = armHuntSettled(hunt, candidateHz: 192_000, startNs: startNs)
        seq = burnHuntingOffGrace(
            hunt, candidateHz: 192_000, startNs: startNs, startSeq: seq
        )
        let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
        let procs = Int(quantap_hunt_preroll_samples(192_000)) / Int(quantapTapIOProcFrames)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: 192_000, packHz: StreamFormat.cdRate, tapHz: 192_000, musicIO: 1, absorb: 1, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(quantapGridHuntCadenceWindowSamples), ioprocFirstOff: bad.first)
        _ = procs
        sensors.cadenceSeq = seq
        let last = quantap_grid_hunt_on_window(hunt, sensors)
        XCTAssertEqual(last.action, Int32(quantapGridHuntActionStep), "hunting Off after grace Steps despite pack lag")
        XCTAssertEqual(last.apply, 1)
        XCTAssertEqual(last.shouldReject, 1)
    }

    func testWrongMixPackLagOffStepsAt44100() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let startNs: UInt64 = 94_000_000_000
        fx.arm(candidateHz: StreamFormat.cdRate, packHz: StreamFormat.dvdRate, startNs: startNs, candidateBits: 24)
        var seq = armHuntSettled(hunt, candidateHz: StreamFormat.cdRate, startNs: startNs)
        seq = burnHuntingOffGrace(
            hunt,
            candidateHz: StreamFormat.cdRate,
            startNs: startNs,
            startSeq: seq
        )
        let bad = measuredIOProc([Float](repeating: 0.001, count: Int(quantapTapIOProcFrames)))
        let procs = Int(quantap_hunt_preroll_samples(StreamFormat.cdRate)) / Int(quantapTapIOProcFrames)
        var sensors = QuantapGridHuntSensors.fixture(measuredHz: StreamFormat.cdRate, packHz: StreamFormat.dvdRate, tapHz: StreamFormat.cdRate, musicIO: 1, absorb: 1, slidingOff: 1, modified24: 1, nowNs: startNs, tapPeak: 1, ioprocBudget: 32, ioprocBadCount: bad.count, ioprocFrames: Int32(quantapGridHuntCadenceWindowSamples), ioprocFirstOff: bad.first)
        var d = QuantapGridHuntDecision()
        for _ in 1...(procs + 2) {
            seq += 1
            sensors.cadenceSeq = seq
            d = quantap_grid_hunt_on_window(hunt, sensors)
            if d.action == Int32(quantapGridHuntActionStep) {
                break
            }
        }
        XCTAssertEqual(d.action, Int32(quantapGridHuntActionStep), "pack lag at wrong Mix must not freeze Step")
        XCTAssertEqual(d.apply, 1)
        XCTAssertGreaterThan(d.nextHz, 0)
    }
}

extension GridMixHuntTests {
    func testHuntOrderAndColdStart() {
        XCTAssertTrue(GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates))
        XCTAssertEqual(GridSession.huntRates, [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        XCTAssertEqual(GridSession.coldStartHz, StreamFormat.cdRate)
        XCTAssertEqual(GridSession.huntOrderFirstHz, StreamFormat.cdRate, "production hunt-order-first == sanitize default")
        XCTAssertEqual(GridSession.startHz(dbHz: nil), StreamFormat.cdRate)
        XCTAssertEqual(GridSession.startHz(dbHz: 96_000), 96_000)
        XCTAssertEqual(GridSession.startHz(dbHz: 12_000), StreamFormat.cdRate, "off-grid DB → hunt-order-first")
        XCTAssertEqual(GridSession.startHz(dbHz: .nan), StreamFormat.cdRate)
        XCTAssertEqual(GridSession.startHz(dbHz: nil, lastLockedHz: nil), StreamFormat.cdRate)
        XCTAssertEqual(GridSession.startHz(dbHz: nil, lastLockedHz: 0), StreamFormat.cdRate)
        XCTAssertEqual(GridSession.startHz(dbHz: nil, lastLockedHz: 176_400), 176_400)
        XCTAssertEqual(GridSession.startHz(dbHz: 96_000, lastLockedHz: 176_400), 96_000)
        XCTAssertEqual(GridSession.startHz(dbHz: 12_000, lastLockedHz: 176_400), 176_400)
        XCTAssertEqual(GridMixHunt.nextCandidate(after: 176_400, tried: []), 192_000)
        XCTAssertEqual(GridMixHunt.slidingOffDwellWindows(candidateHz: 176_400), 4)
        XCTAssertEqual(GridMixHunt.slidingOffDwellWindows(candidateHz: StreamFormat.cdRate), 2)
    }

    func testEnterOnTapData() {
        for state in GridMixHuntState.allCases {
            XCTAssertFalse(GridSession.shouldEnterOnTapData(hasTapData: false, state: state), "\(state)")
        }
        XCTAssertTrue(GridSession.shouldEnterOnTapData(hasTapData: true, state: .idle))
        XCTAssertTrue(GridSession.shouldEnterOnTapData(hasTapData: true, state: .hunting))
        XCTAssertTrue(GridSession.shouldEnterOnTapData(hasTapData: true, state: .held))
        XCTAssertFalse(GridSession.shouldEnterOnTapData(hasTapData: true, state: .playing))
    }

    func testFollowMusicClockHzPrefersHuntOverRememberedLastLog() {
        // Rate never from lastMusicFormat — lock / candidate / mix Get / cold only.
        XCTAssertEqual(
            GridSession.followMusicClockHz(
                state: .hunting,
                lockedHz: 0,
                candidateHz: StreamFormat.cdRate,
                mixHz: 96_000
            ),
            StreamFormat.cdRate,
            "hunting paints candidate — not mix Get / remembered"
        )
        XCTAssertEqual(
            GridSession.followMusicClockHz(
                state: .held,
                lockedHz: 0,
                candidateHz: 96_000,
                mixHz: StreamFormat.cdRate
            ),
            96_000
        )
        XCTAssertEqual(
            GridSession.followMusicClockHz(
                state: .playing,
                lockedHz: 88_200,
                candidateHz: StreamFormat.cdRate,
                mixHz: StreamFormat.cdRate
            ),
            88_200
        )
        XCTAssertEqual(
            GridSession.followMusicClockHz(
                state: .idle,
                lockedHz: 0,
                candidateHz: StreamFormat.cdRate,
                mixHz: StreamFormat.dvdRate
            ),
            StreamFormat.dvdRate,
            "idle prefers mix Get — never lastMusicFormat"
        )
        XCTAssertEqual(
            GridSession.followMusicClockHz(
                state: .idle,
                lockedHz: 0,
                candidateHz: 0,
                mixHz: 0
            ),
            GridSession.coldStartHz,
            "idle with no mix → cold park (not remembered last-log)"
        )
        XCTAssertEqual(
            GridSession.followMusicClockHz(
                state: .playing,
                lockedHz: 7_999,
                candidateHz: StreamFormat.cdRate,
                mixHz: StreamFormat.dvdRate
            ),
            StreamFormat.dvdRate,
            "sub-floor locked Hz falls through to mix"
        )
        for state in GridMixHuntState.allCases {
            _ = GridSession.followMusicClockHz(
                state: state,
                lockedHz: StreamFormat.cdRate,
                candidateHz: StreamFormat.dvdRate,
                mixHz: 88_200
            )
        }
    }

    func testHoldsUntilLockAndMayProgressAfterLock() {
        XCTAssertFalse(GridSession.holdsUntilLock(phase: .idle))
        XCTAssertTrue(GridSession.holdsUntilLock(phase: .hunting))
        XCTAssertTrue(GridSession.holdsUntilLock(phase: .held))
        XCTAssertFalse(GridSession.holdsUntilLock(phase: .playing))
        XCTAssertFalse(GridSession.holdsUntilLock(phase: .handingOff))

        XCTAssertFalse(GridSession.mayProgressAfterLock(phase: .idle))
        XCTAssertFalse(GridSession.mayProgressAfterLock(phase: .hunting))
        XCTAssertFalse(GridSession.mayProgressAfterLock(phase: .held))
        XCTAssertTrue(GridSession.mayProgressAfterLock(phase: .playing))
        XCTAssertTrue(GridSession.mayProgressAfterLock(phase: .handingOff))

        for state in GridMixHuntState.allCases {
            let holds = GridSession.holdsUntilLock(phase: state)
            let progress = GridSession.mayProgressAfterLock(phase: state)
            XCTAssertFalse(holds && progress, "\(state) cannot both hold and progress")
            switch state {
            case .playing, .handingOff:
                XCTAssertTrue(progress)
                XCTAssertFalse(holds)
            case .hunting, .held:
                XCTAssertTrue(holds)
                XCTAssertFalse(progress)
            case .idle:
                XCTAssertFalse(holds)
                XCTAssertFalse(progress)
            }
        }
    }

    func testShouldListenOnSensorPublishWhenGridAlreadyClean() {
        XCTAssertFalse(
            GridSession.shouldListenOnSensorPublish(
                confirm16: 0, confirm24: 0, modified24: false, silent: false
            ),
            "no confirm yet — wait for closed windows"
        )
        XCTAssertTrue(
            GridSession.shouldListenOnSensorPublish(
                confirm16: 1, confirm24: 0, modified24: false, silent: false
            ),
            "int16 confirm → vote now so Holding can clear"
        )
        XCTAssertTrue(
            GridSession.shouldListenOnSensorPublish(
                confirm16: 0, confirm24: gridFull, modified24: false, silent: false
            ),
            "int24 full grid → vote now"
        )
        XCTAssertFalse(
            GridSession.shouldListenOnSensorPublish(
                confirm16: gridFull, confirm24: 0, modified24: true, silent: false
            ),
            "modified must not force a premature lock vote"
        )
        XCTAssertFalse(
            GridSession.shouldListenOnSensorPublish(
                confirm16: gridFull, confirm24: 0, modified24: false, silent: true
            ),
            "silence must not vote"
        )
    }

    func testHoldingChromeClearsOnlyAfterLockEvenWhenSlidingOn() {
        let cadencePending = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: false)
        for (slidingOn, slidingBuilding, expectedQuality, expectedBitPerfect) in [
            (false, true, "proving", false),
            (true, false, "proving", false),
        ] {
            let hunting = GridSession.holdingChromeWhileHunting(
                state: .hunting,
                huntCadence: cadencePending,
                streaming: true,
                slidingOn: slidingOn,
                slidingOff: false,
                slidingBuilding: slidingBuilding
            )
            XCTAssertEqual(hunting.holdCause, .mixHuntWait, "slidingOn=\(slidingOn)")
            XCTAssertEqual(hunting.holdCause.tapCardLabel, "Waiting for Source")
            XCTAssertEqual(
                hunting.showsBitPerfect,
                expectedBitPerfect,
                "cadence gates stale slidingOn while Holding (slidingOn=\(slidingOn))"
            )
            XCTAssertEqual(hunting.quality, expectedQuality, "hop quality is cadence/sliding while Holding")
            XCTAssertTrue(hunting.holdCause.qualityHelp?.contains("Source") == true, "Holding help says Source, not TAP container")
            XCTAssertFalse(hunting.holdCause.qualityHelp?.contains("TAP container") == true)
        }

        let locked = GridSession.holdingChromeWhileHunting(
            state: .playing,
            streaming: true,
            slidingOn: true,
            slidingOff: false,
            slidingBuilding: false
        )
        XCTAssertEqual(locked.holdCause, .none)
        XCTAssertNil(locked.holdCause.tapCardLabel)
        XCTAssertTrue(locked.showsBitPerfect, "after lock, slidingOn may paint bit-perfect")
        XCTAssertEqual(locked.quality, "bit-perfect")
        XCTAssertTrue(GridSession.mayProgressAfterLock(phase: .playing))
        XCTAssertFalse(GridSession.holdsUntilLock(phase: .playing))

        let held = GridSession.holdingChromeWhileHunting(
            state: .held,
            streaming: true,
            slidingOn: true,
            slidingOff: false,
            slidingBuilding: false
        )
        XCTAssertEqual(held.holdCause, .waitExpired)
        XCTAssertEqual(held.holdCause.tapCardLabel, "Held")
        XCTAssertFalse(held.showsBitPerfect, "Held without cadence feed is not bit-perfect hop")
        XCTAssertEqual(held.quality, "no data")
    }
}
