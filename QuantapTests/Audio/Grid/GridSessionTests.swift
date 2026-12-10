@testable import Quantap
import XCTest

final class GridSessionTests: XCTestCase {
    func testCaseIterableCounts() {
        XCTAssertEqual(GridSessionPhase.allCases.count, 5)
        XCTAssertEqual(GridSessionEvent.allCases.count, 13)
        XCTAssertEqual(GridSessionEffect.allCases.count, 9)
        XCTAssertEqual(GridPlayingMode.allCases.count, 2)
        XCTAssertEqual(GridMixHuntState.allCases.count, 5)
        XCTAssertEqual(GridCadenceDuty.allCases.count, 3)
        XCTAssertTrue(GridMixHuntState.self == GridSessionPhase.self, "GridMixHuntState is a typealias of GridSessionPhase")
        // Session SM playing modes are pauseHold / proven only.
        XCTAssertFalse(
            GridPlayingMode.allCases.map { String(describing: $0) }
                .contains(where: { $0.lowercased().contains("soft") }),
            "GridPlayingMode has pauseHold / proven only"
        )
        XCTAssertFalse(
            GridSessionEvent.allCases.map { String(describing: $0) }
                .contains(where: {
                    $0.lowercased().contains("softlock")
                        || $0.lowercased().contains("softvolume")
                }),
            "GridSessionEvent has no softlock/softvolume cases"
        )
    }

    func testPhaseRoundTripWithMixHuntState() {
        for phase in GridSessionPhase.allCases {
            let mix: GridMixHuntState = phase
            XCTAssertEqual(mix, phase)
            XCTAssertEqual(GridSession.ownsLockRate(phase), phase == .handingOff || phase == .playing)
        }
    }

    /// `.handingOff` keeps the DAC gate closed until post-lock unmute.
    func testPendingKeepEgressArmsOnlyWhilePlaying() {
        for phase in GridSessionPhase.allCases {
            let may = GridSession.mayArmPendingKeepEgress(phase: phase)
            XCTAssertEqual(may, phase == .playing, "\(phase)")
            if may {
                XCTAssertTrue(GridSession.ownsLockRate(phase), "arming implies a held lock rate")
                XCTAssertTrue(GridSession.mayRehunt(phase: phase), "same phase that may rehunt")
            }
        }
        XCTAssertFalse(GridSession.mayArmPendingKeepEgress(phase: .handingOff), "handingOff: post-lock unmute is the sole opener")
    }

    func testCppHuntStateMapsPlayingToHuntingListen() {
        XCTAssertEqual(GridSession.cppHuntState(from: .handingOff), Int32(quantapGridHuntStateHunting))
        XCTAssertEqual(GridSession.cppHuntState(from: .playing), Int32(quantapGridHuntStateHunting))
        XCTAssertEqual(
            GridSession.phase(fromCppState: Int32(quantapGridHuntStateHunting)),
            .hunting,
            "C++ hunting does not recover Swift playing — phase is authoritative"
        )
    }

    func testEveryPhaseEventComboIsDefined() {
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
                        XCTAssertTrue(
                            GridSessionPhase.allCases.contains(result.phase),
                            "phase=\(phase) event=\(event) mode=\(mode) clean=\(gridClean) → \(result.phase)"
                        )
                        XCTAssertTrue(GridPlayingMode.allCases.contains(result.playingMode), "mode out of range")
                        for effect in result.effects {
                            XCTAssertTrue(GridSessionEffect.allCases.contains(effect), "unknown effect \(effect)")
                        }
                        seen += 1
                    }
                }
            }
        }
        XCTAssertEqual(
            seen,
            GridSessionPhase.allCases.count
                * GridSessionEvent.allCases.count
                * GridPlayingMode.allCases.count
                * 2 // gridClean true/false
        )
    }

    func testHandingOffNeverRehunts() {
        let sensors = GridSessionSensors(playingMode: .proven)
        for event in [
            GridSessionEvent.rehuntArmed,
            .provenSeedConflict,
        ] {
            let r = GridSession.transition(phase: .handingOff, event: event, sensors: sensors)
            XCTAssertEqual(r.phase, .handingOff, "\(event) must stay handingOff")
            XCTAssertFalse(r.effects.contains(.rehunt), "\(event) rehunt illegal")
            XCTAssertTrue(r.effects.contains(.wait), "\(event) waits")
        }
        XCTAssertFalse(GridSession.mayRehunt(phase: .handingOff))
        XCTAssertTrue(GridSession.mayRehunt(phase: .playing))
    }

    func testBigLoveProvenSeedConflictAdoptsNeverRehunts() {
        let sensors = GridSessionSensors(hasTrustedSeed: true, seedMatchesLock: false, historyEnabled: true, playingMode: .proven)
        let r = GridSession.transition(phase: .playing, event: .provenSeedConflict, sensors: sensors)
        XCTAssertEqual(r.phase, .playing)
        XCTAssertEqual(r.playingMode, .proven)
        XCTAssertTrue(r.effects.contains(.adoptSeed), "must adopt poison seed := lock")
        XCTAssertFalse(r.effects.contains(.rehunt), "must not rehunt")
    }

    func testBigLoveProvenSeedConflictDBOffDoesNotAdopt() {
        let sensors = GridSessionSensors(hasTrustedSeed: true, seedMatchesLock: false, historyEnabled: false, playingMode: .proven)
        let r = GridSession.transition(phase: .playing, event: .provenSeedConflict, sensors: sensors)
        XCTAssertEqual(r.phase, .playing)
        XCTAssertFalse(r.effects.contains(.adoptSeed), "DB off — no remember")
        XCTAssertFalse(r.effects.contains(.rehunt))
    }

    func testSessionOmitsRetiredHuntSymbols() {
        let names = GridSessionPhase.allCases.map { String(describing: $0) }
            + GridSessionEvent.allCases.map { String(describing: $0) }
            + GridSessionEffect.allCases.map { String(describing: $0) }
            + GridPlayingMode.allCases.map { String(describing: $0) }
            + GridCadenceDuty.allCases.map { String(describing: $0) }
        for name in names {
            XCTAssertFalse(name.lowercased().contains("soft"), name)
        }
    }

    func testHelloNilSeedTrackKeepStaysLocked() {
        for phase in [GridSessionPhase.playing, .handingOff] {
            let keep = GridSession.step(phase, .trackKeep, seed: false, seedMatch: false)
            XCTAssertEqual(keep.phase, phase, "\(phase) nil-seed keep stays")
            XCTAssertTrue(keep.effects.contains(.keepLock))
            XCTAssertFalse(keep.effects.contains(.repark))
            XCTAssertFalse(keep.effects.contains(.rehunt))
            XCTAssertFalse(keep.effects.contains(.adoptSeed), "keep must not remember A's Hz into B (Hello)")
            let repark = GridSession.step(phase, .trackRepark, seedMatch: false)
            XCTAssertEqual(repark.phase, .hunting, "\(phase) DB other-rate reparks")
            XCTAssertTrue(repark.effects.contains(.repark))
            XCTAssertTrue(repark.effects.contains(.park))
            XCTAssertFalse(repark.effects.contains(.keepLock))
        }
    }

    func testAlbumKeepCleanGridKeepsLock() {
        for phase in [GridSessionPhase.playing, .handingOff] {
            let r = GridSession.step(phase, .trackKeep)
            XCTAssertEqual(r.phase, phase, "\(phase) clean keep stays")
            XCTAssertTrue(r.effects.contains(.keepLock))
            XCTAssertFalse(r.effects.contains(.lock), "clean keep is keepLock, not prove-lock")
            XCTAssertFalse(r.effects.contains(.repark))
            XCTAssertFalse(r.effects.contains(.rehunt), "gapless must not rehunt")
            XCTAssertFalse(r.effects.contains(.park), "gapless must not park/hunt")
            XCTAssertFalse(r.effects.contains(.adoptSeed), "keep must not remember A's Hz into B")
        }
    }

    func testGaplessKeepLockIgnoresEarlyGoAndLeftoverPack() {
        for state in GridMixHuntState.allCases {
            let applies = GridMixHunt.packMatchEarlyGoApplies(state: state)
            XCTAssertEqual(applies, state == .hunting, "early-go applies only while hunting — got \(state)")
        }
        XCTAssertTrue(
            TrackRateRace.gridCleanForPendingFlush(
                confirm16: 0, confirm24: 1, modified24: false
            ),
            "c24=1 is clean for keepLock — not the hunt-wait dial"
        )
        XCTAssertEqual(
            GridMixHunt.packMatchLockConfirmNeeded(candidateHz: 176_400),
            Int(quantap_grid_ioproc_count(176_400, Int32(quantapIOProcDialHuntWait)))
        )
        XCTAssertFalse(GridMixHunt.packMatchEarlyGoApplies(state: .playing))
        XCTAssertFalse(GridMixHunt.packMatchEarlyGoApplies(state: .handingOff))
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
            XCTAssertEqual(r.phase, phase, "\(phase) leftover pack still keep")
            XCTAssertTrue(r.effects.contains(.keepLock))
            XCTAssertFalse(r.effects.contains(.rehunt))
            XCTAssertFalse(r.effects.contains(.repark))
            XCTAssertFalse(r.effects.contains(.park))
            XCTAssertFalse(r.effects.contains(.lock))
        }
        for state in [GridMixHuntState.playing, .handingOff] {
            XCTAssertTrue(
                TrackRateRace.mayKeepLockAcrossTrack(
                    huntState: state,
                    lockedHz: StreamFormat.cdRate
                ),
                "\(state) 44.1→44.1 keep"
            )
            XCTAssertTrue(GridSession.ownsLockRate(state), "\(state) owns lock — early-go N/A")
        }
    }

    func testPlayingDirtyGridTrackKeepStillKeepsWithoutPull() {
        let r = GridSession.step(.playing, .trackKeep)
        XCTAssertEqual(r.phase, .playing, "dirty keep stays playing — test, don't pull")
        XCTAssertTrue(r.effects.contains(.keepLock))
        XCTAssertFalse(r.effects.contains(.lock), "no prove-scrub on same-rate keep")
        XCTAssertFalse(r.effects.contains(.repark))
        XCTAssertFalse(r.effects.contains(.rehunt))
    }
}
