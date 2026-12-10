import Foundation
@testable import Quantap

struct SpectrumGPUVertex: Equatable, Sendable {
    var x: Float
    var y: Float
    var r: Float
    var g: Float
    var b: Float
    var a: Float

    init(x: Float, y: Float, color: SIMD4<Float>) {
        self.x = x
        self.y = y
        r = color.x
        g = color.y
        b = color.z
        a = color.w
    }
}

struct SpectrumGPULane: Equatable {
    var bins: [Float]
    var sampleRate: Double
    var fftSize: Int
    var floorDb: Double
    var ceilDb: Double
    var color: SIMD4<Float>
    var fill: Bool
    /// Optional Y floor for under-trace fill so the fill stops at the grid bit mark.
    var fillFloorDb: Double?
    /// Below-zero stroke color; `nil` uses `color` unless `signed` is true (which hides below-zero).
    var negative: SIMD4<Float>?
    var positive: Bool = true
    var signed: Bool = false

    var resolvedFillFloorDb: Double {
        fillFloorDb ?? floorDb
    }
}

struct SpectrumGPUDraw: Equatable, Sendable {
    var fill: [SpectrumGPUVertex]
    var stroke: [SpectrumGPUVertex]
    var negativeStroke: [SpectrumGPUVertex]

    var isEmpty: Bool {
        fill.isEmpty && stroke.isEmpty && negativeStroke.isEmpty
    }
}

enum SpectrumGPUMesh {
    /// Maps `t` in `[0, 1]` and dB to plot coordinates with `y` growing downward from `ceilDb`.
    static func point(
        t: Double,
        db: Double,
        width: Double,
        height: Double,
        floorDb: Double,
        ceilDb: Double
    ) -> (x: Double, y: Double) {
        let span = max(ceilDb - floorDb, 1)
        var clamped = db
        if !clamped.isFinite { clamped = floorDb }
        clamped = min(ceilDb, max(floorDb, clamped))
        let x = (t.isFinite ? min(1, max(0, t)) : 0) * max(width, 0)
        let y = (1 - (clamped - floorDb) / span) * max(height, 0)
        return (x, y)
    }

    static func fillStrip(
        samples: [SpectrumTraceCurve.Sample],
        width: Double,
        height: Double,
        floorDb: Double,
        ceilDb: Double,
        color: SIMD4<Float>,
        scale: Double,
        fillFloorDb: Double? = nil
    ) -> [SpectrumGPUVertex] {
        guard samples.count > 1, width > 1, height > 1, scale > 0 else { return [] }
        let paint = SpectrumGPUMesh.fill(of: color)
        let span = max(ceilDb - floorDb, 1)
        let fillFloor = fillFloorDb ?? floorDb
        let clampedFill = min(ceilDb, max(floorDb, fillFloor.isFinite ? fillFloor : floorDb))
        let bottom = (1 - (clampedFill - floorDb) / span) * max(height, 0) * scale
        var verts: [SpectrumGPUVertex] = []
        verts.reserveCapacity((samples.count - 1) * 6)
        for i in 0..<samples.count - 1 {
            if !samples[i].db.isFinite || !samples[i + 1].db.isFinite { continue }
            let a = placed(samples[i], width: width, height: height, floorDb: floorDb, ceilDb: ceilDb, scale: scale)
            let b = placed(samples[i + 1], width: width, height: height, floorDb: floorDb, ceilDb: ceilDb, scale: scale)
            verts.append(SpectrumGPUVertex(x: a.x, y: a.y, color: paint))
            verts.append(SpectrumGPUVertex(x: a.x, y: Float(bottom), color: paint))
            verts.append(SpectrumGPUVertex(x: b.x, y: b.y, color: paint))
            verts.append(SpectrumGPUVertex(x: a.x, y: Float(bottom), color: paint))
            verts.append(SpectrumGPUVertex(x: b.x, y: Float(bottom), color: paint))
            verts.append(SpectrumGPUVertex(x: b.x, y: b.y, color: paint))
        }
        return verts
    }

    static func strokeQuads(
        samples: [SpectrumTraceCurve.Sample],
        width: Double,
        height: Double,
        floorDb: Double,
        ceilDb: Double,
        color: SIMD4<Float>,
        scale: Double,
        halfWidth: Double
    ) -> [SpectrumGPUVertex] {
        guard samples.count > 1, width > 1, height > 1, scale > 0, halfWidth > 0 else { return [] }
        var verts: [SpectrumGPUVertex] = []
        verts.reserveCapacity((samples.count - 1) * 6)
        for i in 0..<samples.count - 1 {
            if !samples[i].db.isFinite || !samples[i + 1].db.isFinite { continue }
            let a = placed(samples[i], width: width, height: height, floorDb: floorDb, ceilDb: ceilDb, scale: scale)
            let b = placed(samples[i + 1], width: width, height: height, floorDb: floorDb, ceilDb: ceilDb, scale: scale)
            let dx = Double(b.x - a.x)
            let dy = Double(b.y - a.y)
            let len = (dx * dx + dy * dy).squareRoot()
            if !(len > 0) { continue }
            let nx = Float(-dy / len * halfWidth)
            let ny = Float(dx / len * halfWidth)
            let a0 = SpectrumGPUVertex(x: a.x + nx, y: a.y + ny, color: color)
            let a1 = SpectrumGPUVertex(x: a.x - nx, y: a.y - ny, color: color)
            let b0 = SpectrumGPUVertex(x: b.x + nx, y: b.y + ny, color: color)
            let b1 = SpectrumGPUVertex(x: b.x - nx, y: b.y - ny, color: color)
            verts.append(contentsOf: [a0, a1, b0, a1, b1, b0])
        }
        return verts
    }

    static func draw(
        samples: [SpectrumTraceCurve.Sample],
        width: Double,
        height: Double,
        floorDb: Double,
        ceilDb: Double,
        color: SIMD4<Float>,
        fill: Bool,
        negative: SIMD4<Float>?,
        positive: Bool = true,
        signed: Bool = false,
        scale: Double,
        fillFloorDb: Double? = nil
    ) -> SpectrumGPUDraw {
        let half = 0.7 * scale
        if signed || negative != nil || !positive {
            guard samples.count > 1, width > 1, height > 1, scale > 0, half > 0 else {
                return SpectrumGPUDraw(fill: [], stroke: [], negativeStroke: [])
            }
            var posVerts: [SpectrumGPUVertex] = []
            var negVerts: [SpectrumGPUVertex] = []
            if positive { posVerts.reserveCapacity(samples.count * 6) }
            if negative != nil { negVerts.reserveCapacity(samples.count * 6) }
            for i in 0..<samples.count - 1 {
                let s0 = samples[i]
                let s1 = samples[i + 1]
                let p0 = s0.db >= 0
                let p1 = s1.db >= 0
                guard p0 == p1, s0.db.isFinite, s1.db.isFinite else { continue }
                if p0 {
                    guard positive else { continue }
                } else {
                    guard negative != nil else { continue }
                }
                let a = placed(s0, width: width, height: height, floorDb: floorDb, ceilDb: ceilDb, scale: scale)
                let b = placed(s1, width: width, height: height, floorDb: floorDb, ceilDb: ceilDb, scale: scale)
                let dx = Double(b.x - a.x)
                let dy = Double(b.y - a.y)
                let len = (dx * dx + dy * dy).squareRoot()
                if !(len > 0) { continue }
                let nx = Float(-dy / len * half)
                let ny = Float(dx / len * half)
                let col = p0 ? color : negative!
                let a0 = SpectrumGPUVertex(x: a.x + nx, y: a.y + ny, color: col)
                let a1 = SpectrumGPUVertex(x: a.x - nx, y: a.y - ny, color: col)
                let b0 = SpectrumGPUVertex(x: b.x + nx, y: b.y + ny, color: col)
                let b1 = SpectrumGPUVertex(x: b.x - nx, y: b.y - ny, color: col)
                if p0 {
                    posVerts.append(contentsOf: [a0, a1, b0, a1, b1, b0])
                } else {
                    negVerts.append(contentsOf: [a0, a1, b0, a1, b1, b0])
                }
            }
            return SpectrumGPUDraw(fill: [], stroke: posVerts, negativeStroke: negVerts)
        }
        return SpectrumGPUDraw(
            fill: fill
                ? fillStrip(
                    samples: samples,
                    width: width,
                    height: height,
                    floorDb: floorDb,
                    ceilDb: ceilDb,
                    color: color,
                    scale: scale,
                    fillFloorDb: fillFloorDb
                )
                : [],
            stroke: strokeQuads(
                samples: samples,
                width: width,
                height: height,
                floorDb: floorDb,
                ceilDb: ceilDb,
                color: color,
                scale: scale,
                halfWidth: half
            ),
            negativeStroke: []
        )
    }

    private static func placed(
        _ sample: SpectrumTraceCurve.Sample,
        width: Double,
        height: Double,
        floorDb: Double,
        ceilDb: Double,
        scale: Double
    ) -> (x: Float, y: Float) {
        let p = point(t: sample.t, db: sample.db, width: width, height: height, floorDb: floorDb, ceilDb: ceilDb)
        return (Float(p.x * scale), Float(p.y * scale))
    }

    static func signedRuns(
        _ samples: [SpectrumTraceCurve.Sample]
    ) -> (positive: [SpectrumTraceCurve.Sample], negative: [SpectrumTraceCurve.Sample]) {
        var positive: [SpectrumTraceCurve.Sample] = []
        var negative: [SpectrumTraceCurve.Sample] = []
        var run: [SpectrumTraceCurve.Sample] = []
        var runPositive = true
        func flush() {
            guard run.count > 1 else {
                run.removeAll(keepingCapacity: true)
                return
            }
            if runPositive {
                positive.append(contentsOf: run)
            } else {
                negative.append(contentsOf: run)
            }
            run.removeAll(keepingCapacity: true)
        }
        for sample in samples {
            let above = sample.db >= 0
            if run.isEmpty {
                runPositive = above
            } else if above != runPositive {
                flush()
                runPositive = above
            }
            run.append(sample)
        }
        flush()
        return (positive, negative)
    }
}

extension SpectrumGPUMesh {
    static func gpuColor(_ id: Int32) -> SIMD4<Float> {
        let c = quantap_spectrum_gpu_color(id)
        return SIMD4(c.r, c.g, c.b, c.a)
    }

    static var blue: SIMD4<Float> {
        gpuColor(Int32(quantapSpectrumGPUColorBlue))
    }

    static var teal: SIMD4<Float> {
        gpuColor(Int32(quantapSpectrumGPUColorTeal))
    }

    static var tealSolid: SIMD4<Float> {
        gpuColor(Int32(quantapSpectrumGPUColorTealSolid))
    }

    static var tealFaint: SIMD4<Float> {
        gpuColor(Int32(quantapSpectrumGPUColorTealFaint))
    }

    static var orange: SIMD4<Float> {
        gpuColor(Int32(quantapSpectrumGPUColorOrange))
    }

    static var orangeSolid: SIMD4<Float> {
        gpuColor(Int32(quantapSpectrumGPUColorOrangeSolid))
    }

    static var purple: SIMD4<Float> {
        gpuColor(Int32(quantapSpectrumGPUColorPurple))
    }

    static var indigo: SIMD4<Float> {
        gpuColor(Int32(quantapSpectrumGPUColorIndigo))
    }

    static var pink: SIMD4<Float> {
        gpuColor(Int32(quantapSpectrumGPUColorPink))
    }

    static var shaped: SIMD4<Float> {
        gpuColor(Int32(quantapSpectrumGPUColorShaped))
    }

    static func fill(of color: SIMD4<Float>) -> SIMD4<Float> {
        let c = quantap_spectrum_gpu_fill(color.x, color.y, color.z)
        return SIMD4(c.r, c.g, c.b, c.a)
    }
}
