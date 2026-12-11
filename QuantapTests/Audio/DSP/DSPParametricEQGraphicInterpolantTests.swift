import CoreGraphics
@testable import Quantap
import Testing

private struct ToneGraphicInterpolant {
    let nodes: [DSPToneGraphicNode]

    func segmentEnd(_ hz: Double) -> Int {
        let freqs = nodes.map(\.hz)
        return freqs.withUnsafeBufferPointer { buf in
            Int(quantap_tone_segment_end(buf.baseAddress, Int32(buf.count), hz))
        }
    }

    func db(at hz: Double) -> Double {
        let freqs = nodes.map(\.hz)
        let gains = nodes.map(\.db)
        return freqs.withUnsafeBufferPointer { f in
            gains.withUnsafeBufferPointer { d in
                quantap_tone_interp_db(f.baseAddress, d.baseAddress, Int32(f.count), hz)
            }
        }
    }
}

extension DSPParametricEQTests {
    @Test func graphicInterpolantMatchesTheFrozenExportToTheBit() {
        let plot = DSPTonePlot(size: CGSize(width: 1, height: 1), minHz: 20, maxHz: 20_000)
        var seen = Set<String>()
        for row in ToneInterpExport.rows {
            seen.insert(row.kind)
            let interpolant = ToneGraphicInterpolant(nodes: row.nodes)
            #expect(interpolant.nodes == row.nodes, "\(row.kind)")
            let got = interpolant.db(at: row.hz)
            #expect(got.bitPattern == row.bits, "\(row.kind) \(row.hz)")
            #expect(DSPToneGraphicNode.interpolateDb(row.hz, nodes: row.nodes).bitPattern == row.bits, "\(row.kind)")
            let trace = row.nodes.map { (hz: $0.hz, db: $0.db) }
            #expect(plot.interpolateDb(row.hz, trace: trace).bitPattern == row.bits, "\(row.kind)")
        }
        #expect(seen == Set(["empty", "one", "duplicate", "unsorted", "under1Hz", "nonFinite", "kernelGrid"]))

        // Segment ends: the first node at or above hz, from index 1; NaN and
        // anything past the last node fall off the end.
        let grid = [10.0, 100, 1_000, 1_000, 10_000].map { DSPToneGraphicNode(hz: $0, db: 0) }
        let ascending = ToneGraphicInterpolant(nodes: grid)
        #expect(ascending.segmentEnd(5) == 1)
        #expect(ascending.segmentEnd(10) == 1)
        #expect(ascending.segmentEnd(100) == 1)
        #expect(ascending.segmentEnd(100.5) == 2)
        #expect(ascending.segmentEnd(1_000) == 2, "duplicate frequency: the first of the pair")
        #expect(ascending.segmentEnd(1_001) == 4)
        #expect(ascending.segmentEnd(10_000) == 4)
        #expect(ascending.segmentEnd(20_000) == 4, "past the last node the search pins to it; db(at:) has already returned last.db")
        #expect(ascending.segmentEnd(.nan) == grid.count)
        let shuffled = ToneGraphicInterpolant(nodes: [grid[2], grid[0], grid[4], grid[1]])
        #expect(shuffled.segmentEnd(5) == 1, "unsorted: first later node at or above")
        #expect(shuffled.segmentEnd(5_000) == 2)
        #expect(shuffled.segmentEnd(20_000) == 4)
        #expect(shuffled.segmentEnd(.nan) == 4)
        #expect(shuffled.db(at: 5_000).bitPattern == 0)
        let none = ToneGraphicInterpolant(nodes: [])
        #expect(none.segmentEnd(1_000) == 1)
        #expect(none.segmentEnd(.nan) == 0)
        #expect(none.db(at: 1_000).bitPattern == 0)
        let one = ToneGraphicInterpolant(nodes: [DSPToneGraphicNode(hz: 1_000, db: 3)])
        #expect(one.segmentEnd(.nan) == 1)
        #expect(one.segmentEnd(10) == 1)
        func segmentEnd(_ nodes: [DSPToneGraphicNode], _ hz: Double) -> Int {
            let freqs = nodes.map(\.hz)
            return freqs.withUnsafeBufferPointer { buf in
                Int(quantap_tone_segment_end(buf.baseAddress, Int32(buf.count), hz))
            }
        }
        #expect(segmentEnd(ToneInterpExport.duplicate, 1_500) == 2)
        #expect(segmentEnd(ToneInterpExport.duplicate, 2_000) == 4)
        #expect(segmentEnd(ToneInterpExport.unsorted, 200) == 1)
        #expect(segmentEnd(ToneInterpExport.unsorted, 6_000) == 3)
        #expect(ToneGraphicInterpolant(nodes: ToneInterpExport.duplicate).segmentEnd(1_500) == segmentEnd(ToneInterpExport.duplicate, 1_500))

        // The frozen probes sit on the 2048-point grid at 96 kHz. The live
        // kernel at 96 kHz is 4096 taps, so every probe is still a kernel bin.
        let ir = DSPToneGraphicKernel.make(nodes: ToneInterpExport.kernelNodes, sampleRate: 96_000)
        let n = DSPToneGraphicKernel.tapCount
        #expect(n == 2_048)
        #expect(ir.count == DSPToneGraphicKernel.tapCount(sampleRate: 96_000))
        #expect(ir.count == 4_096)
        #expect(ToneInterpExport.kernelBins.map(\.k) == [0, 1, 17, n / 4, n / 2])
        for bin in ToneInterpExport.kernelBins {
            let f = Double(bin.k) * 96_000 / Double(n)
            #expect(f == bin.hz, "kernel bin \(bin.k)")
            #expect(ToneGraphicInterpolant(nodes: ToneInterpExport.kernelNodes).db(at: f).bitPattern == bin.bits, "kernel bin \(bin.k)")
        }
    }

    @Test func defaultGridIsAnalogMatchedAndFactoryStaysCookbook() {
        #expect(DSPToneCurve.default.bands.allSatisfy { $0.topology == .analogMatched })
        for config in DSPToneUserConfig.factory {
            #expect(config.curve.bands.allSatisfy { $0.topology == .cookbook }, "\(config.name)")
        }
    }

    @Test func notchAnalogMatchedEqualsCookbook() {
        let cookbook = DSPToneBand(enabled: true, kind: .notch, frequency: 60, gainDb: 0, q: 10, topology: .cookbook)
        let matched = DSPToneBand(enabled: true, kind: .notch, frequency: 60, gainDb: 0, q: 10, topology: .analogMatched)
        let a = DSPToneSOS.make(band: cookbook, sampleRate: StreamFormat.cdRate)
        let b = DSPToneSOS.make(band: matched, sampleRate: StreamFormat.cdRate)
        #expect(a == b)
    }

    @Test func analogMatchedButterworthHighCutIsNotCookbook() {
        let fs = StreamFormat.cdRate
        let f0 = 16_000.0
        let q = 0.707
        let cookbook = DSPToneBand(enabled: true, kind: .highCut, frequency: f0, gainDb: 0, q: q, topology: .cookbook)
        let matched = DSPToneBand(enabled: true, kind: .highCut, frequency: f0, gainDb: 0, q: q, topology: .analogMatched)
        guard let rbj = DSPToneSOS.make(band: cookbook, sampleRate: fs),
              let analogMatch = DSPToneSOS.make(band: matched, sampleRate: fs)
        else {
            Issue.record("sos")
            return
        }
        #expect(rbj != analogMatch)
        #expect(abs((rbj.magnitude(atHz: fs / 2, sampleRate: fs)) - 0) <= 1e-15)
        #expect(analogMatch.magnitude(atHz: fs / 2, sampleRate: fs) > 0.05)
        let analog = DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * f0 / fs, q: q)
        #expect(abs((analogMatch.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) <= 1e-12)
    }

    @Test func massbergHighCutNyquistCloserToAnalogThanCookbook() {
        let fs = StreamFormat.cdRate
        let f0 = 16_000.0
        let q = 1.2
        let cookbook = DSPToneBand(enabled: true, kind: .highCut, frequency: f0, gainDb: 0, q: q, topology: .cookbook)
        let matched = DSPToneBand(enabled: true, kind: .highCut, frequency: f0, gainDb: 0, q: q, topology: .analogMatched)
        guard let rbj = DSPToneSOS.make(band: cookbook, sampleRate: fs),
              let massberg = DSPToneSOS.make(band: matched, sampleRate: fs)
        else {
            Issue.record("sos")
            return
        }
        #expect(rbj != massberg)
        let analog = DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * f0 / fs, q: q)
        let analogDb = 20 * log10(max(analog, 1e-18))
        let rbjDb = 20 * log10(max(rbj.magnitude(atHz: fs / 2, sampleRate: fs), 1e-18))
        let matchDb = 20 * log10(max(massberg.magnitude(atHz: fs / 2, sampleRate: fs), 1e-18))
        #expect(abs(matchDb - analogDb) < abs(rbjDb - analogDb))
        #expect(abs(matchDb - analogDb) <= 1.5)
        #expect(rbjDb < analogDb - 6, "RBJ LPF zeros Nyquist")
    }

    @Test func orfanidisPeakNyquistMatchesAnalog() {
        let fs = StreamFormat.cdRate
        let f0 = 16_000.0
        let q = 1.0
        let gainDb = 6.0
        let cookbook = DSPToneBand(enabled: true, kind: .peak, frequency: f0, gainDb: gainDb, q: q, topology: .cookbook)
        let matched = DSPToneBand(enabled: true, kind: .peak, frequency: f0, gainDb: gainDb, q: q, topology: .analogMatched)
        guard let rbj = DSPToneSOS.make(band: cookbook, sampleRate: fs),
              let orf = DSPToneSOS.make(band: matched, sampleRate: fs)
        else {
            Issue.record("sos")
            return
        }
        #expect(rbj != orf)
        let analog = DSPToneSOS.analogPeakMag(omega: .pi, omega0: 2 * .pi * f0 / fs, q: q, gainLinear: pow(10, gainDb / 20))
        let analogDb = 20 * log10(max(analog, 1e-18))
        let orfDb = 20 * log10(max(orf.magnitude(atHz: fs / 2, sampleRate: fs), 1e-18))
        let rbjDb = 20 * log10(max(rbj.magnitude(atHz: fs / 2, sampleRate: fs), 1e-18))
        #expect(abs(orfDb - analogDb) <= 0.15)
        #expect(abs(rbjDb - analogDb) > 0.4)
        #expect(abs((orf.magnitude(atHz: f0, sampleRate: fs)) - pow(10, gainDb / 20)) <= 0.08)
    }

    @Test func orfanidisPeakCutNyquistMatchesAnalog() {
        let fs = StreamFormat.cdRate
        let f0 = 16_000.0
        let q = 1.0
        let gainDb = -6.0
        let matched = DSPToneBand(enabled: true, kind: .peak, frequency: f0, gainDb: gainDb, q: q, topology: .analogMatched)
        let cookbook = DSPToneBand(enabled: true, kind: .peak, frequency: f0, gainDb: gainDb, q: q, topology: .cookbook)
        guard let orf = DSPToneSOS.make(band: matched, sampleRate: fs),
              let rbj = DSPToneSOS.make(band: cookbook, sampleRate: fs)
        else {
            Issue.record("sos")
            return
        }
        #expect(rbj != orf)
        let analog = DSPToneSOS.analogPeakMag(omega: .pi, omega0: 2 * .pi * f0 / fs, q: q, gainLinear: pow(10, gainDb / 20))
        #expect(abs((orf.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) <= 0.02)
        #expect(abs(rbj.magnitude(atHz: fs / 2, sampleRate: fs) - analog) > 0.05)
    }

    @Test func analogMatchedNyquistCloserToAnalogThanCookbook() {
        let rates = [StreamFormat.cdRate, StreamFormat.dvdRate, 96_000.0]
        let cases: [(DSPToneKind, Double, Double, Double)] = [
            (.highCut, 16_000, 0, 1.2),
            (.highCut, 16_000, 0, 0.707),
            (.highCut, 16_000, 0, 0.4),
            (.peak, 16_000, 6, 1),
            (.peak, 16_000, -6, 1),
        ]
        for fs in rates {
            let nyquist = fs / 2
            for item in cases {
                let f0 = min(item.1, nyquist * 0.90)
                let cookbook = DSPToneBand(enabled: true, kind: item.0, frequency: f0, gainDb: item.2, q: item.3, topology: .cookbook)
                let bandM = DSPToneBand(
                    enabled: true, kind: item.0, frequency: f0, gainDb: item.2, q: item.3, topology: .analogMatched
                )
                guard let rbj = DSPToneSOS.make(band: cookbook, sampleRate: fs),
                      let am = DSPToneSOS.make(band: bandM, sampleRate: fs)
                else {
                    Issue.record("sos \(item) @ \(fs)")
                    return
                }
                let w0 = 2 * .pi * f0 / fs
                let analogNy: Double
                switch item.0 {
                case .highCut:
                    analogNy = DSPToneSOS.analogLowpassMag(omega: .pi, omega0: w0, q: item.3)
                case .peak:
                    analogNy = DSPToneSOS.analogPeakMag(
                        omega: .pi, omega0: w0, q: item.3, gainLinear: pow(10, item.2 / 20)
                    )
                default:
                    continue
                }
                func errDb(_ sos: DSPToneSOS) -> Double {
                    abs(20 * log10(max(sos.magnitude(atHz: nyquist, sampleRate: fs), 1e-12)) - 20 * log10(max(analogNy, 1e-12)))
                }
                #expect(errDb(am) <= errDb(rbj) + 0.05, "\(item.0) \(f0) Q=\(item.3) @ \(fs)")
            }
        }
    }

    @Test func analogMatchedDesignsAreJuryStable() {
        let fs = StreamFormat.cdRate
        let kinds = DSPToneKind.allCases
        let freqs = [40.0, 1_000.0, 16_000.0]
        let qs = [0.4, 0.707, 1.2, 4.0]
        let gains = [-6.0, 0.0, 6.0]
        for kind in kinds {
            for f0 in freqs {
                for q in qs {
                    for g in kind.usesGain ? gains : [0.0] {
                        let band = DSPToneBand(enabled: true, kind: kind, frequency: f0, gainDb: g, q: q, topology: .analogMatched)
                        guard let sos = DSPToneSOS.make(band: band, sampleRate: fs) else { continue }
                        #expect(abs(sos.a2) < 1, "\(kind) \(f0) Q=\(q) G=\(g) a2")
                        #expect(abs(sos.a1) < 1 + sos.a2, "\(kind) \(f0) Q=\(q) G=\(g) a1")
                        #expect(abs(sos.b0) + 1e-12 >= abs(sos.b2), "\(kind) \(f0) Q=\(q) G=\(g) |b0|≥|b2|")
                        #expect(sos.b0 + sos.b2 + 1e-12 >= abs(sos.b1), "\(kind) \(f0) Q=\(q) G=\(g) b0+b2≥|b1|")
                    }
                }
            }
        }
    }

    @Test func flattenKeepsAnalogMatchedTopology() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5].gainDb = 6
        #expect(curve.bands[5].topology == .analogMatched)
        curve = curve.flattened()
        #expect(curve.bands[5].topology == .analogMatched)
        #expect(curve.bands[5].gainDb == 0)
        #expect(abs((curve.bands[5].frequency) - 1_000) <= 0.1)
    }

    @Test func graphicEQFlattenRestoresAnalogMatchedGrid() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.graphicNodes = [
            DSPToneGraphicNode(hz: 100, db: 2),
            DSPToneGraphicNode(hz: 8_000, db: -1.5),
        ]
        #expect(curve.usesGraphicEQ)
        let flat = curve.flattened()
        #expect(!(flat.usesGraphicEQ))
        #expect(flat.bands.allSatisfy { $0.topology == .analogMatched })
        #expect(flat.bands.count == DSPToneCurve.defaultSlotCount)
    }
}
