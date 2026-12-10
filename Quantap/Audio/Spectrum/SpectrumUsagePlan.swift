import Dispatch
import Foundation

struct SpectrumUsagePlan: Equatable, Sendable {
    var sampleRate: Double
    var fftSize: SpectrumFFTSize
    var hopFrames: Int
    var live: Bool

    static var targetBinHz: Double {
        quantap_spectrum_usage_target_bin_hz()
    }

    static let idleReadout = "Follows the live rate"
    static let help =
        "FFT length and hop follow the live sample rate. 44.1 kHz keeps about 1.3 Hz per bin and a hop inside one 120 Hz frame. Higher rates use a longer FFT, up to 131072."

    var binHz: Double {
        guard live, fftSize.rawValue > 0 else { return 0 }
        return sampleRate / Double(fftSize.rawValue)
    }

    var hopSeconds: Double {
        guard live, sampleRate > 0 else { return 0 }
        return Double(hopFrames) / sampleRate
    }

    var summary: String {
        packedLine(label: nil)
    }

    /// Two-line Plot readout: "Source" / "DSP" plus rate, FFT size, Hz/bin, and ms
    /// in fixed monospaced columns so the · separators line up.
    private func packedLine(label: String?) -> String {
        guard live, sampleRate > 0, fftSize.rawValue > 0 else { return Self.idleReadout }
        let rate = StreamFormat.rateLabel(for: sampleRate)
        let ms = hopSeconds * 1_000
        guard let label else {
            return String(format: "%@ · %@ · %.2f Hz/bin · %.1f ms", rate, fftSize.pickerLabel, binHz, ms)
        }
        let bin = String(format: "%.2f", binHz)
        let hop = String(format: "%.1f", ms)
        return "\(leftSlot(label, 6)) \(rightSlot(rate, 10)) · \(rightSlot(fftSize.pickerLabel, 6))"
            + " · \(rightSlot(bin, 6)) Hz/bin · \(rightSlot(hop, 4)) ms"
    }

    static func resolve(sampleRate: Double) -> SpectrumUsagePlan {
        from(quantap_spectrum_usage_resolve(sampleRate))
    }

    static func nearestFFT(sampleRate: Double) -> SpectrumFFTSize {
        SpectrumFFTSize.clamped(Int(quantap_spectrum_usage_nearest_fft(sampleRate)))
    }

    static func chooseNearest(_ ranked: [(SpectrumFFTSize, Double)]) -> SpectrumFFTSize {
        var sizes = ranked.map { Int32($0.0.rawValue) }
        var distances = ranked.map(\.1)
        let n = Int32(ranked.count)
        return sizes.withUnsafeMutableBufferPointer { sp in
            distances.withUnsafeMutableBufferPointer { dp in
                guard let sizesPtr = sp.baseAddress, let distPtr = dp.baseAddress else {
                    // C ABI is _Nonnull; empty → 2048 (SpectrumFFTSize.min).
                    return SpectrumFFTSize.min
                }
                return SpectrumFFTSize.clamped(Int(quantap_spectrum_usage_choose_nearest(sizesPtr, distPtr, n)))
            }
        }
    }

    static func hopFrames(fftSize: Int, sampleRate: Double) -> Int {
        Int(quantap_spectrum_usage_hop_frames(Int32(fftSize), sampleRate))
    }

    static func matchingDSPWindow(tap: SpectrumUsagePlan, dsp: SpectrumUsagePlan) -> SpectrumUsagePlan {
        from(quantap_spectrum_usage_matching_dsp(tap.asC, dsp.asC))
    }

    static func shorterWindow(_ a: SpectrumUsagePlan, _ b: SpectrumUsagePlan) -> SpectrumUsagePlan {
        from(quantap_spectrum_usage_shorter(a.asC, b.asC))
    }

    static func readout(tapRate: Double, overlayNyquist: Double, dspLive: Bool) -> String {
        let tap = resolve(sampleRate: tapRate)
        guard tap.live else { return idleReadout }
        guard dspLive else { return tap.summary }
        let dsp = resolve(sampleRate: overlayNyquist * 2)
        guard dsp.live, dsp.fftSize != tap.fftSize || dsp.hopFrames != tap.hopFrames else {
            return tap.summary
        }
        return tap.packedLine(label: "Source") + "\n" + dsp.packedLine(label: "DSP")
    }

    private func rightSlot(_ text: String, _ width: Int) -> String {
        text.count >= width ? text : String(repeating: " ", count: width - text.count) + text
    }

    private func leftSlot(_ text: String, _ width: Int) -> String {
        text.count >= width ? text : text + String(repeating: " ", count: width - text.count)
    }

    private var asC: QuantapSpectrumUsagePlan {
        QuantapSpectrumUsagePlan(
            sampleRate: sampleRate,
            fftSize: Int32(fftSize.rawValue),
            hopFrames: Int32(hopFrames),
            live: live ? 1 : 0
        )
    }

    private static func from(_ p: QuantapSpectrumUsagePlan) -> SpectrumUsagePlan {
        SpectrumUsagePlan(
            sampleRate: p.sampleRate,
            fftSize: SpectrumFFTSize.clamped(Int(p.fftSize)),
            hopFrames: Int(p.hopFrames),
            live: p.live != 0
        )
    }
}

enum SpectrumLRebin {
    static var maxStride: Int {
        Int(quantap_spectrum_lrebin_max_stride())
    }

    static var feedFrames: Int {
        Int(quantap_spectrum_lrebin_feed_frames())
    }

    static func stride(_ multiplier: Int) -> Int {
        Int(quantap_spectrum_lrebin_stride(Int32(multiplier)))
    }

    static func stride(pipeRate: Double, tapRate: Double, multiplier: Int) -> Int {
        Int(quantap_spectrum_lrebin_stride_rates(pipeRate, tapRate, Int32(multiplier)))
    }

    static func sourceFrames(tapFFT: Int, stride: Int) -> Int {
        Int(quantap_spectrum_lrebin_source_frames(Int32(tapFFT), Int32(stride)))
    }

    static func tapPhase(peakIndex: Int, stride: Int) -> Int {
        Int(quantap_spectrum_lrebin_tap_phase(Int32(peakIndex), Int32(stride)))
    }

    static func tapDelayFrames(peakIndex: Int, stride: Int, queuedTapFrames: Int = 0) -> Int {
        Int(quantap_spectrum_lrebin_tap_delay_frames(Int32(peakIndex), Int32(stride), Int32(queuedTapFrames)))
    }

    static func holdEnd(pipeCursor: UInt64, stride: Int, tapDelayFrames: Int) -> UInt64 {
        quantap_spectrum_lrebin_hold_end(pipeCursor, Int32(stride), Int32(tapDelayFrames))
    }

    static func sourceHoldEnd(musicEnd: UInt64, tapDelayFrames: Int) -> UInt64 {
        quantap_spectrum_lrebin_source_hold_end(musicEnd, Int32(tapDelayFrames))
    }

    static func outputDelayTapFrames(
        filterLength: Int,
        multiplier: Int,
        phase: DSPPhase,
        passband: DSPPassband,
        allowImaging: Bool,
        limiterTapFrames: Int
    ) -> Int {
        let step = stride(multiplier)
        let peak = DSPSincKernel.delayVisual(
            length: filterLength,
            multiplier: step,
            phase: phase,
            passband: passband,
            allowImaging: allowImaging
        ).peakIndex
        return tapDelayFrames(peakIndex: peak, stride: step, queuedTapFrames: limiterTapFrames)
    }

    static func outputMusicEnd(tapFrames: UInt64, tapDelayFrames: Int) -> UInt64 {
        quantap_spectrum_lrebin_output_music_end(tapFrames, Int32(tapDelayFrames))
    }

    static func holdEndMatchingPipeLag(
        holdHead: UInt64,
        pipeHead: UInt64,
        pipeEnd: UInt64,
        stride: Int,
        tapDelayFrames: Int
    ) -> UInt64 {
        quantap_spectrum_lrebin_hold_end_matching_pipe_lag(holdHead, pipeHead, pipeEnd, Int32(stride), Int32(tapDelayFrames))
    }

    static func musicEndForPipe(pipeCursor: UInt64, stride: Int, stamped: UInt64) -> UInt64 {
        quantap_spectrum_lrebin_music_end_for_pipe(pipeCursor, Int32(stride), stamped)
    }

    @discardableResult
    static func blockAverageDecimate(
        source: UnsafePointer<Float>,
        sourceFrames: Int,
        stride: Int,
        dest: UnsafeMutablePointer<Float>,
        maxFrames: Int
    ) -> Int {
        Int(quantap_spectrum_block_average_decimate(source, Int32(sourceFrames), Int32(stride), dest, Int32(maxFrames)))
    }
}
