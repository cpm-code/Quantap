@testable import Quantap
import Testing

/// The C++ trace build draws exactly what the Swift trace path drew: same lanes, same order,
/// same vertices, across DSP off and on at L = 2/4/8/16, Solo Δ, PEQ, Hold, shaped images,
/// underlays, the Δ pane, cold start, lanes appearing and going, NaN/inf and short lanes.
struct SpectrumTraceBuildTests {
    private struct Geometry {
        var width: Double
        var height: Double
        var scale: Double
        var fMin: Double
        var fMax: Double
    }

    private struct MapCacheKey: Hashable {
        // periphery:ignore - synthesized Hashable dictionary key for mapCache
        var binCount: Int
        // periphery:ignore - synthesized Hashable dictionary key for mapCache
        var fftSize: Int
        // periphery:ignore - synthesized Hashable dictionary key for mapCache
        var pixels: Int
        // periphery:ignore - synthesized Hashable dictionary key for mapCache
        var sampleRateBits: UInt64
        // periphery:ignore - synthesized Hashable dictionary key for mapCache
        var fMinBits: UInt64
        // periphery:ignore - synthesized Hashable dictionary key for mapCache
        var fMaxBits: UInt64
    }

    @Test func traceBuildMatchesSwiftTracePathAcrossMatrix() {
        let trace = quantap_spectrum_trace_create()
        defer { quantap_spectrum_trace_destroy(trace) }
        let store = SpectrumStore()
        var verts: [QuantapSpectrumTraceVertex] = []
        var mapCache: [MapCacheKey: SpectrumTraceColumnMap] = [:]
        var cases = 0
        var drawn = 0
        var vertexCount = 0
        var maxError: Float = 0
        var mismatches = 0
        for (index, frame) in Self.frames().enumerated() {
            var published = frame
            published.hopSeq = UInt64(index + 1)
            store.publish(published)
            let read = store.snapshot()
            for mode in Self.modes() {
                for deltaPlot in [false, true] {
                    for g in Self.geometries(read) {
                        let expected = Self.swiftVertices(read, mode: mode, deltaPlot: deltaPlot, g, mapCache: &mapCache)
                        let settings = SpectrumGPUTrace.settings(
                            mode: mode, deltaPlot: deltaPlot, fMin: g.fMin, fMax: g.fMax,
                            plotWidth: g.width, plotHeight: g.height, scale: g.scale
                        )
                        let out = store.buildTrace(trace, present: 0, settings: settings, into: &verts)
                        cases += 1
                        drawn += expected.verts.isEmpty ? 0 : 1
                        vertexCount += expected.verts.count
                        let error = Self.maxError(expected.verts, verts, Int(out.count))
                        let same = Int(out.count) == expected.verts.count && Int(out.laneCount) == expected.lanes
                        if !same || error != 0 {
                            mismatches += 1
                            if mismatches <= 5 {
                                Issue.record("frame \(index) deltaPlot \(deltaPlot) w \(g.width) zoom \(g.fMin)-\(g.fMax): C++ \(out.count) verts / \(out.laneCount) lanes, Swift \(expected.verts.count) / \(expected.lanes), max error \(error)")
                            }
                        }
                        if same { maxError = max(maxError, error) }
                    }
                }
            }
        }
        print("trace build equivalence: \(cases) cases (\(drawn) drawing), \(vertexCount) vertices, " +
            "\(mismatches) mismatches, max abs error \(maxError)")
        #expect(mismatches == 0)
        #expect(drawn > cases / 3)
    }

    private static func swiftVertices(
        _ frame: SpectrumFrame,
        mode: SpectrumMode,
        deltaPlot: Bool,
        _ g: Geometry,
        mapCache: inout [MapCacheKey: SpectrumTraceColumnMap]
    ) -> (verts: [SpectrumGPUVertex], lanes: Int) {
        let pixels = max(Int(g.width.rounded(.up)), 1)
        let lanes = SpectrumGPUTrace.lanes(frame: frame, mode: mode, deltaPlot: deltaPlot, fMin: g.fMin, fMax: g.fMax, pixels: pixels)
        var verts: [SpectrumGPUVertex] = []
        var drawnLanes = 0
        for lane in lanes {
            let fft = max(lane.fftSize, 1)
            let cacheKey = MapCacheKey(
                binCount: lane.bins.count,
                fftSize: fft,
                pixels: pixels,
                sampleRateBits: lane.sampleRate.bitPattern,
                fMinBits: g.fMin.bitPattern,
                fMaxBits: g.fMax.bitPattern
            )
            let map: SpectrumTraceColumnMap
            if let cached = mapCache[cacheKey] {
                map = cached
            } else {
                let built = SpectrumTraceColumnMap.build(
                    SpectrumTraceColumnMap.Key(
                        binCount: lane.bins.count, fftSize: fft, pixels: pixels,
                        sampleRate: lane.sampleRate, fMin: g.fMin, fMax: g.fMax
                    )
                )
                mapCache[cacheKey] = built
                map = built
            }
            let draw = SpectrumGPUTrace.draw(lane: lane, map: map, plotWidth: g.width, plotHeight: g.height, scale: g.scale)
            guard !draw.isEmpty else { continue }
            drawnLanes += 1
            verts += draw.fill + draw.negativeStroke + draw.stroke
        }
        return (verts, drawnLanes)
    }

    private static func worstField(_ worst: Float, _ x: Float, _ y: Float) -> Float {
        let d = abs(x - y)
        return d.isNaN ? .infinity : max(worst, d)
    }

    private static func maxError(_ swift: [SpectrumGPUVertex], _ cpp: [QuantapSpectrumTraceVertex], _ count: Int) -> Float {
        let limit = min(swift.count, count)
        guard limit > 0 else { return 0 }
        return swift.withUnsafeBufferPointer { sBuf in
            cpp.withUnsafeBufferPointer { cBuf in
                var worst: Float = 0
                for i in 0..<limit {
                    let a = sBuf[i]
                    let b = cBuf[i]
                    worst = worstField(worst, a.x, b.x)
                    worst = worstField(worst, a.y, b.y)
                    worst = worstField(worst, a.r, b.r)
                    worst = worstField(worst, a.g, b.g)
                    worst = worstField(worst, a.b, b.b)
                    worst = worstField(worst, a.a, b.a)
                }
                return worst
            }
        }
    }

    // MARK: - Matrix

    private static func lane(
        _ count: Int,
        rate: Double,
        fft: Int,
        seed: UInt32,
        level: Float = -40,
        secondary: Bool = false,
        signed: Bool = false,
        specials: Bool = false
    ) -> SpectrumLane {
        var state = seed &* 2_654_435_761 &+ 1
        func next() -> Float {
            state = state &* 1_664_525 &+ 1_013_904_223
            return Float(state >> 8) / Float(1 << 24)
        }
        var db = (0..<count).map { k -> Float in
            let tilt = signed ? 0 : -Float(k) / Float(max(count, 1)) * 40
            let wave = sin(Float(k) * 0.37) * (signed ? 9 : 6)
            return level + tilt + wave + (next() - 0.5) * 12
        }
        if specials, count > 40 {
            db[3] = .nan
            db[count / 2] = .infinity
            db[count / 3] = -.infinity
            for k in (count - 20)..<count {
                db[k] = -.infinity
            }
        }
        let sec = secondary ? db.map { $0.isFinite ? $0 + 3 : $0 } : []
        return SpectrumLane(db: db, dbSecondary: sec, sampleRate: rate, fftSize: fft)
    }

    private static func frames() -> [SpectrumFrame] {
        var frames: [SpectrumFrame] = [.silent]
        var tapOnly = SpectrumFrame.silent
        tapOnly.tap = lane(2_049, rate: StreamFormat.dvdRate, fft: 4_096, seed: 1, secondary: true)
        tapOnly.sourceOutBits = 24
        frames.append(tapOnly)
        var extras = tapOnly
        extras.tap = lane(1_025, rate: StreamFormat.cdRate, fft: 2_048, seed: 2, secondary: true)
        extras.tone = lane(1_025, rate: StreamFormat.cdRate, fft: 2_048, seed: 3, level: -35)
        extras.bypassHold = lane(1_025, rate: StreamFormat.cdRate, fft: 2_048, seed: 4, level: -45)
        extras.soloDelta = lane(1_025, rate: StreamFormat.cdRate, fft: 2_048, seed: 5, level: 0, signed: true)
        extras.underlay = lane(1_025, rate: StreamFormat.cdRate, fft: 2_048, seed: 6, level: 0, signed: true)
        extras.delta = lane(1_025, rate: StreamFormat.cdRate, fft: 2_048, seed: 7, level: 0, signed: true)
        extras.sourceOutBits = 16
        frames.append(extras)
        for (i, multiplier) in [2, 4, 8, 16].enumerated() {
            let pipeRate = StreamFormat.dvdRate * Double(multiplier)
            let pipeFFT = 4_096 * multiplier
            let pipeBins = pipeFFT / 2 + 1
            var dsp = extras
            dsp.tap = lane(2_049, rate: StreamFormat.dvdRate, fft: 4_096, seed: 10 + UInt32(i), secondary: true)
            dsp.dsp = lane(pipeBins, rate: pipeRate, fft: pipeFFT, seed: 20 + UInt32(i), secondary: true)
            dsp.tone = lane(pipeBins, rate: pipeRate, fft: pipeFFT, seed: 30 + UInt32(i), level: -38)
            dsp.bypassHold = lane(pipeBins, rate: pipeRate, fft: pipeFFT, seed: 40 + UInt32(i), level: -42)
            dsp.soloDelta = lane(2_049, rate: StreamFormat.dvdRate, fft: 4_096, seed: 50 + UInt32(i), level: 0, signed: true)
            dsp.shaped = lane(2_049, rate: StreamFormat.dvdRate, fft: 4_096, seed: 60 + UInt32(i), level: -70)
            dsp.shapedPipe = lane(pipeBins, rate: pipeRate, fft: pipeFFT, seed: 70 + UInt32(i), level: -80)
            dsp.underlay = lane(pipeBins, rate: pipeRate, fft: pipeFFT, seed: 80 + UInt32(i), level: 0, signed: true)
            dsp.delta = lane(2_049, rate: StreamFormat.dvdRate, fft: 4_096, seed: 90 + UInt32(i), level: 0, signed: true)
            dsp.dspLive = true
            dsp.dspPipeSampleRate = pipeRate
            dsp.sourceOutBits = [0, 16, 24, 24][i]
            frames.append(dsp)
        }
        var coarse = frames[4]
        coarse.dsp = lane(2_049, rate: 192_000, fft: 4_096, seed: 100, secondary: true)
        coarse.shapedPipe = lane(2_049, rate: 192_000, fft: 4_096, seed: 101, level: -80)
        frames.append(coarse)
        var specials = frames[4]
        specials.tap = lane(2_049, rate: StreamFormat.dvdRate, fft: 4_096, seed: 110, secondary: true, specials: true)
        specials.dsp = lane(8_193, rate: 192_000, fft: 16_384, seed: 111, secondary: true, specials: true)
        specials.delta = lane(2_049, rate: StreamFormat.dvdRate, fft: 4_096, seed: 112, level: 0, signed: true, specials: true)
        specials.soloDelta = lane(2_049, rate: StreamFormat.dvdRate, fft: 4_096, seed: 113, level: 0, signed: true, specials: true)
        frames.append(specials)
        var noSource = frames[4]
        noSource.tap = .silent
        frames.append(noSource)
        var noDSP = frames[4]
        noDSP.dsp = .silent
        noDSP.shapedPipe = .silent
        frames.append(noDSP)
        var noShaped = frames[5]
        noShaped.shaped = .silent
        frames.append(noShaped)
        var short = SpectrumFrame.silent
        for (i, n) in [1, 3, 4, 5].enumerated() {
            let l = lane(n, rate: StreamFormat.dvdRate, fft: max((n - 1) * 2, 1), seed: 120 + UInt32(i), level: -20)
            switch i {
            case 0: short.delta = l
            case 1: short.tap = l
            case 2: short.dsp = l
            default: short.tone = l
            }
        }
        frames.append(short)
        frames.append(.silent)
        return frames
    }

    private static func modes() -> [SpectrumMode] {
        var modes: [SpectrumMode] = [.default]
        let floors = SpectrumPlotFloor.allCases
        let meterings = SpectrumMetering.allCases
        var i = 0
        for pass in 0..<2 {
            for channel in SpectrumChannel.allCases {
                var m = SpectrumMode.default
                m.legend = SpectrumLegend()
                m.hold = pass == 1
                m.channel = channel
                m.plotFloor = floors[i % floors.count]
                m.metering = meterings[(i / floors.count + i) % meterings.count]
                m.deltaLegend = SpectrumDeltaLegend(hidden: [[], [.above], [.below]][i % 3])
                modes.append(m)
                i += 1
            }
        }
        for item in SpectrumLegendItem.allCases {
            var m = SpectrumMode.default
            m.legend = SpectrumLegend(hidden: Set(SpectrumLegendItem.allCases.filter { $0 != item }))
            m.channel = [SpectrumChannel.left, .both][i % 2]
            m.deltaLegend = SpectrumDeltaLegend(hidden: Set(SpectrumDeltaMark.allCases))
            modes.append(m)
            i += 1
        }
        return modes
    }

    private static func geometries(_ frame: SpectrumFrame) -> [Geometry] {
        let pipeNyquist = max(frame.dsp.nyquist, frame.tap.nyquist, 24_000)
        return [
            Geometry(width: 400, height: 200, scale: 1, fMin: 20, fMax: 20_000),
            Geometry(width: 800.4, height: 240, scale: 2, fMin: 20, fMax: pipeNyquist),
            Geometry(width: 1_600, height: 300, scale: 2, fMin: 1_000, fMax: 1_020),
            Geometry(width: 1, height: 40, scale: 1, fMin: 20, fMax: 20_000),
        ]
    }
}
