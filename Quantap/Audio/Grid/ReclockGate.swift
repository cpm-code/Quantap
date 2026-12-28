import AudioToolbox
import AVFoundation
import CoreAudio
import Foundation
import SQLite3
import Synchronization

struct ReclockSnapshot: Equatable, Sendable {
    var phase: ReclockPhase
    var generation: UInt64
    var targetRate: Double

    static let matching = ReclockSnapshot(phase: .matching, generation: 0, targetRate: 0)
    /// Returned when the gate lock is busy so callers reject the snapshot without blocking.
    static let contended = ReclockSnapshot(phase: .reclocking, generation: .max, targetRate: 0)
}

final nonisolated class ReclockGate: Sendable {
    private let boxHandle: SendableOpaquePointer
    private let callbackToken: UInt
    private let ingestCallback = Mutex<(@Sendable (Bool) -> Void)?>(nil)

    var box: OpaquePointer {
        boxHandle.pointer
    }

    var onIngestChanged: (@Sendable (Bool) -> Void)? {
        get { ingestCallback.withLock { $0 } }
        set { ingestCallback.withLock { $0 = newValue } }
    }

    init() {
        let token = CBridgeTokenRegistry.allocate()
        callbackToken = token
        boxHandle = SendableOpaquePointer(
            quantap_reclock_box_create(Self.ingestThunk, CBridgeTokenRegistry.rawContext(token))
        )
        CBridgeTokenRegistry.bind(token, to: self)
    }

    deinit {
        CBridgeTokenRegistry.unregister(callbackToken)
        quantap_reclock_box_destroy(box)
    }

    private static let ingestThunk: @convention(c) (UnsafeMutableRawPointer?, Int32) -> Void = { ctx, on in
        CBridgeTokenRegistry.lookup(ctx, as: ReclockGate.self)?.onIngestChanged?(on != 0)
    }

    var isIngestEnabled: Bool {
        quantap_reclock_box_ingest_on(box) != 0
    }

    func setStreaming(_ streaming: Bool) {
        quantap_reclock_box_set_streaming(box, streaming ? 1 : 0)
    }

    func snapshot() -> ReclockSnapshot {
        var state = QuantapReclockState()
        guard quantap_reclock_box_export(box, &state) != 0 else { return .contended }
        return ReclockSnapshot(phase: ReclockPhase(gateCode: state.phase), generation: state.generation, targetRate: state.targetRate)
    }

    @discardableResult
    func bumpGeneration() -> UInt64 {
        quantap_reclock_box_bump(box)
    }

    func beginReclocking(targetRate: Double, generation expected: UInt64) -> Bool {
        quantap_reclock_box_begin(box, targetRate, expected) != 0
    }

    @discardableResult
    func beginPackedPipeRebuild(tapRate: Double) -> UInt64 {
        quantap_reclock_box_begin_pipe(box, tapRate, StreamFormat.minRate)
    }

    func markReady(observedRate: Double, generation expected: UInt64) -> Bool {
        quantap_reclock_box_mark_ready(box, observedRate, expected, StreamFormat.minRate) != 0
    }

    func markReadyUnchecked(generation expected: UInt64) -> Bool {
        quantap_reclock_box_mark_unchecked(box, expected) != 0
    }

    func matchesTarget(_ rate: Double) -> Bool {
        quantap_reclock_box_matches(box, rate, StreamFormat.minRate) != 0
    }

    func disableIngest() {
        quantap_reclock_box_disable_ingest(box)
    }

    func parkMatching() {
        quantap_reclock_box_park(box)
    }
}

enum CaptureHALWorker {
    static let loop = SessionExecutionControlLoop(manual: false, threadPolicy: .userInteractive)

    static var isCurrent: Bool {
        loop.isLoopThread()
    }

    private static func runPrepared<T>(_ work: () -> T) -> T {
        quantap_capture_hal_worker_prepare_job()
        return work()
    }

    static func async(execute work: @escaping @Sendable () -> Void) {
        if isCurrent {
            let box = SessionExecutionControlRunBox {
                runPrepared { work() }
                return 0
            }
            if !loop.postRunDetached(box) {
                runPrepared { work() }
            }
            return
        }
        let box = SessionExecutionControlRunBox {
            runPrepared { work() }
            return 0
        }
        var spins = 0
        while !loop.postRunDetached(box) {
            if spins >= 200 {
                // Worker stopped or saturated; run inline so async callers never deadlock.
                runPrepared { work() }
                return
            }
            if spins < 16 {
                sched_yield()
            } else {
                usleep(50)
            }
            spins += 1
        }
    }
}

struct BitExactDiagnosticHop: Equatable, Sendable {
    var id: String
    var caption: String
    var width: String
    var detail: String
    var warning: Bool = false

    var line: String {
        let cap = caption.padding(toLength: 10, withPad: " ", startingAt: 0)
        let w = width.padding(toLength: 12, withPad: " ", startingAt: 0)
        return "\(cap) \(w) \(detail)"
    }
}

enum BitExactPlayChrome: Int32, CaseIterable, Equatable, Hashable, Sendable {
    case playQuantapTest = 0

    var label: String {
        "Play Quantap Test"
    }
}

enum BitExactListenSafety: Int32, Equatable, Sendable {
    case shortCode = 0
    case confirmCode = 1

    static let short = "amp or headphones off or very low (0 dBFS)"
    static let confirm = String(localized: "Full-scale 0 dBFS on the Local DAC. Unplug headphones, or turn the amplifier and speakers off or very low.")
}

struct EngineDiagnosticModeController: Equatable, Sendable {
    static let duration: TimeInterval = 5
    static let durationRange: ClosedRange<TimeInterval> = 5...10
    static let syntheticSafetyCap: TimeInterval = 30
    static let wavSafetyCap: TimeInterval = 120
    static let quantapWAVExportSeconds: TimeInterval = 8
    static let fullScaleVolume: Double = 1
    private static let fullScaleSlop: Double = 0.0005

    static func clampedDuration(_ seconds: TimeInterval) -> TimeInterval {
        guard seconds.isFinite else { return duration }
        if seconds < durationRange.lowerBound { return durationRange.lowerBound }
        if seconds > durationRange.upperBound { return durationRange.upperBound }
        return seconds
    }

    static func wavPlayDuration(fileSeconds: TimeInterval) -> TimeInterval {
        fileSeconds.isFinite ? wavSafetyCap : duration
    }

    static func lock(
        from snapshot: EngineDiagnosticSnapshot,
        duration seconds: TimeInterval = duration
    ) -> EngineDiagnosticLock {
        let lockDuration = (seconds.isFinite && seconds > 0) ? seconds : duration
        return EngineDiagnosticLock(
            dspEnabled: false,
            dspABBypass: false,
            toneABBypass: snapshot.toneShaping || snapshot.toneABBypass,
            outputVolume: fullScaleVolume,
            allowAboveSafety: true,
            outputMuted: false,
            duration: lockDuration
        )
    }

    static func needsPackedPipeRebuild(from snapshot: EngineDiagnosticSnapshot) -> Bool {
        quantap_needs_packed_pipe_rebuild(
            snapshot.dspEnabled ? 1 : 0,
            snapshot.always24BitPipe ? 1 : 0,
            snapshot.always32BitPipe ? 1 : 0
        ) != 0
    }

    static func needsDSPKernelRebuild(from snapshot: EngineDiagnosticSnapshot) -> Bool {
        snapshot.dspEnabled
    }

    static func volumeNeedsFullScale(from snapshot: EngineDiagnosticSnapshot) -> Bool {
        snapshot.outputMuted || !snapshot.allowAboveSafety || snapshot.outputVolume < fullScaleVolume - fullScaleSlop
    }
}

extension TrackRateRace {
    static func notifyAction(
        previousIdentity: TrackRateIdentity?,
        nextIdentity: TrackRateIdentity?,
        huntState: GridMixHuntState,
        pendingLockHz: Double?,
        gridClean: Bool = true,
        pendingAgeSeconds: TimeInterval? = nil,
        lockedHz: Double? = nil,
        nextSeedHz: Double? = nil,
        candidateHz: Double? = nil
    ) -> NotifyAction {
        guard nextIdentity != nil else { return .ignore }
        var input = QuantapTrackRateNotifyInput()
        input.hasNextIdentity = 1
        input.hasPreviousIdentity = previousIdentity != nil ? 1 : 0
        input.identitiesEqual = previousIdentity == nextIdentity ? 1 : 0
        input.sessionPhase = Int32(clamping: Self.sessionPhase(huntState))
        input.gridClean = gridClean ? 1 : 0
        if let pendingLockHz {
            input.hasPendingLockHz = 1
            input.pendingLockHz = pendingLockHz
        }
        if let pendingAgeSeconds {
            input.hasPendingAge = 1
            input.pendingAgeSeconds = pendingAgeSeconds
        }
        if let lockedHz {
            input.hasLockedHz = 1
            input.lockedHz = lockedHz
        }
        if let nextSeedHz {
            input.hasNextSeedHz = 1
            input.nextSeedHz = nextSeedHz
        }
        if let candidateHz {
            input.hasCandidateHz = 1
            input.candidateHz = candidateHz
        }
        var decision = QuantapTrackRateNotifyDecision()
        quantap_track_rate_notify_decide(&input, &decision)
        return mapNotifyDecision(decision)
    }

    static func lockedSeedDisagrees(lockedHz: Double, trustedSeedHz: Double?) -> Bool {
        var hasSeed = 0
        var seed = 0.0
        if let trustedSeedHz {
            hasSeed = 1
            seed = trustedSeedHz
        }
        return quantap_track_rate_locked_seed_disagrees(lockedHz, 1, seed, Int32(hasSeed)) != 0
    }

    static func mayRememberLock(
        lockHz: Double,
        confirm16: Int,
        confirm24: Int,
        modified24: Bool
    ) -> Bool {
        quantap_track_rate_may_remember_lock(
            lockHz, Int32(confirm16), Int32(confirm24), modified24 ? 1 : 0
        ) != 0
    }
}

extension TrackRateRace {
    static func sessionPhase(_ phase: GridSessionPhase) -> Int32 {
        switch phase {
        case .idle: Int32(quantapTrackRatePhaseIdle)
        case .hunting: Int32(quantapTrackRatePhaseHunting)
        case .handingOff: Int32(quantapTrackRatePhaseHandingOff)
        case .playing: Int32(quantapTrackRatePhasePlaying)
        case .held: Int32(quantapTrackRatePhaseHeld)
        }
    }

    static func softKeepPlan(
        bitPerfectAtNotify: Bool,
        gridCleanAtNotify: Bool,
        cadenceAliveAtLock: Bool,
        sessionOwnsLockRate: Bool,
        lockedHz: Double?,
        nextSeedHz: Double?,
        previous: TrackRateIdentity?,
        next: TrackRateIdentity?,
        albumUnchanged: Bool
    ) -> QuantapTrackRateSoftKeepPlan {
        var input = QuantapTrackRateSoftKeepInput()
        input.bitPerfectAtNotify = bitPerfectAtNotify ? 1 : 0
        input.gridCleanAtNotify = gridCleanAtNotify ? 1 : 0
        input.cadenceAliveAtLock = cadenceAliveAtLock ? 1 : 0
        input.sessionOwnsLockRate = sessionOwnsLockRate ? 1 : 0
        if let lockedHz {
            input.hasLockedHz = 1
            input.lockedHz = lockedHz
        }
        if let nextSeedHz {
            input.hasNextSeedHz = 1
            input.nextSeedHz = nextSeedHz
        }
        input.previousKeyKind = previous?.keyKind ?? Int32(quantapTrackRateKeyKindNone)
        input.nextKeyKind = next?.keyKind ?? Int32(quantapTrackRateKeyKindNone)
        input.identitiesDistinct = (previous != nil && next != nil && previous != next) ? 1 : 0
        input.albumUnchanged = albumUnchanged ? 1 : 0
        var plan = QuantapTrackRateSoftKeepPlan()
        quantap_track_rate_soft_keep_plan(&input, &plan)
        return plan
    }

    static func mapNotifyDecision(
        _ decision: QuantapTrackRateNotifyDecision
    ) -> TrackRateRace.NotifyAction {
        let flush = decision.flushPendingToNew != 0
        switch Int(decision.action) {
        case Int(quantapTrackRateNotifyIgnore):
            return .ignore
        case Int(quantapTrackRateNotifyAdopt):
            return .adopt(flushPending: flush)
        case Int(quantapTrackRateNotifyAdoptNewTrackIdle):
            return .adoptNewTrackIdle
        case Int(quantapTrackRateNotifySwitchTrackKeepLock):
            return .switchTrackKeepLock(flushPendingToNew: flush)
        case Int(quantapTrackRateNotifySwitchTrackRepark):
            return .switchTrackRepark(flushPendingToNew: flush)
        default:
            return .ignore
        }
    }
}
