@testable import Quantap
import XCTest

extension DSPQuantizerGoldenTests {
    func testRepeatSetDitherKeepsTheShaperAndAModeChangeRestartsIt() {
        let half = 64
        let frames = half * 2
        var tone = [Double](repeating: 0, count: frames)
        for i in 0..<half {
            tone[i] = sin(Double(i) * 0.37) * 0.02
        }
        for i in (half - 4)..<half {
            tone[i] = 1.5
        }
        for i in half..<frames {
            tone[i] = sin(Double(i) * 0.37) * 0.02
        }
        let shaped = DSPDither.hpTPDFShaped.cMode
        enum Between { case none, repeatSame, changeAndBack }
        func pack(seed: UInt32, _ between: Between) -> [UInt8] {
            let q = quantap_dsp_quantizer_create(seed)
            defer { quantap_dsp_quantizer_state_destroy(q) }
            quantap_dsp_quantizer_state_set_dither(q, shaped)
            var bytes = [UInt8](repeating: 0, count: frames * 6)
            func write(_ start: Int, _ count: Int) {
                tone.withUnsafeBufferPointer { src in
                    bytes.withUnsafeMutableBytes { dest in
                        var peakL: Float = 0
                        var peakR: Float = 0
                        let out = dest.baseAddress!.advanced(by: start * 6)
                            .assumingMemoryBound(to: UInt8.self)
                        quantap_dsp_quantizer_state_pack_stereo24(
                            q, src.baseAddress! + start, src.baseAddress! + start,
                            Int32(count), out, &peakL, &peakR
                        )
                    }
                }
            }
            write(0, half)
            switch between {
            case .none:
                break
            case .repeatSame:
                quantap_dsp_quantizer_state_set_dither(q, shaped)
            case .changeAndBack:
                quantap_dsp_quantizer_state_set_dither(q, DSPDither.truncate.cMode)
                quantap_dsp_quantizer_state_set_dither(q, shaped)
            }
            write(half, half)
            return bytes
        }
        // Per-sample reference; `restartAt` zeroes prevRand and the error
        // history (not the LCG) before that frame.
        func reference(seed: UInt32, restartAt: Int?) -> [UInt8] {
            var lcg = seed
            var prevL = 0.0, prevR = 0.0, histL = 0.0, histR = 0.0
            var codes: [Int32] = []
            codes.reserveCapacity(frames * 2)
            for i in 0..<frames {
                if i == restartAt {
                    prevL = 0; prevR = 0; histL = 0; histR = 0
                }
                let l = quantap_dsp_quantizer_quantize_sample(&lcg, &prevL, &histL, shaped, tone[i], 0)
                let r = quantap_dsp_quantizer_quantize_sample(&lcg, &prevR, &histR, shaped, tone[i], 0)
                codes.append(l)
                codes.append(r)
            }
            return TapProbeFixtures.storePacked(codes, bits: 24)
        }
        let firstRestarted = half * 6..<(half * 6 + 6)
        for seed: UInt32 in [DSPLive.quantizerSeed, 1, 99, 0xDEAD_BEEF, 0xFFFF_FFFF] {
            let once = pack(seed: seed, .none)
            XCTAssertEqual(once, reference(seed: seed, restartAt: nil), "baseline matches the reference, seed \(seed)")
            XCTAssertEqual(pack(seed: seed, .repeatSame), once, "setting the current mode keeps the shaper and the LCG, seed \(seed)")
            let restarted = pack(seed: seed, .changeAndBack)
            XCTAssertEqual(
                restarted,
                reference(seed: seed, restartAt: half),
                "a mode change zeroes the shaper state and keeps the LCG, seed \(seed)"
            )
            XCTAssertNotEqual(
                Array(restarted[firstRestarted]),
                Array(once[firstRestarted]),
                "a mode change restarts the shaper: first frame after it differs, seed \(seed)"
            )
        }
    }

    /// A NaN through `std::min` / `std::max` would come out as +full scale and pin the noise-shaper history.
    /// Non-finite is silence and the shaper recovers on the next block, in every dither mode.
    func testCppNonFiniteSamplesAreSilenceNotAClick() {
        let dirtyL: [Double] = [.nan, 0.5, .infinity, -.infinity]
        let dirtyR: [Double] = [0.25, .nan, 0, 0]
        let cleanL = dirtyL.map { $0.isFinite ? $0 : 0 }
        let cleanR = dirtyR.map { $0.isFinite ? $0 : 0 }
        for mode in DSPDither.allCases {
            let cpp = quantap_dsp_quantizer_create(DSPLive.quantizerSeed)
            defer { quantap_dsp_quantizer_state_destroy(cpp) }
            quantap_dsp_quantizer_state_set_dither(cpp, mode.cMode)
            let dirty = pack(into: cpp, wide: false, left: dirtyL, right: dirtyR)
            let clean = pack(mode: mode, wide: false, left: cleanL, right: cleanR)
            XCTAssertEqual(dirty.bytes, clean.bytes, "\(mode) non-finite matches silence substitution")
            XCTAssertEqual(dirty.bytes, bytes(vectorHex(Self.dirty24, mode: mode)), "\(mode)")
            XCTAssertEqual(dirty.peakL, 0.5, "\(mode)")
            XCTAssertEqual(dirty.peakR, 0.25, "\(mode)")

            // Sixty-four NaN frames then silence: the shaper history did not
            // latch, so silence packs as dither-only.
            let nan = [Double](repeating: .nan, count: 64)
            let zero = [Double](repeating: 0, count: 64)
            let washed = pack(into: cpp, wide: false, left: nan, right: nan)
            XCTAssertEqual(washed.peakL, 0)
            XCTAssertEqual(washed.peakR, 0)
            let tail = pack(into: cpp, wide: false, left: zero, right: zero)
            let near = (Int32(-2)...2).map { TapProbeFixtures.storePacked([$0], bits: 24) }
            for i in 0..<64 {
                let left = Self.channelBytes(tail.bytes, frame: i, channel: 0, bits: 24)
                let right = Self.channelBytes(tail.bytes, frame: i, channel: 1, bits: 24)
                XCTAssertTrue(near.contains(left), "\(mode) frame \(i) L")
                XCTAssertTrue(near.contains(right), "\(mode) frame \(i) R")
            }
        }
    }

    func vectorHex(_ table: [DSPDither: String], mode: DSPDither, file: StaticString = #filePath, line: UInt = #line) -> String {
        guard let hex = table[mode] else {
            XCTFail("missing vector \(mode)", file: file, line: line)
            return ""
        }
        return hex
    }

    func pack(
        mode: DSPDither,
        wide: Bool,
        left: [Double],
        right: [Double],
        seed: UInt32 = DSPLive.quantizerSeed
    ) -> (bytes: [UInt8], peakL: Float, peakR: Float) {
        let q = quantap_dsp_quantizer_create(seed)
        defer { quantap_dsp_quantizer_state_destroy(q) }
        quantap_dsp_quantizer_state_set_dither(q, mode.cMode)
        return pack(into: q, wide: wide, left: left, right: right)
    }

    func pack(
        into q: OpaquePointer,
        wide: Bool,
        left: [Double],
        right: [Double]
    ) -> (bytes: [UInt8], peakL: Float, peakR: Float) {
        precondition(left.count == right.count)
        let frames = left.count
        let stride = wide ? 8 : 6
        var bytes = [UInt8](repeating: 0, count: frames * stride)
        var peakL: Float = -1
        var peakR: Float = -1
        left.withUnsafeBufferPointer { lBuf in
            right.withUnsafeBufferPointer { rBuf in
                bytes.withUnsafeMutableBytes { dest in
                    let out = dest.bindMemory(to: UInt8.self).baseAddress!
                    if wide {
                        quantap_dsp_quantizer_state_pack_stereo32(q, lBuf.baseAddress!, rBuf.baseAddress!, Int32(frames), out, &peakL, &peakR)
                    } else {
                        quantap_dsp_quantizer_state_pack_stereo24(q, lBuf.baseAddress!, rBuf.baseAddress!, Int32(frames), out, &peakL, &peakR)
                    }
                }
            }
        }
        return (bytes, peakL, peakR)
    }

    func bytes(_ hex: String, file: StaticString = #file, line: UInt = #line) -> [UInt8] {
        precondition(hex.count.isMultiple(of: 2), "odd hex", file: file, line: line)
        var out: [UInt8] = []
        out.reserveCapacity(hex.count / 2)
        var index = hex.startIndex
        while index < hex.endIndex {
            let next = hex.index(index, offsetBy: 2)
            guard let byte = UInt8(hex[index..<next], radix: 16) else {
                preconditionFailure("bad hex", file: file, line: line)
            }
            out.append(byte)
            index = next
        }
        return out
    }

    static func channelBytes(_ bytes: [UInt8], frame: Int, channel: Int, bits: Int) -> [UInt8] {
        let bpp = bits >= 32 ? 4 : 3
        let start = (frame * 2 + channel) * bpp
        return Array(bytes[start..<(start + bpp)])
    }

    func assertStored(
        _ bytes: [UInt8],
        frame: Int,
        channel: Int,
        code: Int32,
        bits: Int,
        _ message: String,
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        XCTAssertEqual(
            Self.channelBytes(bytes, frame: frame, channel: channel, bits: bits),
            TapProbeFixtures.storePacked([code], bits: bits),
            message,
            file: file,
            line: line
        )
    }

    /// Same seed and mode as `pack`. The packer stores these codes.
    func quantizedCodes(
        mode: DSPDither,
        wide: Bool,
        left: [Double],
        right: [Double],
        seed: UInt32 = DSPLive.quantizerSeed
    ) -> [Int32] {
        precondition(left.count == right.count)
        var lcg = seed
        var prevL = 0.0
        var prevR = 0.0
        var histL = 0.0
        var histR = 0.0
        let bits32: Int32 = wide ? 1 : 0
        var codes: [Int32] = []
        codes.reserveCapacity(left.count * 2)
        for i in left.indices {
            codes.append(quantap_dsp_quantizer_quantize_sample(&lcg, &prevL, &histL, mode.cMode, left[i], bits32))
            codes.append(quantap_dsp_quantizer_quantize_sample(&lcg, &prevR, &histR, mode.cMode, right[i], bits32))
        }
        return codes
    }
}
