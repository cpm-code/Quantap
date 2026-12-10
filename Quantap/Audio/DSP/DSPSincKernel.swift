import Foundation

enum DSPSincKernel {
    static let apodizingNyquistFraction = DSPPassband.relaxed.nyquistFraction

    static let gaussianSigmaPerMultiplier = quantap_dsp_gaussian_sigma_per_multiplier()

    static func copyDesigned(
        length: Int,
        multiplier: Int,
        phase: DSPPhase,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        prototype: DSPPrototype = .hann,
        phaseMath: DSPPhaseMath = .soxLerp
    ) -> [Double] {
        guard length >= 3, multiplier >= 1 else { return [] }
        var kernel = [Double](repeating: 0, count: length)
        kernel.withUnsafeMutableBufferPointer { buf in
            guard let base = buf.baseAddress else { return }
            _ = quantap_dsp_kernel_fill(
                base,
                Int32(length),
                Int32(multiplier),
                phase.doorCode,
                passband.designCode,
                allowImaging ? 1 : 0,
                prototype.designCode,
                phaseMath.doorCode
            )
        }
        return kernel
    }

    static func make(length: Int, multiplier: Int) -> [Double] {
        copyDesigned(length: length, multiplier: multiplier, phase: .linear)
    }

    static func make(
        length: Int,
        multiplier: Int,
        passband: DSPPassband,
        allowImaging: Bool = false,
        prototype: DSPPrototype = .hann
    ) -> [Double] {
        copyDesigned(
            length: length,
            multiplier: multiplier,
            phase: .linear,
            passband: passband,
            allowImaging: allowImaging,
            prototype: prototype
        )
    }

    static func makeApodizing(length: Int, multiplier: Int) -> [Double] {
        make(length: length, multiplier: multiplier, passband: .relaxed)
    }

    static func makeMainLobe(length: Int, multiplier: Int) -> [Double] {
        copyDesigned(length: length, multiplier: multiplier, phase: .mainLobe)
    }

    static func makeGaussian(length: Int, multiplier: Int) -> [Double] {
        copyDesigned(length: length, multiplier: multiplier, phase: .gaussian)
    }

    /// Pairs user-passband and relaxed minimum-phase kernels so aligned peaks mix without combing.
    static func makeBandwidthMixPair(
        length: Int,
        multiplier: Int,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        prototype: DSPPrototype = .hann
    ) -> (brick: [Double], wide: [Double]) {
        let brick = copyDesigned(
            length: length,
            multiplier: multiplier,
            phase: .minimum,
            passband: passband,
            allowImaging: allowImaging,
            prototype: prototype
        )
        let wide = copyDesigned(length: length, multiplier: multiplier, phase: .minimum, passband: .relaxed, prototype: prototype)
        return (brick, wide)
    }

    static func makeLive(
        length: Int,
        multiplier: Int,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        prototype: DSPPrototype = .hann
    ) -> [Double] {
        copyDesigned(
            length: length,
            multiplier: multiplier,
            phase: .minimum,
            passband: passband,
            allowImaging: allowImaging,
            prototype: prototype
        )
    }

    static func makeMaximum(
        length: Int,
        multiplier: Int,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        prototype: DSPPrototype = .hann
    ) -> [Double] {
        copyDesigned(
            length: length,
            multiplier: multiplier,
            phase: .maximum,
            passband: passband,
            allowImaging: allowImaging,
            prototype: prototype
        )
    }

    static func makeIntermediate(
        length: Int,
        multiplier: Int,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        prototype: DSPPrototype = .hann,
        phaseMath: DSPPhaseMath = .soxLerp
    ) -> [Double] {
        copyDesigned(
            length: length,
            multiplier: multiplier,
            phase: .intermediate,
            passband: passband,
            allowImaging: allowImaging,
            prototype: prototype,
            phaseMath: phaseMath
        )
    }

    static func makePassbandLinear(
        length: Int,
        multiplier: Int,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        prototype: DSPPrototype = .hann
    ) -> [Double] {
        copyDesigned(
            length: length,
            multiplier: multiplier,
            phase: .passbandLinear,
            passband: passband,
            allowImaging: allowImaging,
            prototype: prototype
        )
    }

    static func make(
        length: Int,
        multiplier: Int,
        phase: DSPPhase,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        prototype: DSPPrototype = .hann,
        phaseMath: DSPPhaseMath = .soxLerp
    ) -> [Double] {
        copyDesigned(
            length: length,
            multiplier: multiplier,
            phase: phase,
            passband: passband,
            allowImaging: allowImaging,
            prototype: prototype,
            phaseMath: phaseMath
        )
    }
}

extension DSPSincKernel {
    static func mixHold(
        linear: UnsafePointer<Double>,
        alignedMin: UnsafePointer<Double>,
        mixIn: UnsafePointer<Double>,
        inputFrames: Int,
        multiplier: Int,
        out: UnsafeMutablePointer<Double>
    ) {
        quantap_hybrid_mix_hold(linear, alignedMin, mixIn, Int32(inputFrames), Int32(multiplier), out)
    }

    static func holdTapToHighRate(
        tap: UnsafePointer<Double>,
        tapFrames: Int,
        multiplier: Int,
        out: UnsafeMutablePointer<Double>
    ) {
        quantap_hybrid_hold_tap(tap, Int32(tapFrames), Int32(multiplier), out)
    }

    static func lerpTapToHighRate(
        tap: UnsafePointer<Double>,
        tapFrames: Int,
        multiplier: Int,
        prevTap: Double,
        out: UnsafeMutablePointer<Double>
    ) -> Double {
        quantap_hybrid_lerp_tap(tap, Int32(tapFrames), Int32(multiplier), prevTap, out)
    }

    static func mixPerSample(
        linear: UnsafePointer<Double>,
        alignedMin: UnsafePointer<Double>,
        mix: UnsafePointer<Double>,
        frames: Int,
        out: UnsafeMutablePointer<Double>
    ) {
        quantap_hybrid_mix_per_sample(linear, alignedMin, mix, Int32(frames), out)
    }

    static func delayedClickMix(length: Int, peakIndex: Int) -> [Double] {
        let n = max(length, 0)
        guard n > 0 else { return [] }
        var out = [Double](repeating: 0, count: n)
        let written = out.withUnsafeMutableBufferPointer { buf in
            quantap_hybrid_delayed_click_mix(Int32(n), Int32(peakIndex), buf.baseAddress, Int32(n))
        }
        return Array(out.prefix(Int(written)))
    }

    static func clickCombined(linear: [Double], alignedMin: [Double]) -> [Double] {
        let n = min(linear.count, alignedMin.count)
        guard n > 0 else { return [] }
        var out = [Double](repeating: 0, count: n)
        linear.withUnsafeBufferPointer { a in
            alignedMin.withUnsafeBufferPointer { b in
                out.withUnsafeMutableBufferPointer { o in
                    guard let ap = a.baseAddress, let bp = b.baseAddress, let op = o.baseAddress else { return }
                    _ = quantap_hybrid_click_combined(ap, bp, Int32(n), op)
                }
            }
        }
        return out
    }

    static func deltaPeak(
        _ a: UnsafePointer<Double>,
        _ b: UnsafePointer<Double>,
        frames: Int,
        out: UnsafeMutablePointer<Double>?
    ) -> Double {
        quantap_hybrid_delta_peak(a, b, Int32(frames), out)
    }
}
