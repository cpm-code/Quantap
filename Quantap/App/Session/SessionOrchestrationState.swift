import Foundation
import Observation

private struct OrchSlot<T: Equatable> {
    var last: T?

    mutating func observe(_ current: T, _ readRev: () -> UInt64) -> T {
        last = current
        _ = readRev()
        return current
    }

    mutating func note(previous: T, current: T, _ bump: () -> Void) {
        let changed = last.map { $0 != current } ?? (previous != current)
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

    @ObservationIgnored private var holdCause = OrchSlot<LocalDACHoldCause>()
    @ObservationIgnored private var reclockPhase = OrchSlot<ReclockPhase>()
    @ObservationIgnored private var sessionPhase = OrchSlot<SessionPhase>()
    @ObservationIgnored private var sourceRateOrigin = OrchSlot<CaptureChrome.RateOrigin?>()
    @ObservationIgnored private var gridHuntState = OrchSlot<GridSessionPhase>()
    @ObservationIgnored private var gridLockedHz = OrchSlot<Double>()
    @ObservationIgnored private var gridProveState = OrchSlot<Int32>()
    @ObservationIgnored private var gridProveKind = OrchSlot<Int32>()

    func observeHoldCause(_ v: LocalDACHoldCause) -> LocalDACHoldCause {
        holdCause.observe(v) { holdCauseRev }
    }

    func noteHoldCause(previous: LocalDACHoldCause, current: LocalDACHoldCause) {
        holdCause.note(previous: previous, current: current) { holdCauseRev &+= 1 }
    }

    func syncHoldCause(_ v: LocalDACHoldCause) {
        holdCause.sync(v) { holdCauseRev &+= 1 }
    }

    func observeReclockPhase(_ v: ReclockPhase) -> ReclockPhase {
        reclockPhase.observe(v) { reclockPhaseRev }
    }

    func noteReclockPhase(previous: ReclockPhase, current: ReclockPhase) {
        reclockPhase.note(previous: previous, current: current) { reclockPhaseRev &+= 1 }
    }

    func syncReclockPhase(_ v: ReclockPhase) {
        reclockPhase.sync(v) { reclockPhaseRev &+= 1 }
    }

    func observeSessionPhase(_ v: SessionPhase) -> SessionPhase {
        sessionPhase.observe(v) { sessionPhaseRev }
    }

    func noteSessionPhase(previous: SessionPhase, current: SessionPhase) {
        sessionPhase.note(previous: previous, current: current) { sessionPhaseRev &+= 1 }
    }

    func syncSessionPhase(_ v: SessionPhase) {
        sessionPhase.sync(v) { sessionPhaseRev &+= 1 }
    }

    func observeSourceRateOrigin(_ v: CaptureChrome.RateOrigin?) -> CaptureChrome.RateOrigin? {
        sourceRateOrigin.observe(v) { sourceRateOriginRev }
    }

    func noteSourceRateOrigin(previous: CaptureChrome.RateOrigin?, current: CaptureChrome.RateOrigin?) {
        sourceRateOrigin.note(previous: previous, current: current) { sourceRateOriginRev &+= 1 }
    }

    func syncSourceRateOrigin(_ v: CaptureChrome.RateOrigin?) {
        sourceRateOrigin.sync(v) { sourceRateOriginRev &+= 1 }
    }

    func observeGridHuntState(_ v: GridSessionPhase) -> GridSessionPhase {
        gridHuntState.observe(v) { gridHuntStateRev }
    }

    func noteGridHuntState(previous: GridSessionPhase, current: GridSessionPhase) {
        gridHuntState.note(previous: previous, current: current) { gridHuntStateRev &+= 1 }
    }

    func syncGridHuntState(_ v: GridSessionPhase) {
        gridHuntState.sync(v) { gridHuntStateRev &+= 1 }
    }

    func observeGridLockedHz(_ v: Double) -> Double {
        gridLockedHz.observe(v) { gridLockedHzRev }
    }

    func noteGridLockedHz(previous: Double, current: Double) {
        gridLockedHz.note(previous: previous, current: current) { gridLockedHzRev &+= 1 }
    }

    func syncGridLockedHz(_ v: Double) {
        gridLockedHz.sync(v) { gridLockedHzRev &+= 1 }
    }

    func observeGridProveState(_ v: Int32) -> Int32 {
        gridProveState.observe(v) { gridProveStateRev }
    }

    func noteGridProveState(previous: Int32, current: Int32) {
        gridProveState.note(previous: previous, current: current) { gridProveStateRev &+= 1 }
    }

    func syncGridProveState(_ v: Int32) {
        gridProveState.sync(v) { gridProveStateRev &+= 1 }
    }

    func observeGridProveKind(_ v: Int32) -> Int32 {
        gridProveKind.observe(v) { gridProveKindRev }
    }

    func noteGridProveKind(previous: Int32, current: Int32) {
        gridProveKind.note(previous: previous, current: current) { gridProveKindRev &+= 1 }
    }

    func syncGridProveKind(_ v: Int32) {
        gridProveKind.sync(v) { gridProveKindRev &+= 1 }
    }

    func syncExecutionSnapshot(_ snap: QuantapSessionExecutionSnapshot) {
        if snap.hasOrchestration != 0 {
            syncHoldCause(LocalDACHoldCause(cCode: snap.holdCause))
            syncReclockPhase(ReclockPhase(gateCode: snap.reclockPhase))
            syncSessionPhase(policyFromCode(snap.sessionPhase, unknown: .idle))
            let origin: CaptureChrome.RateOrigin? = snap.hasSourceRateOrigin != 0
                ? policyFromCode(snap.sourceRateOrigin, unknown: .discovered)
                : nil
            syncSourceRateOrigin(origin)
            syncGridHuntState(policyFromCode(snap.huntPhase, unknown: .idle))
            syncGridLockedHz(snap.lockedHz)
            syncGridProveState(snap.proveState)
            syncGridProveKind(snap.proveKind)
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
        get { orchestrationChrome.observeHoldCause(StreamSession.readOrchHoldCause()) }
        set {
            let previous = StreamSession.readOrchHoldCause()
            StreamSession.writeOrchHoldCause(newValue)
            orchestrationChrome.noteHoldCause(previous: previous, current: newValue)
        }
    }

    var reclockPhase: ReclockPhase {
        get { orchestrationChrome.observeReclockPhase(StreamSession.readOrchReclockPhase()) }
        set {
            let previous = StreamSession.readOrchReclockPhase()
            StreamSession.writeOrchReclockPhase(newValue)
            orchestrationChrome.noteReclockPhase(previous: previous, current: newValue)
        }
    }

    var phase: SessionPhase {
        get { orchestrationChrome.observeSessionPhase(StreamSession.readOrchSessionPhase()) }
        set {
            let previous = StreamSession.readOrchSessionPhase()
            StreamSession.writeOrchSessionPhase(newValue)
            orchestrationChrome.noteSessionPhase(previous: previous, current: newValue)
        }
    }

    var sourceRateOrigin: CaptureChrome.RateOrigin? {
        get { orchestrationChrome.observeSourceRateOrigin(StreamSession.readOrchSourceRateOrigin()) }
        set {
            let previous = StreamSession.readOrchSourceRateOrigin()
            if let origin = newValue {
                StreamSession.writeOrchSourceRateOriginPresent(origin)
            } else {
                StreamSession.clearOrchSourceRateOrigin()
            }
            orchestrationChrome.noteSourceRateOrigin(previous: previous, current: newValue)
        }
    }

    var gridProveState: Int32 {
        get { orchestrationChrome.observeGridProveState(StreamSession.readOrchProveState()) }
        set {
            let previous = StreamSession.readOrchProveState()
            StreamSession.writeOrchProveState(newValue)
            orchestrationChrome.noteGridProveState(previous: previous, current: newValue)
        }
    }

    var gridProveKind: Int32 {
        get { orchestrationChrome.observeGridProveKind(StreamSession.readOrchProveKind()) }
        set {
            let previous = StreamSession.readOrchProveKind()
            StreamSession.writeOrchProveKind(newValue)
            orchestrationChrome.noteGridProveKind(previous: previous, current: newValue)
        }
    }

    var gridProveGaplessPreFence: Bool {
        get { quantap_session_orch_gapless_pre_fence() != 0 }
        set { quantap_session_orch_set_gapless_pre_fence(newValue ? 1 : 0) }
    }

    var gridProveScrubAwaitFreshWindow: Bool {
        get { quantap_session_orch_scrub_fresh_window() != 0 }
        set { quantap_session_orch_set_scrub_fresh_window(newValue ? 1 : 0) }
    }

    var gridProveScrubFreshConfirmBaseline: Int {
        get { Int(quantap_session_orch_scrub_fresh_confirm_baseline()) }
        set { quantap_session_orch_set_scrub_fresh_confirm_baseline(Int32(newValue)) }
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

    var gridHardLeaveCommitTicksRemaining: Int {
        get { Int(gridHardLeave.commitTicksRemaining) }
        set { gridHardLeave.commitTicksRemaining = Int32(newValue) }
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
}
