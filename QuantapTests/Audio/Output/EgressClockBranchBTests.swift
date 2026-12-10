import os
@testable import Quantap
import XCTest

extension EgressClockTests {
    func testChromeReadsDACIOPhaseFromSnapshot() {
        let snap = DACIOSnapshot(phase: .settling, targetHz: 96_000)
        XCTAssertEqual(snap.phase, .settling)
        XCTAssertEqual(snap.targetHz, 96_000, accuracy: 0.5)
    }

    func testMustForbidColdStartAfterHuntPlayMixLForLock() {
        XCTAssertTrue(
            EgressClock.mustForbidColdStart(
                ownsLockRate: true,
                finalEgressHz: 768_000,
                playHz: 768_000
            ),
            "handingOff/playing + Mix×L programmed → forbid coldStart"
        )
        XCTAssertTrue(
            EgressClock.mustForbidColdStart(
                ownsLockRate: true,
                finalEgressHz: 176_400,
                playHz: 176_400
            ),
            "DSP-off Mix lock also forbids coldStart after huntPlay"
        )
        // True cold start: not owning lock rate yet.
        XCTAssertFalse(
            EgressClock.mustForbidColdStart(
                ownsLockRate: false,
                finalEgressHz: 768_000,
                playHz: 768_000
            ),
            "pre-lock: mustForbid does not fire — holdsEgressUntilProven blocks coldStart"
        )
        XCTAssertFalse(EgressClock.mustForbidColdStart(ownsLockRate: true, finalEgressHz: 0, playHz: 768_000))
        XCTAssertFalse(
            EgressClock.mustForbidColdStart(
                ownsLockRate: true,
                finalEgressHz: 768_000,
                playHz: 192_000
            ),
            "Mix play vs Mix×L final is not post-lock coldStart re-arm"
        )
    }

    func testBeltFirstStartHuntHoldNoColdStartPlayProgramsOnce() {
        var dacPrograms = 0
        let nominalHz = StreamFormat.cdRate
        let provenHz = 96_000.0
        func program(target: Double, want: Double) -> Int {
            DACIOPhaseMachine.clock(.ready, target: target, want: want) == .program ? 1 : 0
        }
        XCTAssertTrue(GridSession.holdsUntilLock(phase: .hunting))
        XCTAssertEqual(dacPrograms, 0, "Start+walk: no DAC program before Play")
        dacPrograms += program(target: nominalHz, want: provenHz)
        XCTAssertEqual(dacPrograms, 1, "Play: exactly 1 program at the proven rate")
        XCTAssertEqual(program(target: provenHz, want: provenHz), 0, "nominal already matches: skip")
        XCTAssertTrue(
            EgressClock.mustForbidColdStart(
                ownsLockRate: true,
                finalEgressHz: provenHz,
                playHz: provenHz
            ),
            "no clash with e0ae37ac — forbid coldStart after Mix×L programmed"
        )
    }

    func testHoldsEgressUntilProvenCoversIdleStartBeforePark() {
        XCTAssertFalse(GridSession.holdsUntilLock(phase: .idle), "holdsUntilLock stays hunt-walk only")
        XCTAssertTrue(GridSession.holdsEgressUntilProven(phase: .idle), "idle Start must not coldStart/SetURI Mix×L before park/Play")
        for hold in [GridSessionPhase.hunting, .held] {
            XCTAssertTrue(GridSession.holdsUntilLock(phase: hold))
            XCTAssertTrue(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) egress held")
        }
        for open in [GridSessionPhase.playing, .handingOff] {
            XCTAssertFalse(GridSession.holdsUntilLock(phase: open))
            XCTAssertFalse(GridSession.holdsEgressUntilProven(phase: open), "\(open) may program after proven")
            XCTAssertTrue(GridSession.ownsLockRate(open))
        }
        XCTAssertTrue(GridSession.holdsEgressUntilProven(phase: .idle))
        XCTAssertTrue(GridSession.holdsEgressUntilProven(phase: .hunting))
    }

    func testPlayAndWaitReenterFailMustHoldWhileUnproven() {
        for hold in [GridSessionPhase.idle, .hunting, .held] {
            XCTAssertTrue(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) post-playAndWait reenter-fail must holdDownstream")
        }
        for open in [GridSessionPhase.playing, .handingOff] {
            XCTAssertFalse(GridSession.holdsEgressUntilProven(phase: open), "\(open) post-playAndWait may continue")
        }
    }

    func testAlreadySettledSkipsStartReprogramWhenLastProgrammedOwnsWant() {
        XCTAssertTrue(
            DACIOPhaseMachine.alreadySettled(
                phase: .ready,
                targetHz: 192_000,
                wantHz: 192_000,
                downstream: .present
            ),
            "DSP-off Mix already at want → skip Start reprogram"
        )
        XCTAssertTrue(
            DACIOPhaseMachine.alreadySettled(
                phase: .ready,
                targetHz: 768_000,
                wantHz: 768_000,
                downstream: .present
            ),
            "DSP Mix×L already at want → skip Start reprogram"
        )
        XCTAssertFalse(
            DACIOPhaseMachine.alreadySettled(
                phase: .ready,
                targetHz: 192_000,
                wantHz: 96_000,
                downstream: .present
            ),
            "want differs → must program"
        )
        XCTAssertFalse(
            DACIOPhaseMachine.alreadySettled(
                phase: .ready,
                targetHz: 0,
                wantHz: 192_000,
                downstream: .present
            ),
            "no lastProgrammed → must program"
        )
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
    func testProvenPlayOffMatchesAndHuntDoesNotProgram() {
        let mix = StreamFormat.cdRate
        let gridMultiple = 176_400.0
        XCTAssertNotNil(GridHuntRate.from(hz: gridMultiple))
        XCTAssertNotNil(GridHuntRate.from(hz: mix))
        for state in GridSessionPhase.allCases {
            let holds = GridSession.holdsUntilLock(phase: state)
            let want = GridSession.followMusicClockHz(state: state, lockedHz: mix, candidateHz: gridMultiple, mixHz: gridMultiple)
            if holds {
                XCTAssertEqual(want, gridMultiple, "\(state) still names the candidate")
                XCTAssertFalse(
                    PipeModeEgress.programmedTripleMatches(
                        clock: gridMultiple, client: mix, ring: mix
                    ),
                    "\(state) must not treat a split candidate program as matched"
                )
            } else if state == .playing || state == .handingOff {
                XCTAssertEqual(want, mix, "\(state) programs the locked Mix, not 176.4")
            }
        }
        XCTAssertTrue(
            PipeModeEgress.programmedTripleMatches(clock: mix, client: mix, ring: mix),
            "one Off program leaves clock, client, and ring on Mix"
        )
        XCTAssertFalse(PipeModeEgress.programmedTripleMatches(clock: gridMultiple, client: mix, ring: mix))
        XCTAssertFalse(PipeModeEgress.programmedTripleMatches(clock: mix, client: 0, ring: mix))
        XCTAssertFalse(PipeModeEgress.programmedTripleMatches(clock: 0, client: 0, ring: 0))
        XCTAssertEqual(Int(quantap_dsp_off_restamp_usb_sets_per_off_toggle(0)), 1)
    }

    func testConfirmAdoptDoesNotOpenEgressWhilePipeOrHuntOwnsIt() {
        for mode in PipeModeState.allCases {
            for phase in GridSessionPhase.allCases {
                let open = PipeModeEgress.mayRequestConfirmAdoptEgress(
                    pipeReady: mode.isReady,
                    holdsUntilLock: GridSession.holdsUntilLock(phase: phase)
                )
                XCTAssertEqual(open, mode.isReady && !GridSession.holdsUntilLock(phase: phase), "\(mode) \(phase)")
            }
        }
        XCTAssertFalse(PipeModeEgress.mayRequestConfirmAdoptEgress(pipeReady: false, holdsUntilLock: false))
        XCTAssertFalse(PipeModeEgress.mayRequestConfirmAdoptEgress(pipeReady: true, holdsUntilLock: true))
        XCTAssertTrue(PipeModeEgress.mayRequestConfirmAdoptEgress(pipeReady: true, holdsUntilLock: false))
    }

    func testPipeReadyOnAndOffSkipUSBWhileHuntHolds() {
        for state in GridSessionPhase.allCases {
            let holds = GridSession.holdsUntilLock(phase: state)
            let may = PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: holds)
            XCTAssertEqual(may, !holds, "\(state) Ready USB may=\(may) holds=\(holds)")
        }
        XCTAssertFalse(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: true))
        XCTAssertTrue(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: false))
        XCTAssertTrue(GridSession.holdsUntilLock(phase: .hunting))
        XCTAssertTrue(GridSession.holdsUntilLock(phase: .held))
        XCTAssertFalse(GridSession.holdsUntilLock(phase: .playing))
        XCTAssertFalse(GridSession.holdsUntilLock(phase: .handingOff))
    }

    func testApplyReadyHTTPRearmAndClockOnlySkipWhileHuntHolds() {
        for hold in [GridSessionPhase.hunting, .held] {
            let holds = GridSession.holdsUntilLock(phase: hold)
            XCTAssertTrue(holds, "\(hold) holdsUntilLock")
            XCTAssertFalse(
                PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: holds),
                "\(hold) clockOnly / Ready USB / SetURI helpers must skip"
            )
            XCTAssertFalse(
                PipeModeEgress.mayRequestConfirmAdoptEgress(
                    pipeReady: true,
                    holdsUntilLock: holds
                ),
                "\(hold) confirm adopt must not open egress"
            )
        }
        for open in [GridSessionPhase.playing, .handingOff] {
            let holds = GridSession.holdsUntilLock(phase: open)
            XCTAssertFalse(holds, "\(open) must not hold")
            XCTAssertTrue(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: holds), "\(open) Ready/clockOnly USB allowed")
            XCTAssertTrue(
                PipeModeEgress.mayRequestConfirmAdoptEgress(
                    pipeReady: true,
                    holdsUntilLock: holds
                ),
                "\(open) confirm adopt may open when pipe Ready"
            )
        }
        XCTAssertFalse(GridSession.holdsUntilLock(phase: .idle))
        XCTAssertTrue(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: false))
        XCTAssertFalse(PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: true))
    }

    /// Unmute defers during in-flight post-lock scrub even though handingOff allows Ready USB.
    func testPipeReadyUnmuteDefersWhilePostLockScrubPending() {
        XCTAssertFalse(
            PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                holdsUntilLock: false,
                postLockScrubPending: true
            ),
            "handingOff + scrubSeekPending must not Ready-unmute"
        )
        XCTAssertTrue(
            PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                holdsUntilLock: false,
                postLockScrubPending: false
            ),
            "fail-close cleared scrubSeekPending — Ready may complete handoff"
        )
        XCTAssertFalse(
            PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                holdsUntilLock: true,
                postLockScrubPending: false
            ),
            "hunt hold still blocks Ready unmute"
        )
        XCTAssertTrue(
            PipeModeEgress.mayProgramPipeReadyUSB(holdsUntilLock: false),
            "handingOff Ready USB stays allowed (engine-serial; unmute gated)"
        )
    }

    static func physicalASBD(rate: Double) -> AudioStreamBasicDescription {
        var asbd = AudioStreamBasicDescription()
        asbd.mSampleRate = rate
        return asbd
    }

    func testListenStartGateUsesFinalEgressNotMixOnlyForParkSilentResume() {
        let mix = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let mixL = EgressClock.listenStartRenderingFormat(sessionPlay: mix, mixHz: StreamFormat.cdRate, dspOn: true, multiplier: 16)
        XCTAssertEqual(mixL.sampleRate, 705_600, accuracy: 1)
        XCTAssertTrue(abs(mixL.sampleRate - mix.sampleRate) >= 1, "DSP on must coalesce Mix session play → Mix×L for isRendering")
        XCTAssertEqual(quantap_listen_start_action(1, 0, StreamFormat.cdRate, 1, 1), Int32(quantapListenGoLive))
        XCTAssertEqual(quantap_listen_start_action(1, 0, StreamFormat.cdRate, 0, 1), Int32(quantapListenRestampOutput))
        let off = EgressClock.listenStartRenderingFormat(sessionPlay: mix, mixHz: StreamFormat.cdRate, dspOn: false, multiplier: 16)
        XCTAssertEqual(off.sampleRate, StreamFormat.cdRate, accuracy: 1)
    }
}

extension EgressClockTests {
    func testSessionPlayOrCoalesceParameterized() {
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
                XCTAssertTrue(c.expectPlay, c.label)
                XCTAssertEqual(forced, c.forced, c.label)
            case .coalesceSkip(let pendingOS):
                XCTAssertFalse(c.expectPlay, c.label)
                XCTAssertEqual(pendingOS, c.expectPendingOS, c.label)
            }
        }
    }
}
