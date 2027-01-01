import Foundation
@testable import Quantap
import Synchronization

extension TapGridProbe {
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

    mutating func merge(with other: TapGridProbe) {
        var dst = quantapGridVerdict(from: self)
        var src = quantapGridVerdict(from: other)
        quantap_grid_merge(&dst, &src)
        self = TapGridProbe(grid: dst)
    }

    mutating func accumulate(_ other: TapGridProbe) {
        var dst = quantapGridVerdict(from: self)
        var src = quantapGridVerdict(from: other)
        quantap_grid_accumulate(&dst, &src)
        self = TapGridProbe(grid: dst)
    }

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

final class AudioFormatAnalyzer: Sendable {
    static let gridThresholds = TapGridPolicy.gridThresholds
    static let windowFrames = Int(gridThresholds.windowFrames)
    static let confirmWindows = TapGridPolicy.confirmWindows
    static let maxMeanResidual: Float = gridThresholds.maxMeanResidual
    static let minShapeUnitDyadicMass: Float = gridThresholds.minShapeUnitDyadicMass
    static let maxShapeMessy: Float = gridThresholds.maxShapeMessy
    static let maxVolumeMean: Float = gridThresholds.maxVolumeMean
    static let maxBimodalMean: Float = gridThresholds.maxBimodalMean
    static let maxHotChorusMean: Float = gridThresholds.maxHotChorusMean
    static let minHotChorusMass: Float = gridThresholds.minHotChorusMass
    static let maxHotChorusMessy: Float = gridThresholds.maxHotChorusMessy
    static let minBimodalHitRate: Float = gridThresholds.minBimodalHitRate
    static let minBimodalMass: Float = gridThresholds.minBimodalMass
    static let maxBimodalMessy: Float = gridThresholds.maxBimodalMessy
    static let residualQuarterHi: Float = gridThresholds.residualQuarterHi
    static let residualUnitDyadic25Hi: Float = gridThresholds.residualUnitDyadic25Hi
    static let minHalfResidual: Float = gridThresholds.minHalfResidual
    static let minPadRateForScaled16: Float = gridThresholds.minPadRateForScaled16
    static let scale24: Float = gridThresholds.scale24
    static let maxInt24: Float = gridThresholds.maxInt24
    static let scale16: Float = gridThresholds.scale16
    static let maxInt16: Float = gridThresholds.maxInt16

    private struct Scratch: Sendable {
        var scaled: [Float]
        var rounded: [Float]
        var residual: [Float]
        var fixed: [Int32]
        var lsbBins: [Int]
        var lastProbeCount = 0
    }

    let capacity: Int
    private let scratch: Mutex<Scratch>

    func withScratchRead<R: Sendable>(_ body: (_ scaled: [Float], _ rounded: [Float], _ residual: [Float], _ fixed: [Int32], _ lsbBins: [Int], _ lastProbeCount: Int) -> R) -> R {
        scratch.withLock { s in
            body(s.scaled, s.rounded, s.residual, s.fixed, s.lsbBins, s.lastProbeCount)
        }
    }

    init(maxSamples: Int) {
        let cap = max(maxSamples, 64)
        capacity = cap
        scratch = Mutex(Scratch(
            scaled: [Float](repeating: 0, count: cap),
            rounded: [Float](repeating: 0, count: cap),
            residual: [Float](repeating: 0, count: cap),
            fixed: [Int32](repeating: 0, count: cap),
            lsbBins: [Int](repeating: 0, count: 256)
        ))
    }

    func probe(buffer: UnsafePointer<Float>, stride: Int = 1, count: Int, knownPeak: Float? = nil, isFloatTap: Bool = true) -> TapGridProbe {
        var verdict = QuantapGridVerdict()
        let havePeak = knownPeak == nil ? 0 : 1
        let peak = knownPeak ?? 0
        let cap = capacity
        scratch.withLock { s in
            s.lastProbeCount = 0
            s.scaled.withUnsafeMutableBufferPointer { scaledBuf in
                s.rounded.withUnsafeMutableBufferPointer { roundedBuf in
                    s.residual.withUnsafeMutableBufferPointer { residualBuf in
                        s.fixed.withUnsafeMutableBufferPointer { fixedBuf in
                            s.lsbBins.withUnsafeMutableBufferPointer { bins in
                                quantap_grid_probe(buffer, Int32(stride), Int32(count), Int32(havePeak), peak, isFloatTap ? 1 : 0, scaledBuf.baseAddress, roundedBuf.baseAddress, residualBuf.baseAddress, fixedBuf.baseAddress, bins.baseAddress, Int32(cap), &verdict)
                            }
                        }
                    }
                }
            }
            s.lastProbeCount = Int(verdict.examined)
        }
        return TapGridProbe(grid: verdict)
    }

    static func isOnGridWindow(meanBest: Float, hitRate: Float, quarterRate: Float = 0, unitDyadic25Rate: Float = 0, messyRate: Float = 0, halfRate: Float, floatPCMUnitDyadic: Bool = false) -> Bool {
        if floatPCMUnitDyadic { return true }
        return quantap_grid_on_window(meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate) != 0
    }

    static func isOnUnitDyadicWindow(hitRate: Float, quarterRate: Float = 0, unitDyadic25Rate: Float = 0, messyRate: Float = 0, halfRate: Float) -> Bool {
        quantap_grid_window_on_unit_dyadic(hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate) != 0
    }

    static func isBimodalFloatULP(meanBest: Float, hitRate: Float, quarterRate: Float = 0, unitDyadic25Rate: Float = 0, messyRate: Float = 0, halfRate: Float) -> Bool {
        quantap_grid_bimodal(meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate) != 0
    }

    static func offGridWhy(meanBest: Float, hitRate: Float, quarterRate: Float, unitDyadic25Rate: Float, messyRate: Float, halfRate: Float, isFloatTap: Bool = false, floatPCMUnitDyadic: Bool = false) -> String {
        TapGridPolicy.offGridWhy(
            meanBest: meanBest,
            hitRate: hitRate,
            quarterRate: quarterRate,
            unitDyadic25Rate: unitDyadic25Rate,
            messyRate: messyRate,
            halfRate: halfRate,
            isFloatTap: isFloatTap,
            floatPCMUnitDyadic: floatPCMUnitDyadic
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
        var depthKind: TapDepthKind
    }
}

func tapGridWindowVoterAbsorb(
    _ voter: inout QuantapTapGridWindowVoter,
    probe: TapGridProbe
) -> AudioFormatAnalyzer.WindowCommit? {
    var probeVerdict = quantapGridVerdict(from: probe)
    var outWindow = QuantapGridVerdict()
    var outPadZeros: Int32 = 0
    var outPadConsidered: Int32 = 0
    var outDepth: Int32 = 0
    let committed = quantap_tap_grid_window_voter_absorb(
        &voter,
        &probeVerdict,
        Int32(AudioFormatAnalyzer.windowFrames),
        AudioFormatAnalyzer.minPadRateForScaled16,
        &outWindow,
        &outPadZeros,
        &outPadConsidered,
        &outDepth
    )
    guard committed != 0 else { return nil }
    return AudioFormatAnalyzer.WindowCommit(
        window: TapGridProbe(grid: outWindow),
        depthKind: tapGridWindowDepthKind(outDepth)
    )
}

func tapGridWindowDepthKind(_ code: Int32) -> TapDepthKind {
    switch TapDepthKind(rawValue: QuantapTapDepthKind.RawValue(code)) {
    case .perfect16: .perfect16
    case .perfect24: .perfect24
    case .modified24: .modified24
    case .none: .modified24
    @unknown default: .modified24
    }
}

func tapGridWindowLastDepth(_ voter: QuantapTapGridWindowVoter) -> TapDepthKind? {
    guard voter.hasLastDepth != 0 else { return nil }
    return tapGridWindowDepthKind(voter.lastDepth)
}

extension QuantapTapDepthKind {
    static func parseConfirm(_ name: String) -> TapDepthKind {
        let code = quantap_tap_depth_parse_confirm(name)
        return TapDepthKind(rawValue: QuantapTapDepthKind.RawValue(code)) ?? .perfect24
    }
}

extension QuantapLogPolicy {
    static func windowKind(_ kind: TapDepthKind) -> UInt8 {
        switch kind {
        case .modified24: UInt8(quantapRTLogWindowModified24)
        case .perfect16: UInt8(quantapRTLogWindowPerfect16)
        case .perfect24: UInt8(quantapRTLogWindowPerfect24)
        @unknown default:
            UInt8(quantapRTLogWindowModified24)
        }
    }

    static func windowKind(fromConfirm name: String) -> UInt8 {
        windowKind(TapDepthKind.parseConfirm(name))
    }
}
