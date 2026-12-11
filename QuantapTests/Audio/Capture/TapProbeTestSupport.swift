@testable import Quantap
import Testing

/// Shared TAP fixtures for analyzer tests. Math goldens stay in
/// `AudioFormatAnalyzerGoldenTests`; LSB/vector contracts in
/// `AudioFormatAnalyzerLSBTests`.
enum TapProbeFixtures {
    static func floatFromI24(_ i24: Int32) -> Float {
        Float(Double(i24) / Double(AudioFormatAnalyzer.scale24))
    }

    static func floatFromI16(_ i16: Int16) -> Float {
        floatFromI24(Int32(i16) << 8)
    }

    static func probe(
        _ buffer: [Float],
        analyzer: AudioFormatAnalyzer? = nil,
        stride: Int = 1,
        isFloatTap: Bool = true
    ) -> TapGridProbe {
        let host = analyzer ?? AudioFormatAnalyzer(maxSamples: max(buffer.count, 64))
        return buffer.withUnsafeBufferPointer { ptr in
            host.probe(buffer: ptr.baseAddress!, stride: stride, count: ptr.count, isFloatTap: isFloatTap)
        }
    }

    /// Live pack convert. Dest is contiguous. Empty input does not call C.
    static func liveConvertInt16(
        _ samples: [Float],
        offset: Int = 0,
        stride: Int = 1,
        count: Int? = nil
    ) -> [Int16] {
        let n = count ?? samples.count
        guard n > 0, stride > 0, offset >= 0, samples.count >= offset + (n - 1) * stride + 1 else { return [] }
        var scratch = [Float](repeating: 0, count: n)
        var dest = [Int16](repeating: 0, count: n)
        samples.withUnsafeBufferPointer { src in
            scratch.withUnsafeMutableBufferPointer { s in
                dest.withUnsafeMutableBufferPointer { d in
                    quantap_tap_convert_int16(src.baseAddress! + offset, Int32(stride), Int32(n), s.baseAddress, d.baseAddress)
                }
            }
        }
        return dest
    }

    /// Live pack convert. Dest is contiguous. Empty input does not call C.
    static func liveConvertInt24(
        _ samples: [Float],
        offset: Int = 0,
        stride: Int = 1,
        count: Int? = nil
    ) -> [Int32] {
        let n = count ?? samples.count
        guard n > 0, stride > 0, offset >= 0, samples.count >= offset + (n - 1) * stride + 1 else { return [] }
        var scratch = [Float](repeating: 0, count: n)
        var dest = [Int32](repeating: 0, count: n)
        samples.withUnsafeBufferPointer { src in
            scratch.withUnsafeMutableBufferPointer { s in
                dest.withUnsafeMutableBufferPointer { d in
                    quantap_tap_convert_int24(src.baseAddress! + offset, Int32(stride), Int32(n), s.baseAddress, d.baseAddress)
                }
            }
        }
        return dest
    }

    /// One `quantap_synthetic_store_packed` per code. 16, 24, or 32.
    static func storePacked(_ codes: [Int32], bits: Int) -> [UInt8] {
        let bpp = bits <= 16 ? 2 : (bits >= 32 ? 4 : 3)
        guard !codes.isEmpty else { return [] }
        var out = [UInt8](repeating: 0, count: codes.count * bpp)
        out.withUnsafeMutableBufferPointer { buf in
            guard let base = buf.baseAddress else { return }
            for (i, code) in codes.enumerated() {
                quantap_synthetic_store_packed(code, Int32(bits), base + i * bpp)
            }
        }
        return out
    }

    static func storePacked16(_ codes: [Int16]) -> [UInt8] {
        storePacked(codes.map { Int32($0) }, bits: 16)
    }

    /// Live `quantap_tap_pack_int32_shift`. Stereo planes, `<< 8`, interleaved L|R.
    static func packInt32Shift(left: [Int32], right: [Int32]) -> [UInt8] {
        precondition(left.count == right.count)
        let frames = left.count
        guard frames > 0 else { return [] }
        var out = [UInt8](repeating: 0, count: frames * 8)
        left.withUnsafeBufferPointer { l in
            right.withUnsafeBufferPointer { r in
                out.withUnsafeMutableBufferPointer { o in
                    quantap_tap_pack_int32_shift(l.baseAddress, r.baseAddress, Int32(frames), 0, o.baseAddress)
                }
            }
        }
        return out
    }

    /// One mono frame per left code. Right copies left.
    static func packInt32ShiftMono(_ left: [Int32]) -> [UInt8] {
        let frames = left.count
        guard frames > 0 else { return [] }
        var out = [UInt8](repeating: 0, count: frames * 8)
        left.withUnsafeBufferPointer { l in
            out.withUnsafeMutableBufferPointer { o in
                quantap_tap_pack_int32_shift(l.baseAddress, nil, Int32(frames), 1, o.baseAddress)
            }
        }
        return out
    }

    /// Interleaved L,R codes through `quantap_tap_pack_int32_shift`.
    static func packInt32ShiftInterleaved(_ codes: [Int32]) -> [UInt8] {
        let frames = codes.count / 2
        var left = [Int32]()
        var right = [Int32]()
        left.reserveCapacity(frames)
        right.reserveCapacity(frames)
        for i in 0..<frames {
            left.append(codes[i * 2])
            right.append(codes[i * 2 + 1])
        }
        return packInt32Shift(left: left, right: right)
    }

    /// One grid word through the live integer feed and `quantap_tap_lsb_zero_stats`.
    /// `material` and `zeros` are that word's counts. `considered` defaults to 1.
    static func assertFeedAndVoteGridLSB(
        word: Int32,
        material: Int,
        zeros: Int,
        considered: Int = 1,
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        let lsb = Int(word & 0xFF)
        guard let grid = quantap_sliding_grid_create() else {
            Issue.record("sliding grid create", sourceLocation: sourceLocation)
            return
        }
        defer { quantap_sliding_grid_destroy(grid) }
        var sample = floatFromI24(word)
        withUnsafePointer(to: &sample) { ptr in
            quantap_sliding_grid_feed_integer(grid, ptr, 1, nil, 1, 1, 1)
        }
        #expect(Int(quantap_sliding_grid_depth_material_strays(grid)) == material, "feed LSB \(lsb)", sourceLocation: sourceLocation)
        #expect(Int(quantap_sliding_grid_depth_pad_zeros(grid)) == zeros, "feed LSB \(lsb)", sourceLocation: sourceLocation)
        #expect(Int(quantap_sliding_grid_depth_pad_considered(grid)) == considered, "feed LSB \(lsb)", sourceLocation: sourceLocation)

        var bins = [Int](repeating: 0, count: 256)
        var voteZeros = Int32(0)
        var voteMaterial = Int32(0)
        var voteConsidered = Int32(0)
        let fixed = [word]
        let residual = [Float(0)]
        bins.withUnsafeMutableBufferPointer { binPtr in
            fixed.withUnsafeBufferPointer { fixedPtr in
                residual.withUnsafeBufferPointer { residualPtr in
                    quantap_tap_lsb_zero_stats(
                        fixedPtr.baseAddress!,
                        residualPtr.baseAddress!,
                        1,
                        AudioFormatAnalyzer.maxMeanResidual,
                        binPtr.baseAddress!,
                        &voteZeros,
                        &voteMaterial,
                        &voteConsidered
                    )
                }
            }
        }
        #expect(Int(voteMaterial) == material, "vote LSB \(lsb)", sourceLocation: sourceLocation)
        #expect(Int(voteZeros) == zeros, "vote LSB \(lsb)", sourceLocation: sourceLocation)
        #expect(Int(voteConsidered) == considered, "vote LSB \(lsb)", sourceLocation: sourceLocation)
        #expect(bins[lsb] == material, "vote bin LSB \(lsb)", sourceLocation: sourceLocation)
        #expect(bins.reduce(0, +) == material, "vote hist LSB \(lsb)", sourceLocation: sourceLocation)
    }

    static func zipChannels<T>(_ left: [T], _ right: [T]) -> [T] {
        precondition(left.count == right.count)
        var out: [T] = []
        out.reserveCapacity(left.count * 2)
        for i in left.indices {
            out.append(left[i])
            out.append(right[i])
        }
        return out
    }
}
