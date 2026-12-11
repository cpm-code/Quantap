@testable import Quantap
import Testing

enum EgressPipeReadyGate {
    static let holdUntilProven: [GridSessionPhase] = [.idle, .hunting, .held]
    static let holdHuntingHeld: [GridSessionPhase] = [.hunting, .held]
    static let openPhases: [GridSessionPhase] = [.playing, .handingOff]

    static func dualHold(_ phase: GridSessionPhase, streaming: Bool) -> Bool {
        GridSession.holdsPipeReadyUSB(phase: phase, streaming: streaming)
    }

    static func assertMayProgramUSBDual(
        phases: [GridSessionPhase],
        streaming: Bool,
        want: Bool,
        label: (GridSessionPhase) -> String,
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        for phase in phases {
            #expect(PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: dualHold(phase, streaming: streaming)
            ) == want, "\(label(phase))", sourceLocation: sourceLocation)
        }
    }

    static func assertMayProgramUSBEgressProvenBelt(
        blocked: (GridSessionPhase) -> String,
        allowed: (GridSessionPhase) -> String,
        onOpen: ((GridSessionPhase) -> Void)? = nil,
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        for hold in holdUntilProven {
            #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: GridSession.holdsEgressUntilProven(phase: hold)
            )), "\(blocked(hold))", sourceLocation: sourceLocation)
        }
        for open in openPhases {
            #expect(PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: GridSession.holdsEgressUntilProven(phase: open)
            ), "\(allowed(open))", sourceLocation: sourceLocation)
            onOpen?(open)
        }
    }

    static func assertMayRestorePlaybackStreamingDual(
        idleStreamingBlocks: Bool,
        idleStreamingMessage: String,
        holdStreamingBlocks: Bool,
        holdMessage: (GridSessionPhase) -> String,
        openStreamingAllows: Bool,
        openMessage: (GridSessionPhase) -> String,
        idleMonitoringAllows: Bool,
        idleMonitoringMessage: String,
        postLockScrubPending: Bool = false,
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        #expect(PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
            holdsUntilLock: dualHold(.idle, streaming: true),
            postLockScrubPending: postLockScrubPending
        ) == !idleStreamingBlocks, "\(idleStreamingMessage)", sourceLocation: sourceLocation)
        for hold in holdHuntingHeld {
            #expect(PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                holdsUntilLock: dualHold(hold, streaming: true),
                postLockScrubPending: postLockScrubPending
            ) == !holdStreamingBlocks, "\(holdMessage(hold))", sourceLocation: sourceLocation)
        }
        for open in openPhases {
            #expect(PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                holdsUntilLock: dualHold(open, streaming: true),
                postLockScrubPending: postLockScrubPending
            ) == openStreamingAllows, "\(openMessage(open))", sourceLocation: sourceLocation)
        }
        #expect(PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
            holdsUntilLock: dualHold(.idle, streaming: false),
            postLockScrubPending: postLockScrubPending
        ) == idleMonitoringAllows, "\(idleMonitoringMessage)", sourceLocation: sourceLocation)
    }

    static func assertConfirmAdoptOpenWhenPipeReady(
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        #expect(!(PipeModeEgress.mayRequestConfirmAdoptEgress(
            pipeReady: true,
            holdsUntilLock: dualHold(.idle, streaming: true)
        )), "streaming idle Start must not confirm-adopt open before park/Play", sourceLocation: sourceLocation)
        #expect(PipeModeEgress.mayRequestConfirmAdoptEgress(
            pipeReady: true,
            holdsUntilLock: dualHold(.idle, streaming: false)
        ), "monitoring idle may confirm-adopt open when pipe Ready", sourceLocation: sourceLocation)
        for hold in holdHuntingHeld {
            #expect(!(PipeModeEgress.mayRequestConfirmAdoptEgress(
                pipeReady: true,
                holdsUntilLock: dualHold(hold, streaming: true)
            )), "\(hold) confirm-adopt closed", sourceLocation: sourceLocation)
        }
        for open in openPhases {
            #expect(PipeModeEgress.mayRequestConfirmAdoptEgress(
                pipeReady: true,
                holdsUntilLock: dualHold(open, streaming: true)
            ), "\(open) confirm-adopt open when pipe Ready", sourceLocation: sourceLocation)
        }
    }

    static func assertEgressProvenHoldsOnIdleHuntingHeld(
        holdMessage: (GridSessionPhase) -> String,
        openMessage: (GridSessionPhase) -> String,
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        for hold in holdUntilProven {
            #expect(GridSession.holdsEgressUntilProven(phase: hold), "\(holdMessage(hold))", sourceLocation: sourceLocation)
        }
        for open in openPhases {
            #expect(!(GridSession.holdsEgressUntilProven(phase: open)), "\(openMessage(open))", sourceLocation: sourceLocation)
        }
    }

    static func assertStreamingUSBMarkReadyAfterAwaitBlocked(
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        for hold in holdUntilProven {
            #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: dualHold(hold, streaming: true)
            )), "streaming \(hold) after Ready egress must not markReady", sourceLocation: sourceLocation)
        }
        for open in openPhases {
            #expect(PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: dualHold(open, streaming: true)
            ), "streaming \(open) after Ready egress may markReady", sourceLocation: sourceLocation)
        }
    }
}
