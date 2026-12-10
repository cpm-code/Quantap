import Foundation

enum DSPCoordinator {
    static let settingsAPI = "applyDSPSettings"
    static let reconcileAPI = "reconcileDSPWithEndpoint"
    static let livePipelineAccessPolicy = "quantap_dsp_live_pipeline_access_requires_snapshot"
    static let livePipelineAccessCheckScript = "scripts/check-dsp-pipeline-access.py"
    static let writerFiles: Set<String> = [
        "DSPCoordinatorSettings.swift",
        "DSPCoordinatorEndpoint.swift",
        "DSPCoordinatorAB.swift",
        "DSPCoordinatorTone.swift",
        "SessionDSPModelKnobs.swift",
        "StreamSessionPipeMode.swift",
        "HostPipeSwiftDispatch.swift",
    ]
    static let pipeIntentFiles: Set<String> = [
        "DSPCoordinatorSettings.swift",
        "DSPCoordinatorEndpoint.swift",
        "SessionDSPModelKnobs.swift",
    ]
    static func dspABDeltaText(_ value: Float) -> String {
        String(format: "%5.3f", min(max(value, 0), 99.999))
    }
}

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
