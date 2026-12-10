import Foundation
@testable import Quantap

/// The Swift lane choice and mesh the analyser drew with before the native trace build. Kept as the
/// reference the native build must match vertex for vertex.
extension SpectrumGPUTrace {
    static func lanes(
        frame: SpectrumFrame,
        mode: SpectrumMode,
        deltaPlot: Bool,
        fMin: Double = SpectrumMode.minDisplayHz,
        fMax: Double = 20_000,
        pixels: Int = 800
    ) -> [SpectrumGPULane] {
        if deltaPlot {
            let above = mode.showsDelta(.above)
            let below = mode.showsDelta(.below)
            guard !frame.delta.db.isEmpty, above || below else { return [] }
            return [
                SpectrumGPULane(
                    bins: frame.delta.db,
                    sampleRate: frame.delta.sampleRate,
                    fftSize: frame.delta.fftSize,
                    floorDb: SpectrumDelta.floorDb,
                    ceilDb: SpectrumDelta.ceilingDb,
                    color: SpectrumGPUMesh.tealSolid,
                    fill: false,
                    negative: below ? SpectrumGPUMesh.orangeSolid : nil,
                    positive: above,
                    signed: true
                ),
            ]
        }
        let floorDb = mode.plotFloorDb(gridBits: frame.sourceOutBits)
        let ceilDb = mode.metering.ceilingDb
        let fillFloorDb = SpectrumBitFloor.fillFloorDb(plotFloor: floorDb, gridBits: frame.sourceOutBits, ceiling: ceilDb)
        let px = max(pixels, 1)
        func pipeDisplay(_ pipe: SpectrumLane) -> SpectrumLane {
            let mixRef = frame.tap.db.isEmpty ? pipe : pipe.hzAligned(onto: frame.tap)
            return SpectrumDisplayBinning.displayLane(pipe: pipe, mix: mixRef, fMin: fMin, fMax: fMax, pixels: px)
        }
        var lanes: [SpectrumGPULane] = []
        func add(
            _ lane: SpectrumLane,
            color: SIMD4<Float>,
            fill: Bool,
            negative: SIMD4<Float>? = nil
        ) {
            guard lane.db.count > 4 else { return }
            lanes.append(
                SpectrumGPULane(
                    bins: lane.db,
                    sampleRate: lane.sampleRate,
                    fftSize: lane.fftSize,
                    floorDb: floorDb,
                    ceilDb: ceilDb,
                    color: color,
                    fill: fill,
                    fillFloorDb: fill ? fillFloorDb : nil,
                    negative: negative
                )
            )
        }
        if mode.shows(.bypassHold) {
            add(frame.bypassHold, color: SpectrumGPUMesh.purple, fill: false)
        }
        if mode.shows(.tone) {
            add(frame.tone, color: SpectrumGPUMesh.indigo, fill: false)
        }
        if mode.shows(.soloDelta) {
            add(frame.soloDelta, color: SpectrumGPUMesh.pink, fill: false)
        }
        if mode.shows(.underlay), mode.channel.drawsUnderlay {
            add(frame.underlay, color: SpectrumGPUMesh.tealFaint, fill: false)
        }
        if mode.shows(.peak), frame.tap.dbSecondary.count > 4 {
            add(
                SpectrumLane(
                    db: frame.tap.dbSecondary,
                    dbSecondary: [],
                    sampleRate: frame.tap.sampleRate,
                    fftSize: frame.tap.fftSize
                ),
                color: SpectrumGPUMesh.orange,
                fill: false
            )
        }
        if mode.shows(.dsp) {
            add(pipeDisplay(frame.dsp), color: SpectrumGPUMesh.teal, fill: false)
        }
        if mode.shows(.shaped) {
            add(
                SpectrumDisplayBinning.shapedDisplayLane(
                    shaped: frame.shaped,
                    shapedPipe: frame.shapedPipe,
                    mix: frame.tap,
                    fMin: fMin,
                    fMax: fMax,
                    pixels: px
                ),
                color: SpectrumGPUMesh.shaped,
                fill: false
            )
        }
        if mode.shows(.tap) {
            add(frame.tap, color: SpectrumGPUMesh.blue, fill: true)
        }
        return lanes
    }

    static func draw(
        lane: SpectrumGPULane,
        map: SpectrumTraceColumnMap,
        plotWidth: Double,
        plotHeight: Double,
        scale: Double
    ) -> SpectrumGPUDraw {
        let samples = SpectrumTraceCurve.samples(bins: lane.bins, map: map)
        return SpectrumGPUMesh.draw(
            samples: samples,
            width: plotWidth,
            height: plotHeight,
            floorDb: lane.floorDb,
            ceilDb: lane.ceilDb,
            color: lane.color,
            fill: lane.fill,
            negative: lane.negative,
            positive: lane.positive,
            signed: lane.signed,
            scale: scale,
            fillFloorDb: lane.resolvedFillFloorDb
        )
    }
}

/// Reduces uniform-Hz FFT bins to one peak per log-frequency pixel column with monotone cubic interpolation.
enum SpectrumTraceCurve {
    struct Sample: Equatable {
        var t: Double
        var db: Double
    }

    static func samples(bins: [Float], map: SpectrumTraceColumnMap) -> [Sample] {
        let pixels = map.key.pixels
        guard pixels > 0, map.key.binCount == bins.count, map.column.count == bins.count else {
            return []
        }
        return withUnsafeTemporaryAllocation(of: Double.self, capacity: pixels * 2) { scratch in
            let tBase = scratch.baseAddress!
            let dbBase = tBase + pixels
            let count = bins.withUnsafeBufferPointer { binBuf in
                map.column.withUnsafeBufferPointer { colBuf in
                    let hold = quantap_spectrum_trace_hold_edges(map.key.sampleRate, map.key.fMax)
                    return Int(
                        quantap_spectrum_trace_curve_samples(
                            binBuf.baseAddress,
                            colBuf.baseAddress,
                            Int32(binBuf.count),
                            Int32(pixels),
                            SpectrumMode.floorDb,
                            tBase,
                            dbBase,
                            Int32(pixels),
                            Int32(hold)
                        )
                    )
                }
            }
            guard count > 0 else { return [] }
            return [Sample](unsafeUninitializedCapacity: count) { outBuf, initialized in
                for i in 0..<count {
                    outBuf[i] = Sample(t: tBase[i], db: dbBase[i])
                }
                initialized = count
            }
        }
    }
}

/// Maps each FFT bin to a pixel column, or `-1` when outside `[fMin, fMax]`.
struct SpectrumTraceColumnMap: Equatable {
    struct Key: Equatable {
        var binCount: Int
        var fftSize: Int
        var pixels: Int
        var sampleRate: Double
        var fMin: Double
        var fMax: Double
    }

    let key: Key
    let column: [Int32]

    static func build(_ key: Key) -> SpectrumTraceColumnMap {
        guard key.pixels > 0, key.fftSize > 0, key.sampleRate >= StreamFormat.minRate, key.binCount > 1 else {
            return SpectrumTraceColumnMap(key: key, column: [])
        }
        let column = [Int32](unsafeUninitializedCapacity: key.binCount) { buf, initializedCount in
            quantap_spectrum_trace_build_column_map(
                Int32(key.binCount),
                Int32(key.fftSize),
                Int32(key.pixels),
                key.sampleRate,
                key.fMin,
                key.fMax,
                buf.baseAddress
            )
            initializedCount = key.binCount
        }
        return SpectrumTraceColumnMap(key: key, column: column)
    }
}
