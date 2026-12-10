import Synchronization

/// Mutex-guarded FIFO-evicting map; values are touched only under the lock.
public final class LockedBoundedCache<Key: Hashable & Sendable, Value: Sendable>: Sendable {
    private struct State: Sendable {
        var order: [Key] = []
        var entries: [Key: Value] = [:]

        mutating func insertNew(_ key: Key, value: Value, capacity: Int) {
            if order.count >= capacity, let oldest = order.first {
                order.removeFirst()
                entries[oldest] = nil
            }
            order.append(key)
            entries[key] = value
        }
    }

    private let capacity: Int
    private let state: Mutex<State>

    public init(capacity: Int) {
        precondition(capacity > 0)
        self.capacity = capacity
        state = Mutex(State())
    }

    public func value(for key: Key) -> Value? {
        state.withLock { $0.entries[key] }
    }

    public func store(_ value: Value, for key: Key) {
        state.withLock { store in
            if store.entries[key] != nil {
                store.entries[key] = value
                return
            }
            store.insertNew(key, value: value, capacity: capacity)
        }
    }

    /// Keeps the value already stored for `key`.
    public func storeIfAbsent(_ value: Value, for key: Key) -> Value {
        state.withLock { store in
            if let existing = store.entries[key] {
                return existing
            }
            store.insertNew(key, value: value, capacity: capacity)
            return value
        }
    }

    public func remove(_ key: Key) {
        state.withLock { store in
            guard store.entries.removeValue(forKey: key) != nil else { return }
            store.order.removeAll { $0 == key }
        }
    }

    public func removeAll() {
        state.withLock { store in
            store.order.removeAll(keepingCapacity: true)
            store.entries.removeAll(keepingCapacity: true)
        }
    }

    public func remove(where predicate: (Key) -> Bool) {
        state.withLock { store in
            let dropped = store.order.filter(predicate)
            guard !dropped.isEmpty else { return }
            for key in dropped {
                store.entries.removeValue(forKey: key)
            }
            store.order.removeAll(where: predicate)
        }
    }
}
