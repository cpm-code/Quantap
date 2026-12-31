import Dispatch
import Foundation
import Synchronization

struct MetalDrawableRedraw {
    let epoch: UInt64
    let recycle: @Sendable () -> Void
    let redraw: @Sendable () -> Void
}

final class MetalDrawableFlightLedger: Sendable {
    static let completedFlightTimeoutNs: UInt64 = 250_000_000

    private struct FlightSlot: Sendable {
        var count = 0
        var t0: UInt64 = 0, t1: UInt64 = 0, t2: UInt64 = 0
        var c0: UInt64 = 0, c1: UInt64 = 0, c2: UInt64 = 0

        mutating func append(_ ticket: UInt64) {
            if count == 0 { t0 = ticket; c0 = 0 }
            else if count == 1 { t1 = ticket; c1 = 0 }
            else { t2 = ticket; c2 = 0 }
            count += 1
        }

        mutating func remove(_ ticket: UInt64) -> Bool {
            if count >= 1, t0 == ticket { t0 = t1; c0 = c1; t1 = t2; c1 = c2; t2 = 0; c2 = 0; count -= 1; return true }
            if count >= 2, t1 == ticket { t1 = t2; c1 = c2; t2 = 0; c2 = 0; count -= 1; return true }
            if count >= 3, t2 == ticket { t2 = 0; c2 = 0; count -= 1; return true }
            return false
        }

        mutating func markCompleted(_ ticket: UInt64, atNs: UInt64) -> Bool {
            let stamp = max(atNs, 1)
            if count >= 1, t0 == ticket { c0 = stamp; return true }
            if count >= 2, t1 == ticket { c1 = stamp; return true }
            if count >= 3, t2 == ticket { c2 = stamp; return true }
            return false
        }

        var hasCompleted: Bool {
            (count >= 1 && c0 != 0) || (count >= 2 && c1 != 0) || (count >= 3 && c2 != 0)
        }

        func nextRemainingTimeoutNs(nowNs: UInt64, timeoutNs: UInt64) -> UInt64? {
            var best: UInt64?
            for idx in 0..<count {
                let completedAt = idx == 0 ? c0 : (idx == 1 ? c1 : c2)
                guard completedAt != 0 else { continue }
                let remaining: UInt64
                if nowNs >= completedAt {
                    let elapsed = nowNs - completedAt
                    remaining = elapsed >= timeoutNs ? 0 : (timeoutNs - elapsed)
                } else {
                    remaining = timeoutNs
                }
                best = best.map { min($0, remaining) } ?? remaining
            }
            return best
        }

        mutating func reapExpired(nowNs: UInt64, timeoutNs: UInt64) {
            var idx = 0
            while idx < count {
                let completedAt = idx == 0 ? c0 : (idx == 1 ? c1 : c2)
                if completedAt != 0, nowNs >= completedAt, nowNs - completedAt >= timeoutNs {
                    let ticket = idx == 0 ? t0 : (idx == 1 ? t1 : t2)
                    _ = remove(ticket)
                } else {
                    idx += 1
                }
            }
        }
    }

    private struct State: Sendable {
        var tickets: [ObjectIdentifier: FlightSlot] = [:]
        var nextTicket: UInt64 = 1
        var epoch: [ObjectIdentifier: UInt64] = [:]
        var pending: [ObjectIdentifier: MetalDrawableRedraw] = [:]
        var watchdogs: [ObjectIdentifier: Task<Void, Never>] = [:]
    }

    private let state = Mutex(State())

    func epoch(of id: ObjectIdentifier) -> UInt64 {
        state.withLock { $0.epoch[id] ?? 0 }
    }

    func tryBegin(
        id: ObjectIdentifier,
        maximumDrawableCount: Int,
        nowNs: UInt64 = DispatchTime.now().uptimeNanoseconds
    ) -> UInt64? {
        state.withLock { s in
            var slot = s.tickets[id] ?? FlightSlot()
            slot.reapExpired(nowNs: nowNs, timeoutNs: Self.completedFlightTimeoutNs)
            guard MetalAlphaPipeline.shouldAcquireDrawable(
                inFlight: slot.count,
                maximumDrawableCount: maximumDrawableCount
            ), slot.count < 3 else {
                if slot.count == 0 {
                    s.tickets.removeValue(forKey: id)
                } else {
                    s.tickets[id] = slot
                }
                return nil
            }
            s.epoch[id, default: 0] &+= 1
            let ticket = s.nextTicket
            s.nextTicket &+= 1
            slot.append(ticket)
            s.tickets[id] = slot
            return ticket
        }
    }

    /// Records GPU completion for `ticket`; schedules a single watchdog only if a pending redraw is waiting.
    func markCompleted(id: ObjectIdentifier, ticket: UInt64, atNs: UInt64, maximumDrawableCount: Int = 3) {
        state.withLock { s in
            guard var slot = s.tickets[id], slot.markCompleted(ticket, atNs: atNs) else { return }
            s.tickets[id] = slot
            armWatchdogLocked(&s, for: id, maximumDrawableCount: maximumDrawableCount)
        }
    }

    private func armWatchdogLocked(
        _ s: inout State,
        for id: ObjectIdentifier,
        maximumDrawableCount: Int,
        delayNs: UInt64 = completedFlightTimeoutNs
    ) {
        guard s.tickets[id] != nil, s.pending[id] != nil, s.watchdogs[id] == nil else { return }
        let clampedDelayNs = max(delayNs, 1_000_000)
        s.watchdogs[id] = Task(priority: .utility) { [weak self] in
            // SuspendingClock shares CLOCK_UPTIME_RAW with DispatchTime.now().uptimeNanoseconds.
            try? await Task.sleep(for: .nanoseconds(clampedDelayNs), clock: .suspending)
            guard let self, !Task.isCancelled else { return }
            let nowNs = DispatchTime.now().uptimeNanoseconds
            guard let pending = reapExpiredPending(id: id, nowNs: nowNs, maximumDrawableCount: maximumDrawableCount) else {
                return
            }
            MetalAlphaPipeline.presentQueue.async {
                if self.epoch(of: id) != pending.epoch {
                    pending.recycle()
                    return
                }
                pending.redraw()
            }
        }
    }

    func reapExpiredPending(id: ObjectIdentifier, nowNs: UInt64, maximumDrawableCount: Int) -> MetalDrawableRedraw? {
        let (pending, oldWatchdog) = state.withLock { s -> (MetalDrawableRedraw?, Task<Void, Never>?) in
            let prevWd = s.watchdogs.removeValue(forKey: id)
            guard var slot = s.tickets[id] else { return (s.pending.removeValue(forKey: id), prevWd) }
            slot.reapExpired(nowNs: nowNs, timeoutNs: Self.completedFlightTimeoutNs)
            if slot.count == 0 {
                s.tickets.removeValue(forKey: id)
            } else {
                s.tickets[id] = slot
            }
            if MetalAlphaPipeline.shouldAcquireDrawable(
                inFlight: slot.count,
                maximumDrawableCount: maximumDrawableCount
            ) {
                return (s.pending.removeValue(forKey: id), prevWd)
            }
            if s.pending[id] != nil,
               let remaining = slot.nextRemainingTimeoutNs(nowNs: nowNs, timeoutNs: Self.completedFlightTimeoutNs) {
                armWatchdogLocked(&s, for: id, maximumDrawableCount: maximumDrawableCount, delayNs: remaining)
            }
            return (nil, prevWd)
        }
        oldWatchdog?.cancel()
        return pending
    }

    func setPending(
        id: ObjectIdentifier,
        redraw: MetalDrawableRedraw,
        maximumDrawableCount: Int = 3
    ) -> MetalDrawableRedraw? {
        enum Outcome {
            case notBusy
            case replaced(MetalDrawableRedraw?)
        }
        let outcome = state.withLock { s -> Outcome in
            guard let slot = s.tickets[id], slot.count > 0 else {
                return .notBusy
            }
            let prev = s.pending.updateValue(redraw, forKey: id)
            if slot.hasCompleted {
                armWatchdogLocked(&s, for: id, maximumDrawableCount: maximumDrawableCount)
            }
            return .replaced(prev)
        }
        switch outcome {
        case .notBusy:
            return redraw
        case .replaced(let previous):
            previous?.recycle()
            return nil
        }
    }

    func end(
        id: ObjectIdentifier,
        ticket: UInt64,
        retry: Bool,
        maximumDrawableCount: Int = 3
    ) -> MetalDrawableRedraw? {
        let (pending, watchdog) = state.withLock { s -> (MetalDrawableRedraw?, Task<Void, Never>?) in
            guard var slot = s.tickets[id], slot.remove(ticket) else { return (nil, nil) }
            if slot.count == 0 {
                s.tickets.removeValue(forKey: id)
            } else {
                s.tickets[id] = slot
            }
            if !retry {
                let dropped = slot.count == 0 ? s.pending.removeValue(forKey: id) : nil
                let wd = (slot.count == 0 || dropped != nil) ? s.watchdogs.removeValue(forKey: id) : nil
                return (dropped, wd)
            }
            guard MetalAlphaPipeline.shouldAcquireDrawable(
                inFlight: slot.count,
                maximumDrawableCount: maximumDrawableCount
            ) else { return (nil, nil) }
            let next = s.pending.removeValue(forKey: id)
            let wd = (slot.count == 0 || next != nil) ? s.watchdogs.removeValue(forKey: id) : nil
            return (next, wd)
        }
        watchdog?.cancel()
        return pending
    }

    func reset(layerIDs: [ObjectIdentifier]) -> [MetalDrawableRedraw] {
        let (dropped, watchdogs) = state.withLock { s -> ([MetalDrawableRedraw], [Task<Void, Never>]) in
            var items: [MetalDrawableRedraw] = []
            var tasks: [Task<Void, Never>] = []
            for id in layerIDs {
                let hadTickets = s.tickets.removeValue(forKey: id) != nil
                let item = s.pending.removeValue(forKey: id)
                if let wd = s.watchdogs.removeValue(forKey: id) { tasks.append(wd) }
                if hadTickets || item != nil {
                    s.epoch[id, default: 0] &+= 1
                } else {
                    s.epoch.removeValue(forKey: id)
                }
                if let item { items.append(item) }
            }
            return (items, tasks)
        }
        for wd in watchdogs {
            wd.cancel()
        }
        return dropped
    }

    func evict(layerIDs: [ObjectIdentifier]) -> [MetalDrawableRedraw] {
        let (dropped, watchdogs) = state.withLock { s -> ([MetalDrawableRedraw], [Task<Void, Never>]) in
            var items: [MetalDrawableRedraw] = []
            var tasks: [Task<Void, Never>] = []
            for id in layerIDs {
                s.tickets.removeValue(forKey: id)
                s.epoch.removeValue(forKey: id)
                if let wd = s.watchdogs.removeValue(forKey: id) { tasks.append(wd) }
                if let item = s.pending.removeValue(forKey: id) { items.append(item) }
            }
            return (items, tasks)
        }
        for wd in watchdogs {
            wd.cancel()
        }
        return dropped
    }
}

extension MetalAlphaPipeline { static let drawableFlights = MetalDrawableFlightLedger() }
