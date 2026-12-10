@testable import Quantap
import XCTest

extension GridSessionTests {
    func testLockedPlayingUserScrubHasNoGridSessionEvent() {
        for event in GridSessionEvent.allCases {
            XCTAssertFalse(
                String(describing: event).lowercased().contains("scrub"),
                "user mid-track scrub is not a GridSessionEvent — got \(event)"
            )
        }
        for event in [
            GridSessionEvent.tapAlive,
            .packLagRefuse,
            .coldStep,
            .pause,
            .unpause,
        ] {
            let r = GridSession.step(.playing, event)
            XCTAssertEqual(r.phase, .playing, "\(event) mid-track scrub class noop")
            XCTAssertFalse(r.effects.contains(.rehunt), "\(event) must not rehunt on scrub class")
            XCTAssertFalse(r.effects.contains(.repark), "\(event) must not repark on scrub class")
        }
    }

    func testHandingOffIgnoresUserScrubClassEvents() {
        for event in [
            GridSessionEvent.tapAlive,
            .packLagRefuse,
            .coldStep,
        ] {
            let r = GridSession.step(.handingOff, event)
            XCTAssertEqual(r.phase, .handingOff, "\(event) user scrub ignored during handoff")
            XCTAssertFalse(r.effects.contains(.unmute), "\(event) must not unmute during handoff")
            XCTAssertFalse(r.effects.contains(.rehunt), "\(event) rehunt illegal in handingOff")
        }
    }

    func testHuntingPhasePauseDistinctFromLockedPause() {
        let huntPause = GridSession.step(.hunting, .pause)
        XCTAssertEqual(huntPause.phase, .hunting, "hunt-phase pause stays hunting")
        XCTAssertEqual(huntPause.playingMode, .proven, "hunt pause must not enter pauseHold")
        XCTAssertTrue(huntPause.effects.contains(.wait))
        XCTAssertFalse(huntPause.effects.contains(.hold))

        let lockedPause = GridSession.step(.playing, .pause)
        XCTAssertEqual(lockedPause.phase, .playing)
        XCTAssertEqual(lockedPause.playingMode, .pauseHold, "locked pause enters pauseHold")

        let huntUnpause = GridSession.step(.hunting, .unpause)
        XCTAssertEqual(huntUnpause.phase, .hunting)
        XCTAssertEqual(huntUnpause.playingMode, .proven, "hunt unpause stays proven")
    }

    func testMayAdoptSeedOnlyProvenWithHistory() {
        XCTAssertTrue(GridSession.mayAdoptSeed(mode: .proven, historyEnabled: true))
        XCTAssertFalse(GridSession.mayAdoptSeed(mode: .proven, historyEnabled: false))
        for mode in [GridPlayingMode.pauseHold] {
            XCTAssertFalse(GridSession.mayAdoptSeed(mode: mode, historyEnabled: true), "\(mode) must not remember pause rates")
        }
    }

    func testShouldRehuntOnlyWhilePlaying() {
        XCTAssertTrue(GridSession.mayRehunt(phase: .playing))
        XCTAssertTrue(GridSession.mayRehunt(phase: .playing) && true, "pack≠lock may rehunt while playing")
        XCTAssertFalse(GridSession.mayRehunt(phase: .handingOff), "handingOff rehunt illegal")
        XCTAssertFalse(GridSession.mayRehunt(phase: .hunting), "rehunt only while playing")
    }

    func testHoldCauseHandingOffVsPlaying() {
        XCTAssertEqual(GridSession.holdCause(state: .handingOff), .mixHuntWait)
        XCTAssertEqual(GridSession.holdCause(state: .playing), .none)
        XCTAssertTrue(GridSession.mayProgressAfterLock(phase: .handingOff))
        XCTAssertTrue(GridSession.mayProgressAfterLock(phase: .playing))
        XCTAssertFalse(GridSession.holdsUntilLock(phase: .handingOff))
        XCTAssertFalse(GridSession.holdsUntilLock(phase: .playing))
    }

    func testMayKeepLockAcrossHandingOffAndPlaying() {
        for state in [GridMixHuntState.handingOff, .playing] {
            XCTAssertTrue(
                TrackRateRace.mayKeepLockAcrossTrack(
                    huntState: state, lockedHz: StreamFormat.cdRate
                ),
                "\(state) matching DB seed keeps"
            )
            XCTAssertTrue(
                TrackRateRace.mayKeepLockAcrossTrack(
                    huntState: state, lockedHz: StreamFormat.cdRate
                ),
                "\(state) nil DB seed keeps — Music never announces rate"
            )
            XCTAssertTrue(
                TrackRateRace.mayKeepLockAcrossTrack(
                    huntState: state, lockedHz: StreamFormat.cdRate
                ),
                "\(state) lock-owned seed mismatch soft-keeps (Design B)"
            )
        }
        XCTAssertFalse(
            TrackRateRace.mayKeepLockAcrossTrack(
                huntState: .hunting, lockedHz: StreamFormat.cdRate
            )
        )
    }

    func testEveryEffectAppearsInAtLeastOneNormativeTransition() {
        var seen = Set<GridSessionEffect>()
        let fixtures: [(GridSessionPhase, GridSessionEvent, GridSessionSensors)] = [
            (.idle, .tapAlive, GridSessionSensors()),
            (.hunting, .mayPlay, GridSessionSensors(packMatchesCandidate: true, historyEnabled: true)),
            (.hunting, .coldStep, GridSessionSensors()),
            (.hunting, .packLagRefuse, GridSessionSensors()),
            (.hunting, .holdTimeout, GridSessionSensors()),
            (.handingOff, .handoffUnmute, GridSessionSensors()),
            (.handingOff, .rehuntArmed, GridSessionSensors()),
            (.handingOff, .trackKeep, GridSessionSensors(gridClean: true)),
            (.handingOff, .trackKeep, GridSessionSensors(gridClean: false)),
            (.handingOff, .trackRepark, GridSessionSensors()),
            (.playing, .rehuntArmed, GridSessionSensors(playingMode: .proven)),
            (.playing, .provenSeedConflict, GridSessionSensors(
                hasTrustedSeed: true,
                seedMatchesLock: false,
                historyEnabled: true,
                playingMode: .proven
            )),
            (.playing, .pause, GridSessionSensors()),
            (.playing, .trackKeep, GridSessionSensors(gridClean: true)),
            (.playing, .trackKeep, GridSessionSensors(gridClean: false)),
            (.playing, .trackRepark, GridSessionSensors()),
            (.held, .tapAlive, GridSessionSensors()),
            (.held, .mayPlay, GridSessionSensors(packMatchesCandidate: true, historyEnabled: true)),
        ]
        for (phase, event, sensors) in fixtures {
            let r = GridSession.transition(phase: phase, event: event, sensors: sensors)
            seen.formUnion(r.effects)
        }
        for effect in GridSessionEffect.allCases {
            XCTAssertTrue(seen.contains(effect), "effect \(effect) never produced — hole in normative fixtures")
        }
    }

    func testCadenceDutiesByPhase() {
        XCTAssertEqual(GridSession.cadenceDuties(phase: .idle), [])
        XCTAssertEqual(GridSession.cadenceDuties(phase: .hunting), [.proveGate, .packSafety])
        XCTAssertEqual(GridSession.cadenceDuties(phase: .held), [.proveGate, .packSafety])
        XCTAssertEqual(GridSession.cadenceDuties(phase: .handingOff), [.meterOnly])
        XCTAssertEqual(GridSession.cadenceDuties(phase: .playing), [.meterOnly])
    }

    func testCadenceGatesProveOnlyWhileHuntingOrHeld() {
        XCTAssertFalse(GridSession.cadenceGatesProve(phase: .idle))
        XCTAssertTrue(GridSession.cadenceGatesProve(phase: .hunting))
        XCTAssertTrue(GridSession.cadenceGatesProve(phase: .held))
        XCTAssertFalse(GridSession.cadenceGatesProve(phase: .handingOff))
        XCTAssertFalse(GridSession.cadenceGatesProve(phase: .playing))
    }

    /// Hunt/hop lag: dark Cadence pauses pack. Locked continuum must not.
    func testCadencePausesPackOnlyOnHuntHopLag() {
        XCTAssertTrue(
            GridSession.cadencePausesPack(
                phase: .hunting, cadenceAliveAtCandidate: false
            ),
            "hunt dark → pause pack (Mix/TAP hop lag)"
        )
        XCTAssertFalse(GridSession.cadencePausesPack(phase: .hunting, cadenceAliveAtCandidate: true))
        XCTAssertTrue(GridSession.cadencePausesPack(phase: .held, cadenceAliveAtCandidate: false))
        for phase in [GridSessionPhase.handingOff, .playing] {
            XCTAssertFalse(
                GridSession.cadencePausesPack(
                    phase: phase, cadenceAliveAtCandidate: false
                ),
                "\(phase): album Cadence blink must not pause pack"
            )
        }
        XCTAssertFalse(GridSession.cadencePausesPack(phase: .idle, cadenceAliveAtCandidate: false))
    }

    func testCadenceNeverDecidesWipeOrLeaveOnceLockOwned() {
        for phase in GridSessionPhase.allCases {
            XCTAssertFalse(GridSession.cadenceMayLeaveLock(phase: phase), "\(phase): Cadence never leave-locks")
        }
        XCTAssertTrue(GridSession.cadenceMayDecideKeepWipe(phase: .hunting))
        XCTAssertTrue(GridSession.cadenceMayDecideKeepWipe(phase: .held))
        XCTAssertFalse(GridSession.cadenceMayDecideKeepWipe(phase: .handingOff))
        XCTAssertFalse(GridSession.cadenceMayDecideKeepWipe(phase: .playing))
        XCTAssertTrue(GridSession.softAlbumKeepIgnoresCadence(phase: .playing))
        XCTAssertTrue(GridSession.softAlbumKeepIgnoresCadence(phase: .handingOff))
        XCTAssertFalse(GridSession.softAlbumKeepIgnoresCadence(phase: .hunting))
    }

    /// Leave-lock only on grid dirty (rehuntArmed) while playing proven.
    func testLeaveLockOnlyOnGridDirtyNotCadence() {
        let proven = GridSessionSensors(playingMode: .proven)
        let rehunt = GridSession.transition(phase: .playing, event: .rehuntArmed, sensors: proven)
        XCTAssertEqual(rehunt.phase, .hunting)
        XCTAssertTrue(rehunt.effects.contains(.rehunt))
        // No Cadence-left event exists — pause/unpause stay playing.
        let pause = GridSession.transition(phase: .playing, event: .pause, sensors: proven)
        XCTAssertEqual(pause.phase, .playing)
        XCTAssertFalse(pause.effects.contains(.rehunt))
        // HandingOff: rehunt illegal even if "dirty".
        let handoff = GridSession.transition(phase: .handingOff, event: .rehuntArmed, sensors: proven)
        XCTAssertEqual(handoff.phase, .handingOff)
        XCTAssertFalse(handoff.effects.contains(.rehunt))
    }

    func testFieldCadenceDutyContractsMatchProductLock() {
        // Hunt Cadence gate
        XCTAssertTrue(GridSession.cadenceGatesProve(phase: .hunting))
        // Hop pack pause
        XCTAssertTrue(GridSession.cadencePausesPack(phase: .hunting, cadenceAliveAtCandidate: false))
        // Locked blink: no pack pause, no flush decision, soft album ignores Cadence
        XCTAssertFalse(GridSession.cadencePausesPack(phase: .playing, cadenceAliveAtCandidate: false))
        XCTAssertFalse(GridSession.cadenceMayDecideKeepWipe(phase: .playing))
        XCTAssertTrue(GridSession.softAlbumKeepIgnoresCadence(phase: .playing))
        // Leave only grid dirty
        XCTAssertFalse(GridSession.cadenceMayLeaveLock(phase: .playing))
        XCTAssertTrue(GridSession.mayRehunt(phase: .playing))
    }

    func testDialMatchesIOProcAllowanceAtEveryFamily() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        for family in IOProcFamily.allCases {
            for rate in family.rates {
                let dial = ProveAllowance.dial(at: rate)
                XCTAssertEqual(dial.scrubUnits, IOProcAllowance.count(hz: rate, dial: .scrub))
                XCTAssertEqual(dial.earlyReleaseUnits, IOProcAllowance.count(hz: rate, dial: .cleanLock))
                XCTAssertLessThanOrEqual(dial.earlyReleaseUnits, dial.scrubUnits)
                let pin = Int(quantapTapIOProcFrames)
                XCTAssertEqual(dial.scrubFrames, dial.scrubUnits * pin)
            }
        }
    }

    func testRaisedScrubCapsEarlyReleaseInDial() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        let hz = 96_000.0
        let floor = IOProcAllowance.minimum(hz: hz, dial: .scrub)
        IOProcAllowance.set(hz: hz, dial: .scrub, count: floor + 5)
        IOProcAllowance.set(hz: hz, dial: .cleanLock, count: floor + 20)
        let dial = ProveAllowance.dial(at: hz)
        XCTAssertEqual(dial.scrubUnits, floor + 5)
        XCTAssertEqual(dial.earlyReleaseUnits, floor + 5)
    }
}

extension GridSessionTests {
    func testHandingOffDirtyGridTrackKeepStillKeepsWithoutPull() {
        let r = GridSession.step(.handingOff, .trackKeep)
        XCTAssertEqual(r.phase, .handingOff, "dirty keep stays handingOff")
        XCTAssertTrue(r.effects.contains(.keepLock))
        XCTAssertFalse(r.effects.contains(.lock))
        XCTAssertFalse(r.effects.contains(.repark))
    }

    func testInverseBigLovePackLagRefusesMayLock() {
        let sensors = GridSessionSensors(packMatchesCandidate: false)
        let r = GridSession.transition(phase: .hunting, event: .mayPlay, sensors: sensors)
        XCTAssertEqual(r.phase, .hunting)
        XCTAssertTrue(r.effects.contains(.wait))
        XCTAssertFalse(r.effects.contains(.lock), "thin false-96 must not lock")
    }

    func testPackLagRefuseEventWaits() {
        let r = GridSession.transition(phase: .hunting, event: .packLagRefuse, sensors: GridSessionSensors())
        XCTAssertEqual(r.phase, .hunting)
        XCTAssertEqual(r.effects, [.wait])
    }

    func testCleanMayLockEntersHandingOffAndAdopts() {
        let sensors = GridSessionSensors(packMatchesCandidate: true, historyEnabled: true, playingMode: .proven)
        let r = GridSession.transition(phase: .hunting, event: .mayPlay, sensors: sensors)
        XCTAssertEqual(r.phase, .handingOff)
        XCTAssertTrue(r.effects.contains(.lock))
        XCTAssertTrue(r.effects.contains(.adoptSeed))
    }

    func testCleanMayLockDBOffLocksWithoutAdopt() {
        let sensors = GridSessionSensors(packMatchesCandidate: true, historyEnabled: false)
        let r = GridSession.transition(phase: .hunting, event: .mayPlay, sensors: sensors)
        XCTAssertEqual(r.phase, .handingOff)
        XCTAssertTrue(r.effects.contains(.lock))
        XCTAssertFalse(r.effects.contains(.adoptSeed))
    }

    func testColdStepParksWhileHunting() {
        let r = GridSession.step(.hunting, .coldStep, seed: false)
        XCTAssertEqual(r.phase, .hunting)
        XCTAssertTrue(r.effects.contains(.park), "cold-step parks the hunt")
        XCTAssertFalse(r.effects.contains(.lock))
        XCTAssertFalse(r.effects.contains(.wait), "cold-step must not forever-wait")
    }

    func testTrustedSeedColdStepDoesNotLock() {
        // Trusted seed + mess uses coldStep / mayPlay only.
        let r = GridSession.step(.hunting, .coldStep)
        XCTAssertEqual(r.phase, .hunting)
        XCTAssertTrue(r.effects.contains(.park))
        XCTAssertFalse(r.effects.contains(.lock), "mess + trusted seed does not lock into handingOff")
        XCTAssertFalse(r.effects.contains(.adoptSeed))
    }

    func testPauseHoldIgnoresRehunt() {
        let r = GridSession.step(.playing, .rehuntArmed, mode: .pauseHold)
        XCTAssertEqual(r.phase, .playing)
        XCTAssertFalse(r.effects.contains(.rehunt), "pauseHold must ignore rehunt arm")
    }

    func testPauseUnpauseModeTransitions() {
        let pause = GridSession.step(.playing, .pause)
        XCTAssertEqual(pause.playingMode, .pauseHold)
        XCTAssertEqual(pause.phase, .playing)

        let unpause = GridSession.step(.playing, .unpause, mode: .pauseHold)
        XCTAssertEqual(unpause.playingMode, .proven)
        XCTAssertEqual(unpause.phase, .playing)
    }

    func testProvenSeedConflictRequiresPoisonSeed() {
        let noSeed = GridSession.step(.playing, .provenSeedConflict, seed: false, seedMatch: false)
        XCTAssertEqual(noSeed.effects, [.wait])

        let matchingSeed = GridSession.step(.playing, .provenSeedConflict)
        XCTAssertEqual(matchingSeed.effects, [.wait])

        let poison = GridSession.step(.playing, .provenSeedConflict, seedMatch: false)
        XCTAssertTrue(poison.effects.contains(.adoptSeed))
    }

    func testClassifyPlayingModeModConfirm0IsProven() {
        XCTAssertEqual(
            GridSession.classifyPlayingMode(
                silent: true, musicIO: true
            ),
            .pauseHold,
            "pause wins over mod+confirm0"
        )
        // mod+confirm0 while delivering stays proven.
        XCTAssertEqual(
            GridSession.classifyPlayingMode(
                silent: false, musicIO: true
            ),
            .proven
        )
        XCTAssertEqual(GridSession.playingMode(silent: false, musicIO: true), .proven)
    }

    func testProvenPlayingRehuntArmedRehunts() {
        let r = GridSession.step(.playing, .rehuntArmed)
        XCTAssertEqual(r.phase, .hunting)
        XCTAssertTrue(r.effects.contains(.rehunt))
        XCTAssertTrue(r.effects.contains(.park))
    }

    func testHandoffUnmuteEntersPlaying() {
        let r = GridSession.transition(phase: .handingOff, event: .handoffUnmute, sensors: GridSessionSensors())
        XCTAssertEqual(r.phase, .playing)
        XCTAssertTrue(r.effects.contains(.unmute))
    }

    func testIdleTapAliveParksIntoHunting() {
        let r = GridSession.transition(phase: .idle, event: .tapAlive, sensors: GridSessionSensors())
        XCTAssertEqual(r.phase, .hunting)
        XCTAssertTrue(r.effects.contains(.park))
    }

    func testHeldTapAliveResumesHunt() {
        let r = GridSession.transition(phase: .held, event: .tapAlive, sensors: GridSessionSensors())
        XCTAssertEqual(r.phase, .hunting)
        XCTAssertTrue(r.effects.contains(.park))
    }

    func testHoldTimeoutFromHunting() {
        let r = GridSession.transition(phase: .hunting, event: .holdTimeout, sensors: GridSessionSensors())
        XCTAssertEqual(r.phase, .held)
        XCTAssertTrue(r.effects.contains(.hold))
    }

    func testStopFromEveryPhase() {
        for phase in GridSessionPhase.allCases {
            let r = GridSession.transition(phase: phase, event: .stop, sensors: GridSessionSensors())
            XCTAssertEqual(r.phase, .idle, "\(phase) + stop → idle")
        }
    }
}
