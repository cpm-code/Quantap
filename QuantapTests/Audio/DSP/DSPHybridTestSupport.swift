import Foundation
@testable import Quantap

/// Linear-phase complementary split: `high = delay(x) - low`.
/// FIR is vDSP correlation with reversed taps (same math as the naive loop).
final class DSPCrossover: @unchecked Sendable {
    static let defaultFrequency = 5_000.0
    static let defaultTapCount = 255
    /// Live Music hop; pad is sized at init so the first split does not grow.
    static let defaultBlockFrames = 4_096

    let taps: [Double]
    let delay: Int
    private let cpp: OpaquePointer

    /// Sole production owner of `quantap_crossover_open`.
    init(
        sampleRate: Double,
        frequency: Double = defaultFrequency,
        tapCount: Int = defaultTapCount,
        blockFrames: Int = defaultBlockFrames
    ) {
        let odd = max(tapCount, 3) | 1
        var proto = [Double](repeating: 0, count: odd)
        var opened = QuantapCrossoverOpen()
        proto.withUnsafeMutableBufferPointer { buf in
            quantap_crossover_open(buf.baseAddress, Int32(tapCount), sampleRate, frequency, Int32(max(blockFrames, 1)), &opened)
        }
        taps = proto
        delay = Int(opened.delay)
        guard let created = opened.crossover else {
            fatalError("quantap_crossover_create failed")
        }
        cpp = created
    }

    deinit {
        quantap_crossover_destroy(cpp)
    }

    func reserve(frames: Int) {
        _ = frames
    }

    func reset() {
        quantap_crossover_reset(cpp)
    }

    func split(
        input: UnsafePointer<Double>,
        frames: Int,
        low: UnsafeMutablePointer<Double>,
        high: UnsafeMutablePointer<Double>
    ) {
        quantap_crossover_split(cpp, input, Int32(frames), low, high)
    }
}

// Circular integer delay. Length 0 is a no-op copy (in-place safe).
// Live path uses memcpy chunks so a 1M-tap alignment (D ≈ N/2) is not a
// per-sample Swift loop over the high-rate block.

// 0 = sustained / linear-phase, 1 = transient / min-phase.

// Dual interpolators: brick-wall linear-phase + min-phase, output-aligned.
// Kernels, delays, and the 5 kHz crossover are built by `quantap_hybrid_assemble`.

// Two min-phase interpolators: brick-wall (tones) and 90% cutoff (transients).
// Built by `quantap_bandwidth_assemble` — the same designer the live block uses.

final class DSPBandwidthMixRuntime: @unchecked Sendable {
    let multiplier: Int
    private(set) var sampleRate: Double
    let blockFrames: Int
    let outFrames: Int
    let knobs: DSPAdvancedKnobs
    let alignmentDelay: Int
    let mixDelayLength: Int
    var cpp: OpaquePointer?

    init?(
        filterLength: Int,
        blockFrames: Int,
        multiplier: Int,
        sampleRate: Double,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        knobs: DSPAdvancedKnobs = .default
    ) {
        let L = max(multiplier, 1)
        guard L > 1 else { return nil }
        var info = QuantapHybridInfo()
        guard let ptr = quantap_bandwidth_assemble(
            Int32(blockFrames),
            Int32(L),
            sampleRate,
            Int32(filterLength),
            passband.designCode,
            allowImaging ? 1 : 0,
            knobs.prototype.designCode,
            knobs.hybridSplit == .hpss ? 1 : 0,
            &info
        ) else { return nil }
        self.multiplier = L
        self.sampleRate = sampleRate
        self.blockFrames = blockFrames
        self.knobs = knobs
        outFrames = blockFrames * L
        alignmentDelay = Int(info.alignmentDelay)
        mixDelayLength = Int(info.mixDelay)
        cpp = ptr
    }

    deinit { quantap_bandwidth_destroy(cpp) }

    func adoptTapRate(_ rate: Double) {
        if DSPLive.adoptTapRateSkip(current: sampleRate, proposed: rate) {
            return
        }
        let sr = max(rate, 1.0)
        sampleRate = sr
        quantap_bandwidth_set_rate(cpp, sr)
    }

    func reset() {
        quantap_bandwidth_reset(cpp)
    }

    func render(
        inL: UnsafePointer<Double>,
        inR: UnsafePointer<Double>,
        outL: UnsafeMutablePointer<Double>,
        outR: UnsafeMutablePointer<Double>,
        soloDelta: Bool,
        mixTapOverride: UnsafePointer<Double>? = nil
    ) -> Float {
        quantap_bandwidth_render(cpp, inL, inR, outL, outR, soloDelta ? 1 : 0, mixTapOverride)
    }
}
