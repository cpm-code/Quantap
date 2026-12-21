import Foundation
import Observation

struct OrchSlot<T: Equatable> {
    var last: T?

    mutating func observe(_ current: T, _ readRev: () -> UInt64) -> T {
        last = current
        _ = readRev()
        return current
    }

    mutating func note(current: T, readPrevious: () -> T, _ bump: () -> Void) {
        let changed = last.map { $0 != current } ?? (readPrevious() != current)
        last = current
        if changed { bump() }
    }

    mutating func sync(_ current: T, _ bump: () -> Void) {
        if let seen = last, seen != current {
            last = current
            bump()
        } else {
            last = current
        }
    }
}

@MainActor
@Observable
final class SessionOrchestrationChrome {
    var holdCauseRev: UInt64 = 0
    var reclockPhaseRev: UInt64 = 0
    var sessionPhaseRev: UInt64 = 0
    var sourceRateOriginRev: UInt64 = 0
    var gridHuntStateRev: UInt64 = 0
    var gridLockedHzRev: UInt64 = 0
    var gridProveStateRev: UInt64 = 0
    var gridProveKindRev: UInt64 = 0

    var candidateHz: Double = 0
    var aliveWindows: Int32 = 0
    var identityTrusted: Int32 = 0

    @ObservationIgnored var holdCause = OrchSlot<LocalDACHoldCause>()
    @ObservationIgnored var reclockPhase = OrchSlot<ReclockPhase>()
    @ObservationIgnored var sessionPhase = OrchSlot<SessionPhase>()
    @ObservationIgnored var sourceRateOrigin = OrchSlot<CaptureChrome.RateOrigin?>()
    @ObservationIgnored var gridHuntState = OrchSlot<GridSessionPhase>()
    @ObservationIgnored var gridLockedHz = OrchSlot<Double>()
    @ObservationIgnored var gridProveState = OrchSlot<Int32>()
    @ObservationIgnored var gridProveKind = OrchSlot<Int32>()

    func observe<T: Equatable>(
        _ current: T,
        slot: ReferenceWritableKeyPath<SessionOrchestrationChrome, OrchSlot<T>>,
        rev: KeyPath<SessionOrchestrationChrome, UInt64>
    ) -> T {
        self[keyPath: slot].observe(current) { self[keyPath: rev] }
    }

    func note<T: Equatable>(
        current: T,
        slot: ReferenceWritableKeyPath<SessionOrchestrationChrome, OrchSlot<T>>,
        rev: ReferenceWritableKeyPath<SessionOrchestrationChrome, UInt64>,
        previous: @autoclosure () -> T
    ) {
        self[keyPath: slot].note(current: current, readPrevious: previous) { self[keyPath: rev] &+= 1 }
    }

    func sync<T: Equatable>(
        _ current: T,
        slot: ReferenceWritableKeyPath<SessionOrchestrationChrome, OrchSlot<T>>,
        rev: ReferenceWritableKeyPath<SessionOrchestrationChrome, UInt64>
    ) {
        self[keyPath: slot].sync(current) { self[keyPath: rev] &+= 1 }
    }

    func syncExecutionSnapshot(_ snap: QuantapSessionExecutionSnapshot) {
        if snap.hasOrchestration != 0 {
            sync(LocalDACHoldCause(cCode: snap.holdCause), slot: \.holdCause, rev: \.holdCauseRev)
            sync(ReclockPhase(gateCode: snap.reclockPhase), slot: \.reclockPhase, rev: \.reclockPhaseRev)
            sync(policyFromCode(snap.sessionPhase, unknown: .idle), slot: \.sessionPhase, rev: \.sessionPhaseRev)
            let origin: CaptureChrome.RateOrigin? = snap.hasSourceRateOrigin != 0
                ? policyFromCode(snap.sourceRateOrigin, unknown: .discovered)
                : nil
            sync(origin, slot: \.sourceRateOrigin, rev: \.sourceRateOriginRev)
            sync(policyFromCode(snap.huntPhase, unknown: .idle), slot: \.gridHuntState, rev: \.gridHuntStateRev)
            sync(snap.lockedHz, slot: \.gridLockedHz, rev: \.gridLockedHzRev)
            sync(snap.proveState, slot: \.gridProveState, rev: \.gridProveStateRev)
            sync(snap.proveKind, slot: \.gridProveKind, rev: \.gridProveKindRev)
        }
        if snap.hasDecisionMetrics != 0 || snap.candidateHz != 0 || snap.aliveWindows != 0 {
            if candidateHz != snap.candidateHz { candidateHz = snap.candidateHz }
            if aliveWindows != snap.aliveWindows { aliveWindows = snap.aliveWindows }
        }
        if snap.hasIdentityTrusted != 0 || snap.identityTrusted != 0, identityTrusted != snap.identityTrusted { identityTrusted = snap.identityTrusted }
    }
}

extension StreamSession {
    private static func readOrchHoldCause() -> LocalDACHoldCause {
        LocalDACHoldCause(cCode: quantap_session_orch_hold_cause())
    }

    private static func writeOrchHoldCause(_ value: LocalDACHoldCause) {
        quantap_session_orch_set_hold_cause(policyCode(value))
    }

    private static func readOrchReclockPhase() -> ReclockPhase {
        ReclockPhase(gateCode: quantap_session_orch_reclock_phase())
    }

    private static func writeOrchReclockPhase(_ value: ReclockPhase) {
        quantap_session_orch_set_reclock_phase(value.gateCode)
    }

    private static func readOrchSessionPhase() -> SessionPhase {
        policyFromCode(quantap_session_orch_session_phase(), unknown: .idle)
    }

    private static func writeOrchSessionPhase(_ value: SessionPhase) {
        quantap_session_orch_set_session_phase(policyCode(value))
    }

    private static func readOrchSourceRateOrigin() -> CaptureChrome.RateOrigin? {
        var code: Int32 = 0
        guard quantap_session_orch_source_rate_origin(&code) != 0 else { return nil }
        return policyFromCode(code, unknown: .discovered)
    }

    private static func writeOrchSourceRateOriginPresent(_ origin: CaptureChrome.RateOrigin) {
        quantap_session_orch_set_source_rate_origin(1, policyCode(origin))
    }

    private static func clearOrchSourceRateOrigin() {
        quantap_session_orch_clear_source_rate_origin()
    }

    private static func readOrchProveState() -> Int32 {
        quantap_session_orch_prove_state()
    }

    private static func writeOrchProveState(_ value: Int32) {
        quantap_session_orch_set_prove_state(value)
    }

    private static func readOrchProveKind() -> Int32 {
        quantap_session_orch_prove_kind()
    }

    private static func writeOrchProveKind(_ value: Int32) {
        quantap_session_orch_set_prove_kind(value)
    }

    var mixLocalDACHoldCause: LocalDACHoldCause {
        get { orchestrationChrome.observe(StreamSession.readOrchHoldCause(), slot: \.holdCause, rev: \.holdCauseRev) }
        set {
            orchestrationChrome.note(current: newValue, slot: \.holdCause, rev: \.holdCauseRev, previous: StreamSession.readOrchHoldCause())
            StreamSession.writeOrchHoldCause(newValue)
        }
    }

    var reclockPhase: ReclockPhase {
        get { orchestrationChrome.observe(StreamSession.readOrchReclockPhase(), slot: \.reclockPhase, rev: \.reclockPhaseRev) }
        set {
            orchestrationChrome.note(current: newValue, slot: \.reclockPhase, rev: \.reclockPhaseRev, previous: StreamSession.readOrchReclockPhase())
            StreamSession.writeOrchReclockPhase(newValue)
        }
    }

    var phase: SessionPhase {
        get { orchestrationChrome.observe(StreamSession.readOrchSessionPhase(), slot: \.sessionPhase, rev: \.sessionPhaseRev) }
        set {
            orchestrationChrome.note(current: newValue, slot: \.sessionPhase, rev: \.sessionPhaseRev, previous: StreamSession.readOrchSessionPhase())
            StreamSession.writeOrchSessionPhase(newValue)
        }
    }

    var sourceRateOrigin: CaptureChrome.RateOrigin? {
        get { orchestrationChrome.observe(StreamSession.readOrchSourceRateOrigin(), slot: \.sourceRateOrigin, rev: \.sourceRateOriginRev) }
        set {
            orchestrationChrome.note(current: newValue, slot: \.sourceRateOrigin, rev: \.sourceRateOriginRev, previous: StreamSession.readOrchSourceRateOrigin())
            if let origin = newValue {
                StreamSession.writeOrchSourceRateOriginPresent(origin)
            } else {
                StreamSession.clearOrchSourceRateOrigin()
            }
        }
    }

    var gridProveState: Int32 {
        get { orchestrationChrome.observe(StreamSession.readOrchProveState(), slot: \.gridProveState, rev: \.gridProveStateRev) }
        set {
            orchestrationChrome.note(current: newValue, slot: \.gridProveState, rev: \.gridProveStateRev, previous: StreamSession.readOrchProveState())
            StreamSession.writeOrchProveState(newValue)
        }
    }

    var gridProveKind: Int32 {
        get { orchestrationChrome.observe(StreamSession.readOrchProveKind(), slot: \.gridProveKind, rev: \.gridProveKindRev) }
        set {
            orchestrationChrome.note(current: newValue, slot: \.gridProveKind, rev: \.gridProveKindRev, previous: StreamSession.readOrchProveKind())
            StreamSession.writeOrchProveKind(newValue)
        }
    }

    var gridProveGaplessPreFence: Bool {
        get { quantap_session_orch_gapless_pre_fence() != 0 }
        set { quantap_session_orch_set_gapless_pre_fence(newValue ? 1 : 0) }
    }

    var gridHardLeave: QuantapHardLeaveState {
        get {
            var state = QuantapHardLeaveState()
            quantap_session_orch_hard_leave_copy(&state)
            return state
        }
        set {
            var next = newValue
            quantap_session_orch_hard_leave_store(&next)
        }
    }

    var gridHardLeaveArmedEpoch: UInt64 {
        get { gridHardLeave.armedEpoch }
        set { gridHardLeave.armedEpoch = newValue }
    }

    func syncSessionOrchestrationChrome() {
        var snap = QuantapSessionExecutionSnapshot()
        quantap_session_orch_read_snapshot(&snap)
        orchestrationChrome.syncExecutionSnapshot(snap)
    }

    func syncLiveSessionPhase() {
        guard enginePlaying else { return }
        let next = SessionPhase.playingSourceBadge()
        if phase != next {
            phase = next
        }
    }

    func noteMusicPaused(_ paused: Bool) {
        music.tapMusicPaused = paused
    }

    private func huntEgressDSPGateFlushedRead() -> Bool {
        quantap_hunt_egress_dsp_gate_flushed() != 0
    }

    private func huntEgressDSPGateFlushedWrite(_ value: Bool) {
        quantap_hunt_egress_set_dsp_gate_flushed(value ? 1 : 0)
    }

    private func huntEgressPendingOpenRead() -> Bool {
        quantap_hunt_egress_pending_open() != 0
    }

    private func huntEgressPendingOpenWrite(_ value: Bool) {
        quantap_hunt_egress_set_pending_open(value ? 1 : 0)
    }

    var gridDSPEgressGateFlushed: Bool {
        get { huntEgressDSPGateFlushedRead() }
        set { huntEgressDSPGateFlushedWrite(newValue) }
    }

    var gridKeepEgressPendingOpen: Bool {
        get { huntEgressPendingOpenRead() }
        set { huntEgressPendingOpenWrite(newValue) }
    }

    func softRideLeavePreferredHz() -> Double? {
        TrackRateRace.softRideLeavePreferredHz(
            parkSeedHz: gridHunt.parkSeedHz,
            track: music.track,
            historyEnabled: gridHunt.useTrackSampleRateHistory,
            identity: gridHunt.trackIdentity
        )
    }
}
