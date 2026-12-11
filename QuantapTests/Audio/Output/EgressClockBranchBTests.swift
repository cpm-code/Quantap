import os
@testable import Quantap
import Testing

extension EgressClockTests {
    @Test func chromeReadsDACIOPhaseFromSnapshot() {
        let snap = DACIOSnapshot(phase: .settling, targetHz: 96_000)
        #expect(snap.phase == .settling)
        #expect(abs((snap.targetHz) - 96_000) <= 0.5)
    }

    @Test func mustForbidColdStartAfterHuntPlayMixLForLock() {
        #expect(EgressClock.mustForbidColdStart(
            ownsLockRate: true,
            finalEgressHz: 768_000,
            playHz: 768_000
        ), "handingOff/playing + Mix×L programmed → forbid coldStart")
        #expect(EgressClock.mustForbidColdStart(
            ownsLockRate: true,
            finalEgressHz: 176_400,
            playHz: 176_400
        ), "DSP-off Mix lock also forbids coldStart after huntPlay")
        // True cold start: not owning lock rate yet.
        #expect(!(EgressClock.mustForbidColdStart(
            ownsLockRate: false,
            finalEgressHz: 768_000,
            playHz: 768_000
        )), "pre-lock: mustForbid does not fire — holdsEgressUntilProven blocks coldStart")
        #expect(!(EgressClock.mustForbidColdStart(ownsLockRate: true, finalEgressHz: 0, playHz: 768_000)))
        #expect(!(EgressClock.mustForbidColdStart(
            ownsLockRate: true,
            finalEgressHz: 768_000,
            playHz: 192_000
        )), "Mix play vs Mix×L final is not post-lock coldStart re-arm")
    }

    @Test func beltFirstStartHuntHoldNoColdStartPlayProgramsOnce() {
        var dacPrograms = 0
        let nominalHz = StreamFormat.cdRate
        let provenHz = 96_000.0
        func program(target: Double, want: Double) -> Int {
            DACIOPhaseMachine.clock(.ready, target: target, want: want) == .program ? 1 : 0
        }
        #expect(GridSession.holdsUntilLock(phase: .hunting))
        #expect(dacPrograms == 0, "Start+walk: no DAC program before Play")
        dacPrograms += program(target: nominalHz, want: provenHz)
        #expect(dacPrograms == 1, "Play: exactly 1 program at the proven rate")
        #expect(program(target: provenHz, want: provenHz) == 0, "nominal already matches: skip")
        #expect(EgressClock.mustForbidColdStart(
            ownsLockRate: true,
            finalEgressHz: provenHz,
            playHz: provenHz
        ), "no clash with e0ae37ac — forbid coldStart after Mix×L programmed")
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

    @Test func alreadySettledSkipsStartReprogramWhenLastProgrammedOwnsWant() {
        #expect(DACIOPhaseMachine.alreadySettled(
            phase: .ready,
            targetHz: 192_000,
            wantHz: 192_000,
            downstream: .present
        ), "DSP-off Mix already at want → skip Start reprogram")
        #expect(DACIOPhaseMachine.alreadySettled(
            phase: .ready,
            targetHz: 768_000,
            wantHz: 768_000,
            downstream: .present
        ), "DSP Mix×L already at want → skip Start reprogram")
        #expect(!(DACIOPhaseMachine.alreadySettled(
            phase: .ready,
            targetHz: 192_000,
            wantHz: 96_000,
            downstream: .present
        )), "want differs → must program")
        #expect(!(DACIOPhaseMachine.alreadySettled(
            phase: .ready,
            targetHz: 0,
            wantHz: 192_000,
            downstream: .present
        )), "no lastProgrammed → must program")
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
                #expect(!(PipeModeEgress.programmedTripleMatches(
                    clock: gridMultiple, client: mix, ring: mix
                )), "\(state) must not treat a split candidate program as matched")
            } else if state == .playing || state == .handingOff {
                #expect(want == mix, "\(state) programs the locked Mix, not 176.4")
            }
        }
        #expect(PipeModeEgress.programmedTripleMatches(clock: mix, client: mix, ring: mix), "one Off program leaves clock, client, and ring on Mix")
        #expect(!(PipeModeEgress.programmedTripleMatches(clock: gridMultiple, client: mix, ring: mix)))
        #expect(!(PipeModeEgress.programmedTripleMatches(clock: mix, client: 0, ring: mix)))
        #expect(!(PipeModeEgress.programmedTripleMatches(clock: 0, client: 0, ring: 0)))
        #expect(Int(quantap_dsp_off_restamp_usb_sets_per_off_toggle(0)) == 1)
    }

    @Test func confirmAdoptDoesNotOpenEgressWhilePipeOrHuntOwnsIt() {
        for mode in PipeModeState.allCases {
            for phase in GridSessionPhase.allCases {
                let open = PipeModeEgress.mayRequestConfirmAdoptEgress(
                    pipeReady: mode.isReady,
                    holdsUntilLock: GridSession.holdsUntilLock(phase: phase)
                )
                #expect(open == (mode.isReady && !GridSession.holdsUntilLock(phase: phase)), "\(mode) \(phase)")
            }
        }
        #expect(!(PipeModeEgress.mayRequestConfirmAdoptEgress(pipeReady: false, holdsUntilLock: false)))
        #expect(!(PipeModeEgress.mayRequestConfirmAdoptEgress(pipeReady: true, holdsUntilLock: true)))
        #expect(PipeModeEgress.mayRequestConfirmAdoptEgress(pipeReady: true, holdsUntilLock: false))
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
            #expect(!(PipeModeEgress.mayRequestConfirmAdoptEgress(
                pipeReady: true,
                holdsUntilLock: holds
            )), "\(hold) confirm adopt must not open egress")
        }
        for open in [GridSessionPhase.playing, .handingOff] {
            let holds = GridSession.holdsUntilLock(phase: open)
            #expect(!holds, "\(open) must not hold")
            #expect(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: holds), "\(open) Ready/clockOnly USB allowed")
            #expect(PipeModeEgress.mayRequestConfirmAdoptEgress(
                pipeReady: true,
                holdsUntilLock: holds
            ), "\(open) confirm adopt may open when pipe Ready")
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

    static func physicalASBD(rate: Double) -> AudioStreamBasicDescription {
        var asbd = AudioStreamBasicDescription()
        asbd.mSampleRate = rate
        return asbd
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

extension EgressClockTests {
    @Test func sessionPlayOrCoalesceParameterized() {
        struct Case {
            let ringAtWant: Bool
            let phase: DACIOPhase
            let targetHz: Double
            let wantHz: Double
            let clockMatched: Bool
            let clientOK: Bool
            let renderingOK: Bool
            let physicalOK: Bool
            let mixHz: Double
            let finalHz: Double
            let expectPlay: Bool
            let expectPendingOS: Bool
            let forced: EgressClock.SessionPlayDecision.ForceReason?
            let label: String
        }
        let cases: [Case] = [
            .init(
                ringAtWant: false, phase: .ready, targetHz: 705_600, wantHz: 705_600,
                clockMatched: true, clientOK: true, renderingOK: true, physicalOK: true,
                mixHz: StreamFormat.cdRate, finalHz: 705_600, expectPlay: true, expectPendingOS: false,
                forced: nil, label: "ring miss forces program"
            ),
            .init(
                ringAtWant: true, phase: .settling, targetHz: 705_600, wantHz: 705_600,
                clockMatched: false, clientOK: true, renderingOK: true, physicalOK: true,
                mixHz: StreamFormat.cdRate, finalHz: 705_600, expectPlay: false, expectPendingOS: false,
                forced: nil, label: "settling same-R coalesce when SM owns Mix×L"
            ),
            .init(
                ringAtWant: true, phase: .ready, targetHz: 705_600, wantHz: 705_600,
                clockMatched: true, clientOK: true, renderingOK: true, physicalOK: true,
                mixHz: StreamFormat.cdRate, finalHz: 705_600, expectPlay: false, expectPendingOS: false,
                forced: nil, label: "owned R coalesce when rendering+physical OK"
            ),
            .init(
                ringAtWant: true, phase: .ready, targetHz: StreamFormat.cdRate, wantHz: StreamFormat.cdRate,
                clockMatched: true, clientOK: true, renderingOK: true, physicalOK: true,
                mixHz: StreamFormat.cdRate, finalHz: 705_600, expectPlay: false, expectPendingOS: true,
                forced: nil, label: "pending OS skips Mix USB"
            ),
            .init(
                ringAtWant: true, phase: .ready, targetHz: 705_600, wantHz: 705_600,
                clockMatched: true, clientOK: false, renderingOK: true, physicalOK: true,
                mixHz: StreamFormat.cdRate, finalHz: 705_600, expectPlay: true, expectPendingOS: false,
                forced: .clientCleared, label: "cleared client forces program"
            ),
            .init(
                ringAtWant: true, phase: .ready, targetHz: 705_600, wantHz: 705_600,
                clockMatched: true, clientOK: true, renderingOK: false, physicalOK: true,
                mixHz: StreamFormat.cdRate, finalHz: 705_600, expectPlay: true, expectPendingOS: false,
                forced: .notRendering, label: "cold start !rendering forces program"
            ),
            .init(
                ringAtWant: true, phase: .ready, targetHz: 705_600, wantHz: 705_600,
                clockMatched: true, clientOK: true, renderingOK: true, physicalOK: false,
                mixHz: StreamFormat.cdRate, finalHz: 705_600, expectPlay: true, expectPendingOS: false,
                forced: .physicalMiss, label: "physical miss forces program"
            ),
        ]
        for c in cases {
            let r = EgressClock.sessionPlayOrCoalesce(
                ringAtWant: c.ringAtWant,
                phase: c.phase,
                targetHz: c.targetHz,
                wantHz: c.wantHz,
                clockMatched: c.clockMatched,
                clientRateMatched: c.clientOK,
                downstream: .present,
                mixHz: c.mixHz,
                finalHz: c.finalHz,
                clientOK: c.clientOK,
                renderingOK: c.renderingOK,
                physicalOK: c.physicalOK
            )
            switch r {
            case .playAndWait(let forced):
                #expect(c.expectPlay, "\(c.label)")
                #expect(forced == c.forced, "\(c.label)")
            case .coalesceSkip(let pendingOS):
                #expect(!(c.expectPlay), "\(c.label)")
                #expect(pendingOS == c.expectPendingOS, "\(c.label)")
            }
        }
    }
}
