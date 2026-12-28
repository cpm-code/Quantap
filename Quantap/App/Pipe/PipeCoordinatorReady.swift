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
        let restore = QuantapRestoreFacts(
            huntPhase: TrackRateRace.sessionPhase(gridHuntState),
            streaming: enginePlaying ? 1 : 0,
            held: 0,
            gain: Float(volume.localDACGain),
            volume: volume.dacVolumeRequest(allowClientRestart: false)
        )
        struct HandoffState: Sendable {
            var session: QuantapPipeReadyHandoffSession
            var restore: QuantapRestoreFacts
            var didRestore: Int32 = 0
        }
        let state = Mutex(HandoffState(session: session, restore: restore))
        let ctxBits = UInt(bitPattern: hostPipeCommitCtx())
        await runHostPipeCommitFlow {
            state.withLock { s in
                let ctx = UnsafeMutableRawPointer(bitPattern: ctxBits)!
                quantap_pipe_ready_handoff_flow_presampled(ctx, &s.session, &s.restore, &s.didRestore)
            }
        }
        syncSessionOrchestrationChrome()
        if state.withLock({ $0.didRestore }) != 0 {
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
final class PipeSourceSnapshot: Sendable {
    private let stateBits: UInt
    private var state: UnsafeMutablePointer<QuantapPipeSourceSnapshot> {
        UnsafeMutablePointer<QuantapPipeSourceSnapshot>(bitPattern: stateBits)!
    }

    private struct Signal: Sendable {
        var token: UInt64 = 0
        /// Stashed on Main when arming — publish must not touch MainActor `shared`.
        var loop: SessionExecutionControlLoop?
    }

    private let signalState = Mutex(Signal())

    init() {
        let ptr = UnsafeMutablePointer<QuantapPipeSourceSnapshot>.allocate(capacity: 1)
        ptr.initialize(to: QuantapPipeSourceSnapshot())
        stateBits = UInt(bitPattern: ptr)
        quantap_pipe_source_snapshot_bind(ptr)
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
        "SessionDSPModelParameters.swift",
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
