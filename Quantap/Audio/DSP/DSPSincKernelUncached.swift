import AppKit
import AudioToolbox
import Foundation
import QuantapCore

extension DSPSincKernel {
    static func peakIndex(_ taps: [Double]) -> Int {
        taps.withUnsafeBufferPointer { buf in
            quantap_dsp_peak_index(buf.baseAddress, buf.count)
        }
    }

    /// Unnormalized Hann-windowed sinc where `cutoff` is `1 / multiplier` at source Nyquist.
    static func interpolatingSinc(length: Int, multiplier: Int, cutoff: Double) -> [Double] {
        precondition(length >= 3, "sinc kernel length must be at least 3")
        precondition(multiplier >= 1, "multiplier must be >= 1")
        var kernel = [Double](repeating: 0.0, count: length)
        kernel.withUnsafeMutableBufferPointer { buf in
            guard let base = buf.baseAddress else { return }
            quantap_dsp_make_hann_sinc(base, buf.count, multiplier, cutoff)
        }
        return kernel
    }

    /// Power-of-two tap lengths that tile 4096-frame FFT partitions; clamps snap legacy values to the nearest power.
    enum TapLength {
        static let k16 = 16_384
        static let k32 = 32_768
        static let k64 = 65_536
        static let k128 = 131_072
        static let k256 = 262_144
        static let k1M = 1_048_576
        static let allowed = [k16, k32, k64, k128, k256, k1M]
        static let `default` = k1M

        static func clamped(_ length: Int) -> Int {
            Int(quantap_dsp_sinc_tap_length_clamp(Int32(clamping: length)))
        }

        static func shortLabel(_ length: Int) -> String {
            switch length {
            case k16: "16k"
            case k32: "32k"
            case k64: "64k"
            case k128: "128k"
            case k256: "256k"
            case k1M: "1M"
            default: "\(max(length, 0) / 1_000)k"
            }
        }

        static func pickerLabel(_ length: Int) -> String {
            shortLabel(length)
        }
    }

    struct DelayVisual: Equatable {
        var tapCount: Int
        /// Impulse peak index in high-rate samples.
        var peakIndex: Int

        var peakFraction: Double {
            Double(peakIndex) / Double(max(tapCount - 1, 1))
        }

        func delaySeconds(inputRate: Double, multiplier: Int) -> Double {
            seconds(highRateSamples: peakIndex, inputRate: inputRate, multiplier: multiplier)
        }

        func fillFraction(tapFrames: Int, multiplier: Int) -> Double {
            let filled = max(0, tapFrames) * max(multiplier, 1)
            return min(1, Double(filled) / Double(max(tapCount, 1)))
        }

        func remainingSeconds(tapFrames: Int, multiplier: Int, inputRate: Double) -> Double {
            let filled = max(0, tapFrames) * max(multiplier, 1)
            return seconds(highRateSamples: max(0, peakIndex - filled), inputRate: inputRate, multiplier: multiplier)
        }

        func tapDelayFrames(multiplier: Int) -> Int {
            peakIndex / max(multiplier, 1)
        }

        static func formatSeconds(_ seconds: Double) -> String {
            if seconds < 0.0005 { return "0 ms" }
            return healthMillisecondsLabel(seconds * 1_000)
        }

        private func seconds(highRateSamples: Int, inputRate: Double, multiplier: Int) -> Double {
            let hz = inputRate * Double(max(multiplier, 1))
            guard hz > 1 else { return 0 }
            return Double(max(highRateSamples, 0)) / hz
        }
    }

    struct DelayVisualKey: Equatable, Sendable {
        var length: Int
        var multiplier: Int
        var phase: DSPPhase
        var passband: DSPPassband
        var allowImaging: Bool
        var convolve: DSPConvolve

        init(
            length: Int,
            multiplier: Int,
            phase: DSPPhase,
            passband: DSPPassband = .brickWall,
            allowImaging: Bool = false,
            convolve: DSPConvolve = .polyphase
        ) {
            self.length = length
            self.multiplier = multiplier
            self.phase = phase
            self.passband = passband
            self.allowImaging = allowImaging
            self.convolve = convolve
        }
    }

    static let delayPeakCache = LockedBoundedCache<String, Int>(capacity: 128)
    /// Estimates non-linear-phase peak position from a 255-tap prototype to avoid 1M-tap UI designs.
    static let delayPrototypeLength = 255
    static let hannDCCache = LockedBoundedCache<String, Double>(capacity: 128)

    static func delayVisual(
        length: Int,
        multiplier: Int,
        phase: DSPPhase,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        convolve: DSPConvolve = .polyphase
    ) -> DelayVisual {
        delayVisual(for: DelayVisualKey(
            length: length,
            multiplier: multiplier,
            phase: phase,
            passband: passband,
            allowImaging: allowImaging,
            convolve: convolve
        ))
    }

    static func delayVisual(for key: DelayVisualKey) -> DelayVisual {
        let n = max(key.length, 1)
        let L = max(key.multiplier, 1)
        let visualPhase: DSPPhase = if key.convolve.appliesBandwidthMix(phase: key.phase, multiplier: L) {
            .minimum
        } else {
            key.phase
        }
        let protoMin = cachedPrototypePeak(phase: .minimum, multiplier: L, passband: key.passband, allowImaging: key.allowImaging)
        let protoScaled: Int = switch visualPhase {
        case .intermediate, .passbandLinear:
            cachedPrototypePeak(phase: visualPhase, multiplier: L, passband: key.passband, allowImaging: key.allowImaging)
        default:
            0
        }
        let peak = Int(
            quantap_dsp_delay_visual_peak_index(
                Int32(n),
                Int32(L),
                key.phase.bridgeCode,
                key.convolve.bridgeCode,
                Int32(protoMin),
                Int32(protoScaled)
            )
        )
        return DelayVisual(tapCount: n, peakIndex: peak)
    }

    static func cachedPrototypePeak(
        phase: DSPPhase,
        multiplier: Int,
        passband: DSPPassband,
        allowImaging: Bool
    ) -> Int {
        let band = phase.usesPassband ? passband : .brickWall
        let imaging = phase.usesPassband && allowImaging
        let key = "\(phase.rawValue)|\(multiplier)|\(band.rawValue)|\(imaging)"
        if let hit = delayPeakCache.value(for: key) {
            return hit
        }
        let h = make(length: delayPrototypeLength, multiplier: multiplier, phase: phase, passband: band, allowImaging: imaging)
        let peak = peakIndex(h)
        delayPeakCache.store(peak, for: key)
        return peak
    }

    static func dcMatch(_ kernel: [Double], to reference: [Double]) -> [Double] {
        dcMatch(kernel, toSum: reference.withUnsafeBufferPointer { quantap_dsp_kernel_sum($0.baseAddress, $0.count) })
    }

    static func dcMatch(_ kernel: [Double], toSum: Double) -> [Double] {
        var scaled = kernel
        scaled.withUnsafeMutableBufferPointer { buf in
            guard let base = buf.baseAddress else { return }
            quantap_dspdc_match_to_sum(base, buf.count, toSum)
        }
        return scaled
    }

    static func hannInterpolatorDC(length: Int, multiplier: Int) -> Double {
        let key = "\(length)|\(multiplier)"
        if let hit = hannDCCache.value(for: key) {
            return hit
        }
        let sum = quantap_dsp_hann_interpolator_dc(length, multiplier)
        hannDCCache.store(sum, for: key)
        return sum
    }

    static func zeroStuff(
        interleaved: UnsafePointer<Float>,
        frames: Int,
        channels: Int,
        multiplier: Int,
        left: inout [Double],
        right: inout [Double]
    ) {
        let outFrames = frames * multiplier
        precondition(left.count >= outFrames && right.count >= outFrames)
        guard outFrames > 0 else { return }
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                guard let lp = l.baseAddress, let rp = r.baseAddress else { return }
                quantap_dsp_zero_stuff(interleaved, frames, channels, multiplier, lp, rp)
            }
        }
    }
}

typealias MusicPlayerInfo = QuantapMusicPlayerInfo
