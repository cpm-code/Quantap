@testable import Quantap
import XCTest

extension AudioFormatAnalyzerGoldenTests {
    func testGridBinsCountLocksTailLengthsOnTheCycle() {
        // Body of 8 plus a scalar tail. Counts are the exclusive-edge cycle, not a second walk.
        let expect: [(Int, Int, Int, Int, Int, Int)] = [
            (0, 0, 0, 0, 0, 0),
            (1, 1, 0, 0, 0, 0),
            (7, 2, 2, 1, 1, 1),
            (8, 2, 2, 2, 1, 1),
            (9, 2, 2, 2, 2, 1),
            (15, 3, 3, 3, 3, 3),
            (16, 4, 3, 3, 3, 3),
            (17, 4, 4, 3, 3, 3),
            (63, 13, 13, 13, 12, 12),
            (64, 13, 13, 13, 13, 12),
            (65, 13, 13, 13, 13, 13),
            (1_023, 205, 205, 205, 204, 204),
            (1_024, 205, 205, 205, 205, 204),
        ]
        for row in expect {
            let n = row.0
            var buf = [Float](repeating: 0, count: n)
            for i in 0..<n {
                switch i % 5 {
                case 0: buf[i] = 0
                case 1: buf[i] = AudioFormatAnalyzer.maxMeanResidual
                case 2: buf[i] = AudioFormatAnalyzer.residualQuarterHi
                case 3: buf[i] = AudioFormatAnalyzer.residualUnitDyadic25Hi
                default: buf[i] = AudioFormatAnalyzer.minHalfResidual
                }
            }
            assertGridBins(buf, hit: row.1, quarter: row.2, unitDyadic25: row.3, messy: row.4, half: row.5)
        }
    }

    func testGridBinsCountUnalignedPointerLocksTheCycle() {
        var padded = [Float](repeating: 0, count: 65)
        let edges: [Float] = [
            0,
            AudioFormatAnalyzer.maxMeanResidual,
            AudioFormatAnalyzer.residualQuarterHi,
            AudioFormatAnalyzer.residualUnitDyadic25Hi,
            AudioFormatAnalyzer.minHalfResidual,
        ]
        for i in 1..<65 {
            padded[i] = edges[(i - 1) % edges.count]
        }
        padded.withUnsafeBufferPointer { buf in
            let p = buf.baseAddress! + 1
            let bins = AudioFormatAnalyzer.gridResidualBins(p, count: 64)
            let raw = quantap_tap_grid_bins_count(
                p,
                64,
                AudioFormatAnalyzer.maxMeanResidual,
                AudioFormatAnalyzer.residualQuarterHi,
                AudioFormatAnalyzer.residualUnitDyadic25Hi,
                AudioFormatAnalyzer.minHalfResidual
            )
            XCTAssertEqual(bins.hit, Int(raw.hit))
            XCTAssertEqual(bins.quarter, Int(raw.quarter))
            XCTAssertEqual(bins.unitDyadic25, Int(raw.unitDyadic25))
            XCTAssertEqual(bins.messy, Int(raw.messy))
            XCTAssertEqual(bins.half, Int(raw.half))
            XCTAssertEqual(bins, AudioFormatAnalyzer.GridResidualBins(hit: 13, quarter: 13, unitDyadic25: 13, messy: 13, half: 12))
        }
    }

    func testProbeRatesMatchGridBinsOnCycleResidual() {
        let n = 1_000
        var residual = [Float](repeating: 0, count: n)
        for i in 0..<n {
            switch i % 5 {
            case 0: residual[i] = 0.01
            case 1: residual[i] = 0.15
            case 2: residual[i] = 0.25
            case 3: residual[i] = 0.40
            default: residual[i] = 0.50
            }
        }
        let bins = residual.withUnsafeBufferPointer {
            AudioFormatAnalyzer.gridResidualBins($0.baseAddress!, count: n)
        }
        let raw = residual.withUnsafeBufferPointer {
            quantap_tap_grid_bins_count(
                $0.baseAddress!,
                Int32(n),
                AudioFormatAnalyzer.maxMeanResidual,
                AudioFormatAnalyzer.residualQuarterHi,
                AudioFormatAnalyzer.residualUnitDyadic25Hi,
                AudioFormatAnalyzer.minHalfResidual
            )
        }
        XCTAssertEqual(bins.hit, Int(raw.hit))
        XCTAssertEqual(bins, AudioFormatAnalyzer.GridResidualBins(
            hit: 200, quarter: 200, unitDyadic25: 200, messy: 200, half: 200
        ))
        let rate = Float(n)
        XCTAssertEqual(Float(bins.hit) / rate, 0.2)
        XCTAssertEqual(Float(bins.quarter) / rate, 0.2)
        XCTAssertEqual(Float(bins.unitDyadic25) / rate, 0.2)
        XCTAssertEqual(Float(bins.messy) / rate, 0.2)
        XCTAssertEqual(Float(bins.half) / rate, 0.2)
    }

    /// One audible messy-band residual in an otherwise exact stretch.
    /// The window mean stays under 0.12 and the messy fraction under 8%, which must not report depth on-grid while slide is Off.
    func testSoftResidualCannotBeSlideOffAndDepthOnGrid() {
        let rates: [Double] = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000]
        let grid = floatFromI24(0x12_3456)
        let soft = (Float(100_000) + 0.34) / AudioFormatAnalyzer.scale24
        let softResidual = AudioFormatAnalyzer.floatResidual(soft, scale: AudioFormatAnalyzer.scale24)
        XCTAssertGreaterThanOrEqual(softResidual, AudioFormatAnalyzer.residualUnitDyadic25Hi)
        XCTAssertLessThan(softResidual, AudioFormatAnalyzer.minHalfResidual)
        XCTAssertGreaterThan(abs(soft), 1 / AudioFormatAnalyzer.scale16)
        XCTAssertEqual(AudioFormatAnalyzer.floatResidual(grid, scale: AudioFormatAnalyzer.scale24), 0, accuracy: 1e-5)

        let wide = AudioFormatAnalyzer(maxSamples: AudioFormatAnalyzer.windowFrames)
        for hz in rates {
            let frames = Int(quantap_grid_depth_window_frames(hz))
            let quantum = Int(quantap_tap_read_quantum(hz))
            XCTAssertGreaterThan(frames, 0, "window \(hz)")
            XCTAssertEqual(frames % quantum, 0, "window is whole quanta \(hz)")

            let clean = [Float](repeating: grid, count: frames)
            let cleanSlide = slideVote(clean, hz: hz)
            let cleanProbe = TapProbeFixtures.probe(clean, analyzer: wide)
            XCTAssertEqual(cleanSlide.off, 0, "clean slide \(hz)")
            XCTAssertEqual(cleanSlide.hard, 0, "clean hard \(hz)")
            XCTAssertEqual(cleanProbe.verdict, .onGrid, "clean depth \(hz)")
            XCTAssertEqual(depthLSBVerdict(clean, quantum: quantum, analyzer: wide), .onGrid, "clean depth-lsb \(hz)")

            var softPCM = clean
            softPCM[frames / 2] = soft
            let slide = slideVote(softPCM, hz: hz)
            let probe = TapProbeFixtures.probe(softPCM, analyzer: wide)
            XCTAssertEqual(slide.off, 1, "soft slide \(hz)")
            XCTAssertEqual(slide.hard, 0, "soft is not a hard clip \(hz)")
            XCTAssertGreaterThanOrEqual(slide.firstErr, AudioFormatAnalyzer.residualUnitDyadic25Hi, "\(hz)")
            XCTAssertLessThan(slide.firstErr, AudioFormatAnalyzer.minHalfResidual, "\(hz)")
            XCTAssertLessThan(probe.meanBest, AudioFormatAnalyzer.maxMeanResidual, "mean still under the old cap \(hz)")
            XCTAssertGreaterThan(probe.messyRate, 0, "the soft sample is in the messy band \(hz)")
            XCTAssertLessThan(probe.messyRate, AudioFormatAnalyzer.maxShapeMessy, "messy fraction under the old 8% cap \(hz)")
            XCTAssertNotEqual(probe.verdict, .onGrid, "depth onGrid while slide is Off \(hz)")
            XCTAssertEqual(
                AudioFormatAnalyzer.offGridWhy(
                    meanBest: probe.meanBest,
                    hitRate: probe.hitRate,
                    quarterRate: probe.quarterRate,
                    unitDyadic25Rate: probe.unitDyadic25Rate,
                    messyRate: probe.messyRate,
                    halfRate: probe.halfRate,
                    isFloatTap: true,
                    floatPCMUnitDyadic: probe.floatPCMUnitDyadic
                ),
                "unit-dyadic",
                "soft miss is the unit-dyadic veto \(hz)"
            )
            XCTAssertNotEqual(
                depthLSBVerdict(softPCM, quantum: quantum, analyzer: wide),
                .onGrid,
                "depth-lsb onGrid while slide is Off \(hz)"
            )
        }
    }

    func slideVote(_ pcm: [Float], hz: Double) -> (off: Int32, hard: Int32, firstErr: Float) {
        guard let grid = quantap_sliding_grid_create() else {
            XCTFail("sliding grid")
            return (0, 0, 0)
        }
        defer { quantap_sliding_grid_destroy(grid) }
        quantap_sliding_grid_set_live_rate(grid, hz)
        pcm.withUnsafeBufferPointer { ptr in
            quantap_sliding_grid_feed_float(grid, ptr.baseAddress, 1, nil, 1, Int32(pcm.count), 1)
        }
        return (
            quantap_sliding_grid_is_off(grid),
            quantap_sliding_grid_off_burst_hard(grid),
            quantap_sliding_grid_off_burst_first_err(grid)
        )
    }

    /// `depth-lsb` onGrid is the committed window vote, in live quanta.
    func depthLSBVerdict(
        _ pcm: [Float],
        quantum: Int,
        analyzer: AudioFormatAnalyzer
    ) -> TapGridVerdict {
        var voter = QuantapTapGridWindowVoter()
        quantap_tap_grid_window_voter_clear(&voter)
        var commit: AudioFormatAnalyzer.WindowCommit?
        var guardPasses = 0
        while commit == nil, guardPasses < 8 {
            var offset = 0
            while offset < pcm.count {
                let n = min(quantum, pcm.count - offset)
                let slice = Array(pcm[offset..<(offset + n)])
                let probe = TapProbeFixtures.probe(slice, analyzer: analyzer)
                if let folded = tapGridWindowVoterAbsorb(&voter, probe: probe) {
                    commit = folded
                    break
                }
                offset += n
            }
            guardPasses += 1
        }
        return commit?.window.verdict ?? .silence
    }

    func assertGridBins(
        _ residual: [Float],
        hit: Int = 0,
        quarter: Int = 0,
        unitDyadic25: Int = 0,
        messy: Int = 0,
        half: Int = 0,
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        let want = AudioFormatAnalyzer.GridResidualBins(
            hit: hit, quarter: quarter, unitDyadic25: unitDyadic25, messy: messy, half: half
        )
        let c: AudioFormatAnalyzer.GridResidualBins = if residual.isEmpty {
            withUnsafeTemporaryAllocation(of: Float.self, capacity: 1) {
                AudioFormatAnalyzer.gridResidualBins($0.baseAddress!, count: 0)
            }
        } else {
            residual.withUnsafeBufferPointer {
                AudioFormatAnalyzer.gridResidualBins($0.baseAddress!, count: residual.count)
            }
        }
        XCTAssertEqual(c, want, file: file, line: line)
        let raw = rawGridBins(residual)
        XCTAssertEqual(c.hit, Int(raw.hit), file: file, line: line)
        XCTAssertEqual(c.quarter, Int(raw.quarter), file: file, line: line)
        XCTAssertEqual(c.unitDyadic25, Int(raw.unitDyadic25), file: file, line: line)
        XCTAssertEqual(c.messy, Int(raw.messy), file: file, line: line)
        XCTAssertEqual(c.half, Int(raw.half), file: file, line: line)
        XCTAssertEqual(c.hit + c.quarter + c.unitDyadic25 + c.messy + c.half, residual.count, file: file, line: line)
    }

    func rawGridBins(_ residual: [Float]) -> QuantapTapGridBins {
        if residual.isEmpty {
            return withUnsafeTemporaryAllocation(of: Float.self, capacity: 1) {
                quantap_tap_grid_bins_count(
                    $0.baseAddress!,
                    0,
                    AudioFormatAnalyzer.maxMeanResidual,
                    AudioFormatAnalyzer.residualQuarterHi,
                    AudioFormatAnalyzer.residualUnitDyadic25Hi,
                    AudioFormatAnalyzer.minHalfResidual
                )
            }
        }
        return residual.withUnsafeBufferPointer {
            quantap_tap_grid_bins_count(
                $0.baseAddress!,
                Int32(residual.count),
                AudioFormatAnalyzer.maxMeanResidual,
                AudioFormatAnalyzer.residualQuarterHi,
                AudioFormatAnalyzer.residualUnitDyadic25Hi,
                AudioFormatAnalyzer.minHalfResidual
            )
        }
    }

    func probe(_ buffer: [Float]) -> TapGridProbe {
        TapProbeFixtures.probe(buffer, analyzer: analyzer)
    }

    func floatFromI24(_ i24: Int32) -> Float {
        TapProbeFixtures.floatFromI24(i24)
    }

    func floatFromI16(_ i16: Int16) -> Float {
        TapProbeFixtures.floatFromI16(i16)
    }

    func assertRoundTripI16(_ buf: [Float]) {
        for f in buf {
            let i24 = AudioFormatAnalyzer.recoveredInt24(f)
            XCTAssertEqual(i24 & 0xFF, 0, "expected LSByte 00 for \(f)")
        }
    }

    func assertRoundTripI24(_ buf: [Float], _ words: [Int32]) {
        XCTAssertEqual(buf.count, words.count)
        for (f, want) in zip(buf, words) {
            XCTAssertEqual(AudioFormatAnalyzer.recoveredInt24(f), want, "round-trip \(want)")
        }
    }
}

// Test-only views on C door exports; production calls the doors directly.

extension AudioFormatAnalyzer {
    static func floatPCMUnitDyadicPass(residual: UnsafePointer<Float>, count: Int, buffer: UnsafePointer<Float>? = nil, stride: Int = 1) -> Bool {
        if let buffer {
            return quantap_grid_float_pcm_unit_dyadic_pass(buffer, Int32(stride), residual, Int32(count)) != 0
        }
        return quantap_grid_float_pcm_unit_dyadic_pass(nil, 1, residual, Int32(count)) != 0
    }

    static func missError(_ f: Float) -> Double {
        Double(floatResidual(f, scale: scale24))
    }

    static func depthVerdict(padZeros: Int, padMaterialStrays: Int, padConsidered: Int) -> TapDepthKind {
        fromDepthPolicy(quantap_tap_depth_verdict(Int32(padZeros), Int32(padMaterialStrays), Int32(padConsidered), Int32(windowFrames), minPadRateForScaled16))
    }

    private static func fromDepthPolicy(_ code: Int32) -> TapDepthKind {
        TapDepthKind(rawValue: QuantapTapDepthKind.RawValue(code)) ?? .modified24
    }

    static func gridResidualBins(_ residual: UnsafePointer<Float>, count: Int) -> GridResidualBins {
        guard count > 0 else { return GridResidualBins() }
        let c = quantap_tap_grid_bins_count(residual, Int32(count), maxMeanResidual, residualQuarterHi, residualUnitDyadic25Hi, minHalfResidual)
        return GridResidualBins(hit: Int(c.hit), quarter: Int(c.quarter), unitDyadic25: Int(c.unitDyadic25), messy: Int(c.messy), half: Int(c.half))
    }

    static func lsbZeroStats(fixed: UnsafePointer<Int32>, residual: UnsafePointer<Float>, count: Int, bins256: UnsafeMutablePointer<Int>) -> (zeros: Int, material: Int, considered: Int) {
        var zeros = Int32(0)
        var material = Int32(0)
        var considered = Int32(0)
        quantap_tap_lsb_zero_stats(fixed, residual, Int32(count), maxMeanResidual, bins256, &zeros, &material, &considered)
        return (Int(zeros), Int(material), Int(considered))
    }
}

// Test-only views on C door exports; production calls the doors directly.

extension AudioFormatAnalyzer {
    struct GridResidualBins: Equatable {
        var hit = 0, quarter = 0, unitDyadic25 = 0, messy = 0, half = 0
    }
}

extension AudioFormatAnalyzerGoldenTests {
    func testIsOnUnitDyadicWindowRequiresFullUnitDyadicMass() {
        XCTAssertTrue(
            AudioFormatAnalyzer.isOnUnitDyadicWindow(
                hitRate: 0.2,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0,
                halfRate: 0.37
            )
        )
        XCTAssertFalse(
            AudioFormatAnalyzer.isOnUnitDyadicWindow(
                hitRate: 0.2,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0.05,
                halfRate: 0.12
            )
        )
        XCTAssertFalse(
            AudioFormatAnalyzer.isOnUnitDyadicWindow(
                hitRate: 0.2,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0.26,
                halfRate: 0.12
            )
        )
    }

    func testOffGridWhyDistinguishesDyMessVol() {
        XCTAssertEqual(
            AudioFormatAnalyzer.offGridWhy(
                meanBest: 0.25,
                hitRate: 0.2,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0.05,
                halfRate: 0.12,
                isFloatTap: true,
                floatPCMUnitDyadic: false
            ),
            "unit-dyadic"
        )
        XCTAssertEqual(
            AudioFormatAnalyzer.offGridWhy(
                meanBest: 0.25,
                hitRate: 0.2,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0.26,
                halfRate: 0.12,
                isFloatTap: true,
                floatPCMUnitDyadic: false
            ),
            "mess"
        )
        XCTAssertEqual(
            AudioFormatAnalyzer.offGridWhy(
                meanBest: 0.18,
                hitRate: 0.2,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0.12,
                halfRate: 0.25,
                isFloatTap: true,
                floatPCMUnitDyadic: false
            ),
            "mess"
        )
        XCTAssertEqual(
            AudioFormatAnalyzer.offGridWhy(
                meanBest: 0.25,
                hitRate: 0.2,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0.26,
                halfRate: 0.12,
                isFloatTap: false,
                floatPCMUnitDyadic: false
            ),
            "vol"
        )
    }

    func testAccumulateFloatPCMUnitDyadicStaysOnGrid() {
        var a = TapGridProbe.silence
        a.verdict = .onGrid
        a.samples = 4_096
        a.meanBest = 0.25
        a.messyRate = 0
        a.floatPCMUnitDyadic = true
        a.padConsidered = 3_000
        a.padZeros = 12
        a.padMaterialStrays = 2_900
        a.tapBitDepth = 24
        let b = a
        a.accumulate(b)
        XCTAssertEqual(a.verdict, .onGrid)
        XCTAssertTrue(a.floatPCMUnitDyadic)
    }

    func testShapeGridVoteHotChorusVsFader() {
        // Last-play false vol: 24m=0.216 dy=1.00 m=0.00.
        XCTAssertTrue(
            AudioFormatAnalyzer.isOnGridWindow(
                meanBest: 0.216,
                hitRate: 0.50,
                quarterRate: 0.04,
                unitDyadic25Rate: 0.08,
                messyRate: 0,
                halfRate: 0.38
            )
        )
        // Real fader: 24m~0.25, messy filled, dy~0.8.
        XCTAssertFalse(
            AudioFormatAnalyzer.isOnGridWindow(
                meanBest: 0.249,
                hitRate: 0.19,
                quarterRate: 0.15,
                unitDyadic25Rate: 0.28,
                messyRate: 0.26,
                halfRate: 0.12
            )
        )
        // Degenerate single-code volume (golden 0.7022): dy=1 but mean in the fader pile.
        XCTAssertFalse(AudioFormatAnalyzer.isOnGridWindow(meanBest: 0.296, hitRate: 0, unitDyadic25Rate: 1, halfRate: 0))
    }

    func testProbeSlammedChorusBimodalIsOnGridPerfect24() {
        // 75% exact i24 + 25% one float32 ULP at |f| ≥ 0.5 → residual 0 or ~0.5.
        let halfUlp: Float = 1.0 / 16_777_216.0
        let n = 1_024
        var buf = [Float](repeating: 0, count: n)
        for i in 0..<n {
            let word: Int32 = 0x0050_0000 + Int32((i * 31) & 0xFF)
            let clean = floatFromI24(word)
            buf[i] = (i % 4 == 0) ? clean + halfUlp : clean
        }
        let result = probe(buf)
        XCTAssertGreaterThanOrEqual(result.meanBest, AudioFormatAnalyzer.maxMeanResidual)
        XCTAssertLessThan(result.meanBest, AudioFormatAnalyzer.maxBimodalMean)
        XCTAssertEqual(result.verdict, .onGrid)
        XCTAssertGreaterThanOrEqual(result.hitRate, AudioFormatAnalyzer.minBimodalHitRate)
        XCTAssertGreaterThan(result.halfRate, 0.15)
        XCTAssertGreaterThan(result.padConsidered, 16)
        XCTAssertGreaterThan(result.padMaterialStrays, 0)
        XCTAssertEqual(result.tapBitDepth, 24)
        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        XCTAssertEqual(depth, .perfect24)
    }

    func testProbeUnitDyadicULPAtMixedAmplitudesIsOnGrid() {
        // Float32 ULP in the 24-bit scaled domain is 0.5 / 0.25 / 0.125 by |f|.
        let n = 1_024
        var buf = [Float](repeating: 0, count: n)
        for i in 0..<n {
            let lsb = Int32((i * 31) & 0xFF)
            switch i % 5 {
            case 0:
                buf[i] = floatFromI24(0x0050_0000 + lsb)
            case 1:
                buf[i] = floatFromI24(0x0050_0000 + lsb).nextUp
            case 2:
                buf[i] = floatFromI24(0x0030_0000 + lsb)
            case 3:
                buf[i] = floatFromI24(0x0030_0000 + lsb).nextUp
            default:
                buf[i] = floatFromI24(0x0018_0000 + lsb).nextUp
            }
        }
        let result = probe(buf)
        XCTAssertGreaterThanOrEqual(result.meanBest, AudioFormatAnalyzer.maxMeanResidual)
        XCTAssertLessThan(result.meanBest, AudioFormatAnalyzer.maxBimodalMean)
        XCTAssertEqual(result.verdict, .onGrid)
        XCTAssertGreaterThan(result.quarterRate + result.unitDyadic25Rate, 0.20)
        XCTAssertLessThan(result.messyRate, AudioFormatAnalyzer.maxBimodalMessy)
        XCTAssertGreaterThanOrEqual(result.unitDyadicMass, AudioFormatAnalyzer.minBimodalMass)
        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        XCTAssertEqual(depth, .perfect24)
    }

    func testAccumulateBimodalHotWindowStaysOnGrid() {
        var a = TapGridProbe.silence
        a.verdict = .offGrid
        a.samples = 4_096
        a.meanBest = 0.13
        a.hitRate = 0.74
        a.halfRate = 0.26
        a.padConsidered = 3_000
        a.padZeros = 12
        a.padMaterialStrays = 2_900
        a.tapBitDepth = 24
        let b = a
        a.accumulate(b)
        XCTAssertEqual(a.meanBest, 0.13, accuracy: 0.0001)
        XCTAssertEqual(a.verdict, .onGrid)
        XCTAssertEqual(a.hitRate, 0.74, accuracy: 0.0001)
        XCTAssertEqual(a.halfRate, 0.26, accuracy: 0.0001)
    }
}
