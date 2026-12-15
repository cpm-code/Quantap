@testable import Quantap
import Testing

/// Block-grid classify (`TapBlockGrid`): one sample and SIMD block coarsest-wins.
struct TapGridPackTests {
    func f16(_ v: Int) -> Float {
        Float(Int16(truncatingIfNeeded: v)) / 32_768
    }

    func f24(_ v: Int32) -> Float {
        Float(v) / 8_388_608
    }

    /// Exact for |v| < 2²⁴.
    func f32(_ v: Int32) -> Float {
        Float(v) / 2_147_483_648
    }

    /// Quiet float32 whose mantissa reaches below 2⁻³¹: off unit-dyadic.
    let offUnitDyadicSample: Float = .init(sign: .plus, exponent: -20, significand: 1) + Float(sign: .plus, exponent: -43, significand: 1)

    func classify(_ v: [Float], stride s: Int = 1) -> TapBlockGrid {
        v.withUnsafeBufferPointer { TapBlockGrid.classify($0.baseAddress!, stride: s, count: v.count / s) }
    }

    @Test func everyCaseHasBitsExactnessAndJoinOrder() {
        #expect(TapBlockGrid.allCases == [.int16, .int24, .int32, .offUnitDyadic])
        for c in TapBlockGrid.allCases {
            switch c {
            case .int16:
                #expect(c.bits == 16)
                #expect(c.isExact(inPipeBits: 16))
                #expect(c.isExact(inPipeBits: 24))
                #expect(c.isExact(inPipeBits: 32))
            case .int24:
                #expect(c.bits == 24)
                #expect(!(c.isExact(inPipeBits: 16)))
                #expect(c.isExact(inPipeBits: 24))
                #expect(c.isExact(inPipeBits: 32))
            case .int32:
                #expect(c.bits == 32)
                #expect(!(c.isExact(inPipeBits: 16)))
                #expect(!(c.isExact(inPipeBits: 24)))
                #expect(c.isExact(inPipeBits: 32))
            case .offUnitDyadic:
                #expect(c.bits == .max)
                #expect(!(c.isExact(inPipeBits: 16)))
                #expect(!(c.isExact(inPipeBits: 24)))
                #expect(!(c.isExact(inPipeBits: 32)))
            }
            for other in TapBlockGrid.allCases {
                let j = TapBlockGrid.join(c, other)
                #expect(j == TapBlockGrid.join(other, c), "join is symmetric")
                #expect(j.bits == max(c.bits, other.bits), "join is the coarser grid")
            }
        }
    }

    @Test func oneSampleGridOnEveryBoundary() {
        #expect(TapBlockGrid.of(0) == .int16)
        #expect(TapBlockGrid.of(-0.0) == .int16)
        #expect(TapBlockGrid.of(Double(f16(12_345))) == .int16)
        #expect(TapBlockGrid.of(Double(f16(-32_768))) == .int16)
        #expect(TapBlockGrid.of(1.0) == .int16, "+1.0 is 32768: integral, clamps at pack")
        #expect(TapBlockGrid.of(-1.0) == .int16)
        #expect(TapBlockGrid.of(Double(f24(0x12_3401))) == .int24)
        #expect(TapBlockGrid.of(Double(f24(-1))) == .int24)
        #expect(TapBlockGrid.of(Double(f24(0x7F_FFFF))) == .int24)
        #expect(TapBlockGrid.of(Double(f32(1))) == .int32, "integer-word grid can be 32")
        #expect(TapBlockGrid.of(Double(f32(0x20_0001))) == .int32)
        #expect(TapBlockGrid.of(Double(f32(-0x20_0001))) == .int32)
        #expect(TapBlockGrid.ofSourceFloat(f32(1)) == .offUnitDyadic, "float32 source is never 32-bit")
        #expect(TapBlockGrid.ofSourceFloat(f32(0x20_0001)) == .offUnitDyadic)
        #expect(TapBlockGrid.ofSourceFloat(f32(-0x20_0001)) == .offUnitDyadic)
        #expect(TapBlockGrid.ofSourceFloat(f24(0x12_3401)) == .int24)
        #expect(TapBlockGrid.ofSourceFloat(f16(12_345)) == .int16)
        #expect(TapBlockGrid.of(Double(offUnitDyadicSample)) == .offUnitDyadic)
        #expect(TapBlockGrid.of(1.0 / 3.0) == .offUnitDyadic)
        #expect(TapBlockGrid.of(1.0000001) == .offUnitDyadic, "past full scale is a clip, never exact")
        #expect(TapBlockGrid.of(-1.5) == .offUnitDyadic)
        #expect(TapBlockGrid.of(.nan) == .offUnitDyadic)
        #expect(TapBlockGrid.of(.infinity) == .offUnitDyadic)
        #expect(TapBlockGrid.of(-.infinity) == .offUnitDyadic)
        #expect(TapBlockGrid.of(Double(Float.leastNonzeroMagnitude)) == .offUnitDyadic, "denormal is below every LSB")
    }

    @Test func emptyOrDegenerateBlockIsTriviallyExact() {
        let v: [Float] = [offUnitDyadicSample, .nan]
        v.withUnsafeBufferPointer { p in
            #expect(TapBlockGrid.classify(p.baseAddress!, stride: 1, count: 0) == .int16)
            #expect(TapBlockGrid.classify(p.baseAddress!, stride: 0, count: 2) == .int16)
            #expect(TapBlockGrid.classify(p.baseAddress!, stride: -1, count: 2) == .int16)
        }
    }

    @Test func blockGridIsTheCoarsestSampleOverBodyAndTail() {
        // 19 samples: SIMD8 body ×2 + 3-sample tail.
        let base = (0..<19).map { f16($0 * 1_000 - 9_000) }
        #expect(classify(base) == .int16)
        for position in [0, 7, 8, 15, 16, 18] {
            var v = base
            v[position] = f24(0x12_3401)
            #expect(classify(v) == .int24, "24-bit stray at \(position)")
            v[position] = f32(0x20_0001)
            #expect(classify(v) == .offUnitDyadic, "float below 24 at \(position) is off unit-dyadic")
            v[position] = offUnitDyadicSample
            #expect(classify(v) == .offUnitDyadic, "off unit-dyadic stray at \(position)")
            v[position] = .nan
            #expect(classify(v) == .offUnitDyadic, "NaN at \(position)")
            v[position] = .infinity
            #expect(classify(v) == .offUnitDyadic, "+inf at \(position)")
            v[position] = -.infinity
            #expect(classify(v) == .offUnitDyadic, "−inf at \(position)")
            v[position] = 1.0000001
            #expect(classify(v) == .offUnitDyadic, "past +1 at \(position)")
            v[position] = -1.0000001
            #expect(classify(v) == .offUnitDyadic, "past −1 at \(position)")
            v[position] = 1
            #expect(classify(v) == .int16, "+1.0 at \(position) is still the 16-bit grid")
        }
        // A 24 stray in the body and a 32 stray in the tail: the coarser wins.
        var mixed = base
        mixed[3] = f24(0x10_0001)
        mixed[17] = f32(3)
        #expect(classify(mixed) == .offUnitDyadic, "float below 24 makes the block off unit-dyadic")
        // Digital silence is 16-bit material.
        #expect(classify([Float](repeating: 0, count: 37)) == .int16)
    }

    // The SIMD8 body tests 2¹⁵ first and skips 2²³ while the chunk is still
    // 16-bit exact. Its verdict must equal `ofSourceFloat` for every chunk
    // order: 16, 24, a float below 24 (off unit-dyadic, not int32), a sample
    // below every LSB (off unit-dyadic), and NaN / ±inf / past ±1.

    private func tapPackPathLive(
        tapIOLive: Bool,
        isStreaming: Bool,
        captureRunning: Bool,
        gridPhase: GridSessionPhase
    ) -> Bool {
        guard tapIOLive else { return false }
        if isStreaming || captureRunning { return true }
        switch gridPhase {
        case .idle:
            return false
        case .hunting, .held, .handingOff, .playing:
            return true
        }
    }

    private func applyEffective(
        logAmount: QuantapLogAmount,
        packTraceArmed: Bool,
        pcmTraceArmed: Bool,
        tapPackPathLive: Bool,
        keepDigWhileLive: Bool
    ) -> Bool {
        let demote = TapProbeLog.digShouldDemote(
            logAmount: logAmount,
            packTraceArmed: packTraceArmed,
            pcmTraceArmed: pcmTraceArmed,
            tapPackPathLive: tapPackPathLive,
            keepDigWhileLive: keepDigWhileLive
        )
        return TapProbeLog.shared.applyDigEffective(packTrace: packTraceArmed && !demote, pcmTrace: pcmTraceArmed && !demote)
    }

    @Test func digShouldDemoteMatchesNativeWhileLive() {
        #expect(TapProbeLog.digShouldDemote(
            logAmount: .general,
            packTraceArmed: true,
            pcmTraceArmed: false,
            tapPackPathLive: true,
            keepDigWhileLive: false
        ))
        #expect(!(TapProbeLog.digShouldDemote(
            logAmount: .general,
            packTraceArmed: true,
            pcmTraceArmed: false,
            tapPackPathLive: true,
            keepDigWhileLive: true
        )))
        #expect(TapProbeLog.digShouldDemote(
            logAmount: .general,
            packTraceArmed: false,
            pcmTraceArmed: true,
            tapPackPathLive: true,
            keepDigWhileLive: false
        ))
    }

    @Test func tapPackPathLiveGridPhases() {
        #expect(!tapPackPathLive(tapIOLive: true, isStreaming: false, captureRunning: false, gridPhase: .idle))
        for phase in GridSessionPhase.allCases where phase != .idle {
            #expect(tapPackPathLive(tapIOLive: true, isStreaming: false, captureRunning: false, gridPhase: phase), "\(phase)")
        }
    }

    @Test func applyEffectiveDemotesPackAndPCMWhileLive() {
        quantap_rt_log_reset_for_tests()
        defer { quantap_rt_log_reset_for_tests() }
        quantap_rt_log_set_pack_trace(true)
        quantap_rt_log_set_pcm_trace(true)
        let changed = applyEffective(
            logAmount: .general,
            packTraceArmed: true,
            pcmTraceArmed: true,
            tapPackPathLive: true,
            keepDigWhileLive: false
        )
        #expect(changed)
        #expect(quantap_rt_log_get_pack_trace() == 0)
        #expect(quantap_rt_log_get_pcm_trace() == 0)
        _ = applyEffective(
            logAmount: .general,
            packTraceArmed: true,
            pcmTraceArmed: true,
            tapPackPathLive: true,
            keepDigWhileLive: true
        )
        #expect(quantap_rt_log_get_pack_trace() != 0)
        #expect(quantap_rt_log_get_pcm_trace() != 0)
    }

    @Test func tapProbeFileSinkRotatesMidSession() throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-sink-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }

        let logURL = dir.appendingPathComponent("tap-probe.log")
        let backupURL = dir.appendingPathComponent("tap-probe.log.1")
        var sink = TapProbeFileSink(url: logURL, maxBytes: 256)
        defer { sink.close() }

        let line = Data(repeating: UInt8(ascii: "x"), count: 100)
        for _ in 0..<4 {
            sink.append(line)
        }
        sink.close()

        let activeSize = (try? FileManager.default.attributesOfItem(atPath: logURL.path)[.size] as? UInt64) ?? 0
        let backupSize = (try? FileManager.default.attributesOfItem(atPath: backupURL.path)[.size] as? UInt64) ?? 0
        #expect(backupSize > 256)
        #expect(activeSize > 0 && activeSize <= 256)
    }
}
