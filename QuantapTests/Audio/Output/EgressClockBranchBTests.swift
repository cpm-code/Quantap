import os
@testable import Quantap
import Testing

extension EgressClockTests {
    @Test func chromeReadsDACIOPhaseFromSnapshot() {
        let snap = DACIOSnapshot(phase: .settling, targetHz: 96_000)
        #expect(snap.phase == .settling)
        #expect(abs((snap.targetHz) - 96_000) <= 0.5)
    }

    @Test func holdsEgressUntilProvenCoversIdleStartBeforePark() {
        #expect(!(GridSession.holdsUntilLock(phase: .idle)), "holdsUntilLock stays hunt-walk only")
        #expect(GridSession.holdsEgressUntilProven(phase: .idle), "idle Start must not coldStart/SetURI Mix×L before park/Play")
        for hold in [GridSessionPhase.hunting, .held] {
            #expect(GridSession.holdsUntilLock(phase: hold))
            #expect(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) egress held")
        }
        for open in [GridSessionPhase.playing, .handingOff] {
            #expect(!(GridSession.holdsUntilLock(phase: open)))
            #expect(!(GridSession.holdsEgressUntilProven(phase: open)), "\(open) may program after proven")
            #expect(GridSession.ownsLockRate(open))
        }
        #expect(GridSession.holdsEgressUntilProven(phase: .idle))
        #expect(GridSession.holdsEgressUntilProven(phase: .hunting))
    }

    @Test func playAndWaitReenterFailMustHoldWhileUnproven() {
        for hold in [GridSessionPhase.idle, .hunting, .held] {
            #expect(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) post-playAndWait reenter-fail must holdDownstream")
        }
        for open in [GridSessionPhase.playing, .handingOff] {
            #expect(!(GridSession.holdsEgressUntilProven(phase: open)), "\(open) post-playAndWait may continue")
        }
    }
}

final class RingHandle: @unchecked Sendable {
    let ring: OpaquePointer
    init(_ ring: OpaquePointer) {
        self.ring = ring
    }
}

final class ManagedAtomicFlag: @unchecked Sendable {
    private let lock = NSLock()
    private var flag = false
    var isSet: Bool {
        lock.lock()
        defer { lock.unlock() }
        return flag
    }

    func set() {
        lock.lock()
        flag = true
        lock.unlock()
    }
}

final class ManagedCounter: @unchecked Sendable {
    private let lock = NSLock()
    private var count = 0
    var value: Int {
        lock.lock()
        defer { lock.unlock() }
        return count
    }

    func increment() {
        lock.lock()
        count += 1
        lock.unlock()
    }
}

extension EgressClockTests {
    @Test func provenPlayOffMatchesAndHuntDoesNotProgram() {
        let mix = StreamFormat.cdRate
        let gridMultiple = 176_400.0
        #expect(GridHuntRate.from(hz: gridMultiple) != nil)
        #expect(GridHuntRate.from(hz: mix) != nil)
        for state in GridSessionPhase.allCases {
            let holds = GridSession.holdsUntilLock(phase: state)
            let want = GridSession.followMusicClockHz(state: state, lockedHz: mix, candidateHz: gridMultiple, mixHz: gridMultiple)
            if holds {
                #expect(want == gridMultiple, "\(state) still names the candidate")
            } else if state == .playing || state == .handingOff {
                #expect(want == mix, "\(state) programs the locked Mix, not 176.4")
            }
        }
    }

    @Test func pipeReadyOnAndOffSkipUSBWhileHuntHolds() {
        for state in GridSessionPhase.allCases {
            let holds = GridSession.holdsUntilLock(phase: state)
            let may = PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: holds)
            #expect(may == !holds, "\(state) Ready USB may=\(may) holds=\(holds)")
        }
        #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: true)))
        #expect(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: false))
        #expect(GridSession.holdsUntilLock(phase: .hunting))
        #expect(GridSession.holdsUntilLock(phase: .held))
        #expect(!(GridSession.holdsUntilLock(phase: .playing)))
        #expect(!(GridSession.holdsUntilLock(phase: .handingOff)))
    }

    @Test func applyReadyHTTPRearmAndClockOnlySkipWhileHuntHolds() {
        for hold in [GridSessionPhase.hunting, .held] {
            let holds = GridSession.holdsUntilLock(phase: hold)
            #expect(holds, "\(hold) holdsUntilLock")
            #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: holds)), "\(hold) clockOnly / Ready USB / SetURI helpers must skip")
        }
        for open in [GridSessionPhase.playing, .handingOff] {
            let holds = GridSession.holdsUntilLock(phase: open)
            #expect(!holds, "\(open) must not hold")
            #expect(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: holds), "\(open) Ready/clockOnly USB allowed")
        }
        #expect(!(GridSession.holdsUntilLock(phase: .idle)))
        #expect(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: false))
        #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: true)))
    }

    /// Unmute defers during in-flight post-lock scrub even though handingOff allows Ready USB.
    @Test func pipeReadyUnmuteDefersWhilePostLockScrubPending() {
        #expect(!(PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
            holdsUntilLock: false,
            postLockScrubPending: true
        )), "handingOff + scrubSeekPending must not Ready-unmute")
        #expect(PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
            holdsUntilLock: false,
            postLockScrubPending: false
        ), "fail-close cleared scrubSeekPending — Ready may complete handoff")
        #expect(!(PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
            holdsUntilLock: true,
            postLockScrubPending: false
        )), "hunt hold still blocks Ready unmute")
        #expect(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: false), "handingOff Ready USB stays allowed (engine-serial; unmute gated)")
    }

    @Test func listenStartGateUsesFinalEgressNotMixOnlyForParkSilentResume() {
        let mix = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let mixL = EgressClock.listenStartRenderingFormat(sessionPlay: mix, mixHz: StreamFormat.cdRate, dspOn: true, multiplier: 16)
        #expect(abs((mixL.sampleRate) - 705_600) <= 1)
        #expect(abs(mixL.sampleRate - mix.sampleRate) >= 1, "DSP on must coalesce Mix session play → Mix×L for isRendering")
        #expect(quantap_listen_start_action(1, 0, StreamFormat.cdRate, 1, 1) == Int32(quantapListenGoLive))
        #expect(quantap_listen_start_action(1, 0, StreamFormat.cdRate, 0, 1) == Int32(quantapListenRestampOutput))
        let off = EgressClock.listenStartRenderingFormat(sessionPlay: mix, mixHz: StreamFormat.cdRate, dspOn: false, multiplier: 16)
        #expect(abs((off.sampleRate) - (StreamFormat.cdRate)) <= 1)
    }
}
