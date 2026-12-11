@testable import Quantap
import Testing

struct GridSessionTests {
    @Test func caseIterableCounts() {
        #expect(GridSessionPhase.allCases.count == 5)
        #expect(GridSessionEvent.allCases.count == 13)
        #expect(GridSessionEffect.allCases.count == 9)
        #expect(GridPlayingMode.allCases.count == 2)
        #expect(GridMixHuntState.allCases.count == 5)
        #expect(GridCadenceDuty.allCases.count == 3)
        #expect(GridMixHuntState.self == GridSessionPhase.self, "GridMixHuntState is a typealias of GridSessionPhase")
        // Session SM playing modes are pauseHold / proven only.
        #expect(!(GridPlayingMode.allCases.map { String(describing: $0) }
                .contains(where: { $0.lowercased().contains("soft") })), "GridPlayingMode has pauseHold / proven only")
        #expect(!(GridSessionEvent.allCases.map { String(describing: $0) }
                .contains(where: {
                    $0.lowercased().contains("softlock")
                        || $0.lowercased().contains("softvolume")
                })), "GridSessionEvent has no softlock/softvolume cases")
    }

    @Test func phaseRoundTripWithMixHuntState() {
        for phase in GridSessionPhase.allCases {
            let mix: GridMixHuntState = phase
            #expect(mix == phase)
            #expect(GridSession.ownsLockRate(phase) == (phase == .handingOff || phase == .playing))
        }
    }

    /// `.handingOff` keeps the DAC gate closed until post-lock unmute.
    @Test func pendingKeepEgressArmsOnlyWhilePlaying() {
        for phase in GridSessionPhase.allCases {
            let may = GridSession.mayArmPendingKeepEgress(phase: phase)
            #expect(may == (phase == .playing), "\(phase)")
            if may {
                #expect(GridSession.ownsLockRate(phase), "arming implies a held lock rate")
                #expect(GridSession.mayRehunt(phase: phase), "same phase that may rehunt")
            }
        }
        #expect(!(GridSession.mayArmPendingKeepEgress(phase: .handingOff)), "handingOff: post-lock unmute is the sole opener")
    }

    @Test func cppHuntStateMapsPlayingToHuntingListen() {
        #expect(GridSession.cppHuntState(from: .handingOff) == Int32(quantapGridHuntStateHunting))
        #expect(GridSession.cppHuntState(from: .playing) == Int32(quantapGridHuntStateHunting))
        #expect(GridSession.phase(fromCppState: Int32(quantapGridHuntStateHunting)) == .hunting, "C++ hunting does not recover Swift playing — phase is authoritative")
    }

    @Test func everyPhaseEventComboIsDefined() {
        var seen = 0
        for phase in GridSessionPhase.allCases {
            for event in GridSessionEvent.allCases {
                for mode in GridPlayingMode.allCases {
                    for gridClean in [true, false] {
                        let sensors = GridSessionSensors(
                            hasTrustedSeed: true,
                            seedMatchesLock: true,
                            packMatchesCandidate: true,
                            historyEnabled: true,
                            gridClean: gridClean,
                            playingMode: mode
                        )
                        let result = GridSession.transition(phase: phase, event: event, sensors: sensors)
                        #expect(GridSessionPhase.allCases.contains(result.phase), "phase=\(phase) event=\(event) mode=\(mode) clean=\(gridClean) → \(result.phase)")
                        #expect(GridPlayingMode.allCases.contains(result.playingMode), "mode out of range")
                        for effect in result.effects {
                            #expect(GridSessionEffect.allCases.contains(effect), "unknown effect \(effect)")
                        }
                        seen += 1
                    }
                }
            }
        }
        #expect(seen == GridSessionPhase.allCases.count
            * GridSessionEvent.allCases.count
            * GridPlayingMode.allCases.count
            * 2) // gridClean true/false
    }

    @Test func handingOffNeverRehunts() {
        let sensors = GridSessionSensors(playingMode: .proven)
        for event in [
            GridSessionEvent.rehuntArmed,
            .provenSeedConflict,
        ] {
            let r = GridSession.transition(phase: .handingOff, event: event, sensors: sensors)
            #expect(r.phase == .handingOff, "\(event) must stay handingOff")
            #expect(!(r.effects.contains(.rehunt)), "\(event) rehunt illegal")
            #expect(r.effects.contains(.wait), "\(event) waits")
        }
        #expect(!(GridSession.mayRehunt(phase: .handingOff)))
        #expect(GridSession.mayRehunt(phase: .playing))
    }

    @Test func bigLoveProvenSeedConflictAdoptsNeverRehunts() {
        let sensors = GridSessionSensors(hasTrustedSeed: true, seedMatchesLock: false, historyEnabled: true, playingMode: .proven)
        let r = GridSession.transition(phase: .playing, event: .provenSeedConflict, sensors: sensors)
        #expect(r.phase == .playing)
        #expect(r.playingMode == .proven)
        #expect(r.effects.contains(.adoptSeed), "must adopt poison seed := lock")
        #expect(!(r.effects.contains(.rehunt)), "must not rehunt")
    }

    @Test func bigLoveProvenSeedConflictDBOffDoesNotAdopt() {
        let sensors = GridSessionSensors(hasTrustedSeed: true, seedMatchesLock: false, historyEnabled: false, playingMode: .proven)
        let r = GridSession.transition(phase: .playing, event: .provenSeedConflict, sensors: sensors)
        #expect(r.phase == .playing)
        #expect(!(r.effects.contains(.adoptSeed)), "DB off — no remember")
        #expect(!(r.effects.contains(.rehunt)))
    }

    @Test func sessionOmitsRetiredHuntSymbols() {
        let names = GridSessionPhase.allCases.map { String(describing: $0) }
            + GridSessionEvent.allCases.map { String(describing: $0) }
            + GridSessionEffect.allCases.map { String(describing: $0) }
            + GridPlayingMode.allCases.map { String(describing: $0) }
            + GridCadenceDuty.allCases.map { String(describing: $0) }
        for name in names {
            #expect(!(name.lowercased().contains("soft")), "\(name)")
        }
    }

    @Test func helloNilSeedTrackKeepStaysLocked() {
        for phase in [GridSessionPhase.playing, .handingOff] {
            let keep = GridSession.step(phase, .trackKeep, seed: false, seedMatch: false)
            #expect(keep.phase == phase, "\(phase) nil-seed keep stays")
            #expect(keep.effects.contains(.keepLock))
            #expect(!(keep.effects.contains(.repark)))
            #expect(!(keep.effects.contains(.rehunt)))
            #expect(!(keep.effects.contains(.adoptSeed)), "keep must not remember A's Hz into B (Hello)")
            let repark = GridSession.step(phase, .trackRepark, seedMatch: false)
            #expect(repark.phase == .hunting, "\(phase) DB other-rate reparks")
            #expect(repark.effects.contains(.repark))
            #expect(repark.effects.contains(.park))
            #expect(!(repark.effects.contains(.keepLock)))
        }
    }

    @Test func albumKeepCleanGridKeepsLock() {
        for phase in [GridSessionPhase.playing, .handingOff] {
            let r = GridSession.step(phase, .trackKeep)
            #expect(r.phase == phase, "\(phase) clean keep stays")
            #expect(r.effects.contains(.keepLock))
            #expect(!(r.effects.contains(.lock)), "clean keep is keepLock, not prove-lock")
            #expect(!(r.effects.contains(.repark)))
            #expect(!(r.effects.contains(.rehunt)), "gapless must not rehunt")
            #expect(!(r.effects.contains(.park)), "gapless must not park/hunt")
            #expect(!(r.effects.contains(.adoptSeed)), "keep must not remember A's Hz into B")
        }
    }

    @Test func gaplessKeepLockIgnoresEarlyGoAndLeftoverPack() {
        for state in GridMixHuntState.allCases {
            let applies = GridMixHunt.packMatchEarlyGoApplies(state: state)
            #expect(applies == (state == .hunting), "early-go applies only while hunting — got \(state)")
        }
        #expect(TrackRateRace.gridCleanForPendingFlush(
            confirm16: 0, confirm24: 1, modified24: false
        ), "c24=1 is clean for keepLock — not the hunt-wait dial")
        #expect(GridMixHunt.packMatchLockConfirmNeeded(candidateHz: 176_400) == Int(quantap_grid_ioproc_count(176_400, Int32(quantapIOProcDialHuntWait))))
        #expect(!(GridMixHunt.packMatchEarlyGoApplies(state: .playing)))
        #expect(!(GridMixHunt.packMatchEarlyGoApplies(state: .handingOff)))
        for phase in [GridSessionPhase.playing, .handingOff] {
            let r = GridSession.transition(
                phase: phase,
                event: .trackKeep,
                sensors: GridSessionSensors(
                    hasTrustedSeed: true,
                    seedMatchesLock: true,
                    packMatchesCandidate: false,
                    gridClean: true,
                    playingMode: .proven
                )
            )
            #expect(r.phase == phase, "\(phase) leftover pack still keep")
            #expect(r.effects.contains(.keepLock))
            #expect(!(r.effects.contains(.rehunt)))
            #expect(!(r.effects.contains(.repark)))
            #expect(!(r.effects.contains(.park)))
            #expect(!(r.effects.contains(.lock)))
        }
        for state in [GridMixHuntState.playing, .handingOff] {
            #expect(TrackRateRace.mayKeepLockAcrossTrack(
                huntState: state,
                lockedHz: StreamFormat.cdRate
            ), "\(state) 44.1→44.1 keep")
            #expect(GridSession.ownsLockRate(state), "\(state) owns lock — early-go N/A")
        }
    }

    @Test func playingDirtyGridTrackKeepStillKeepsWithoutPull() {
        let r = GridSession.step(.playing, .trackKeep)
        #expect(r.phase == .playing, "dirty keep stays playing — test, don't pull")
        #expect(r.effects.contains(.keepLock))
        #expect(!(r.effects.contains(.lock)), "no prove-scrub on same-rate keep")
        #expect(!(r.effects.contains(.repark)))
        #expect(!(r.effects.contains(.rehunt)))
    }
}
