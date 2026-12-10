@testable import Quantap
import XCTest

final class DSPQuantizerGoldenTests: XCTestCase {
    static let scale24 = 8_388_608.0
    static let scale32 = 2_147_483_648.0

    static let silence24: [DSPDither: String] = [
        .hpTPDFShaped: "000000010000000000feffff000000020000000000ffffff000000000000ffffff000000010000000000000000000000",
        .hpTPDF: "000000010000000000ffffff000000010000000000000000000000000000ffffff000000000000000000000000000000",
        .tpdf: "000000000000000000000000000000000000000000000000ffffff000000000000000000000000000000ffffff000000",
        .rpdf: "000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
        .truncate: "000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
    ]
    static let silence32: [DSPDither: String] = [
        .hpTPDFShaped: "000000000100000000000000feffffff000000000200000000000000ffffffff0000000000000000ffffffff0000000001000000000000000000000000000000",
        .hpTPDF: "000000000100000000000000ffffffff000000000100000000000000000000000000000000000000ffffffff0000000000000000000000000000000000000000",
        .tpdf: "0000000000000000000000000000000000000000000000000000000000000000ffffffff0000000000000000000000000000000000000000ffffffff00000000",
        .rpdf: "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
        .truncate: "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
    ]

    static let signal24: [DSPDither: String] = [
        .hpTPDFShaped: "000000010000000020feff1f0000e00200e0000060ffff5f",
        .hpTPDF: "000000010000000020ffff1f0000e00100e0000060000060",
        .tpdf: "0000000000000000200000200000e00000e0000060000060",
        .rpdf: "0000000000000000200000200000e00000e0000060000060",
        .truncate: "0000000000000000200000200000e00000e0000060000060",
    ]
    static let signal32: [DSPDither: String] = [
        .hpTPDFShaped: "000000000100000000000020feffff1f000000e0020000e000000060ffffff5f",
        .hpTPDF: "000000000100000000000020ffffff1f000000e0010000e00000006000000060",
        .tpdf: "00000000000000000000002000000020000000e0000000e00000006000000060",
        .rpdf: "00000000000000000000002000000020000000e0000000e00000006000000060",
        .truncate: "00000000000000000000002000000020000000e0000000e00000006000000060",
    ]

    static let dirty24: [DSPDither: String] = [
        .hpTPDFShaped: "000000010020000040feffff000000020000000000ffffff",
        .hpTPDF: "000000010020000040ffffff000000010000000000000000",
        .tpdf: "000000000020000040000000000000000000000000000000",
        .rpdf: "000000000020000040000000000000000000000000000000",
        .truncate: "000000000020000040000000000000000000000000000000",
    ]

    func testConstantsMatchPipeline() {
        XCTAssertEqual(Self.scale24, Double(AudioFormatAnalyzer.scale24), "same grid as TAP recover")
        for table in [Self.silence24, Self.silence32, Self.signal24, Self.signal32, Self.dirty24] {
            XCTAssertEqual(Set(table.keys), Set(DSPDither.allCases))
        }
    }

    func testDitheredModesAreUnbiasedOnAGridWord() {
        let n: Int32 = 6_291_456
        let x = Double(n) / Self.scale24
        let frames = 8_192
        let signal = [Double](repeating: x, count: frames)
        for mode in DSPDither.allCases {
            let packed = pack(mode: mode, wide: false, left: signal, right: signal)
            let codes = quantizedCodes(mode: mode, wide: false, left: signal, right: signal)
            XCTAssertEqual(packed.bytes, TapProbeFixtures.storePacked(codes, bits: 24), "\(mode) bytes are the quantizer codes")
            var sum = 0.0
            var maxAbs = 0
            for i in 0..<frames {
                let l = codes[i * 2]
                let r = codes[i * 2 + 1]
                sum += Double(l - n) + Double(r - n)
                maxAbs = max(maxAbs, abs(Int(l - n)), abs(Int(r - n)))
            }
            let mean = sum / Double(frames * 2)
            XCTAssertEqual(mean, 0, accuracy: 0.03, "\(mode) mean error in LSB")
            switch mode {
            case .truncate:
                XCTAssertEqual(maxAbs, 0, "no dither: exact")
            case .rpdf:
                XCTAssertLessThanOrEqual(maxAbs, 1)
            case .tpdf, .hpTPDF:
                XCTAssertLessThanOrEqual(maxAbs, 1)
            case .hpTPDFShaped:
                XCTAssertLessThanOrEqual(maxAbs, 3, "error feedback adds at most the clamp")
            @unknown default:
                XCTFail("dither \(mode)")
            }
        }
    }

    func testPackInt24LittleEndianKnownVectors() {
        let vectors: [(Int32, UInt8, UInt8, UInt8)] = [
            (0, 0x00, 0x00, 0x00),
            (1, 0x01, 0x00, 0x00),
            (-1, 0xFF, 0xFF, 0xFF),
            (-2, 0xFE, 0xFF, 0xFF),
            (0x12_3456, 0x56, 0x34, 0x12),
            (8_388_607, 0xFF, 0xFF, 0x7F),
            (-8_388_608, 0x00, 0x00, 0x80),
        ]
        let left = vectors.map { Double($0.0) / Self.scale24 }
        let right = [Double](repeating: 0, count: vectors.count)
        let packed = pack(mode: .truncate, wide: false, left: left, right: right)
        XCTAssertEqual(packed.bytes, bytes("000000000000010000000000ffffff000000feffff000000563412000000ffff7f000000000080000000"))
        for (i, v) in vectors.enumerated() {
            XCTAssertEqual(packed.bytes[i * 6], v.1, "lo \(v.0)")
            XCTAssertEqual(packed.bytes[i * 6 + 1], v.2, "mid \(v.0)")
            XCTAssertEqual(packed.bytes[i * 6 + 2], v.3, "hi \(v.0)")
            XCTAssertEqual(TapProbeFixtures.storePacked([v.0], bits: 24), [v.1, v.2, v.3], "store \(v.0)")
            assertStored(packed.bytes, frame: i, channel: 0, code: v.0, bits: 24, "word \(v.0)")
            assertStored(packed.bytes, frame: i, channel: 1, code: 0, bits: 24, "right \(v.0)")
        }
        XCTAssertEqual(packed.peakL, 1)
        XCTAssertEqual(packed.peakR, 0)
    }

    func testClipErrorHistoryIsClamped() {
        let hotL = [2.0, 0.0]
        let hotR = [-2.0, 0.0]
        let quiet = [0.0, 0.0]
        let shaped = pack(mode: .hpTPDFShaped, wide: false, left: hotL, right: hotR)
        let shapedWide = pack(mode: .hpTPDFShaped, wide: true, left: hotL, right: hotR)
        let quietShaped = pack(mode: .hpTPDFShaped, wide: false, left: quiet, right: quiet)
        XCTAssertEqual(shaped.bytes, bytes("ffff7f000080020000fdffff"))
        XCTAssertEqual(shapedWide.bytes, bytes("ffffff7f0000008002000000fdffffff"))
        XCTAssertEqual(shaped.peakL, 2)
        XCTAssertEqual(shaped.peakR, 2)
        assertStored(shaped.bytes, frame: 0, channel: 0, code: 8_388_607, bits: 24, "clip L")
        assertStored(shaped.bytes, frame: 0, channel: 1, code: -8_388_608, bits: 24, "clip R")
        assertStored(shaped.bytes, frame: 1, channel: 0, code: 2, bits: 24, "clamped −2 LSB feeds the next sample")
        assertStored(shaped.bytes, frame: 1, channel: 1, code: -3, bits: 24, "clip history R")
        XCTAssertNotEqual(Array(shaped.bytes[6..<12]), Array(quietShaped.bytes[6..<12]))

        let hp = pack(mode: .hpTPDF, wide: false, left: hotL, right: hotR)
        let quietHP = pack(mode: .hpTPDF, wide: false, left: quiet, right: quiet)
        XCTAssertEqual(hp.bytes, bytes("ffff7f000080000000ffffff"))
        XCTAssertEqual(Array(hp.bytes[6..<12]), Array(quietHP.bytes[6..<12]), "HP-TPDF does not feed error history")
    }

    func testHighPassDitherNegativelyCorrelatesAdjacentSamples() {
        let frames = 4_096
        let zeros = [Double](repeating: 0, count: frames)
        let packed = pack(mode: .hpTPDF, wide: false, left: zeros, right: zeros)
        let codes = quantizedCodes(mode: .hpTPDF, wide: false, left: zeros, right: zeros)
        XCTAssertEqual(packed.bytes, TapProbeFixtures.storePacked(codes, bits: 24))
        var series = [Double]()
        series.reserveCapacity(frames)
        for i in 0..<frames {
            series.append(Double(codes[i * 2]))
        }
        var acc = 0.0
        for i in 1..<series.count {
            acc += series[i] * series[i - 1]
        }
        let corr = acc / Double(series.count - 1)
        XCTAssertEqual(corr, -1.0 / 12.0, accuracy: 0.03)
        XCTAssertLessThan(corr, 0, "HP-TPDF lag-1 correlation should be negative")
    }
}
