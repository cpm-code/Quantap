import Foundation
import QuantapCore

enum DSPToneResponse {
    private struct TraceCacheKey: Equatable, Hashable, Sendable {
        // periphery:ignore - cache key field read by synthesized Equatable/Hashable
        var curve: DSPToneCurve
        // periphery:ignore - cache key field read by synthesized Equatable/Hashable
        var sampleRateBits: UInt64
        // periphery:ignore - cache key field read by synthesized Equatable/Hashable
        var minHzBits: UInt64
        // periphery:ignore - cache key field read by synthesized Equatable/Hashable
        var maxHzBits: UInt64
        // periphery:ignore - cache key field read by synthesized Equatable/Hashable
        var count: Int
    }

    private struct TraceEntry: Sendable {
        var points: [(hz: Double, db: Double)]
        var meanDb: Double
    }

    private static let traceCache = LockedBoundedCache<TraceCacheKey, TraceEntry>(capacity: 24)

    static func clearTraceCache() {
        traceCache.removeAll()
    }

    private static func evaluate(
        spec: UnsafePointer<QuantapToneSpec>,
        sampleRate: Double,
        minHz: Double = 0,
        maxHz: Double = 0,
        count: Int32 = 0,
        singleHz: Double = 0,
        outHz: UnsafeMutablePointer<Double>? = nil,
        outDb: UnsafeMutablePointer<Double>? = nil,
        outCap: Int32 = 0
    ) -> QuantapToneMagnitudeResult {
        var result = QuantapToneMagnitudeResult()
        quantap_tone_spec_evaluate_magnitude(
            spec,
            sampleRate,
            minHz,
            maxHz,
            count,
            singleHz,
            outHz,
            outDb,
            outCap,
            &result
        )
        return result
    }

    static func magnitudeDb(_ curve: DSPToneCurve, sampleRate: Double, atHz frequency: Double) -> Double {
        curve.withQuantapToneSpec { spec in
            evaluate(spec: spec, sampleRate: sampleRate, singleHz: frequency).pointDb
        }
    }

    private static func computeTrace(
        _ curve: DSPToneCurve,
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        count: Int
    ) -> TraceEntry {
        let steps = max(count, 2)
        let points = steps + 1
        var hzOut = [Double](repeating: 0, count: points)
        var dbOut = [Double](repeating: 0, count: points)
        let result = curve.withQuantapToneSpec { spec in
            hzOut.withUnsafeMutableBufferPointer { hzBuf in
                dbOut.withUnsafeMutableBufferPointer { dbBuf in
                    evaluate(
                        spec: spec,
                        sampleRate: sampleRate,
                        minHz: minHz,
                        maxHz: maxHz,
                        count: Int32(clamping: steps),
                        outHz: hzBuf.baseAddress,
                        outDb: dbBuf.baseAddress,
                        outCap: Int32(clamping: points)
                    )
                }
            }
        }
        let take = max(Int(result.traceWritten), 0)
        return TraceEntry(
            points: (0..<take).map { (hzOut[$0], dbOut[$0]) },
            meanDb: result.meanDb
        )
    }

    private static func cachedTrace(
        _ curve: DSPToneCurve,
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        count: Int
    ) -> TraceEntry {
        if sampleRate.isFinite, minHz.isFinite, maxHz.isFinite, count > 0 {
            let key = TraceCacheKey(
                curve: curve,
                sampleRateBits: sampleRate.bitPattern,
                minHzBits: minHz.bitPattern,
                maxHzBits: maxHz.bitPattern,
                count: count
            )
            if let cached = traceCache.value(for: key) {
                return cached
            }
            let built = computeTrace(curve, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz, count: count)
            traceCache.store(built, for: key)
            return built
        }
        return computeTrace(curve, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz, count: count)
    }

    static func magnitudeTrace(
        _ curve: DSPToneCurve,
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        count: Int
    ) -> [(hz: Double, db: Double)] {
        cachedTrace(curve, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz, count: count).points
    }

    /// Mean power of the log-spaced magnitude, in dB versus a flat bypass.
    static func meanLevelDb(
        _ curve: DSPToneCurve,
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        count: Int = 160
    ) -> Double {
        cachedTrace(curve, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz, count: count).meanDb
    }

    static func peakMagnitude(
        _ curve: DSPToneCurve,
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        count: Int = 160
    ) -> (hz: Double, db: Double) {
        let result = curve.withQuantapToneSpec { spec in
            evaluate(
                spec: spec,
                sampleRate: sampleRate,
                minHz: minHz,
                maxHz: maxHz,
                count: Int32(clamping: max(count, 2))
            )
        }
        return (result.peakHz, result.peakDb)
    }

    static func convolutionPeakMagnitudeDb(
        ir: [Double],
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        count: Int = 512
    ) -> Double {
        ir.withUnsafeBufferPointer { leftBuf in
            var spec = QuantapToneSpec(
                on: 1,
                trimDb: 0,
                linearPhase: 1,
                bands: nil,
                bandCount: 0,
                nodes: nil,
                nodeCount: 0,
                hasConvolution: 1,
                irSampleRate: sampleRate,
                irLeft: leftBuf.baseAddress,
                irRight: nil,
                irTapCount: Int32(clamping: leftBuf.count),
                tiltDb: 0,
                bassDb: 0,
                trebleDb: 0
            )
            return withUnsafePointer(to: &spec) { ptr in
                evaluate(
                    spec: ptr,
                    sampleRate: sampleRate,
                    minHz: minHz,
                    maxHz: maxHz,
                    count: Int32(clamping: max(count, 2))
                ).peakDb
            }
        }
    }
}
