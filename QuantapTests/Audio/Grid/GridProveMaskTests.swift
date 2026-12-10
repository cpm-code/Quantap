@testable import Quantap
import XCTest

/// Unified grid prove: gapless keep (fence) + post-lock scrub (rehunt shield).
final class GridProveMaskTests: XCTestCase {
    func testCasesCovered() {
        XCTAssertEqual(GridProveState.allCases, [.idle, .proving])
        XCTAssertEqual(GridProveKind.allCases, [.none, .keep, .scrub])
        XCTAssertEqual(GridProveEvent.allCases, [.trackNotifyKeep, .postLockUnmute, .provenSame, .provenClean, .dropRehunt, .clear])
        XCTAssertEqual(GridProveAction.allCases, [.none, .armKeep, .armScrub, .release, .wipeAndClear, .clearOnly])
    }

    func testKeepProveDelayFramesFollowPlayHoldNotTheAfterHoldFade() {
        XCTAssertEqual(KeepProveDelay.fadeFrames, MixHuntFade.inAfterHoldFrames)
        XCTAssertEqual(KeepProveDelay.fadeFrames, 2 * Int(quantapDSPSourceBlockFrames))
        let hold = ClockDomainPreRoll.holdFrames(sampleRate: StreamFormat.cdRate)
        XCTAssertEqual(
            KeepProveDelay.frames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512),
            hold,
            "soft-keep lead is live play_hold, not the after-hold fade"
        )
        XCTAssertEqual(KeepProveDelay.bytes(sampleRate: StreamFormat.cdRate, bytesPerFrame: 8, ioProcFrames: 512), hold * 8)
        XCTAssertGreaterThan(hold, KeepProveDelay.fadeFrames, "play_hold outlasts the after-hold fade at 44.1")
        for rate in [StreamFormat.cdRate, 96_000.0, 192_000.0] {
            let h = ClockDomainPreRoll.holdFrames(sampleRate: rate)
            XCTAssertEqual(KeepProveDelay.frames(sampleRate: rate), h)
            XCTAssertEqual(h, Int(quantap_play_hold_samples(rate)), "rate \(rate)")
        }
    }

    func testArmKeepFromAnyState() {
        for state in GridProveState.allCases {
            for kind in GridProveKind.allCases {
                XCTAssertEqual(GridProveMask.action(state: state, kind: kind, event: .trackNotifyKeep), .armKeep)
                XCTAssertEqual(GridProveMask.nextState(state: state, action: .armKeep), .idle, "keep arms as playing (idle+keep)")
                XCTAssertEqual(GridProveMask.nextKind(kind: kind, action: .armKeep), .keep)
            }
        }
    }

    func testArmScrubFromAnyState() {
        for state in GridProveState.allCases {
            for kind in GridProveKind.allCases {
                let action = GridProveMask.action(state: state, kind: kind, event: .postLockUnmute)
                let blocksKeep = kind == .keep
                let alreadyScrub = kind == .scrub && state == .proving
                if blocksKeep || alreadyScrub {
                    XCTAssertEqual(action, .none, "\(state)/\(kind) must not re-arm scrub")
                } else {
                    XCTAssertEqual(action, .armScrub, "\(state)/\(kind)")
                }
                XCTAssertEqual(GridProveMask.nextKind(kind: kind, action: .armScrub), .scrub)
            }
        }
    }

    func testProvenSameOnlyForKeep() {
        XCTAssertEqual(GridProveMask.action(state: .idle, kind: .keep, event: .provenSame), .release, "armed keep is idle+keep")
        XCTAssertEqual(GridProveMask.action(state: .proving, kind: .keep, event: .provenSame), .release)
        XCTAssertEqual(GridProveMask.action(state: .proving, kind: .scrub, event: .provenSame), .none)
        XCTAssertEqual(GridProveMask.nextState(state: .idle, action: .release), .idle)
    }

    func testProvenCleanOnlyForScrub() {
        XCTAssertEqual(GridProveMask.action(state: .idle, kind: .scrub, event: .provenClean), .none)
        XCTAssertEqual(GridProveMask.action(state: .proving, kind: .scrub, event: .provenClean), .release)
        XCTAssertEqual(GridProveMask.action(state: .proving, kind: .keep, event: .provenClean), .none)
    }

    func testDropRehuntAlwaysWipes() {
        for state in GridProveState.allCases {
            for kind in GridProveKind.allCases {
                XCTAssertEqual(GridProveMask.action(state: state, kind: kind, event: .dropRehunt), .wipeAndClear)
                XCTAssertEqual(GridProveMask.nextState(state: state, action: .wipeAndClear), .idle)
                XCTAssertEqual(GridProveMask.nextKind(kind: kind, action: .wipeAndClear), .none)
            }
        }
    }

    func testClearOnlyWhenArmed() {
        XCTAssertEqual(GridProveMask.action(state: .idle, kind: .none, event: .clear), .none)
        XCTAssertEqual(GridProveMask.action(state: .proving, kind: .keep, event: .clear), .clearOnly)
        XCTAssertEqual(GridProveMask.action(state: .proving, kind: .scrub, event: .clear), .clearOnly)
        XCTAssertEqual(GridProveMask.action(state: .idle, kind: .keep, event: .clear), .clearOnly)
    }

    func testAllowanceShieldBlocksRehuntForScrubSeekOnly() {
        XCTAssertTrue(GridProveMask.mayRehunt(state: .idle, kind: .none))
        XCTAssertTrue(GridProveMask.mayRehunt(state: .proving, kind: .keep), "keep is playing with grace — no prove shield")
        XCTAssertTrue(GridProveMask.mayRehunt(state: .idle, kind: .keep))
        XCTAssertFalse(GridProveMask.mayRehunt(state: .proving, kind: .scrub))
        XCTAssertTrue(GridProveMask.shieldsRehunt(state: .proving, kind: .scrub))
        XCTAssertFalse(GridProveMask.shieldsRehunt(state: .proving, kind: .keep), "keep tracking is playing; C++ keepWatch owns Leave")
        XCTAssertFalse(GridProveMask.shieldsRehunt(state: .idle, kind: .keep))
        XCTAssertFalse(GridProveMask.shieldsRehunt(state: .proving, kind: .none))
    }

    func testMayReleaseKeepKindAlone() {
        XCTAssertTrue(GridProveMask.mayReleaseKeep(state: .idle, kind: .keep), "armed keep is idle+keep (playing)")
        XCTAssertTrue(GridProveMask.mayReleaseKeep(state: .proving, kind: .keep))
        XCTAssertFalse(GridProveMask.mayReleaseKeep(state: .idle, kind: .none))
        XCTAssertFalse(GridProveMask.mayReleaseKeep(state: .proving, kind: .scrub))
    }

    func testGaplessPreFenceHelpers() {
        XCTAssertTrue(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: true))
        XCTAssertFalse(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: false))
        XCTAssertTrue(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: true))
        XCTAssertFalse(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: false))
    }

    func testKeepHappyPathArmPlayingRelease() {
        var state = GridProveState.idle
        var kind = GridProveKind.none
        let arm = GridProveMask.action(state: state, kind: kind, event: .trackNotifyKeep)
        XCTAssertEqual(arm, .armKeep)
        state = GridProveMask.nextState(state: state, action: arm)
        kind = GridProveMask.nextKind(kind: kind, action: arm)
        XCTAssertEqual(state, .idle, "keep looks like playing")
        XCTAssertEqual(kind, .keep)
        XCTAssertFalse(GridProveMask.shieldsRehunt(state: state, kind: kind))
        XCTAssertTrue(GridProveMask.mayRehunt(state: state, kind: kind), "keep is playing with grace — C++ keepWatch owns Leave")

        let release = GridProveMask.action(state: state, kind: kind, event: .provenSame)
        XCTAssertEqual(release, .release)
        state = GridProveMask.nextState(state: state, action: release)
        kind = GridProveMask.nextKind(kind: kind, action: release)
        XCTAssertEqual(state, .idle)
        XCTAssertEqual(kind, .none)
    }

    func testScrubHappyPathArmRelease() {
        var state = GridProveState.idle
        var kind = GridProveKind.none
        let arm = GridProveMask.action(state: state, kind: kind, event: .postLockUnmute)
        XCTAssertEqual(arm, .armScrub)
        state = GridProveMask.nextState(state: state, action: arm)
        kind = GridProveMask.nextKind(kind: kind, action: arm)
        XCTAssertEqual(state, .proving)
        XCTAssertEqual(kind, .scrub)
        XCTAssertFalse(GridProveMask.mayRehunt(state: state, kind: kind))
        let release = GridProveMask.action(state: state, kind: kind, event: .provenClean)
        XCTAssertEqual(release, .release)
        state = GridProveMask.nextState(state: state, action: release)
        kind = GridProveMask.nextKind(kind: kind, action: release)
        XCTAssertEqual(state, .idle)
        XCTAssertTrue(GridProveMask.mayRehunt(state: state, kind: kind))
    }

    func testPostLockUnmuteDoesNotReplaceKeep() {
        for state in GridProveState.allCases {
            let arm = GridProveMask.action(state: state, kind: .keep, event: .postLockUnmute)
            XCTAssertEqual(arm, .none, "\(state) keep must not be overwritten by scrub arm")
        }
        // Already-armed scrub is a no-op (counters stay).
        XCTAssertEqual(GridProveMask.action(state: .proving, kind: .scrub, event: .postLockUnmute), .none)
        // Idle may arm scrub.
        XCTAssertEqual(GridProveMask.action(state: .idle, kind: .none, event: .postLockUnmute), .armScrub)
    }

    func testPendingWrongHzStepBranches() {
        XCTAssertFalse(
            PendingWrongHzStep.shouldDrop(
                whyWrongHz: false, ownsLock: true, shieldUp: true,
                hardResidual: false, cadenceOutsideBand: true
            ),
            "gridOff leave is not this gate"
        )
        XCTAssertFalse(
            PendingWrongHzStep.shouldDrop(
                whyWrongHz: true, ownsLock: false, shieldUp: true,
                hardResidual: false, cadenceOutsideBand: true
            ),
            "a hunting Step still runs"
        )
        let rows: [(shield: Bool, hard: Bool, outside: Bool, drop: Bool, name: String)] = [
            (false, false, false, true, "healthy after release"),
            (true, false, false, true, "healthy while shield up"),
            (false, true, false, true, "healthy even if a hard flag lingers"),
            (true, true, false, true, "healthy under shield and hard"),
            (false, false, true, false, "still outside, shield down — real leave"),
            (true, false, true, true, "still outside, shield up — fence owns leave"),
            (false, true, true, false, "hard residual, shield down"),
            (true, true, true, false, "hard residual punches the shield"),
        ]
        for row in rows {
            XCTAssertEqual(
                PendingWrongHzStep.shouldDrop(
                    whyWrongHz: true,
                    ownsLock: true,
                    shieldUp: row.shield,
                    hardResidual: row.hard,
                    cadenceOutsideBand: row.outside
                ),
                row.drop,
                row.name
            )
        }
    }

    @MainActor

    func testTotalTransitionTableClosed() {
        for state in GridProveState.allCases {
            for kind in GridProveKind.allCases {
                for event in GridProveEvent.allCases {
                    let action = GridProveMask.action(state: state, kind: kind, event: event)
                    XCTAssertTrue(GridProveAction.allCases.contains(action), "\(state)/\(kind)/\(event) → \(action)")
                    let next = GridProveMask.nextState(state: state, action: action)
                    XCTAssertTrue(GridProveState.allCases.contains(next), "nextState \(state)/\(action)")
                    let nextK = GridProveMask.nextKind(kind: kind, action: action)
                    XCTAssertTrue(GridProveKind.allCases.contains(nextK), "nextKind \(kind)/\(action)")
                }
            }
        }
    }
}
