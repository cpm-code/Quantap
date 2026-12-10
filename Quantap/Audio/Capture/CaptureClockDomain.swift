import Foundation
import Synchronization

enum ClockDomainPreRoll {
    static let waitPollSeconds: TimeInterval = quantap_clock_domain_wait_poll_seconds()
    static let underrunStreakBeforeRebuffer = Int(quantap_clock_domain_underrun_streak())

    static func clockRate(_ sampleRate: Double) -> Double {
        quantap_clock_domain_clock_rate(sampleRate)
    }

    static func holdFrames(sampleRate: Double) -> Int {
        Int(quantap_play_hold_samples(sampleRate))
    }

    static func dacFrames(sampleRate: Double, ioProcFrames: Int) -> Int {
        Int(quantap_clock_domain_dac_frames(sampleRate, Int32(clamping: ioProcFrames)))
    }

    static func dacBytes(sampleRate: Double, bytesPerFrame: Int, ioProcFrames: Int) -> Int {
        Int(quantap_clock_domain_dac_bytes(
            sampleRate,
            Int32(clamping: bytesPerFrame),
            Int32(clamping: ioProcFrames)
        ))
    }

    static func waitAttempts(pollSeconds: TimeInterval = waitPollSeconds) -> Int {
        Int(quantap_clock_domain_wait_attempts(pollSeconds))
    }
}

enum FanoutPump {
    static var maxChunkFrames: Int {
        Int(quantap_fanout_max_chunk_frames())
    }

    static var emptyPollFloorSeconds: TimeInterval {
        quantap_fanout_empty_poll_floor_seconds()
    }

    static func emptyPollSeconds(sampleRate: Double) -> TimeInterval {
        quantap_fanout_empty_poll_seconds(sampleRate)
    }
}

enum ClockDomainFill {
    static func ceilingSeconds(
        liveTarget: Double,
        lanLeadSeconds: Double,
        usesRemoteHTTP: Bool,
        forDAC: Bool
    ) -> Double {
        quantap_clock_domain_fill_ceiling_seconds(liveTarget, lanLeadSeconds, usesRemoteHTTP ? 1 : 0, forDAC ? 1 : 0)
    }
}

enum MixHuntFade {
    static func outFrameCount() -> Int {
        Int(quantap_mix_hunt_fade_out_frames())
    }

    static func inFrameCount() -> Int {
        Int(quantap_mix_hunt_fade_in_frames())
    }

    static func inAfterHoldFrameCount() -> Int {
        Int(quantap_mix_hunt_fade_in_after_hold_frames())
    }

    static let outFrames: Int = outFrameCount()
    static let inFrames: Int = inFrameCount()
    static let inAfterHoldFrames: Int = inAfterHoldFrameCount()

    static func fadeInFrames(heldLocalDAC: Bool) -> Int {
        Int(quantap_mix_hunt_fade_in_for_hold(heldLocalDAC ? 1 : 0))
    }
}

func quantapSnap(_ snapshot: TapLifecycleSnapshot) -> QuantapTapLifeSnap {
    QuantapTapLifeSnap(
        tapInstalled: snapshot.tapInstalled ? 1 : 0,
        ioRunning: snapshot.ioRunning ? 1 : 0,
        tapHALBusy: snapshot.tapHALBusy ? 1 : 0,
        micGranted: snapshot.micGranted ? 1 : 0,
        musicPIDLive: snapshot.musicPIDLive ? 1 : 0,
        ioStartArmed: snapshot.ioStartArmed ? 1 : 0,
        tccMinted: snapshot.tccMinted ? 1 : 0,
        reclocking: snapshot.reclocking ? 1 : 0
    )
}

enum CancelledWait {
    enum Step: Equatable, Sendable, CaseIterable {
        case proceed
        case stop
    }

    static func step(cancelled: Bool) -> Step {
        quantap_cancelled_wait_step(cancelled ? 1 : 0) == quantapCancelledWaitStop
            ? .stop
            : .proceed
    }

    static func sleep(nanoseconds: UInt64) async -> Step {
        switch step(cancelled: Task.isCancelled) {
        case .stop:
            return .stop
        case .proceed:
            break
        }
        switch await CancelledWaitTimers.shared.sleep(nanoseconds: nanoseconds) {
        case Int32(quantapControlWaitCancelled):
            return .stop
        case Int32(quantapControlWaitRefused):
            assertionFailure("CancelledWait: control-loop wait table full")
            // No control-loop slot: fall back to a plain cancellable sleep.
            do {
                try await Task.sleep(nanoseconds: nanoseconds)
            } catch {
                return .stop
            }
        default:
            break
        }
        return step(cancelled: Task.isCancelled)
    }
}

final class CancelledWaitTimers: Sendable {
    static let shared = CancelledWaitTimers()

    private struct State: Sendable {
        var nextToken: UInt64 = 0
        var waiting: [UInt64: CheckedContinuation<Int32, Never>] = [:]
    }

    private let loop = SessionExecutionControlLoop(manual: false)
    private let state = Mutex(State())
    private let notifyToken: UInt

    private init() {
        notifyToken = CBridgeTokenRegistry.allocate()
        CBridgeTokenRegistry.bind(notifyToken, to: self)
        loop.setLoopNotify(Self.notify, owner: CBridgeTokenRegistry.rawContext(notifyToken))
    }

    deinit {
        CBridgeTokenRegistry.unregister(notifyToken)
    }

    func sleep(nanoseconds: UInt64) async -> Int32 {
        let token = state.withLock { s in
            s.nextToken &+= 1
            return s.nextToken
        }
        let loop = loop
        return await withTaskCancellationHandler {
            await withCheckedContinuation { continuation in
                state.withLock { $0.waiting[token] = continuation }
                let box = SessionExecutionControlWaitBox(nil)
                guard loop.postWait(box, period: 0, timeout: nanoseconds, token: token) else {
                    let refused = state.withLock { $0.waiting.removeValue(forKey: token) }
                    refused?.resume(returning: Int32(quantapControlWaitRefused))
                    return
                }
                // A cancel that fired before the post found no wait to end.
                if Task.isCancelled { _ = loop.cancelWait(token: token) }
            }
        } onCancel: {
            _ = loop.cancelWait(token: token)
        }
    }

    private func drain() {
        while let done = loop.takeCompletion() {
            let continuation = state.withLock { $0.waiting.removeValue(forKey: done.token) }
            continuation?.resume(returning: done.status)
        }
    }

    private static let notify: @convention(c) (UnsafeMutableRawPointer?) -> Void = { ctx in
        CBridgeTokenRegistry.lookup(ctx, as: CancelledWaitTimers.self)?.drain()
    }
}
