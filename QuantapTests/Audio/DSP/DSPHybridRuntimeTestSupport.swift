import Foundation
@testable import Quantap

final class DSPHybridRuntime: @unchecked Sendable {
    let phase: DSPPhase
    let multiplier: Int
    private(set) var sampleRate: Double
    let blockFrames: Int
    let outFrames: Int
    let passband: DSPPassband
    let allowImaging: Bool
    let knobs: DSPAdvancedKnobs
    let spectralMix: Bool
    /// High-rate samples to delay min-phase so its peak matches linear-phase.
    let alignmentDelay: Int
    /// High-rate samples to delay the transient mix so it lands on the linear peak.
    let mixDelayLength: Int
    var linOutL: [Double]
    var alignedL: [Double]
    var mixDelayed: [Double]
    var cpp: OpaquePointer?

    init?(
        phase: DSPPhase,
        filterLength: Int,
        blockFrames: Int,
        multiplier: Int,
        sampleRate: Double,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        knobs: DSPAdvancedKnobs = .default
    ) {
        guard phase.usesDualInterpolators else { return nil }
        let L = max(multiplier, 1)
        var info = QuantapHybridInfo()
        guard let ptr = quantap_hybrid_assemble(
            phase == .hybridTransient ? 1 : 0,
            Int32(blockFrames),
            Int32(L),
            sampleRate,
            Int32(filterLength),
            passband.designCode,
            allowImaging ? 1 : 0,
            knobs.prototype.designCode,
            knobs.convolve.appliesSpectralMix(phase: phase) ? 1 : 0,
            knobs.hybridSplit == .hpss ? 1 : 0,
            &info
        ) else { return nil }
        self.phase = phase
        self.multiplier = L
        self.sampleRate = sampleRate
        self.blockFrames = blockFrames
        self.passband = passband
        self.allowImaging = allowImaging
        self.knobs = knobs
        spectralMix = knobs.convolve.appliesSpectralMix(phase: phase)
        outFrames = blockFrames * L
        alignmentDelay = Int(info.alignmentDelay)
        mixDelayLength = Int(info.mixDelay)
        linOutL = [Double](repeating: 0, count: outFrames)
        alignedL = [Double](repeating: 0, count: outFrames)
        mixDelayed = [Double](repeating: 0, count: outFrames)
        cpp = ptr
    }

    deinit { quantap_hybrid_destroy(cpp) }

    func adoptTapRate(_ rate: Double) {
        if DSPLive.adoptTapRateSkip(current: sampleRate, proposed: rate) {
            return
        }
        let sr = max(rate, 1.0)
        sampleRate = sr
        quantap_hybrid_retune(cpp, sr)
    }

    func reset() {
        quantap_hybrid_reset(cpp)
    }

    func render(
        inL: UnsafePointer<Double>,
        inR: UnsafePointer<Double>,
        outL: UnsafeMutablePointer<Double>,
        outR: UnsafeMutablePointer<Double>,
        soloDelta: Bool,
        mixTapOverride: UnsafePointer<Double>? = nil
    ) -> Float {
        let peak = quantap_hybrid_render(cpp, inL, inR, outL, outR, soloDelta ? 1 : 0, mixTapOverride)
        linOutL.withUnsafeMutableBufferPointer { a in
            alignedL.withUnsafeMutableBufferPointer { b in
                mixDelayed.withUnsafeMutableBufferPointer { c in
                    quantap_hybrid_copy_probe(cpp, a.baseAddress, b.baseAddress, c.baseAddress)
                }
            }
        }
        return peak
    }
}
