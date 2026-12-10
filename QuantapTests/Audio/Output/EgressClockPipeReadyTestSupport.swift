@testable import Quantap
import XCTest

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
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        for phase in phases {
            XCTAssertEqual(
                PipeModeEgress.mayProgramPipeReadyUSB(
                    holdsUntilLock: dualHold(phase, streaming: streaming)
                ),
                want,
                label(phase),
                file: file,
                line: line
            )
        }
    }

    static func assertMayProgramUSBEgressProvenBelt(
        blocked: (GridSessionPhase) -> String,
        allowed: (GridSessionPhase) -> String,
        onOpen: ((GridSessionPhase) -> Void)? = nil,
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        for hold in holdUntilProven {
            XCTAssertFalse(
                PipeModeEgress.mayProgramPipeReadyUSB(
                    holdsUntilLock: GridSession.holdsEgressUntilProven(phase: hold)
                ),
                blocked(hold),
                file: file,
                line: line
            )
        }
        for open in openPhases {
            XCTAssertTrue(
                PipeModeEgress.mayProgramPipeReadyUSB(
                    holdsUntilLock: GridSession.holdsEgressUntilProven(phase: open)
                ),
                allowed(open),
                file: file,
                line: line
            )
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
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        XCTAssertEqual(
            PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                holdsUntilLock: dualHold(.idle, streaming: true),
                postLockScrubPending: postLockScrubPending
            ),
            !idleStreamingBlocks,
            idleStreamingMessage,
            file: file,
            line: line
        )
        for hold in holdHuntingHeld {
            XCTAssertEqual(
                PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                    holdsUntilLock: dualHold(hold, streaming: true),
                    postLockScrubPending: postLockScrubPending
                ),
                !holdStreamingBlocks,
                holdMessage(hold),
                file: file,
                line: line
            )
        }
        for open in openPhases {
            XCTAssertEqual(
                PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                    holdsUntilLock: dualHold(open, streaming: true),
                    postLockScrubPending: postLockScrubPending
                ),
                openStreamingAllows,
                openMessage(open),
                file: file,
                line: line
            )
        }
        XCTAssertEqual(
            PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                holdsUntilLock: dualHold(.idle, streaming: false),
                postLockScrubPending: postLockScrubPending
            ),
            idleMonitoringAllows,
            idleMonitoringMessage,
            file: file,
            line: line
        )
    }

    static func assertConfirmAdoptOpenWhenPipeReady(
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        XCTAssertFalse(
            PipeModeEgress.mayRequestConfirmAdoptEgress(
                pipeReady: true,
                holdsUntilLock: dualHold(.idle, streaming: true)
            ),
            "streaming idle Start must not confirm-adopt open before park/Play",
            file: file,
            line: line
        )
        XCTAssertTrue(
            PipeModeEgress.mayRequestConfirmAdoptEgress(
                pipeReady: true,
                holdsUntilLock: dualHold(.idle, streaming: false)
            ),
            "monitoring idle may confirm-adopt open when pipe Ready",
            file: file,
            line: line
        )
        for hold in holdHuntingHeld {
            XCTAssertFalse(
                PipeModeEgress.mayRequestConfirmAdoptEgress(
                    pipeReady: true,
                    holdsUntilLock: dualHold(hold, streaming: true)
                ),
                "\(hold) confirm-adopt closed",
                file: file,
                line: line
            )
        }
        for open in openPhases {
            XCTAssertTrue(
                PipeModeEgress.mayRequestConfirmAdoptEgress(
                    pipeReady: true,
                    holdsUntilLock: dualHold(open, streaming: true)
                ),
                "\(open) confirm-adopt open when pipe Ready",
                file: file,
                line: line
            )
        }
    }

    static func assertEgressProvenHoldsOnIdleHuntingHeld(
        holdMessage: (GridSessionPhase) -> String,
        openMessage: (GridSessionPhase) -> String,
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        for hold in holdUntilProven {
            XCTAssertTrue(GridSession.holdsEgressUntilProven(phase: hold), holdMessage(hold), file: file, line: line)
        }
        for open in openPhases {
            XCTAssertFalse(GridSession.holdsEgressUntilProven(phase: open), openMessage(open), file: file, line: line)
        }
    }

    static func assertStreamingUSBMarkReadyAfterAwaitBlocked(
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        for hold in holdUntilProven {
            XCTAssertFalse(
                PipeModeEgress.mayProgramPipeReadyUSB(
                    holdsUntilLock: dualHold(hold, streaming: true)
                ),
                "streaming \(hold) after Ready egress must not markReady",
                file: file,
                line: line
            )
        }
        for open in openPhases {
            XCTAssertTrue(
                PipeModeEgress.mayProgramPipeReadyUSB(
                    holdsUntilLock: dualHold(open, streaming: true)
                ),
                "streaming \(open) after Ready egress may markReady",
                file: file,
                line: line
            )
        }
    }
}
