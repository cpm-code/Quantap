import Dispatch
import Foundation
import Synchronization

/// Lock-guarded registry mapping compact integer tokens (`1...0x0FFF_FFFF`) to Swift objects so raw pointers never cross into C.
nonisolated enum CBridgeTokenRegistry {
    private struct WeakSlot {
        weak var object: AnyObject?
    }

    private enum Entry {
        case weak(WeakSlot)
        case retained(AnyObject)

        var object: AnyObject? {
            switch self {
            case .weak(let slot):
                slot.object
            case .retained(let strong):
                strong
            }
        }
    }

    private struct State: @unchecked Sendable {
        var nextID: UInt = 1
        var entries: [UInt: Entry] = [:]
    }

    private struct LookupBox: @unchecked Sendable { let object: AnyObject? }

    private static let state = Mutex(State())

    /// Sequential registry tokens stay well below heap / stack pointer ranges on 64-bit macOS.
    static let maxValidTokenID: UInt = 0x0FFF_FFFF

    static func looksLikeRawPointer(_ id: UInt) -> Bool {
        id > maxValidTokenID
    }

    private static func nextIDLocked(_ reg: inout State) -> UInt {
        var id = reg.nextID
        while id == 0 || id > maxValidTokenID || reg.entries[id] != nil {
            id &+= 1
            if id == 0 || id > maxValidTokenID {
                id = 1
            }
        }
        reg.nextID = id &+ 1
        if reg.nextID == 0 || reg.nextID > maxValidTokenID {
            reg.nextID = 1
        }
        return id
    }

    static func allocate() -> UInt {
        state.withLock { nextIDLocked(&$0) }
    }

    static func bind(_ id: UInt, to object: AnyObject) {
        guard id != 0 else { return }
        #if DEBUG
        assert(!looksLikeRawPointer(id), "CBridgeTokenRegistry.bind received pointer-like token 0x\(String(id, radix: 16))")
        #endif
        state.withLock { $0.entries[id] = .weak(WeakSlot(object: object)) }
    }

    static func register(_ object: AnyObject) -> UInt {
        let id = allocate()
        bind(id, to: object)
        return id
    }

    /// Registers `object` strongly until `takeRetained` or `releaseRetained` is called.
    static func retainRegister(_ object: AnyObject) -> UInt {
        state.withLock { reg in
            let id = nextIDLocked(&reg)
            reg.entries[id] = .retained(object)
            return id
        }
    }

    static func unregister(_ id: UInt) {
        guard id != 0 else { return }
        let removed = state.withLock { LookupBox(object: $0.entries.removeValue(forKey: id)?.object) }
        _ = removed
    }

    static func releaseRetained(_ ctx: UnsafeMutableRawPointer?) {
        guard let ctx else { return }
        let id = UInt(bitPattern: ctx)
        guard id != 0, !looksLikeRawPointer(id) else { return }
        let removed = state.withLock { LookupBox(object: $0.entries.removeValue(forKey: id)?.object) }
        _ = removed
    }

    static func takeRetained<T: AnyObject>(_ ctx: UnsafeMutableRawPointer?, as _: T.Type = T.self) -> T? {
        guard let ctx else { return nil }
        let id = UInt(bitPattern: ctx)
        guard id != 0, !looksLikeRawPointer(id) else { return nil }
        let removed = state.withLock { LookupBox(object: $0.entries.removeValue(forKey: id)?.object) }
        return removed.object as? T
    }

    static let releaseCallback: @convention(c) (UnsafeMutableRawPointer?) -> Void = { ctx in
        releaseRetained(ctx)
    }

    static func rawContext(_ id: UInt) -> UnsafeMutableRawPointer {
        precondition(id != 0 && !looksLikeRawPointer(id), "Invalid CBridgeTokenRegistry token \(id)")
        return UnsafeMutableRawPointer(bitPattern: id)!
    }

    static func lookup<T: AnyObject>(_ id: UInt, as _: T.Type = T.self) -> T? {
        guard id != 0 else { return nil }
        #if DEBUG
        assert(
            !looksLikeRawPointer(id),
            "CBridgeTokenRegistry received pointer-like ctx 0x\(String(id, radix: 16)); pass CBridgeTokenRegistry.rawContext(token), never Unmanaged.passUnretained"
        )
        #endif
        if looksLikeRawPointer(id) {
            return nil
        }
        return state.withLock { LookupBox(object: $0.entries[id]?.object) }.object as? T
    }

    static func lookup<T: AnyObject>(_ ctx: UnsafeMutableRawPointer?, as type: T.Type = T.self) -> T? {
        guard let ctx else { return nil }
        return lookup(UInt(bitPattern: ctx), as: type)
    }
}

final nonisolated class CBridgeValueBox<Value: Sendable>: Sendable {
    let value: Value

    init(_ value: Value) {
        self.value = value
    }
}

nonisolated struct UncheckedSendableBox<Value>: @unchecked Sendable {
    let value: Value

    init(wrapping value: Value) {
        self.value = value
    }

    init(_ value: Value) {
        self.value = value
    }
}

private let quantapSerialQueueSpecificKey = DispatchSpecificKey<ObjectIdentifier>()

extension DispatchQueue {
    /// Tags the serial queue with its `ObjectIdentifier` so reentrancy checks never alias across instances.
    nonisolated static func quantapSerial(
        label: String,
        qos: DispatchQoS = .unspecified
    ) -> DispatchQueue {
        let queue = DispatchQueue(label: label, qos: qos)
        queue.setSpecific(key: quantapSerialQueueSpecificKey, value: ObjectIdentifier(queue))
        return queue
    }

    nonisolated var isCurrentQuantapSerial: Bool {
        DispatchQueue.getSpecific(key: quantapSerialQueueSpecificKey) == ObjectIdentifier(self)
    }

    nonisolated func syncReentrant<T>(_ body: () throws -> T) rethrows -> T {
        isCurrentQuantapSerial ? try body() : try sync(execute: body)
    }

    nonisolated func drainReentrant() {
        if !isCurrentQuantapSerial {
            sync {}
        }
    }
}
