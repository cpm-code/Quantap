nonisolated struct SendableOpaquePointer: Sendable, Hashable {
    private let rawBits: UInt

    init(_ pointer: OpaquePointer) {
        rawBits = UInt(bitPattern: pointer)
    }

    var pointer: OpaquePointer {
        OpaquePointer(bitPattern: rawBits)!
    }
}
