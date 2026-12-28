import Foundation
@testable import Quantap

extension VUMeterGPUVertex {
    init(x: Float, y: Float, color: SIMD4<Float>) {
        self.init(x: x, y: y, r: color.x, g: color.y, b: color.z, a: color.w)
    }
}

extension VUMeterGPUTone {
    private func paint() -> QuantapVUMeterGPUTonePresentation {
        var out = QuantapVUMeterGPUTonePresentation()
        quantap_vu_meter_gpu_tone_presentation(Int32(rawValue), &out)
        return out
    }

    var color: SIMD4<Float> {
        let p = paint()
        return SIMD4(p.r, p.g, p.b, p.a)
    }

    var peakColor: SIMD4<Float> {
        let p = paint()
        return SIMD4(p.peakR, p.peakG, p.peakB, p.peakA)
    }
}

extension VUMeterGPUMesh {
    /// Array form of `write(_:into:byteCapacity:)` for tests.
    static func bars(
        left: Float,
        right: Float,
        holdLeft: Float,
        holdRight: Float,
        trackL: Track,
        trackR: Track,
        scale: Double,
        floor: Double = VUMeterGPUMesh.minDB,
        ceiling: Double = 0
    ) -> [VUMeterGPUVertex] {
        let input = QuantapVUMeterBarsIn(
            left: left, right: right, holdLeft: holdLeft, holdRight: holdRight,
            trackL: trackL, trackR: trackR, scale: scale, floor: floor, ceiling: ceiling
        )
        var verts = [VUMeterGPUVertex](repeating: VUMeterGPUVertex(), count: Int(quantapVUMeterBarsMaxVertices))
        let count = verts.withUnsafeMutableBytes { raw in
            raw.baseAddress.map { write(input, into: $0, byteCapacity: raw.count) } ?? 0
        }
        verts.removeSubrange(count...)
        return verts
    }

    static func db(from level: Float) -> Double {
        quantap_vu_gpu_db(level)
    }

    static func fraction(db: Double, floor: Double = -60, ceiling: Double = 0) -> Double {
        quantap_vu_gpu_fraction(db, floor, ceiling)
    }

    static func fillWidth(
        level: Float,
        trackWidth: Double,
        floor: Double = -60,
        ceiling: Double = 0
    ) -> Double {
        quantap_vu_gpu_fill_width(level, trackWidth, floor, ceiling)
    }

    /// The Swift mesh the native `quantap_vu_meter_build_bars` replaced; kept as its reference.
    static func swiftBars(
        left: Float,
        right: Float,
        holdLeft: Float,
        holdRight: Float,
        trackL: Track,
        trackR: Track,
        scale: Double,
        floor: Double = VUMeterGPUMesh.minDB,
        ceiling: Double = 0
    ) -> [VUMeterGPUVertex] {
        guard scale > 0 else { return [] }
        var verts: [VUMeterGPUVertex] = []
        verts.reserveCapacity(24)
        appendFill(into: &verts, level: left, hold: holdLeft, track: trackL, scale: scale, floor: floor, ceiling: ceiling)
        appendFill(into: &verts, level: right, hold: holdRight, track: trackR, scale: scale, floor: floor, ceiling: ceiling)
        return verts
    }

    static func rect(
        x: Double,
        y: Double,
        width: Double,
        height: Double,
        color: SIMD4<Float>,
        scale: Double
    ) -> [VUMeterGPUVertex] {
        var verts: [VUMeterGPUVertex] = []
        verts.reserveCapacity(6)
        appendRect(into: &verts, x: x, y: y, width: width, height: height, color: color, scale: scale)
        return verts
    }

    static func appendRect(
        into verts: inout [VUMeterGPUVertex],
        x: Double,
        y: Double,
        width: Double,
        height: Double,
        color: SIMD4<Float>,
        scale: Double
    ) {
        appendAxisRect(into: &verts, x: x, y: y, width: width, height: height, color: color, scale: scale)
    }

    fileprivate static func appendAxisRect(
        into verts: inout [VUMeterGPUVertex],
        x: Double,
        y: Double,
        width: Double,
        height: Double,
        color: SIMD4<Float>,
        scale: Double
    ) {
        guard width > 0, height > 0, scale > 0 else { return }
        let x0 = Float(x * scale)
        let y0 = Float(y * scale)
        let x1 = Float((x + width) * scale)
        let y1 = Float((y + height) * scale)
        verts.append(VUMeterGPUVertex(x: x0, y: y0, color: color))
        verts.append(VUMeterGPUVertex(x: x0, y: y1, color: color))
        verts.append(VUMeterGPUVertex(x: x1, y: y0, color: color))
        verts.append(VUMeterGPUVertex(x: x0, y: y1, color: color))
        verts.append(VUMeterGPUVertex(x: x1, y: y1, color: color))
        verts.append(VUMeterGPUVertex(x: x1, y: y0, color: color))
    }

    fileprivate static func appendFill(
        into verts: inout [VUMeterGPUVertex],
        level: Float,
        hold: Float,
        track: Track,
        scale: Double,
        floor: Double,
        ceiling: Double
    ) {
        guard track.width > 1, track.height > 0 else { return }
        let db = VUMeterGPUMesh.db(from: level)
        let tone = VUMeterGPUTone.tone(db: db)
        let width = VUMeterGPUMesh.fillWidth(level: level, trackWidth: track.width, floor: floor, ceiling: ceiling)
        appendRect(into: &verts, x: track.x, y: track.y, width: width, height: track.height, color: tone.color, scale: scale)
        guard hold > VUMeterGPUMesh.meterSilence, track.width > 4 else { return }
        let holdDB = VUMeterGPUMesh.db(from: hold)
        let holdTone = VUMeterGPUTone.tone(db: holdDB)
        let peakWidth = holdDB.isFinite && holdDB > -1 ? 3.0 : 2.0
        let holdX = track.x + track.width * VUMeterGPUMesh.fraction(
            db: holdDB,
            floor: floor,
            ceiling: ceiling
        )
        let x = max(track.x, min(track.x + track.width - peakWidth, holdX - peakWidth * 0.5))
        appendRect(into: &verts, x: x, y: track.y, width: peakWidth, height: track.height, color: holdTone.peakColor, scale: scale)
    }
}

extension FillBarMesh {
    static let track = SIMD4<Float>(0.55, 0.55, 0.58, 0.18)

    /// The Swift mesh the native `quantap_fill_bar_build` replaced; kept as its reference.
    static func swiftTriangles(
        lanes: [FillBarLane],
        bounds: CGSize,
        scale: Double
    ) -> [VUMeterGPUVertex] {
        guard scale > 0, bounds.width > 1, bounds.height > 1, !lanes.isEmpty else { return [] }
        let inset = 3.0
        let width = Double(bounds.width) - inset * 2
        let height = Double(bounds.height)
        guard width > 1 else { return [] }
        let gap = lanes.count > 1 ? 2.0 : 0
        let laneH = max(2, (height - gap * Double(lanes.count - 1)) / Double(lanes.count))
        var verts: [VUMeterGPUVertex] = []
        for (index, lane) in lanes.enumerated() {
            let y = Double(index) * (laneH + gap)
            let track = VUMeterGPUMesh.Track(x: inset, y: y, width: width, height: laneH)
            verts.append(contentsOf: VUMeterGPUMesh.rect(
                x: track.x, y: track.y, width: track.width, height: track.height,
                color: Self.track, scale: scale
            ))
            let peak = min(1, max(0, lane.peak))
            if lane.showWait, peak > 0 {
                verts.append(contentsOf: VUMeterGPUMesh.rect(
                    x: track.x, y: track.y, width: track.width * peak, height: track.height,
                    color: lane.waitColor, scale: scale
                ))
            }
            let fill = min(1, max(0, lane.fill))
            if fill > 0 {
                verts.append(contentsOf: VUMeterGPUMesh.rect(
                    x: track.x + 1, y: track.y + 1,
                    width: max(2, track.width * fill - 2), height: max(1, track.height - 2),
                    color: lane.fillColor, scale: scale
                ))
            }
            let markX = track.x + track.width * peak
            verts.append(contentsOf: VUMeterGPUMesh.rect(
                x: markX - 0.5, y: track.y, width: 1, height: track.height,
                color: lane.marker, scale: scale
            ))
        }
        return verts
    }
}

/// The Swift live-meter ballistics the native `quantap_live_meter_ballistics_step` replaced; kept as its reference.
enum SwiftMeterBallistics {
    static func step(_ ch: inout QuantapLiveMeterChannel, instant: Float, dt: Double, now: Double) {
        ch.level = fluid(ch.level, target: instant, dt: dt)
        hold(&ch.hold, until: &ch.holdUntil, instant: instant, now: now, floor: ch.level, dt: dt)
    }

    static func fluid(_ current: Float, target: Float, dt: Double) -> Float {
        let curN = Self.meterNorm(current)
        let tgtN = Self.meterNorm(target)
        let tau = tgtN >= curN ? 0.008 : 0.22
        let alpha = 1 - exp(-dt / tau)
        let nextN = curN + (tgtN - curN) * alpha
        if nextN <= 0.0002 { return target < 0.00005 ? 0 : target }
        return Self.meterAmp(nextN)
    }

    static func meterNorm(_ level: Float) -> Double {
        let db = LevelMeterScale.db(from: level)
        let finite = db.isFinite ? db : LevelMeterScale.minDB
        return min(1, max(0, (finite - LevelMeterScale.minDB) / -LevelMeterScale.minDB))
    }

    static func meterAmp(_ norm: Double) -> Float {
        if norm <= 0 { return 0 }
        let db = LevelMeterScale.minDB + min(1, max(0, norm)) * -LevelMeterScale.minDB
        return Float(DSPAmplitude.fromDecibels(db))
    }

    static func hold(
        _ current: inout Float,
        until: inout CFTimeInterval,
        instant: Float,
        now: CFTimeInterval,
        floor: Float,
        dt: Double
    ) {
        if instant >= current {
            current = instant
            until = now + (instant >= 0.8913 ? 3.0 : 1.7)
            return
        }
        if now < until { return }
        let fall = Float(1 - exp(-dt / 0.28))
        current = max(floor, current + (instant - current) * fall)
        if current < VUMeterGPUMesh.meterSilence { current = instant }
    }
}
