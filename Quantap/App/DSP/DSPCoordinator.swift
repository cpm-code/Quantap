import Foundation

enum DSPPipeGeneration {
    static func bump(_ generation: inout UInt64) -> UInt64 {
        generation &+= 1
        return generation
    }

    static func mayCommitPrepare(
        jobGeneration: UInt64,
        currentGeneration: UInt64,
        sessionDSPOn: Bool
    ) -> Bool {
        quantap_dsp_pipe_may_commit_prepare(jobGeneration, currentGeneration, sessionDSPOn ? 1 : 0) != 0
    }

    static func mayCommitOn(
        jobGeneration: UInt64,
        currentGeneration: UInt64,
        sessionDSPOn: Bool
    ) -> Bool {
        quantap_dsp_pipe_may_commit_on(jobGeneration, currentGeneration, sessionDSPOn ? 1 : 0) != 0
    }

    static func abortPrepareLine(
        jobGeneration: UInt64,
        currentGeneration: UInt64,
        sessionDSPOn: Bool
    ) -> String {
        HostPipePerformSwiftPolicy.dspPrepareOffAbortLog(
            jobGeneration: jobGeneration,
            currentGeneration: currentGeneration,
            sessionDSPOn: sessionDSPOn
        ) ?? "dsp-off prepare abort"
    }

    static func restoreAfterAbortLine(jobGeneration: UInt64) -> String {
        HostPipePerformSwiftPolicy.dspPrepareRestoreAfterAbortLog(jobGeneration: jobGeneration)
            ?? "dsp-off prepare aborted"
    }
}
