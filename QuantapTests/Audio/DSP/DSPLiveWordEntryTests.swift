@testable import Quantap
import XCTest

/// Float fixture → TAP grid words (left-justified int32) for live
/// `processWords`. Default place is int24 (`quantap_tap_pack_int32_shift`),
/// matching production dspIngress packing of float TAP.
enum DSPLiveWordFixtures {
    enum Place: Int, CaseIterable {
        case int16
        case int24
    }

    /// Interleaved float stereo → left-justified int32 words (`frames * 2`).
    static func words(
        fromFloat src: [Float],
        frames: Int,
        place: Place = .int24
    ) -> [Int32] {
        let n = max(frames, 0)
        precondition(src.count >= n * 2)
        var out = [Int32](repeating: 0, count: n * 2)
        switch place {
        case .int16:
            for ch in 0..<2 {
                let i16 = TapProbeFixtures.liveConvertInt16(src, offset: ch, stride: 2, count: n)
                for i in 0..<n {
                    out[i * 2 + ch] = Int32(bitPattern: UInt32(UInt16(bitPattern: i16[i])) << 16)
                }
            }
        case .int24:
            let left = TapProbeFixtures.liveConvertInt24(src, offset: 0, stride: 2, count: n)
            let right = TapProbeFixtures.liveConvertInt24(src, offset: 1, stride: 2, count: n)
            let packed = TapProbeFixtures.packInt32Shift(left: left, right: right)
            packed.withUnsafeBytes { raw in
                let words = raw.bindMemory(to: Int32.self)
                for i in 0..<(n * 2) {
                    out[i] = words[i]
                }
            }
        }
        return out
    }

    /// Canonical float that lifts to the same planar as `words` (for asserts
    /// that compare toneTap back to the fixture).
    static func snappedFloat(fromWords words: [Int32], frames: Int) -> [Float] {
        let n = max(frames, 0)
        precondition(words.count >= n * 2)
        var out = [Float](repeating: 0, count: n * 2)
        for i in 0..<(n * 2) {
            out[i] = Float(Double(words[i]) / 2_147_483_648.0)
        }
        return out
    }
}

final class DSPLiveWordEntryTests: XCTestCase {
    func testWordFixturePlaceIsCaseIterable() {
        XCTAssertEqual(DSPLiveWordFixtures.Place.allCases.count, 2)
        XCTAssertEqual(Set(DSPLiveWordFixtures.Place.allCases), [.int16, .int24])
    }

    func testWordsLeftJustifyInt16AndInt24() {
        let src: [Float] = [
            Float(12_345) / 32_768,
            Float(-2) / 32_768,
            Float(3) / 8_388_608,
            Float(-4) / 8_388_608,
        ]
        let w16 = DSPLiveWordFixtures.words(fromFloat: src, frames: 2, place: .int16)
        XCTAssertEqual(w16[0], 12_345 << 16)
        XCTAssertEqual(w16[1], Int32(bitPattern: UInt32(UInt16(bitPattern: Int16(-2))) << 16))

        let w24 = DSPLiveWordFixtures.words(fromFloat: Array(src[2...]), frames: 1, place: .int24)
        XCTAssertEqual(w24[0], 3 << 8)
        XCTAssertEqual(w24[1], Int32(bitPattern: UInt32(bitPattern: Int32(-4)) << 8))
    }

    // processWords lift / int24 widen parity: native-cpp-tests (DSPLiftProcessWordsPolicyTests).
}

extension DSPKernelGoldenTests {
    func testDSPUserConfigRoundTripAndMatching() {
        let config = DSPUserConfig.make()
        XCTAssertTrue(
            config.matches(
                isUpsamplingEnabled: true,
                upsampleMultiplierMode: 4,
                taps: 16_384,
                phase: .minimum,
                passband: .sox,
                allowImaging: false
            )
        )
        XCTAssertFalse(
            config.matches(
                isUpsamplingEnabled: false,
                upsampleMultiplierMode: 4,
                taps: 16_384,
                phase: .minimum,
                passband: .sox,
                allowImaging: false
            )
        )
        XCTAssertFalse(
            config.matches(
                isUpsamplingEnabled: true,
                upsampleMultiplierMode: 0,
                taps: 16_384,
                phase: .minimum,
                passband: .sox,
                allowImaging: false
            )
        )
        let data = DSPUserConfig.encodeList([config])
        XCTAssertNotNil(data)
        let decoded = DSPUserConfig.decodeList(from: data)
        XCTAssertEqual(decoded, [config])
        XCTAssertEqual(DSPUserConfig.decodeList(from: nil), [])
        XCTAssertEqual(DSPUserConfig.decodeList(from: Data("not-json".utf8)), [])
    }
}

extension DSPKernelGoldenTests {
    func dftMag(_ x: [Double], k: Int, fftN: Int) -> Double {
        var re = 0.0
        var im = 0.0
        for i in x.indices {
            let a = -2.0 * Double.pi * Double(k) * Double(i) / Double(fftN)
            re += x[i] * cos(a)
            im += x[i] * sin(a)
        }
        return hypot(re, im)
    }

    func signChanges(_ h: [Double], floor: Double = 1e-12) -> Int {
        let tagged = h.map { abs($0) < floor ? 0.0 : $0.sign == .minus ? -1.0 : 1.0 }
        var changes = 0
        var last = 0.0
        for s in tagged where s != 0 {
            if last != 0, s != last {
                changes += 1
            }
            last = s
        }
        return changes
    }
}
