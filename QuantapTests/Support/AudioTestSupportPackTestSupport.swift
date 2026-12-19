import AVFoundation
import Foundation
import Testing

extension AudioTestHelpers {
    static func packI16(_ samples: [Int16]) -> [UInt8] {
        var out = [UInt8]()
        out.reserveCapacity(samples.count * 2)
        for s in samples {
            let u = UInt16(bitPattern: s)
            out.append(UInt8(truncatingIfNeeded: u))
            out.append(UInt8(truncatingIfNeeded: u >> 8))
        }
        return out
    }

    static func packI24(_ samples: [Int32]) -> [UInt8] {
        var out = [UInt8]()
        out.reserveCapacity(samples.count * 3)
        for s in samples {
            let v = UInt32(bitPattern: s) & 0x00FF_FFFF
            out.append(UInt8(truncatingIfNeeded: v))
            out.append(UInt8(truncatingIfNeeded: v >> 8))
            out.append(UInt8(truncatingIfNeeded: v >> 16))
        }
        return out
    }

    static func packI32(_ samples: [Int32]) -> [UInt8] {
        var out = [UInt8]()
        out.reserveCapacity(samples.count * 4)
        for s in samples {
            let u = UInt32(bitPattern: s)
            out.append(UInt8(truncatingIfNeeded: u))
            out.append(UInt8(truncatingIfNeeded: u >> 8))
            out.append(UInt8(truncatingIfNeeded: u >> 16))
            out.append(UInt8(truncatingIfNeeded: u >> 24))
        }
        return out
    }

    static func readI32LE(_ p: UnsafePointer<UInt8>) -> Int32 {
        let u = UInt32(p[0]) | UInt32(p[1]) << 8 | UInt32(p[2]) << 16 | UInt32(p[3]) << 24
        return Int32(bitPattern: u)
    }

    static func withPlanarABL(
        frames: Int,
        containerBytes: Int,
        body: (UnsafeMutableAudioBufferListPointer, UnsafeMutablePointer<UInt8>, UnsafeMutablePointer<UInt8>) -> Void
    ) {
        let bytes = frames * containerBytes
        let left = UnsafeMutablePointer<UInt8>.allocate(capacity: bytes)
        let right = UnsafeMutablePointer<UInt8>.allocate(capacity: bytes)
        left.initialize(repeating: 0xFF, count: bytes)
        right.initialize(repeating: 0xFF, count: bytes)
        defer {
            left.deallocate()
            right.deallocate()
        }
        let storage = AudioBufferList.allocate(maximumBuffers: 2)
        defer { storage.unsafeMutablePointer.deallocate() }
        storage[0] = AudioBuffer(mNumberChannels: 1, mDataByteSize: UInt32(bytes), mData: left)
        storage[1] = AudioBuffer(mNumberChannels: 1, mDataByteSize: UInt32(bytes), mData: right)
        body(storage, left, right)
    }

    static func withEphemeralDefaults(_ body: (UserDefaults) throws -> Void) throws {
        let suiteName = "com.quantap.tests.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suiteName))
        defer { defaults.removePersistentDomain(forName: suiteName) }
        try body(defaults)
    }

    static func rmsDiff(_ a: [Double], _ b: [Double], _ range: Range<Int>) -> Double {
        var acc = 0.0
        var n = 0
        for i in range {
            let d = a[i] - b[i]
            acc += d * d
            n += 1
        }
        return n == 0 ? 0 : sqrt(acc / Double(n))
    }
}
