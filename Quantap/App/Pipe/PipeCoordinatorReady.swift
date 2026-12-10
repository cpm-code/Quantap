import CoreAudio
import Foundation
import Synchronization

extension StreamSession {
    func samplePipeReadyHandoff(
        _ session: UnsafeMutablePointer<QuantapPipeReadyHandoffSession>
    ) {
        let firstFill = session.pointee.phase == 0 && session.pointee.op == 0
        quantap_pipe_ready_handoff_sample_fill(hostPipeCommitCtx(), session, firstFill ? 1 : 0)
        if firstFill {
            session.pointee.targetHz = format.sampleRate
            session.pointee.targetBits = Int32(format.bitDepth)
            session.pointee.targetChannels = Int32(format.channels)
        }
    }

    func runPipeReadyHandoff() async {
        registerHostPipeCommitCallbacksIfNeeded()
        _ = makeSessionExecutionPlayBindings()
        var session = QuantapPipeReadyHandoffSession()
        samplePipeReadyHandoff(&session)
        var restore = QuantapRestoreFacts(
            huntPhase: TrackRateRace.sessionPhase(gridHuntState),
            streaming: enginePlaying ? 1 : 0,
            held: 0,
            gain: Float(volume.localDACGain),
            volume: volume.dacVolumeRequest(allowClientRestart: false)
        )
        let ctx = hostPipeCommitCtx()
        var didRestore: Int32 = 0
        await runHostPipeCommitFlow {
            quantap_pipe_ready_handoff_flow_presampled(ctx, &session, &restore, &didRestore)
        }
        syncSessionOrchestrationChrome()
        if didRestore != 0 {
            volume.applyPanAndPublishDecibels()
        }
    }

    func restorePlaybackAfterPipeModeReady() async {
        await runPipeReadyHandoff()
    }

    func waitPipeModeSourceRateConfirmed() async -> Bool {
        if Task.isCancelled { return false }
        let snapshot = pipeSourceSnapshot
        var waitToken: UInt64 = 0
        let result = await SessionExecutionControl.active.waitPipeModeSource { token in
            waitToken = token
            snapshot.armSignal(token: token)
        }
        snapshot.clearSignal(token: waitToken)
        switch result {
        case .cancelled:
            return false
        case .ready:
            QuantapLog.mixClock(.general, "pipeMode Source rate confirmed", component: .mixClock)
            return true
        case .timedOut:
            if pipeModeSourceConfirmedNow() { return true }
            QuantapLog.mixClock(.general, "pipeMode Source rate timeout", component: .mixClock)
            return false
        }
    }

    private func pipeModeSourceConfirmedNow() -> Bool {
        quantap_pipe_mode_source_confirmed_now() != 0
    }
}

/// Bridges `gridHuntState` and `gridLockedHz` so Main writes and control-loop waits read without actor hops.
final class PipeSourceSnapshot: @unchecked Sendable {
    private let state = UnsafeMutablePointer<QuantapPipeSourceSnapshot>.allocate(capacity: 1)
    private struct Signal: @unchecked Sendable {
        var token: UInt64 = 0
        /// Stashed on Main when arming — publish must not touch MainActor `shared`.
        var loop: SessionExecutionControlLoop?
    }

    private let signalState = Mutex(Signal())

    init() {
        state.initialize(to: QuantapPipeSourceSnapshot())
        quantap_pipe_source_snapshot_bind(state)
    }

    deinit {
        quantap_pipe_source_snapshot_unbind(state)
        state.deallocate()
    }

    var phase: GridSessionPhase {
        get { policyFromCode(quantap_pipe_source_snapshot_phase(state), unknown: .idle) }
        set { publish(phase: newValue, lockedHz: lockedHz) }
    }

    var lockedHz: Double {
        get { quantap_pipe_source_snapshot_locked_hz(state) }
        set { publish(phase: phase, lockedHz: newValue) }
    }

    @MainActor
    func armSignal(token: UInt64) {
        let loop = SessionExecutionControl.active.loop
        signalState.withLock { $0 = Signal(token: token, loop: loop) }
    }

    func clearSignal(token: UInt64) {
        signalState.withLock { s in
            if s.token == token { s = Signal() }
        }
    }

    private func publish(phase: GridSessionPhase, lockedHz: Double) {
        quantap_pipe_source_snapshot_publish(state, policyCode(phase), lockedHz)
        guard confirmed else { return }
        let (token, loop) = signalState.withLock { ($0.token, $0.loop) }
        if token != 0, let loop {
            _ = loop.signalWait(token: token)
        }
    }

    var confirmed: Bool {
        quantap_pipe_source_snapshot_confirmed(state) != 0
    }
}

enum PipeCoordinator {
    static let intentAPI = "applyPipeMode"

    static let writerFiles: Set<String> = [
        "PipeCoordinatorHop.swift",
        "PipeCoordinatorCommit.swift",
        "PipeCoordinatorReady.swift",
        "HostPipeSwiftDispatch.swift",
    ]

    static let applyCallers: Set<String> = [
        "DSPCoordinatorSettings.swift",
        "DSPCoordinatorEndpoint.swift",
        "StreamSessionDiagnostic.swift",
        "SessionDSPModelKnobs.swift",
    ]

    static let ceilingWriters: Set<String> = [
        "SessionOutputControllerRenderer.swift",
        "StreamSessionChromeSyncPreview.swift",
    ]

    static let topology: [PipeTopologyHop] = PipeTopologyHop.allCases
}

final class HostCancelFlag: Sendable {
    private let flag = Atomic<Bool>(false)

    func reset() {
        flag.store(false, ordering: .releasing)
    }

    func mark(_ on: Bool) {
        if !on { return }
        flag.store(true, ordering: .releasing)
    }

    var isCancelled: Bool {
        flag.load(ordering: .acquiring)
    }
}

let hostPipeCommitFlowQueue = DispatchQueue.quantapSerial(label: "quantap.pipe-commit-flow")

final class HostQueuedBody: @unchecked Sendable {
    let body: () -> Void

    init(_ body: @escaping () -> Void) {
        self.body = body
    }
}
