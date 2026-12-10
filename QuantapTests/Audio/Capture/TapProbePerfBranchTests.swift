import Accelerate
@testable import Quantap
import simd
import XCTest

extension TapProbePerfTests {
    func testSlidingGridClassifySIMDMatchesScalarThenFaster() {
        let n = frames * 2
        let block = (0..<n).map { i in
            Float(Int32(i % 200) * 0x10001 + 1) / 8_388_608
        }
        block.withUnsafeBufferPointer { buf in
            guard let p = buf.baseAddress else { return }
            var simdKinds = [Int32](repeating: 0, count: n)
            var scalarKinds = [Int32](repeating: 0, count: n)
            for i in 0..<n {
                scalarKinds[i] = quantap_grid_sample_rate_kind_float(p[i])
            }
            simdKinds.withUnsafeMutableBufferPointer { kinds in
                guard let out = kinds.baseAddress else { return XCTFail("kinds") }
                quantap_grid_sample_rate_kinds_float(p, Int32(n), out)
            }
            XCTAssertEqual(simdKinds, scalarKinds)

            var scalarSink = 0
            var simdSink = 0
            let scalarNs = time(repeat: callbacks) {
                for i in 0..<n {
                    scalarSink &+= Int(
                        quantap_grid_sample_rate_kind_float(p[i])
                    )
                }
            }
            let simdNs = time(repeat: callbacks) {
                simdKinds.withUnsafeMutableBufferPointer { kinds in
                    guard let out = kinds.baseAddress else { return }
                    quantap_grid_sample_rate_kinds_float(p, Int32(n), out)
                    simdSink &+= kinds.reduce(0) { $0 + Int($1) }
                }
            }
            XCTAssertEqual(scalarSink, simdSink)
            #if DEBUG
            let opt = "Debug -Onone Swift / -O3 C"
            #else
            let opt = "Release -O"
            #endif
            report(
                "sliding-grid classify 1024-sample (\(opt))",
                names: ["scalar per-sample", "SIMD8 batch"],
                nanos: [scalarNs, simdNs]
            )
            #if !DEBUG
            XCTAssertLessThan(simdNs, scalarNs)
            #endif
        }
    }

    /// `TapBlockGrid.classify` tests 2¹⁵ first and skips 2²³ while the
    /// chunk is still 16-bit exact. A float that misses 2²³ is modified, not
    /// int32. Verdict must match that rule on 16 / 24 / below-24 / off material.
    func testClassifyFinestFirstMatchesAllThreeThenFaster() {
        let n = frames * 2
        let block16 = (0..<n).map { Float(Int16(truncatingIfNeeded: $0 * 37 - 9_000)) / 32_768 }
        let block24 = (0..<n).map { Float(Int32($0 % 100) * 0x10001 + 1) / 8_388_608 }
        let block32 = (0..<n).map { Float(Int32($0) * 0x201 + 1) / 2_147_483_648 }
        var blockOff = block16
        blockOff[n - 1] = Float(sign: .plus, exponent: -20, significand: 1)
            + Float(sign: .plus, exponent: -43, significand: 1)
        var mixed = block16
        mixed[n / 2] = block24[3]
        mixed[n - 5] = block32[5]
        for (name, block) in [("16", block16), ("24", block24), ("32", block32), ("off", blockOff), ("mixed", mixed)] {
            block.withUnsafeBufferPointer { buf in
                let p = buf.baseAddress!
                XCTAssertEqual(TapBlockGrid.classify(p, stride: 1, count: n), classifyAllThree(p, count: n), name)
            }
        }

        block16.withUnsafeBufferPointer { buf in
            let p = buf.baseAddress!
            var liveSink = 0
            var refSink = 0
            let liveNs = time(repeat: callbacks) {
                liveSink &+= TapBlockGrid.classify(p, stride: 1, count: n).bits
            }
            let refNs = time(repeat: callbacks) {
                refSink &+= classifyAllThree(p, count: n).bits
            }
            XCTAssertEqual(liveSink, refSink)
            report(
                "TapBlockGrid.classify 16-bit 1024-sample (1s)",
                names: ["all three per chunk", "finest first"],
                nanos: [refNs, liveNs]
            )
        }
    }

    /// Scalar float32 grid: 16, 24, or modified. No int32.
    func classifyAllThree(_ source: UnsafePointer<Float>, count: Int) -> TapBlockGrid {
        var off16 = false
        var i = 0
        while i < count {
            switch TapBlockGrid.ofSourceFloat(source[i]) {
            case .int16: break
            case .int24: off16 = true
            case .int32, .offUnitDyadic: return .offUnitDyadic
            }
            i &+= 1
        }
        return off16 ? .int24 : .int16
    }

    func materialFixed(count: Int) -> [Int32] {
        var out = [Int32](repeating: 0, count: count)
        for i in 0..<count {
            let code = Int32(1_000 + (i % 200))
            let lsb = Int32(0x10 + (i % 0x70))
            out[i] = (code << 8) | lsb
        }
        return out
    }

    func time(repeat n: Int, _ body: () -> Void) -> UInt64 {
        for _ in 0..<4 {
            body()
        }
        var best = UInt64.max
        for _ in 0..<5 {
            let t0 = DispatchTime.now().uptimeNanoseconds
            for _ in 0..<n {
                body()
            }
            let dt = DispatchTime.now().uptimeNanoseconds &- t0
            if dt < best { best = dt }
        }
        return best
    }

    func report(_ title: String, names: [String], nanos: [UInt64]) {
        var body = "\n[TapProbePerf] \(title)\n"
        for i in 0..<names.count {
            let ms = Double(nanos[i]) / 1_000_000
            let us = Double(nanos[i]) / Double(callbacks) / 1_000
            let label = names[i].padding(toLength: 28, withPad: " ", startingAt: 0)
            body += "  \(label) \(String(format: "%8.2f", ms)) ms  (\(String(format: "%5.1f", us)) us/cb)\n"
        }
        print(body)
        let url = URL(fileURLWithPath: "/tmp/tap-probe-perf.txt")
        if let existing = try? String(contentsOf: url, encoding: .utf8) {
            try? (existing + body).write(to: url, atomically: true, encoding: .utf8)
        } else {
            try? body.write(to: url, atomically: true, encoding: .utf8)
        }
    }

    func unpackFloat(
        left: inout [Int32],
        right: inout [Int32],
        destL: inout [Float],
        destR: inout [Float]
    ) {
        let n = vDSP_Length(frames)
        var scale: Float = 1.0 / 8_388_608.0
        vDSP_vflt32(left, 1, &destL, 1, n)
        vDSP_vflt32(right, 1, &destR, 1, n)
        vDSP_vsmul(destL, 1, &scale, &destL, 1, n)
        vDSP_vsmul(destR, 1, &scale, &destR, 1, n)
    }

    func lsbViaDictionary(_ fixed: [Int32]) -> (zeros: Int, material: Int, considered: Int, hist: [UInt8: Int]) {
        var zeros = 0
        var material = 0
        var considered = 0
        var hist: [UInt8: Int] = [:]
        for idx in 0..<fixed.count {
            let i24 = fixed[idx]
            considered += 1
            let lsb = Int(i24 & 0xFF)
            let c = Int(quantap_lsb_class(i24, 0, AudioFormatAnalyzer.maxMeanResidual))
            if c == Int(quantapLSBZero) {
                zeros += 1
            } else if c == Int(quantapLSBMaterial) {
                material += 1
                hist[UInt8(lsb), default: 0] += 1
            }
        }
        return (zeros, material, considered, hist)
    }

    func lsbViaBins(_ fixed: [Int32]) -> (zeros: Int, material: Int, considered: Int, hist: [UInt8: Int]) {
        var zeros = 0
        var material = 0
        var considered = 0
        var bins = [Int](repeating: 0, count: 256)
        fixed.withUnsafeBufferPointer { buf in
            let p = buf.baseAddress!
            let n = buf.count
            var i = 0
            while i < n {
                let i24 = p[i]
                i &+= 1
                considered &+= 1
                let lsb = Int(i24 & 0xFF)
                let c = Int(quantap_lsb_class(i24, 0, AudioFormatAnalyzer.maxMeanResidual))
                if c == Int(quantapLSBZero) {
                    zeros &+= 1
                } else if c == Int(quantapLSBMaterial) {
                    material &+= 1
                    bins[lsb] &+= 1
                }
            }
        }
        var hist: [UInt8: Int] = [:]
        if material > 0 {
            for b in 0..<256 where bins[b] != 0 {
                hist[UInt8(b)] = bins[b]
            }
        }
        return (zeros, material, considered, hist)
    }

    func zipScalar(left: [Int16], right: [Int16], frames: Int, out: inout [UInt8]) {
        out.withUnsafeMutableBytes { raw in
            let dst = raw.bindMemory(to: UInt32.self).baseAddress!
            for i in 0..<frames {
                let lo = UInt32(UInt16(bitPattern: left[i]))
                let hi = UInt32(UInt16(bitPattern: right[i]))
                dst[i] = lo | (hi << 16)
            }
        }
    }

    func zipSIMD8(left: [Int16], right: [Int16], frames: Int, out: inout [UInt8]) {
        left.withUnsafeBufferPointer { L in
            right.withUnsafeBufferPointer { R in
                out.withUnsafeMutableBytes { raw in
                    let dst = raw.bindMemory(to: UInt32.self).baseAddress!
                    let lp = L.baseAddress!
                    let rp = R.baseAddress!
                    var i = 0
                    let n8 = frames & ~7
                    while i < n8 {
                        let lu = unsafeBitCast(
                            UnsafeRawPointer(lp.advanced(by: i)).loadUnaligned(as: SIMD8<Int16>.self),
                            to: SIMD8<UInt16>.self
                        )
                        let ru = unsafeBitCast(
                            UnsafeRawPointer(rp.advanced(by: i)).loadUnaligned(as: SIMD8<Int16>.self),
                            to: SIMD8<UInt16>.self
                        )
                        let lo = SIMD8<UInt32>(
                            UInt32(lu[0]), UInt32(lu[1]), UInt32(lu[2]), UInt32(lu[3]),
                            UInt32(lu[4]), UInt32(lu[5]), UInt32(lu[6]), UInt32(lu[7])
                        )
                        let hi = SIMD8<UInt32>(
                            UInt32(ru[0]), UInt32(ru[1]), UInt32(ru[2]), UInt32(ru[3]),
                            UInt32(ru[4]), UInt32(ru[5]), UInt32(ru[6]), UInt32(ru[7])
                        )
                        var packed = lo | (hi &<< 16)
                        memcpy(dst.advanced(by: i), &packed, 32)
                        i &+= 8
                    }
                    while i < frames {
                        let lo = UInt32(UInt16(bitPattern: lp[i]))
                        let hi = UInt32(UInt16(bitPattern: rp[i]))
                        dst[i] = lo | (hi << 16)
                        i &+= 1
                    }
                }
            }
        }
    }

    func placeStereoInt24(l: UInt32, r: UInt32, p: UnsafeMutableRawPointer) {
        var word = UInt64(l) | (UInt64(r) << 24)
        p.copyMemory(from: &word, byteCount: 6)
    }

    func placeStereoInt24x4(
        l: SIMD4<UInt32>,
        r: SIMD4<UInt32>,
        p: UnsafeMutableRawPointer
    ) {
        let c4 = l | (r &<< 24)
        let c2 = SIMD4<UInt16>(truncatingIfNeeded: r &>> 8)
        var out = p
        for j in 0..<4 {
            var word = UInt64(c4[j]) | (UInt64(c2[j]) << 32)
            out.copyMemory(from: &word, byteCount: 6)
            out = out.advanced(by: 6)
        }
    }
}

extension TapProbePerfTests {
    func packInt24Scalar(left: [Int32], right: [Int32], frames: Int, out: inout [UInt8]) {
        out.withUnsafeMutableBytes { raw in
            var p = raw.baseAddress!
            for i in 0..<frames {
                let l = UInt32(bitPattern: left[i]) & 0x00FF_FFFF
                let r = UInt32(bitPattern: right[i]) & 0x00FF_FFFF
                placeStereoInt24(l: l, r: r, p: p)
                p += 6
            }
        }
    }

    /// Same place as live `packInt24` on aarch64: mask 24, then NEON placeStereoInt24x4.
    func packInt24SIMD8(left: [Int32], right: [Int32], frames: Int, out: inout [UInt8]) {
        left.withUnsafeBufferPointer { L in
            right.withUnsafeBufferPointer { R in
                out.withUnsafeMutableBytes { raw in
                    var p = raw.baseAddress!
                    let lp = L.baseAddress!
                    let rp = R.baseAddress!
                    var i = 0
                    let n8 = frames & ~7
                    let mask = UInt32(0x00FF_FFFF)
                    while i < n8 {
                        let loL = SIMD4<UInt32>(
                            UInt32(bitPattern: lp[i]) & mask,
                            UInt32(bitPattern: lp[i &+ 1]) & mask,
                            UInt32(bitPattern: lp[i &+ 2]) & mask,
                            UInt32(bitPattern: lp[i &+ 3]) & mask
                        )
                        let loR = SIMD4<UInt32>(
                            UInt32(bitPattern: rp[i]) & mask,
                            UInt32(bitPattern: rp[i &+ 1]) & mask,
                            UInt32(bitPattern: rp[i &+ 2]) & mask,
                            UInt32(bitPattern: rp[i &+ 3]) & mask
                        )
                        let hiL = SIMD4<UInt32>(
                            UInt32(bitPattern: lp[i &+ 4]) & mask,
                            UInt32(bitPattern: lp[i &+ 5]) & mask,
                            UInt32(bitPattern: lp[i &+ 6]) & mask,
                            UInt32(bitPattern: lp[i &+ 7]) & mask
                        )
                        let hiR = SIMD4<UInt32>(
                            UInt32(bitPattern: rp[i &+ 4]) & mask,
                            UInt32(bitPattern: rp[i &+ 5]) & mask,
                            UInt32(bitPattern: rp[i &+ 6]) & mask,
                            UInt32(bitPattern: rp[i &+ 7]) & mask
                        )
                        placeStereoInt24x4(l: loL, r: loR, p: p)
                        p = p.advanced(by: 24)
                        placeStereoInt24x4(l: hiL, r: hiR, p: p)
                        p = p.advanced(by: 24)
                        i &+= 8
                    }
                    while i < frames {
                        let l = UInt32(bitPattern: lp[i]) & mask
                        let r = UInt32(bitPattern: rp[i]) & mask
                        placeStereoInt24(l: l, r: r, p: p)
                        p += 6
                        i &+= 1
                    }
                }
            }
        }
    }

    func packInt32ShiftScalar(left: [Int32], right: [Int32], frames: Int, out: inout [UInt8]) {
        out.withUnsafeMutableBytes { raw in
            let dst = raw.bindMemory(to: Int32.self).baseAddress!
            for i in 0..<frames {
                dst[i * 2] = Int32(bitPattern: UInt32(bitPattern: left[i]) << 8)
                dst[i * 2 + 1] = Int32(bitPattern: UInt32(bitPattern: right[i]) << 8)
            }
        }
    }

    /// Same place as live `quantap_tap_pack_int32_shift` on aarch64: << 8 into interleaved int32.
    func packInt32ShiftSIMD8(left: [Int32], right: [Int32], frames: Int, out: inout [UInt8]) {
        left.withUnsafeBufferPointer { L in
            right.withUnsafeBufferPointer { R in
                out.withUnsafeMutableBytes { raw in
                    let dst = raw.bindMemory(to: Int32.self).baseAddress!
                    let lp = L.baseAddress!
                    let rp = R.baseAddress!
                    var i = 0
                    let n8 = frames & ~7
                    while i < n8 {
                        for k in 0..<8 {
                            dst[(i &+ k) * 2] = Int32(bitPattern: UInt32(bitPattern: lp[i &+ k]) << 8)
                            dst[(i &+ k) * 2 + 1] = Int32(bitPattern: UInt32(bitPattern: rp[i &+ k]) << 8)
                        }
                        i &+= 8
                    }
                    while i < frames {
                        dst[i * 2] = Int32(bitPattern: UInt32(bitPattern: lp[i]) << 8)
                        dst[i * 2 + 1] = Int32(bitPattern: UInt32(bitPattern: rp[i]) << 8)
                        i &+= 1
                    }
                }
            }
        }
    }

    func pack16in24Scalar(left: [Int16], right: [Int16], frames: Int, out: inout [UInt8]) {
        out.withUnsafeMutableBytes { raw in
            var p = raw.baseAddress!
            for i in 0..<frames {
                let l = UInt32(UInt16(bitPattern: left[i])) << 8
                let r = UInt32(UInt16(bitPattern: right[i])) << 8
                placeStereoInt24(l: l, r: r, p: p)
                p += 6
            }
        }
    }

    /// Same place as live `pack16in24` on aarch64: uint16 → << 8, then NEON placeStereoInt24x4.
    func pack16in24SIMD8(left: [Int16], right: [Int16], frames: Int, out: inout [UInt8]) {
        left.withUnsafeBufferPointer { L in
            right.withUnsafeBufferPointer { R in
                out.withUnsafeMutableBytes { raw in
                    var p = raw.baseAddress!
                    let lp = L.baseAddress!
                    let rp = R.baseAddress!
                    var i = 0
                    let n8 = frames & ~7
                    while i < n8 {
                        let lu = unsafeBitCast(
                            UnsafeRawPointer(lp.advanced(by: i)).loadUnaligned(as: SIMD8<Int16>.self),
                            to: SIMD8<UInt16>.self
                        )
                        let ru = unsafeBitCast(
                            UnsafeRawPointer(rp.advanced(by: i)).loadUnaligned(as: SIMD8<Int16>.self),
                            to: SIMD8<UInt16>.self
                        )
                        let loL = SIMD4<UInt32>(UInt32(lu[0]), UInt32(lu[1]), UInt32(lu[2]), UInt32(lu[3])) &<< 8
                        let loR = SIMD4<UInt32>(UInt32(ru[0]), UInt32(ru[1]), UInt32(ru[2]), UInt32(ru[3])) &<< 8
                        let hiL = SIMD4<UInt32>(UInt32(lu[4]), UInt32(lu[5]), UInt32(lu[6]), UInt32(lu[7])) &<< 8
                        let hiR = SIMD4<UInt32>(UInt32(ru[4]), UInt32(ru[5]), UInt32(ru[6]), UInt32(ru[7])) &<< 8
                        placeStereoInt24x4(l: loL, r: loR, p: p)
                        p = p.advanced(by: 24)
                        placeStereoInt24x4(l: hiL, r: hiR, p: p)
                        p = p.advanced(by: 24)
                        i &+= 8
                    }
                    while i < frames {
                        let l = UInt32(UInt16(bitPattern: lp[i])) << 8
                        let r = UInt32(UInt16(bitPattern: rp[i])) << 8
                        placeStereoInt24(l: l, r: r, p: p)
                        p += 6
                        i &+= 1
                    }
                }
            }
        }
    }

    func pack16in32Scalar(left: [Int16], right: [Int16], frames: Int, out: inout [UInt8]) {
        out.withUnsafeMutableBytes { raw in
            let dst = raw.bindMemory(to: Int32.self).baseAddress!
            for i in 0..<frames {
                dst[i * 2] = Int32(bitPattern: UInt32(UInt16(bitPattern: left[i])) << 16)
                dst[i * 2 + 1] = Int32(bitPattern: UInt32(UInt16(bitPattern: right[i])) << 16)
            }
        }
    }

    /// Same place as live `pack16in32` on aarch64: uint16 → << 16, interleaved L|R.
    func pack16in32SIMD8(left: [Int16], right: [Int16], frames: Int, out: inout [UInt8]) {
        left.withUnsafeBufferPointer { L in
            right.withUnsafeBufferPointer { R in
                out.withUnsafeMutableBytes { raw in
                    let dst = raw.bindMemory(to: Int32.self).baseAddress!
                    let lp = L.baseAddress!
                    let rp = R.baseAddress!
                    var i = 0
                    let n8 = frames & ~7
                    while i < n8 {
                        let lu = unsafeBitCast(
                            UnsafeRawPointer(lp.advanced(by: i)).loadUnaligned(as: SIMD8<Int16>.self),
                            to: SIMD8<UInt16>.self
                        )
                        let ru = unsafeBitCast(
                            UnsafeRawPointer(rp.advanced(by: i)).loadUnaligned(as: SIMD8<Int16>.self),
                            to: SIMD8<UInt16>.self
                        )
                        for k in 0..<8 {
                            dst[i * 2 + k * 2] = Int32(bitPattern: UInt32(lu[k]) << 16)
                            dst[i * 2 + k * 2 + 1] = Int32(bitPattern: UInt32(ru[k]) << 16)
                        }
                        i &+= 8
                    }
                    while i < frames {
                        dst[i * 2] = Int32(bitPattern: UInt32(UInt16(bitPattern: lp[i])) << 16)
                        dst[i * 2 + 1] = Int32(bitPattern: UInt32(UInt16(bitPattern: rp[i])) << 16)
                        i &+= 1
                    }
                }
            }
        }
    }

    func packBytes(left: [Int32], right: [Int32], frames: Int, out: inout [UInt8]) {
        out.withUnsafeMutableBufferPointer { dst in
            var p = dst.baseAddress!
            for i in 0..<frames {
                let l = left[i]
                let r = right[i]
                p[0] = UInt8(truncatingIfNeeded: l)
                p[1] = UInt8(truncatingIfNeeded: l >> 8)
                p[2] = UInt8(truncatingIfNeeded: l >> 16)
                p[3] = UInt8(truncatingIfNeeded: r)
                p[4] = UInt8(truncatingIfNeeded: r >> 8)
                p[5] = UInt8(truncatingIfNeeded: r >> 16)
                p += 6
            }
        }
    }

    func packUInt64(left: [Int32], right: [Int32], frames: Int, out: inout [UInt8]) {
        out.withUnsafeMutableBufferPointer { dst in
            var p = dst.baseAddress!
            for i in 0..<frames {
                let l = UInt64(UInt32(bitPattern: left[i]) & 0xFF_FFFF)
                let r = UInt64(UInt32(bitPattern: right[i]) & 0xFF_FFFF)
                var word = l | (r << 24)
                memcpy(p, &word, 6)
                p += 6
            }
        }
    }

    func packU32U16(left: [Int32], right: [Int32], frames: Int, out: inout [UInt8]) {
        out.withUnsafeMutableBytes { raw in
            guard let base = raw.baseAddress else { return }
            for i in 0..<frames {
                let o = i * 6
                let l = UInt32(bitPattern: left[i]) & 0xFF_FFFF
                let r = UInt32(bitPattern: right[i]) & 0xFF_FFFF
                base.storeBytes(of: l | (r << 24), toByteOffset: o, as: UInt32.self)
                base.storeBytes(of: UInt16(truncatingIfNeeded: r >> 8), toByteOffset: o + 4, as: UInt16.self)
            }
        }
    }

    func packPointee4Plus2(left: [Int32], right: [Int32], frames: Int, out: inout [UInt8]) {
        left.withUnsafeBufferPointer { L in
            right.withUnsafeBufferPointer { R in
                out.withUnsafeMutableBytes { raw in
                    var lp = L.baseAddress!
                    var rp = R.baseAddress!
                    var p = raw.baseAddress!
                    var n = frames
                    while n > 0 {
                        let l = UInt32(bitPattern: lp.pointee) & 0x00FF_FFFF
                        let r = UInt32(bitPattern: rp.pointee) & 0x00FF_FFFF
                        let chunk4 = l | (r << 24)
                        let chunk2 = UInt16(truncatingIfNeeded: r >> 8)
                        p.assumingMemoryBound(to: UInt32.self).pointee = chunk4
                        p.advanced(by: 4).assumingMemoryBound(to: UInt16.self).pointee = chunk2
                        lp += 1
                        rp += 1
                        p += 6
                        n &-= 1
                    }
                }
            }
        }
    }

    func expandInt24(_ packed: [UInt8], frames: Int, left: inout [Int32], right: inout [Int32]) {
        packed.withUnsafeBufferPointer { src in
            let p = src.baseAddress!
            for i in 0..<frames {
                let o = i * 6
                left[i] = signExtend24(p[o], p[o + 1], p[o + 2])
                right[i] = signExtend24(p[o + 3], p[o + 4], p[o + 5])
            }
        }
    }

    func expandInt24U32U16(
        _ packed: [UInt8],
        frames: Int,
        left: inout [Int32],
        right: inout [Int32]
    ) {
        packed.withUnsafeBytes { raw in
            guard let base = raw.baseAddress else { return }
            for i in 0..<frames {
                let o = i * 6
                let w0 = base.loadUnaligned(fromByteOffset: o, as: UInt32.self)
                let w1 = base.loadUnaligned(fromByteOffset: o + 4, as: UInt16.self)
                let l24 = Int32(bitPattern: w0 & 0xFF_FFFF)
                let r24 = Int32(bitPattern: (w0 >> 24) | (UInt32(w1) << 8))
                left[i] = (l24 << 8) >> 8
                right[i] = (r24 << 8) >> 8
            }
        }
    }

    func signExtend24(_ b0: UInt8, _ b1: UInt8, _ b2: UInt8) -> Int32 {
        let v = Int32(b0) | (Int32(b1) << 8) | (Int32(b2) << 16)
        return (v << 8) >> 8
    }
}
