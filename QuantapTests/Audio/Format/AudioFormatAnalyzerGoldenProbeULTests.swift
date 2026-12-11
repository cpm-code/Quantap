@testable import Quantap
import Testing

extension AudioFormatAnalyzerGoldenTests {
    @Test func probeULPOnlyStraysStillPerfect16() {
        // Mix exact pad-00 with ±2 ULP LSBs (01, 02, FE, FF) — not material.
        var words: [Int32] = []
        let bases: [Int32] = [
            1_000, 2_000, 3_000, 4_000, 5_000, 6_000, 7_000, 8_000,
            9_000, 10_000, 12_000, 14_000, 16_000, 18_000, 20_000, 22_000,
            -1_000, -2_000, -3_000, -4_000, -5_000, -6_000, -7_000, -8_000,
        ]
        let ulps: [Int32] = [0, 1, 2, 0xFE, 0xFF]
        for (i, base) in bases.enumerated() {
            let lsb = ulps[i % ulps.count]
            let word = (base << 8) | lsb
            #expect(abs(word) >= 256)
            #expect(Int(word & 0xFF) == Int(lsb))
            TapProbeFixtures.assertFeedAndVoteGridLSB(word: word, material: 0, zeros: lsb == 0 ? 1 : 0)
            words.append(word)
        }
        // Extra pure-00 samples so padZeros stay high if counted.
        for base in [100, 200, 300, 400, 500, 600, 700, 800, 900, 1_100] as [Int32] {
            words.append(base << 8)
        }

        let buf = words.map { floatFromI24($0) }
        let result = probe(buf)
        #expect(result.verdict == .onGrid)
        #expect(result.padMaterialStrays == 0)
        #expect(result.tapBitDepth == 16)
        #expect(result.materialLSBHist.isEmpty)

        #expect(result.padConsidered < AudioFormatAnalyzer.windowFrames)
        let shortDepth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        #expect(shortDepth == .modified24)
        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: AudioFormatAnalyzer.windowFrames
        )
        #expect(depth == .perfect16)
    }

    /// Fresh grid per edge, then one running grid. LSB 0 is a pad zero.
    /// ±2 ULP (0…2, 0xFE, 0xFF) leaves material alone. LSB 3, 0x80, 0xFC, and 0xFD each add one.
    @Test func liveGridFeedAndVoteULPMaterialEdges() {
        let boundary: [(lsb: UInt8, material: Int, zeros: Int)] = [
            (0xFD, 1, 0),
            (0xFE, 0, 0),
            (0x02, 0, 0),
        ]
        let edges: [(lsb: UInt8, material: Int, zeros: Int)] = [
            (0, 0, 1),
            (1, 0, 0),
            (2, 0, 0),
            (3, 1, 0),
            (0x80, 1, 0),
            (0xFC, 1, 0),
            (0xFD, 1, 0),
            (0xFE, 0, 0),
            (0xFF, 0, 0),
        ]
        func word(_ lsb: UInt8) -> Int32 {
            (Int32(0x0100) << 8) | Int32(lsb)
        }
        for edge in boundary + edges {
            TapProbeFixtures.assertFeedAndVoteGridLSB(word: word(edge.lsb), material: edge.material, zeros: edge.zeros)
        }

        guard let grid = quantap_sliding_grid_create() else {
            Issue.record("sliding grid create")
            return
        }
        defer { quantap_sliding_grid_destroy(grid) }
        let running: [(lsb: UInt8, material: Int, zeros: Int, considered: Int)] = [
            (2, 0, 0, 1),
            (3, 1, 0, 2),
            (0xFD, 2, 0, 3),
            (0xFC, 3, 0, 4),
            (0, 3, 1, 5),
            (1, 3, 1, 6),
            (0xFE, 3, 1, 7),
            (0xFF, 3, 1, 8),
            (0x80, 4, 1, 9),
        ]
        for step in running {
            var sample = floatFromI24(word(step.lsb))
            withUnsafePointer(to: &sample) { ptr in
                quantap_sliding_grid_feed_integer(grid, ptr, 1, nil, 1, 1, 1)
            }
            #expect(Int(quantap_sliding_grid_depth_material_strays(grid)) == step.material, "LSB \(step.lsb)")
            #expect(Int(quantap_sliding_grid_depth_pad_zeros(grid)) == step.zeros, "LSB \(step.lsb)")
            #expect(Int(quantap_sliding_grid_depth_pad_considered(grid)) == step.considered, "LSB \(step.lsb)")
        }
    }

    @Test func depthVerdictMaterialHighPadIsModified24() {
        // padRate == 0.95 with material strays → scaled 16-in-24 (gain in LSByte).
        let depth = AudioFormatAnalyzer.depthVerdict(padZeros: 190, padMaterialStrays: 10, padConsidered: 200)
        #expect(Float(190) / Float(200) == AudioFormatAnalyzer.minPadRateForScaled16)
        #expect(depth == .modified24)
    }

    @Test func depthVerdictMaterialLowPadIsPerfect24() {
        let depth = AudioFormatAnalyzer.depthVerdict(padZeros: 100, padMaterialStrays: 50, padConsidered: 200)
        #expect(Float(100) / Float(200) < AudioFormatAnalyzer.minPadRateForScaled16)
        #expect(depth == .perfect24)
    }

    @Test func depthVerdictNoMaterialIsPerfect16() {
        let window = AudioFormatAnalyzer.windowFrames
        #expect(AudioFormatAnalyzer.depthVerdict(padZeros: 100, padMaterialStrays: 0, padConsidered: 100) == .modified24)
        #expect(AudioFormatAnalyzer.depthVerdict(padZeros: window, padMaterialStrays: 0, padConsidered: window) == .perfect16)
        #expect(AudioFormatAnalyzer.depthVerdict(
            padZeros: window + 1,
            padMaterialStrays: 0,
            padConsidered: window + 1
        ) == .perfect16)
    }

    @Test func depthVerdictTooFewSamplesIsModified24() {
        let window = AudioFormatAnalyzer.windowFrames
        #expect(AudioFormatAnalyzer.depthVerdict(padZeros: 10, padMaterialStrays: 0, padConsidered: 16) == .modified24)
        #expect(AudioFormatAnalyzer.depthVerdict(padZeros: 17, padMaterialStrays: 0, padConsidered: 17) == .modified24)
        #expect(AudioFormatAnalyzer.depthVerdict(
            padZeros: window - 1,
            padMaterialStrays: 0,
            padConsidered: window - 1
        ) == .modified24)
        #expect(AudioFormatAnalyzer.depthVerdict(padZeros: window, padMaterialStrays: 0, padConsidered: window) == .perfect16)
    }

    @Test func windowVoterShortPadStaysModified24() {
        let window = AudioFormatAnalyzer.windowFrames
        var short = QuantapTapGridWindowVoter()
        quantap_tap_grid_window_voter_clear(&short)
        var thin = TapGridProbe.silence
        thin.verdict = .onGrid
        thin.samples = window
        thin.padZeros = 100
        thin.padConsidered = 100
        thin.padMaterialStrays = 0
        thin.tapBitDepth = 16
        #expect(tapGridWindowVoterAbsorb(&short, probe: thin)?.depthKind == .modified24)
        #expect(tapGridWindowLastDepth(short) == .modified24)

        var full = QuantapTapGridWindowVoter()
        quantap_tap_grid_window_voter_clear(&full)
        var thick = TapGridProbe.silence
        thick.verdict = .onGrid
        thick.samples = window
        thick.padZeros = window
        thick.padConsidered = window
        thick.padMaterialStrays = 0
        thick.tapBitDepth = 16
        #expect(tapGridWindowVoterAbsorb(&full, probe: thick)?.depthKind == .perfect16)
        #expect(tapGridWindowLastDepth(full) == .perfect16)
    }

    @Test func probeMaterialHighPadVotesDepth24AndModifiedVerdict() {
        // Mostly pad-00 with a few material LSBytes (~5%) → probe depth 24; window verdict modified24.
        var words: [Int32] = []
        for i in 1...95 {
            words.append(Int32(i + 20) << 8) // LSB 00
        }
        let material: [Int32] = [
            (30 << 8) | 0x10,
            (31 << 8) | 0x20,
            (32 << 8) | 0x30,
            (33 << 8) | 0x40,
            (34 << 8) | 0x50,
        ]
        words.append(contentsOf: material)

        let buf = words.map { floatFromI24($0) }
        let result = probe(buf)
        #expect(result.verdict == .onGrid)
        #expect(result.padMaterialStrays == 5)
        #expect(result.padConsidered == 100)
        #expect(result.padZeros == 95)
        #expect(abs((result.padRate) - (AudioFormatAnalyzer.minPadRateForScaled16)) <= 1e-6)
        #expect(result.tapBitDepth == 24)

        let depth = AudioFormatAnalyzer.depthVerdict(
            padZeros: result.padZeros,
            padMaterialStrays: result.padMaterialStrays,
            padConsidered: result.padConsidered
        )
        #expect(depth == .modified24)
    }

    @Test func recoveredInt24ClampsFullScale() {
        #expect(quantap_tap_recovered_int24(1.0) == 8_388_607)
        #expect(quantap_tap_recovered_int24(-1.0) == -8_388_608)
        #expect(quantap_tap_recovered_int24(0) == 0)
        #expect(quantap_tap_recovered_int24(.infinity) == 8_388_607)
        #expect(quantap_tap_recovered_int24(-.infinity) == -8_388_608)
        // NaN must not trap the IOProc; it is silence.
        #expect(quantap_tap_recovered_int24(.nan) == 0)
        // Every int24 word round-trips through the `n / 2²³` float grid.
        for n in [1, -1, 4_194_304, 6_291_456, 8_388_606, 8_388_607, -8_388_608] {
            let f = Float(n) / 8_388_608
            #expect(quantap_tap_recovered_int24(f) == Int32(n), "\(n)")
            #expect(AudioFormatAnalyzer.recoveredInt24(f) == quantap_tap_recovered_int24(f), "shell \(n)")
        }
    }

    /// Ingest dump clamps through `recoveredInt24` → `quantap_tap_recovered_int24`.
    @Test func recoveredInt24NonFiniteAndOutOfRangeRails() {
        let maxI: Int32 = 8_388_607
        let minI: Int32 = -8_388_608
        // 0.99999994 × 2²³ is 8388607.5, past maxInt24: clamp, do not round to 2²³.
        let rails: [(Float, Int32)] = [
            (.nan, 0),
            (.infinity, maxI),
            (-.infinity, minI),
            (2, maxI),
            (-2, minI),
            (1.25, maxI),
            (-1.25, minI),
            (0.99999994, maxI),
            (-1.0000001, minI),
        ]
        for (sample, want) in rails {
            #expect(quantap_tap_recovered_int24(sample) == want)
            #expect(AudioFormatAnalyzer.recoveredInt24(sample) == want)
        }
    }

    /// Ingest dump calls the Swift shells. They are the C entries, including ties-to-even.
    @Test func floatResidualAndRecoveredInt24AreTheCEntry() {
        let scale = AudioFormatAnalyzer.scale24
        let tieUp = Float(1.5) / scale
        let tieDown = Float(-1.5) / scale
        let tieEven = Float(2.5) / scale
        #expect(quantap_tap_recovered_int24(tieUp) == 2)
        #expect(quantap_tap_recovered_int24(tieDown) == -2)
        #expect(quantap_tap_recovered_int24(tieEven) == 2)
        #expect(quantap_tap_float_residual(tieUp, scale) == 0.5)
        #expect(quantap_tap_float_residual(.nan, scale) == .infinity)
        #expect(quantap_tap_float_residual(.infinity, scale) == .infinity)
        #expect(quantap_tap_float_residual(-.infinity, scale) == .infinity)
        let samples: [Float] = [0, 1, -1, .infinity, -.infinity, .nan, tieUp, tieDown, tieEven, 0.1, -0.25]
        for f in samples {
            #expect(AudioFormatAnalyzer.recoveredInt24(f) == quantap_tap_recovered_int24(f), "recover \(f)")
            #expect(AudioFormatAnalyzer.floatResidual(f, scale: scale) == quantap_tap_float_residual(f, scale), "residual \(f)")
            #expect(AudioFormatAnalyzer.missError(f) == Double(quantap_tap_float_residual(f, scale)), "miss \(f)")
        }
    }

    @Test func gridBinsCountLocksEachBinAndEdges() {
        let hitHi = AudioFormatAnalyzer.maxMeanResidual.nextDown
        let qLo = AudioFormatAnalyzer.maxMeanResidual
        let qHi = AudioFormatAnalyzer.residualQuarterHi.nextDown
        let dLo = AudioFormatAnalyzer.residualQuarterHi
        let dHi = AudioFormatAnalyzer.residualUnitDyadic25Hi.nextDown
        let mLo = AudioFormatAnalyzer.residualUnitDyadic25Hi
        let mHi = AudioFormatAnalyzer.minHalfResidual.nextDown
        let halfLo = AudioFormatAnalyzer.minHalfResidual

        assertGridBins([Float](repeating: 0, count: 64), hit: 64)
        assertGridBins([Float](repeating: hitHi, count: 64), hit: 64)
        assertGridBins([Float](repeating: qLo, count: 64), quarter: 64)
        assertGridBins([Float](repeating: qHi, count: 64), quarter: 64)
        assertGridBins([Float](repeating: dLo, count: 64), unitDyadic25: 64)
        assertGridBins([Float](repeating: dHi, count: 64), unitDyadic25: 64)
        assertGridBins([Float](repeating: mLo, count: 64), messy: 64)
        assertGridBins([Float](repeating: mHi, count: 64), messy: 64)
        assertGridBins([Float](repeating: halfLo, count: 64), half: 64)
        assertGridBins([Float](repeating: 0.5, count: 64), half: 64)
        assertGridBins([Float](repeating: 1, count: 8), half: 8)
        assertGridBins([], hit: 0)
        assertGridBins([Float.nan], half: 1)
        assertGridBins([Float](repeating: .nan, count: 8), half: 8)
        assertGridBins([Float](repeating: .nan, count: 9), half: 9)
        assertGridBins([Float.infinity], half: 1)
    }
}
