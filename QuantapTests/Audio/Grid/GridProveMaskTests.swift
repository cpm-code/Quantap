@testable import Quantap
import Testing

/// Unified grid prove: gapless keep (fence) + post-lock scrub (rehunt shield).
struct GridProveMaskTests {
    @Test func casesCovered() {
        #expect(GridProveState.allCases == [.idle, .proving])
        #expect(GridProveKind.allCases == [.none, .keep, .scrub])
        #expect(GridProveEvent.allCases == [.trackNotifyKeep, .postLockUnmute, .provenSame, .provenClean, .dropRehunt, .clear])
        #expect(GridProveAction.allCases == [.none, .armKeep, .armScrub, .release, .wipeAndClear, .clearOnly])
    }

    @Test func keepProveDelayFramesFollowPlayHoldNotTheAfterHoldFade() {
        #expect(KeepProveDelay.fadeFrames == MixHuntFade.inAfterHoldFrames)
        #expect(KeepProveDelay.fadeFrames == 2 * Int(quantapDSPSourceBlockFrames))
        let hold = ClockDomainPreRoll.holdFrames(sampleRate: StreamFormat.cdRate)
        #expect(KeepProveDelay.frames(sampleRate: StreamFormat.cdRate, ioProcFrames: 512) == hold, "soft-keep lead is live play_hold, not the after-hold fade")
        #expect(KeepProveDelay.bytes(sampleRate: StreamFormat.cdRate, bytesPerFrame: 8, ioProcFrames: 512) == hold * 8)
        #expect(hold > KeepProveDelay.fadeFrames, "play_hold outlasts the after-hold fade at 44.1")
        for rate in [StreamFormat.cdRate, 96_000.0, 192_000.0] {
            let h = ClockDomainPreRoll.holdFrames(sampleRate: rate)
            #expect(KeepProveDelay.frames(sampleRate: rate) == h)
            #expect(h == Int(quantap_play_hold_samples(rate)), "rate \(rate)")
        }
    }

    @Test func armKeepFromAnyState() {
        for state in GridProveState.allCases {
            for kind in GridProveKind.allCases {
                #expect(GridProveMask.action(state: state, kind: kind, event: .trackNotifyKeep) == .armKeep)
                #expect(GridProveMask.nextState(state: state, action: .armKeep) == .idle, "keep arms as playing (idle+keep)")
                #expect(GridProveMask.nextKind(kind: kind, action: .armKeep) == .keep)
            }
        }
    }

    @Test func armScrubFromAnyState() {
        for state in GridProveState.allCases {
            for kind in GridProveKind.allCases {
                let action = GridProveMask.action(state: state, kind: kind, event: .postLockUnmute)
                let blocksKeep = kind == .keep
                let alreadyScrub = kind == .scrub && state == .proving
                if blocksKeep || alreadyScrub {
                    #expect(action == .none, "\(state)/\(kind) must not re-arm scrub")
                } else {
                    #expect(action == .armScrub, "\(state)/\(kind)")
                }
                #expect(GridProveMask.nextKind(kind: kind, action: .armScrub) == .scrub)
            }
        }
    }

    @Test func provenSameOnlyForKeep() {
        #expect(GridProveMask.action(state: .idle, kind: .keep, event: .provenSame) == .release, "armed keep is idle+keep")
        #expect(GridProveMask.action(state: .proving, kind: .keep, event: .provenSame) == .release)
        #expect(GridProveMask.action(state: .proving, kind: .scrub, event: .provenSame) == .none)
        #expect(GridProveMask.nextState(state: .idle, action: .release) == .idle)
    }

    @Test func provenCleanOnlyForScrub() {
        #expect(GridProveMask.action(state: .idle, kind: .scrub, event: .provenClean) == .none)
        #expect(GridProveMask.action(state: .proving, kind: .scrub, event: .provenClean) == .release)
        #expect(GridProveMask.action(state: .proving, kind: .keep, event: .provenClean) == .none)
    }

    @Test func dropRehuntAlwaysWipes() {
        for state in GridProveState.allCases {
            for kind in GridProveKind.allCases {
                #expect(GridProveMask.action(state: state, kind: kind, event: .dropRehunt) == .wipeAndClear)
                #expect(GridProveMask.nextState(state: state, action: .wipeAndClear) == .idle)
                #expect(GridProveMask.nextKind(kind: kind, action: .wipeAndClear) == .none)
            }
        }
    }

    @Test func clearOnlyWhenArmed() {
        #expect(GridProveMask.action(state: .idle, kind: .none, event: .clear) == .none)
        #expect(GridProveMask.action(state: .proving, kind: .keep, event: .clear) == .clearOnly)
        #expect(GridProveMask.action(state: .proving, kind: .scrub, event: .clear) == .clearOnly)
        #expect(GridProveMask.action(state: .idle, kind: .keep, event: .clear) == .clearOnly)
    }

    @Test func allowanceShieldBlocksRehuntForScrubSeekOnly() {
        #expect(GridProveMask.mayRehunt(state: .idle, kind: .none))
        #expect(GridProveMask.mayRehunt(state: .proving, kind: .keep), "keep is playing with grace — no prove shield")
        #expect(GridProveMask.mayRehunt(state: .idle, kind: .keep))
        #expect(!(GridProveMask.mayRehunt(state: .proving, kind: .scrub)))
        #expect(GridProveMask.shieldsRehunt(state: .proving, kind: .scrub))
        #expect(!(GridProveMask.shieldsRehunt(state: .proving, kind: .keep)), "keep tracking is playing; C++ keepWatch owns Leave")
        #expect(!(GridProveMask.shieldsRehunt(state: .idle, kind: .keep)))
        #expect(!(GridProveMask.shieldsRehunt(state: .proving, kind: .none)))
    }

    @Test func mayReleaseKeepKindAlone() {
        #expect(GridProveMask.mayReleaseKeep(state: .idle, kind: .keep), "armed keep is idle+keep (playing)")
        #expect(GridProveMask.mayReleaseKeep(state: .proving, kind: .keep))
        #expect(!(GridProveMask.mayReleaseKeep(state: .idle, kind: .none)))
        #expect(!(GridProveMask.mayReleaseKeep(state: .proving, kind: .scrub)))
    }

    @Test func gaplessPreFenceHelpers() {
        #expect(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: true))
        #expect(!(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: false)))
        #expect(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: true))
        #expect(!(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: false)))
    }

    @Test func keepHappyPathArmPlayingRelease() {
        var state = GridProveState.idle
        var kind = GridProveKind.none
        let arm = GridProveMask.action(state: state, kind: kind, event: .trackNotifyKeep)
        #expect(arm == .armKeep)
        state = GridProveMask.nextState(state: state, action: arm)
        kind = GridProveMask.nextKind(kind: kind, action: arm)
        #expect(state == .idle, "keep looks like playing")
        #expect(kind == .keep)
        #expect(!(GridProveMask.shieldsRehunt(state: state, kind: kind)))
        #expect(GridProveMask.mayRehunt(state: state, kind: kind), "keep is playing with grace — C++ keepWatch owns Leave")

        let release = GridProveMask.action(state: state, kind: kind, event: .provenSame)
        #expect(release == .release)
        state = GridProveMask.nextState(state: state, action: release)
        kind = GridProveMask.nextKind(kind: kind, action: release)
        #expect(state == .idle)
        #expect(kind == .none)
    }

    @Test func scrubHappyPathArmRelease() {
        var state = GridProveState.idle
        var kind = GridProveKind.none
        let arm = GridProveMask.action(state: state, kind: kind, event: .postLockUnmute)
        #expect(arm == .armScrub)
        state = GridProveMask.nextState(state: state, action: arm)
        kind = GridProveMask.nextKind(kind: kind, action: arm)
        #expect(state == .proving)
        #expect(kind == .scrub)
        #expect(!(GridProveMask.mayRehunt(state: state, kind: kind)))
        let release = GridProveMask.action(state: state, kind: kind, event: .provenClean)
        #expect(release == .release)
        state = GridProveMask.nextState(state: state, action: release)
        kind = GridProveMask.nextKind(kind: kind, action: release)
        #expect(state == .idle)
        #expect(GridProveMask.mayRehunt(state: state, kind: kind))
    }

    @Test func postLockUnmuteDoesNotReplaceKeep() {
        for state in GridProveState.allCases {
            let arm = GridProveMask.action(state: state, kind: .keep, event: .postLockUnmute)
            #expect(arm == .none, "\(state) keep must not be overwritten by scrub arm")
        }
        // Already-armed scrub is a no-op (counters stay).
        #expect(GridProveMask.action(state: .proving, kind: .scrub, event: .postLockUnmute) == .none)
        // Idle may arm scrub.
        #expect(GridProveMask.action(state: .idle, kind: .none, event: .postLockUnmute) == .armScrub)
    }

    @Test func pendingWrongHzStepBranches() {
        #expect(!(PendingWrongHzStep.shouldDrop(
            whyWrongHz: false, ownsLock: true, shieldUp: true,
            hardResidual: false, cadenceOutsideBand: true
        )), "gridOff leave is not this gate")
        #expect(!(PendingWrongHzStep.shouldDrop(
            whyWrongHz: true, ownsLock: false, shieldUp: true,
            hardResidual: false, cadenceOutsideBand: true
        )), "a hunting Step still runs")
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
            #expect(PendingWrongHzStep.shouldDrop(
                whyWrongHz: true,
                ownsLock: true,
                shieldUp: row.shield,
                hardResidual: row.hard,
                cadenceOutsideBand: row.outside
            ) == row.drop, "\(row.name)")
        }
    }

    @MainActor

    @Test func totalTransitionTableClosed() {
        for state in GridProveState.allCases {
            for kind in GridProveKind.allCases {
                for event in GridProveEvent.allCases {
                    let action = GridProveMask.action(state: state, kind: kind, event: event)
                    #expect(GridProveAction.allCases.contains(action), "\(state)/\(kind)/\(event) → \(action)")
                    let next = GridProveMask.nextState(state: state, action: action)
                    #expect(GridProveState.allCases.contains(next), "nextState \(state)/\(action)")
                    let nextK = GridProveMask.nextKind(kind: kind, action: action)
                    #expect(GridProveKind.allCases.contains(nextK), "nextKind \(kind)/\(action)")
                }
            }
        }
    }
}
