import Foundation

enum TapGridVerdict: Equatable {
    case silence
    case tooQuiet
    case onGrid
    case offGrid
}

struct TapGridProbe: Equatable {
    var verdict: TapGridVerdict
    var samples: Int
    var maxStandard: Float
    var meanBest: Float
    var padRate: Float
    var padZeros: Int
    var padConsidered: Int
    var padMaterialStrays: Int
    /// Kept empty on the IO path to avoid per-callback allocation.
    var materialLSBHist: [UInt8: Int]
    var tapBitDepth: Int
    var hitRate: Float
    var quarterRate: Float
    var unitDyadic25Rate: Float
    var messyRate: Float
    var halfRate: Float
    var floatPCMUnitDyadic: Bool

    var unitDyadicMass: Float {
        hitRate + quarterRate + unitDyadic25Rate + halfRate
    }

    static let emptyLSBHist: [UInt8: Int] = [:]

    private static func empty(verdict: TapGridVerdict) -> TapGridProbe {
        TapGridProbe(
            verdict: verdict,
            samples: 0,
            maxStandard: 0,
            meanBest: 0,
            padRate: 0,
            padZeros: 0,
            padConsidered: 0,
            padMaterialStrays: 0,
            materialLSBHist: emptyLSBHist,
            tapBitDepth: 24,
            hitRate: 0,
            quarterRate: 0,
            unitDyadic25Rate: 0,
            messyRate: 0,
            halfRate: 0,
            floatPCMUnitDyadic: false
        )
    }

    static let silence = empty(verdict: .silence)
    static let tooQuiet = empty(verdict: .tooQuiet)

    mutating func merge(with other: TapGridProbe) {
        var dst = quantapGridVerdict(from: self)
        var src = quantapGridVerdict(from: other)
        quantap_grid_merge(&dst, &src)
        self = TapGridProbe(grid: dst)
    }

    func merging(_ other: TapGridProbe) -> TapGridProbe {
        var copy = self
        copy.merge(with: other)
        return copy
    }

    static func depth(fromPad pad: Float) -> Int {
        pad == 1 ? 16 : 24
    }

    mutating func accumulate(_ other: TapGridProbe) {
        var dst = quantapGridVerdict(from: self)
        var src = quantapGridVerdict(from: other)
        quantap_grid_accumulate(&dst, &src)
        self = TapGridProbe(grid: dst)
    }
}

extension TapGridProbe {
    init(grid verdict: QuantapGridVerdict) {
        let kind: TapGridVerdict = switch verdict.kind {
        case Int32(quantapGridTooQuiet): .tooQuiet
        case Int32(quantapGridOn): .onGrid
        case Int32(quantapGridOff): .offGrid
        default: .silence
        }
        self.init(
            verdict: kind,
            samples: Int(verdict.samples),
            maxStandard: verdict.maxStandard,
            meanBest: verdict.meanBest,
            padRate: verdict.padRate,
            padZeros: Int(verdict.padZeros),
            padConsidered: Int(verdict.padConsidered),
            padMaterialStrays: Int(verdict.padMaterialStrays),
            materialLSBHist: TapGridProbe.emptyLSBHist,
            tapBitDepth: Int(verdict.tapBitDepth == 0 ? 24 : verdict.tapBitDepth),
            hitRate: verdict.hitRate,
            quarterRate: verdict.quarterRate,
            unitDyadic25Rate: verdict.unitDyadic25Rate,
            messyRate: verdict.messyRate,
            halfRate: verdict.halfRate,
            floatPCMUnitDyadic: verdict.floatPCMUnitDyadic != 0
        )
    }
}

func quantapGridVerdict(from probe: TapGridProbe) -> QuantapGridVerdict {
    var verdict = QuantapGridVerdict()
    switch probe.verdict {
    case .silence: verdict.kind = Int32(quantapGridSilence)
    case .tooQuiet: verdict.kind = Int32(quantapGridTooQuiet)
    case .onGrid: verdict.kind = Int32(quantapGridOn)
    case .offGrid: verdict.kind = Int32(quantapGridOff)
    }
    verdict.samples = Int32(probe.samples)
    verdict.examined = Int32(probe.samples)
    verdict.maxStandard = probe.maxStandard
    verdict.meanBest = probe.meanBest
    verdict.padRate = probe.padRate
    verdict.padZeros = Int32(probe.padZeros)
    verdict.padConsidered = Int32(probe.padConsidered)
    verdict.padMaterialStrays = Int32(probe.padMaterialStrays)
    verdict.tapBitDepth = Int32(probe.tapBitDepth)
    verdict.hitRate = probe.hitRate
    verdict.quarterRate = probe.quarterRate
    verdict.unitDyadic25Rate = probe.unitDyadic25Rate
    verdict.messyRate = probe.messyRate
    verdict.halfRate = probe.halfRate
    verdict.floatPCMUnitDyadic = probe.floatPCMUnitDyadic ? 1 : 0
    return verdict
}

extension TapProbeLog {
    static func noteText(_ record: QuantapRTLogRecord) -> String {
        quantapBridgedFixedCString(record.text)
    }

    func logMusicNotify(trackKey: String?, playing: Bool?, newTrack: Bool) {
        queue.async {
            let track = trackKey?
                .replacingOccurrences(of: "\u{1e}", with: " — ") ?? "—"
            let state = playing.map { $0 ? "playing" : "paused" } ?? "—"
            if newTrack {
                self.beginRaceLocked(track: track, reason: "notify")
            } else if self.raceStart == nil || self.raceSummarized {
                return
            }
            let ms = self.raceElapsedMsLocked()
            if self.raceNotifyMs == nil {
                self.raceNotifyMs = ms
            }
            let line = String(
                format: "%@ music-notify race=#%llu t+%dms track=%@ state=%@ new-track=%@",
                Self.stamp(),
                self.raceID,
                ms,
                track,
                state,
                newTrack ? "yes" : "no"
            )
            self.emitProbeLine(line, amount: .quiet)
            self.maybeSummarizeRaceLocked()
        }
    }

    func beginRaceLocked(track: String, reason: String) {
        raceID &+= 1
        raceStart = Date()
        raceTrack = track.isEmpty ? "—" : track
        raceNotifyMs = nil
        raceTapFirstMs = nil
        raceTapConfirmMs = nil
        raceTapNote = ""
        raceSummarized = false
        raceConfirmEmitted = false
        lastEmittedUI = ""
        let line =
            "\(Self.stamp()) race-start #\(raceID) via=\(reason) track=\(raceTrack)"
        emitProbeLine(line, amount: .quiet)
    }

    func raceElapsedMsLocked() -> Int {
        guard let start = raceStart else { return 0 }
        return max(0, Int((Date().timeIntervalSince(start) * 1_000).rounded()))
    }

    func markRaceTapLocked(kind: String, gridConfirm: Int, uptimeNs: UInt64 = 0) {
        guard raceStart != nil, raceNotifyMs != nil else { return }
        if raceConfirmEmitted { return }

        let ms = raceElapsedMsLocked()
        // Reset first-tap and confirm if bit depth flips mid-race.
        let kindChanged = raceTapFirstMs != nil
            && !raceTapNote.isEmpty
            && !raceTapNote.hasPrefix(String(kind.prefix(while: { $0 != " " })))
        if kindChanged {
            raceTapFirstMs = nil
            raceTapConfirmMs = nil
            raceTapNote = ""
            raceConfirmEmitted = false
            raceSummarized = false
            lastEmittedUI = ""
        }
        var recordedFirst = false
        if raceTapFirstMs == nil {
            raceTapFirstMs = ms
            recordedFirst = true
            raceTapNote = "\(kind) grid=\(gridConfirm)/\(Self.gridConfirmDenom)"
            let line =
                "\(Self.stamp(uptimeNs: uptimeNs)) race-tap-first #\(raceID) t+\(ms)ms \(raceTapNote)"
            emitProbeLine(line, amount: .quiet)
        }
        // Require a subsequent window so confirm never ties first-tap at the same timestamp.
        if gridConfirm >= AudioFormatAnalyzer.confirmWindows,
           raceTapConfirmMs == nil,
           !recordedFirst {
            raceTapConfirmMs = ms
            let line =
                "\(Self.stamp(uptimeNs: uptimeNs)) race-tap-confirm #\(raceID) t+\(ms)ms \(kind) grid=\(gridConfirm)/\(Self.gridConfirmDenom)"
            emitProbeLine(line, amount: .quiet)
        }
        maybeSummarizeRaceLocked(uptimeNs: uptimeNs)
    }

    static let raceEventOrder: [String: Int] = [
        "notify": 0, "source": 1, "confirm": 2,
    ]

    func maybeSummarizeRaceLocked(uptimeNs: UInt64 = 0) {
        guard raceNotifyMs != nil else { return }

        var events: [(String, Int)] = []
        if let n = raceNotifyMs { events.append(("notify", n)) }
        if let t = raceTapFirstMs { events.append(("source", t)) }
        if let c = raceTapConfirmMs { events.append(("confirm", c)) }
        events.sort {
            if $0.1 != $1.1 { return $0.1 < $1.1 }
            return (Self.raceEventOrder[$0.0] ?? 99) < (Self.raceEventOrder[$1.0] ?? 99)
        }
        guard let leader = events.first else { return }
        let origin = leader.1

        var parts: [String] = events.map { name, ms in
            "\(name) +\(max(0, ms - origin))ms"
        }
        if raceTapFirstMs == nil {
            parts.append("source —")
        }
        if raceTapConfirmMs == nil {
            parts.append("confirm …")
        }

        let relative = parts.joined(separator: " · ")
        let formatLine = raceTrack == "—" ? "" : raceTrack
        let ui = formatLine.isEmpty
            ? "Race #\(raceID) · \(relative)"
            : "Race #\(raceID) · \(relative)\n\(formatLine)"
        guard ui != lastEmittedUI else { return }
        lastEmittedUI = ui

        raceSummarized = true
        if raceTapConfirmMs != nil {
            raceConfirmEmitted = true
        }

        let line =
            "\(Self.stamp(uptimeNs: uptimeNs)) race-summary #\(raceID) leader=\(leader.0) \(relative) track=\(raceTrack)"
        emitProbeLine(line, amount: .quiet)
        let raceSummary = onRaceSummary
        raceSummary?(line, ui)
    }

    func wireRTLogDrainDoor() {
        let ctx = CBridgeTokenRegistry.rawContext(callbackToken)
        QuantapRTLogDrain.setHealth(rtLogDrainDoor, fn: Self.healthDrainTrampoline, context: nil)
        QuantapRTLogDrain.setDSP(rtLogDrainDoor, fn: Self.dspDrainTrampoline, context: nil)
        QuantapRTLogDrain.setProbe(rtLogDrainDoor, fn: Self.probeDrainTrampoline, context: ctx)
    }

    func ensureDrain() {
        guard !QuantapLog.isRunningUnderXCTest else { return }
        QuantapRTLogDrain.start(rtLogDrainDoor, queue: queue)
    }

    private static let healthDrainTrampoline: QuantapRTLogDrain.HealthFn = { _, line in
        QuantapLog.publishHealthLine(QuantapCString.decode(line))
    }

    private static let dspDrainTrampoline: QuantapRTLogDrain.DSPFn = { _, line in
        QuantapLog.publishDSPLine(QuantapCString.decode(line))
    }

    private static let probeDrainTrampoline: QuantapRTLogDrain.ProbeFn = { ctx, record in
        guard let log = CBridgeTokenRegistry.lookup(ctx, as: TapProbeLog.self) else { return }
        log.consumeRT(record.pointee)
    }
}

final class AudioFormatAnalyzer: @unchecked Sendable {
    static let gridThresholds = quantap_grid_thresholds()
    static let windowFrames = Int(gridThresholds.windowFrames)
    static let confirmWindows = Int(gridThresholds.confirmWindows)
    static let maxMeanResidual: Float = gridThresholds.maxMeanResidual
    static let useShapeGridVote = gridThresholds.useShapeGridVote != 0
    static let minShapeUnitDyadicMass: Float = gridThresholds.minShapeUnitDyadicMass, maxShapeMessy: Float = gridThresholds.maxShapeMessy
    static let maxVolumeMean: Float = gridThresholds.maxVolumeMean, maxBimodalMean: Float = gridThresholds.maxBimodalMean
    static let maxHotChorusMean: Float = gridThresholds.maxHotChorusMean, minHotChorusMass: Float = gridThresholds.minHotChorusMass
    static let maxHotChorusMessy: Float = gridThresholds.maxHotChorusMessy, minBimodalHitRate: Float = gridThresholds.minBimodalHitRate
    static let minBimodalMass: Float = gridThresholds.minBimodalMass, maxBimodalMessy: Float = gridThresholds.maxBimodalMessy
    static let residualQuarterHi: Float = gridThresholds.residualQuarterHi, residualUnitDyadic25Hi: Float = gridThresholds.residualUnitDyadic25Hi
    static let minHalfResidual: Float = gridThresholds.minHalfResidual, minPadRateForScaled16: Float = gridThresholds.minPadRateForScaled16
    static let scale24: Float = gridThresholds.scale24, maxInt24: Float = gridThresholds.maxInt24
    static let scale16: Float = gridThresholds.scale16, maxInt16: Float = gridThresholds.maxInt16

    let capacity: Int
    var scaled: [Float]
    var rounded: [Float]
    var residual: [Float]
    var fixed: [Int32]
    var lsbBins: [Int]
    private(set) var lastProbeCount = 0

    init(maxSamples: Int) {
        capacity = max(maxSamples, 64)
        scaled = [Float](repeating: 0, count: capacity)
        rounded = [Float](repeating: 0, count: capacity)
        residual = [Float](repeating: 0, count: capacity)
        fixed = [Int32](repeating: 0, count: capacity)
        lsbBins = [Int](repeating: 0, count: 256)
    }

    func probe(buffer: UnsafePointer<Float>, stride: Int = 1, count: Int, knownPeak: Float? = nil, isFloatTap: Bool = true) -> TapGridProbe {
        lastProbeCount = 0
        var verdict = QuantapGridVerdict()
        let havePeak = knownPeak == nil ? 0 : 1
        let peak = knownPeak ?? 0
        scaled.withUnsafeMutableBufferPointer { scaledBuf in
            rounded.withUnsafeMutableBufferPointer { roundedBuf in
                residual.withUnsafeMutableBufferPointer { residualBuf in
                    fixed.withUnsafeMutableBufferPointer { fixedBuf in
                        lsbBins.withUnsafeMutableBufferPointer { bins in
                            quantap_grid_probe(buffer, Int32(stride), Int32(count), Int32(havePeak), peak, isFloatTap ? 1 : 0, scaledBuf.baseAddress, roundedBuf.baseAddress, residualBuf.baseAddress, fixedBuf.baseAddress, bins.baseAddress, Int32(capacity), &verdict)
                        }
                    }
                }
            }
        }
        lastProbeCount = Int(verdict.examined)
        return TapGridProbe(grid: verdict)
    }

    static func isOnGridWindow(_ probe: TapGridProbe) -> Bool {
        isOnGridWindow(meanBest: probe.meanBest, hitRate: probe.hitRate, quarterRate: probe.quarterRate, unitDyadic25Rate: probe.unitDyadic25Rate, messyRate: probe.messyRate, halfRate: probe.halfRate, floatPCMUnitDyadic: probe.floatPCMUnitDyadic)
    }

    static func isOnGridWindow(meanBest: Float, hitRate: Float, quarterRate: Float = 0, unitDyadic25Rate: Float = 0, messyRate: Float = 0, halfRate: Float, floatPCMUnitDyadic: Bool = false) -> Bool {
        if floatPCMUnitDyadic { return true }
        return quantap_grid_on_window(meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate) != 0
    }

    static func isOnUnitDyadicWindow(hitRate: Float, quarterRate: Float = 0, unitDyadic25Rate: Float = 0, messyRate: Float = 0, halfRate: Float) -> Bool {
        quantap_grid_window_on_unit_dyadic(hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate) != 0
    }

    static func isBimodalFloatULP(_ probe: TapGridProbe) -> Bool {
        isBimodalFloatULP(meanBest: probe.meanBest, hitRate: probe.hitRate, quarterRate: probe.quarterRate, unitDyadic25Rate: probe.unitDyadic25Rate, messyRate: probe.messyRate, halfRate: probe.halfRate)
    }

    static func isBimodalFloatULP(meanBest: Float, hitRate: Float, quarterRate: Float = 0, unitDyadic25Rate: Float = 0, messyRate: Float = 0, halfRate: Float) -> Bool {
        quantap_grid_bimodal(meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate) != 0
    }

    static func offGridWhy(meanBest: Float, hitRate: Float, quarterRate: Float, unitDyadic25Rate: Float, messyRate: Float, halfRate: Float, isFloatTap: Bool = false, floatPCMUnitDyadic: Bool = false) -> String {
        String(cString: quantap_grid_off_why(meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate, isFloatTap ? 1 : 0, floatPCMUnitDyadic ? 1 : 0))
    }

    static func offGridWhy(probe: TapGridProbe, isFloatTap: Bool = true) -> String {
        offGridWhy(
            meanBest: probe.meanBest,
            hitRate: probe.hitRate,
            quarterRate: probe.quarterRate,
            unitDyadic25Rate: probe.unitDyadic25Rate,
            messyRate: probe.messyRate,
            halfRate: probe.halfRate,
            isFloatTap: isFloatTap,
            floatPCMUnitDyadic: probe.floatPCMUnitDyadic
        )
    }

    static func floatResidual(_ f: Float, scale: Float) -> Float {
        quantap_tap_float_residual(f, scale)
    }

    static func onGrid(_ f: Float) -> Bool {
        floatResidual(f, scale: scale24) < maxMeanResidual
    }

    static func recoveredInt24(_ f: Float) -> Int32 {
        quantap_tap_recovered_int24(f)
    }

    struct WindowCommit {
        var window: TapGridProbe
        var padZeros: Int
        var padConsidered: Int
        var depthKind: TapDepthKind
    }
}
