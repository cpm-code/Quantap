import Foundation
import Synchronization

struct HostFlowValues: Sendable {
    var tapClockTap = StreamFormat.fallback
    var multiplierMusic = StreamFormat.fallback
    var multiplierReconfigure: Int32 = 0
    var pipeCommitStampedHz: Double = 0
    var mediaStaged: StreamFormat?
    var egressInit = QuantapEgressSession()
    var egressPlayHz: Double = 0
    var egressPlayBits: Int32 = 0
    var egressPlayChannels: Int32 = 0
    var hopTarget = PipeModeTarget.mix
    var hopReason = ""
    var hopPersist = true
    var hopActive = false
}

@dynamicMemberLookup
final class HostFlowState: Sendable {
    private let stored = Mutex(HostFlowValues())

    var values: HostFlowValues {
        get { stored.withLock { $0 } }
        set { stored.withLock { $0 = newValue } }
    }

    subscript<T: Sendable>(dynamicMember keyPath: WritableKeyPath<HostFlowValues, T>) -> T {
        get { stored.withLock { $0[keyPath: keyPath] } }
        set { stored.withLock { $0[keyPath: keyPath] = newValue } }
    }

    func makingChild() -> HostFlowState {
        let child = HostFlowState()
        child.values = values
        return child
    }

    func absorb(_ child: HostFlowState) {
        values = child.values
    }

    func beginHop(target: PipeModeTarget, reason: String, persist: Bool) -> HostFlowValues? {
        stored.withLock { state in
            let caller = state.hopActive ? state : nil
            state.hopTarget = target
            state.hopReason = reason
            state.hopPersist = persist
            state.hopActive = true
            return caller
        }
    }

    func endHop(callerValues: HostFlowValues?) {
        stored.withLock { state in
            if let callerValues {
                state = callerValues
            } else {
                state.hopActive = false
            }
        }
    }
}
