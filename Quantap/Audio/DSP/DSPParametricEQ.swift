import Foundation
import QuantapCore
import Synchronization

final class DSPParametricEQ: Sendable {
    private struct Gate: Sendable {
        var targetDesign: DSPToneDesign
        var currentDesign: DSPToneDesign
        var incomingDesign: DSPToneDesign?
        var pendingDesign: DSPToneDesign?
        var adoptedDesignCount = 0
    }

    private let gate: Mutex<Gate>
    private let cppHandle: SendableOpaquePointer?
    private var cpp: OpaquePointer? {
        cppHandle?.pointer
    }

    let graphicEngine: DSPToneGraphicEngine
    var adoptedDesignCount: Int {
        gate.withLock { $0.adoptedDesignCount }
    }

    var runtime: OpaquePointer? {
        cpp
    }

    init(sampleRate: Double, curve: DSPToneCurve = .default, graphicEngine: DSPToneGraphicEngine = .live) {
        let sr = max(sampleRate, 1)
        self.graphicEngine = graphicEngine
        let design = DSPToneDesign.make(curve: curve, sampleRate: sr)
        gate = Mutex(Gate(targetDesign: design, currentDesign: design))
        let created = quantap_tone_eq_create(sr, graphicEngine == .fft ? 1 : 0)
        cppHandle = created.map(SendableOpaquePointer.init)
        push(design, to: created, cold: true)
    }

    deinit {
        quantap_tone_eq_destroy(cpp)
    }

    var curve: DSPToneCurve {
        gate.withLock { $0.targetDesign.curve }
    }

    private func toneEQStatus() -> QuantapToneStatus {
        var st = QuantapToneStatus()
        quantap_tone_eq_status(cpp, &st)
        return st
    }

    var designSampleRate: Double {
        resolvedSampleRate(fallback: gate.withLock { $0.targetDesign.sampleRate })
    }

    private func resolvedSampleRate(fallback: Double) -> Double {
        let st = toneEQStatus()
        return st.sampleRate > 0 ? st.sampleRate : fallback
    }

    var processKind: String {
        gate.withLock { $0.targetDesign.kindLabel }
    }

    var currentGraphicEngine: DSPToneGraphicEngine {
        if gate.withLock({ $0.targetDesign.graphicIR.isEmpty }) { return graphicEngine }
        let st = toneEQStatus()
        return st.graphicFFT != 0 ? .fft : .timeDomain
    }

    var isCrossfading: Bool {
        let st = toneEQStatus()
        return st.crossfading != 0
    }

    var hasPendingDesign: Bool {
        let st = toneEQStatus()
        return st.hasPending != 0
    }

    var crossfadeCount: Int {
        let st = toneEQStatus()
        return Int(st.crossfadeCount)
    }

    func adopt(curve: DSPToneCurve, sampleRate: Double? = nil) {
        if let sampleRate {
            let design = DSPToneDesign.make(curve: curve, sampleRate: max(sampleRate, 1))
            gate.withLock { g in
                g.adoptedDesignCount += 1
                move(design, into: &g)
            }
            return
        }
        let rate = designSampleRate
        adopt(design: DSPToneDesign.make(curve: curve, sampleRate: rate))
    }

    func adopt(design incoming: DSPToneDesign) {
        var design = incoming
        while true {
            let currentRate = designSampleRate
            if !design.matchesRate(currentRate) {
                design = DSPToneDesign.make(curve: design.curve.clamped(sampleRate: currentRate), sampleRate: currentRate)
            }
            let committed = gate.withLock { g -> Bool in
                let liveRate = resolvedSampleRate(fallback: g.targetDesign.sampleRate)
                if !design.matchesRate(liveRate) {
                    return false
                }
                g.adoptedDesignCount += 1
                let st = toneEQStatus()
                reconcile(&g, st)
                if st.warm == 0 {
                    g.currentDesign = design
                    g.targetDesign = design
                    g.pendingDesign = nil
                    g.incomingDesign = nil
                    push(design, to: cpp, cold: true)
                } else if g.pendingDesign == nil, g.incomingDesign == nil, g.currentDesign.curve == design.curve {
                    g.targetDesign = g.currentDesign
                } else {
                    g.pendingDesign = design
                    g.targetDesign = design
                    push(design, to: cpp, cold: false)
                }
                return true
            }
            if committed { return }
        }
    }

    func notePublishedRate(_ design: DSPToneDesign) {
        gate.withLock { g in
            g.adoptedDesignCount += 1
            g.currentDesign = design
            g.targetDesign = design
            g.pendingDesign = nil
            g.incomingDesign = nil
        }
    }

    func adoptSampleRate(_ rate: Double) {
        let sr = max(rate, 1)
        let targetCurve = gate.withLock { g -> DSPToneCurve? in
            guard !LocalDACClock.rateMatches(sr, resolvedSampleRate(fallback: g.targetDesign.sampleRate)) else {
                return nil
            }
            return g.targetDesign.curve.clamped(sampleRate: sr)
        }
        guard let targetCurve else { return }
        let design = DSPToneDesign.make(curve: targetCurve, sampleRate: sr)
        gate.withLock { g in
            guard !LocalDACClock.rateMatches(sr, resolvedSampleRate(fallback: g.targetDesign.sampleRate)) else {
                return
            }
            move(design, into: &g)
        }
    }

    func reset() {
        gate.withLock { g in
            if let incomingDesign = g.incomingDesign {
                g.currentDesign = incomingDesign
                g.incomingDesign = nil
            }
            if let pendingDesign = g.pendingDesign {
                g.currentDesign = pendingDesign
                g.pendingDesign = nil
            }
            g.targetDesign = g.currentDesign
            quantap_tone_eq_reset(cpp)
        }
    }

    func process(
        left: UnsafeMutablePointer<Double>,
        right: UnsafeMutablePointer<Double>,
        frames: Int
    ) {
        let n = max(frames, 0)
        guard n > 0 else { return }
        gate.withLock { g in
            quantap_tone_eq_process(cpp, left, right, Int32(n))
            let st = toneEQStatus()
            reconcile(&g, st)
        }
    }

    private func reconcile(_ g: inout Gate, _ st: QuantapToneStatus) {
        if g.pendingDesign != nil, st.hasPending == 0 {
            if st.crossfading != 0 {
                g.incomingDesign = g.pendingDesign
                g.pendingDesign = nil
            } else {
                if let pendingDesign = g.pendingDesign { g.currentDesign = pendingDesign }
                g.pendingDesign = nil
                g.incomingDesign = nil
            }
        }
        if g.incomingDesign != nil, st.crossfading == 0 {
            if let incomingDesign = g.incomingDesign { g.currentDesign = incomingDesign }
            g.incomingDesign = nil
        }
        g.targetDesign = g.pendingDesign ?? g.incomingDesign ?? g.currentDesign
    }

    func magnitudeDb(atHz frequency: Double) -> Double {
        gate.withLock { $0.targetDesign.magnitudeDb(atHz: frequency) }
    }

    static func magnitudeDb(_ curve: DSPToneCurve, sampleRate: Double, atHz frequency: Double) -> Double {
        DSPToneDesign.make(curve: curve, sampleRate: sampleRate, synthesizeFIR: false).magnitudeDb(atHz: frequency)
    }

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

    private static let traceCache = LockedBoundedCache<TraceCacheKey, [(hz: Double, db: Double)]>(capacity: 24)

    static func clearTraceCache() {
        traceCache.removeAll()
    }

    static func magnitudeTrace(
        _ curve: DSPToneCurve,
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        count: Int
    ) -> [(hz: Double, db: Double)] {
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
            let built = DSPToneDesign.make(curve: curve, sampleRate: sampleRate, synthesizeFIR: false)
                .magnitudeTrace(minHz: minHz, maxHz: maxHz, count: count)
            traceCache.store(built, for: key)
            return built
        }
        return DSPToneDesign.make(curve: curve, sampleRate: sampleRate, synthesizeFIR: false)
            .magnitudeTrace(minHz: minHz, maxHz: maxHz, count: count)
    }

    /// Mean power of the log-spaced magnitude, in dB versus a flat bypass.
    static func meanLevelDb(
        _ curve: DSPToneCurve,
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        count: Int = 160
    ) -> Double {
        let db = magnitudeTrace(curve, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz, count: count).map(\.db)
        return db.withUnsafeBufferPointer { buf in
            quantap_dac_volume_bump_level_db(buf.baseAddress, Int32(buf.count))
        }
    }

    static func peakMagnitude(
        _ curve: DSPToneCurve,
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        count: Int = 160
    ) -> (hz: Double, db: Double) {
        DSPToneDesign.make(curve: curve, sampleRate: sampleRate, synthesizeFIR: false)
            .peakMagnitude(minHz: minHz, maxHz: maxHz, count: count)
    }

    private func move(_ design: DSPToneDesign, into g: inout Gate) {
        g.currentDesign = design
        g.targetDesign = design
        g.pendingDesign = nil
        g.incomingDesign = nil
        design.withToneBlob { blob in
            quantap_tone_eq_move_rate(cpp, design.sampleRate, blob)
        }
    }

    private func push(_ design: DSPToneDesign, to eq: OpaquePointer?, cold: Bool) {
        design.withToneBlob { blob in
            quantap_tone_eq_push(eq, blob, cold ? 1 : 0)
        }
    }
}
