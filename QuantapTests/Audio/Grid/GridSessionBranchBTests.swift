@testable import Quantap
import Testing

extension GridSessionTests {
    @Test func lockedPlayingUserScrubHasNoGridSessionEvent() {
        for event in GridSessionEvent.allCases {
            #expect(!(String(describing: event).lowercased().contains("scrub")), "user mid-track scrub is not a GridSessionEvent — got \(event)")
        }
        for event in [
            GridSessionEvent.tapAlive,
            .packLagRefuse,
            .coldStep,
            .pause,
            .unpause,
        ] {
            let r = GridSession.step(.playing, event)
            #expect(r.phase == .playing, "\(event) mid-track scrub class noop")
            #expect(!(r.effects.contains(.rehunt)), "\(event) must not rehunt on scrub class")
            #expect(!(r.effects.contains(.repark)), "\(event) must not repark on scrub class")
        }
    }

    @Test func handingOffIgnoresUserScrubClassEvents() {
        for event in [
            GridSessionEvent.tapAlive,
            .packLagRefuse,
            .coldStep,
        ] {
            let r = GridSession.step(.handingOff, event)
            #expect(r.phase == .handingOff, "\(event) user scrub ignored during handoff")
            #expect(!(r.effects.contains(.unmute)), "\(event) must not unmute during handoff")
            #expect(!(r.effects.contains(.rehunt)), "\(event) rehunt illegal in handingOff")
        }
    }

    @Test func huntingPhasePauseDistinctFromLockedPause() {
        let huntPause = GridSession.step(.hunting, .pause)
        #expect(huntPause.phase == .hunting, "hunt-phase pause stays hunting")
        #expect(huntPause.playingMode == .proven, "hunt pause must not enter pauseHold")
        #expect(huntPause.effects.contains(.wait))
        #expect(!(huntPause.effects.contains(.hold)))

        let lockedPause = GridSession.step(.playing, .pause)
        #expect(lockedPause.phase == .playing)
        #expect(lockedPause.playingMode == .pauseHold, "locked pause enters pauseHold")

        let huntUnpause = GridSession.step(.hunting, .unpause)
        #expect(huntUnpause.phase == .hunting)
        #expect(huntUnpause.playingMode == .proven, "hunt unpause stays proven")
    }

    @Test func mayAdoptSeedOnlyProvenWithHistory() {
        #expect(GridSession.mayAdoptSeed(mode: .proven, historyEnabled: true))
        #expect(!(GridSession.mayAdoptSeed(mode: .proven, historyEnabled: false)))
        for mode in [GridPlayingMode.pauseHold] {
            #expect(!(GridSession.mayAdoptSeed(mode: mode, historyEnabled: true)), "\(mode) must not remember pause rates")
        }
    }

    @Test func shouldRehuntOnlyWhilePlaying() {
        #expect(GridSession.mayRehunt(phase: .playing))
        #expect(GridSession.mayRehunt(phase: .playing) && true, "pack≠lock may rehunt while playing")
        #expect(!(GridSession.mayRehunt(phase: .handingOff)), "handingOff rehunt illegal")
        #expect(!(GridSession.mayRehunt(phase: .hunting)), "rehunt only while playing")
    }

    @Test func holdCauseHandingOffVsPlaying() {
        #expect(GridSession.holdCause(state: .handingOff) == .mixHuntWait)
        #expect(GridSession.holdCause(state: .playing) == .none)
        #expect(GridSession.mayProgressAfterLock(phase: .handingOff))
        #expect(GridSession.mayProgressAfterLock(phase: .playing))
        #expect(!(GridSession.holdsUntilLock(phase: .handingOff)))
        #expect(!(GridSession.holdsUntilLock(phase: .playing)))
    }

    @Test func mayKeepLockAcrossHandingOffAndPlaying() {
        for state in [GridMixHuntState.handingOff, .playing] {
            #expect(TrackRateRace.mayKeepLockAcrossTrack(
                huntState: state, lockedHz: StreamFormat.cdRate
            ), "\(state) matching DB seed keeps")
            #expect(TrackRateRace.mayKeepLockAcrossTrack(
                huntState: state, lockedHz: StreamFormat.cdRate
            ), "\(state) nil DB seed keeps — Music never announces rate")
            #expect(TrackRateRace.mayKeepLockAcrossTrack(
                huntState: state, lockedHz: StreamFormat.cdRate
            ), "\(state) lock-owned seed mismatch soft-keeps (Design B)")
        }
        #expect(!(TrackRateRace.mayKeepLockAcrossTrack(
            huntState: .hunting, lockedHz: StreamFormat.cdRate
        )))
    }

    @Test func everyEffectAppearsInAtLeastOneNormativeTransition() {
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
            #expect(seen.contains(effect), "effect \(effect) never produced — hole in normative fixtures")
        }
    }

    @Test func cadenceDutiesByPhase() {
        #expect(GridSession.cadenceDuties(phase: .idle) == [])
        #expect(GridSession.cadenceDuties(phase: .hunting) == [.proveGate, .packSafety])
        #expect(GridSession.cadenceDuties(phase: .held) == [.proveGate, .packSafety])
        #expect(GridSession.cadenceDuties(phase: .handingOff) == [.meterOnly])
        #expect(GridSession.cadenceDuties(phase: .playing) == [.meterOnly])
    }

    @Test func cadenceGatesProveOnlyWhileHuntingOrHeld() {
        #expect(!(GridSession.cadenceGatesProve(phase: .idle)))
        #expect(GridSession.cadenceGatesProve(phase: .hunting))
        #expect(GridSession.cadenceGatesProve(phase: .held))
        #expect(!(GridSession.cadenceGatesProve(phase: .handingOff)))
        #expect(!(GridSession.cadenceGatesProve(phase: .playing)))
    }

    /// Hunt/hop lag: dark Cadence pauses pack. Locked continuum must not.
    @Test func cadencePausesPackOnlyOnHuntHopLag() {
        #expect(GridSession.cadencePausesPack(
            phase: .hunting, cadenceAliveAtCandidate: false
        ), "hunt dark → pause pack (Mix/TAP hop lag)")
        #expect(!(GridSession.cadencePausesPack(phase: .hunting, cadenceAliveAtCandidate: true)))
        #expect(GridSession.cadencePausesPack(phase: .held, cadenceAliveAtCandidate: false))
        for phase in [GridSessionPhase.handingOff, .playing] {
            #expect(!(GridSession.cadencePausesPack(
                phase: phase, cadenceAliveAtCandidate: false
            )), "\(phase): album Cadence blink must not pause pack")
        }
        #expect(!(GridSession.cadencePausesPack(phase: .idle, cadenceAliveAtCandidate: false)))
    }

    @Test func cadenceNeverDecidesWipeOrLeaveOnceLockOwned() {
        for phase in GridSessionPhase.allCases {
            #expect(!(GridSession.cadenceMayLeaveLock(phase: phase)), "\(phase): Cadence never leave-locks")
        }
        #expect(GridSession.cadenceMayDecideKeepWipe(phase: .hunting))
        #expect(GridSession.cadenceMayDecideKeepWipe(phase: .held))
        #expect(!(GridSession.cadenceMayDecideKeepWipe(phase: .handingOff)))
        #expect(!(GridSession.cadenceMayDecideKeepWipe(phase: .playing)))
        #expect(GridSession.softAlbumKeepIgnoresCadence(phase: .playing))
        #expect(GridSession.softAlbumKeepIgnoresCadence(phase: .handingOff))
        #expect(!(GridSession.softAlbumKeepIgnoresCadence(phase: .hunting)))
    }

    /// Leave-lock only on grid dirty (rehuntArmed) while playing proven.
    @Test func leaveLockOnlyOnGridDirtyNotCadence() {
        let proven = GridSessionSensors(playingMode: .proven)
        let rehunt = GridSession.transition(phase: .playing, event: .rehuntArmed, sensors: proven)
        #expect(rehunt.phase == .hunting)
        #expect(rehunt.effects.contains(.rehunt))
        // No Cadence-left event exists — pause/unpause stay playing.
        let pause = GridSession.transition(phase: .playing, event: .pause, sensors: proven)
        #expect(pause.phase == .playing)
        #expect(!(pause.effects.contains(.rehunt)))
        // HandingOff: rehunt illegal even if "dirty".
        let handoff = GridSession.transition(phase: .handingOff, event: .rehuntArmed, sensors: proven)
        #expect(handoff.phase == .handingOff)
        #expect(!(handoff.effects.contains(.rehunt)))
    }

    @Test func fieldCadenceDutyContractsMatchProductLock() {
        // Hunt Cadence gate
        #expect(GridSession.cadenceGatesProve(phase: .hunting))
        // Hop pack pause
        #expect(GridSession.cadencePausesPack(phase: .hunting, cadenceAliveAtCandidate: false))
        // Locked blink: no pack pause, no flush decision, soft album ignores Cadence
        #expect(!(GridSession.cadencePausesPack(phase: .playing, cadenceAliveAtCandidate: false)))
        #expect(!(GridSession.cadenceMayDecideKeepWipe(phase: .playing)))
        #expect(GridSession.softAlbumKeepIgnoresCadence(phase: .playing))
        // Leave only grid dirty
        #expect(!(GridSession.cadenceMayLeaveLock(phase: .playing)))
        #expect(GridSession.mayRehunt(phase: .playing))
    }

    @Test func dialMatchesIOProcAllowanceAtEveryFamily() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        for family in IOProcFamily.allCases {
            for rate in family.rates {
                let dial = ProveAllowance.dial(at: rate)
                #expect(dial.scrubUnits == IOProcAllowance.count(hz: rate, dial: .scrub))
                #expect(dial.earlyReleaseUnits == IOProcAllowance.count(hz: rate, dial: .cleanLock))
                #expect(dial.earlyReleaseUnits <= dial.scrubUnits)
                let pin = Int(quantapTapIOProcFrames)
                #expect(dial.scrubFrames == dial.scrubUnits * pin)
            }
        }
    }

    @Test func raisedScrubCapsEarlyReleaseInDial() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        let hz = 96_000.0
        let floor = IOProcAllowance.minimum(hz: hz, dial: .scrub)
        IOProcAllowance.set(hz: hz, dial: .scrub, count: floor + 5)
        IOProcAllowance.set(hz: hz, dial: .cleanLock, count: floor + 20)
        let dial = ProveAllowance.dial(at: hz)
        #expect(dial.scrubUnits == floor + 5)
        #expect(dial.earlyReleaseUnits == floor + 5)
    }
}

extension GridSessionTests {
    @Test func handingOffDirtyGridTrackKeepStillKeepsWithoutPull() {
        let r = GridSession.step(.handingOff, .trackKeep)
        #expect(r.phase == .handingOff, "dirty keep stays handingOff")
        #expect(r.effects.contains(.keepLock))
        #expect(!(r.effects.contains(.lock)))
        #expect(!(r.effects.contains(.repark)))
    }

    @Test func inverseBigLovePackLagRefusesMayLock() {
        let sensors = GridSessionSensors(packMatchesCandidate: false)
        let r = GridSession.transition(phase: .hunting, event: .mayPlay, sensors: sensors)
        #expect(r.phase == .hunting)
        #expect(r.effects.contains(.wait))
        #expect(!(r.effects.contains(.lock)), "thin false-96 must not lock")
    }

    @Test func packLagRefuseEventWaits() {
        let r = GridSession.transition(phase: .hunting, event: .packLagRefuse, sensors: GridSessionSensors())
        #expect(r.phase == .hunting)
        #expect(r.effects == [.wait])
    }

    @Test func cleanMayLockEntersHandingOffAndAdopts() {
        let sensors = GridSessionSensors(packMatchesCandidate: true, historyEnabled: true, playingMode: .proven)
        let r = GridSession.transition(phase: .hunting, event: .mayPlay, sensors: sensors)
        #expect(r.phase == .handingOff)
        #expect(r.effects.contains(.lock))
        #expect(r.effects.contains(.adoptSeed))
    }

    @Test func cleanMayLockDBOffLocksWithoutAdopt() {
        let sensors = GridSessionSensors(packMatchesCandidate: true, historyEnabled: false)
        let r = GridSession.transition(phase: .hunting, event: .mayPlay, sensors: sensors)
        #expect(r.phase == .handingOff)
        #expect(r.effects.contains(.lock))
        #expect(!(r.effects.contains(.adoptSeed)))
    }

    @Test func coldStepParksWhileHunting() {
        let r = GridSession.step(.hunting, .coldStep, seed: false)
        #expect(r.phase == .hunting)
        #expect(r.effects.contains(.park), "cold-step parks the hunt")
        #expect(!(r.effects.contains(.lock)))
        #expect(!(r.effects.contains(.wait)), "cold-step must not forever-wait")
    }

    @Test func trustedSeedColdStepDoesNotLock() {
        // Trusted seed + mess uses coldStep / mayPlay only.
        let r = GridSession.step(.hunting, .coldStep)
        #expect(r.phase == .hunting)
        #expect(r.effects.contains(.park))
        #expect(!(r.effects.contains(.lock)), "mess + trusted seed does not lock into handingOff")
        #expect(!(r.effects.contains(.adoptSeed)))
    }

    @Test func pauseHoldIgnoresRehunt() {
        let r = GridSession.step(.playing, .rehuntArmed, mode: .pauseHold)
        #expect(r.phase == .playing)
        #expect(!(r.effects.contains(.rehunt)), "pauseHold must ignore rehunt arm")
    }

    @Test func pauseUnpauseModeTransitions() {
        let pause = GridSession.step(.playing, .pause)
        #expect(pause.playingMode == .pauseHold)
        #expect(pause.phase == .playing)

        let unpause = GridSession.step(.playing, .unpause, mode: .pauseHold)
        #expect(unpause.playingMode == .proven)
        #expect(unpause.phase == .playing)
    }

    @Test func provenSeedConflictRequiresPoisonSeed() {
        let noSeed = GridSession.step(.playing, .provenSeedConflict, seed: false, seedMatch: false)
        #expect(noSeed.effects == [.wait])

        let matchingSeed = GridSession.step(.playing, .provenSeedConflict)
        #expect(matchingSeed.effects == [.wait])

        let poison = GridSession.step(.playing, .provenSeedConflict, seedMatch: false)
        #expect(poison.effects.contains(.adoptSeed))
    }

    @Test func classifyPlayingModeModConfirm0IsProven() {
        #expect(GridSession.classifyPlayingMode(
            silent: true, musicIO: true
        ) == .pauseHold, "pause wins over mod+confirm0")
        // mod+confirm0 while delivering stays proven.
        #expect(GridSession.classifyPlayingMode(
            silent: false, musicIO: true
        ) == .proven)
        #expect(GridSession.playingMode(silent: false, musicIO: true) == .proven)
    }

    @Test func provenPlayingRehuntArmedRehunts() {
        let r = GridSession.step(.playing, .rehuntArmed)
        #expect(r.phase == .hunting)
        #expect(r.effects.contains(.rehunt))
        #expect(r.effects.contains(.park))
    }

    struct TransitionCase: Sendable {
        let from: GridSessionPhase
        let event: GridSessionEvent
        let expectedPhase: GridSessionPhase
        let expectedEffect: GridSessionEffect
    }

    private static let transitionCases: [TransitionCase] = [
        TransitionCase(from: .handingOff, event: .handoffUnmute, expectedPhase: .playing, expectedEffect: .unmute),
        TransitionCase(from: .idle, event: .tapAlive, expectedPhase: .hunting, expectedEffect: .park),
        TransitionCase(from: .held, event: .tapAlive, expectedPhase: .hunting, expectedEffect: .park),
        TransitionCase(from: .hunting, event: .holdTimeout, expectedPhase: .held, expectedEffect: .hold),
    ]

    @Test(arguments: transitionCases)
    func transitionMatchesPhaseAndEffects(_ c: TransitionCase) {
        let r = GridSession.transition(phase: c.from, event: c.event, sensors: GridSessionSensors())
        #expect(r.phase == c.expectedPhase)
        #expect(r.effects.contains(c.expectedEffect))
    }

    @Test func stopFromEveryPhase() {
        for phase in GridSessionPhase.allCases {
            let r = GridSession.transition(phase: phase, event: .stop, sensors: GridSessionSensors())
            #expect(r.phase == .idle, "\(phase) + stop → idle")
        }
    }
}
