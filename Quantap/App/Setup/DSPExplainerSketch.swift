import AppKit
import QuantapCore
import SwiftUI

enum DSPExplainerSketch {
    private struct KernelKey: Equatable, Hashable, Sendable {
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var enabled: Bool
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var multiplier: Int
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var taps: Int
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var phase: DSPPhase
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var passband: DSPPassband
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var allowImaging: Bool
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var prototype: DSPPrototype
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var phaseMath: DSPPhaseMath
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var hybridSplit: DSPHybridSplit
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var convolve: DSPConvolve

        init(_ s: DSPComboSnapshot) {
            enabled = s.enabled
            multiplier = s.multiplier
            taps = s.taps
            phase = s.phase
            passband = s.passband
            allowImaging = s.allowImaging
            prototype = s.prototype
            phaseMath = s.phaseMath
            hybridSplit = s.hybridSplit
            convolve = s.convolve
        }
    }

    private struct PlotCacheKey: Equatable, Hashable, Sendable {
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var primary: KernelKey
        // periphery:ignore - cache key via synthesized Hashable/Equatable
        var compare: KernelKey?
    }

    private static let plotCache = LockedBoundedCache<PlotCacheKey, DSPExplainerPlot>(capacity: 8)

    static func make(_ snap: DSPComboSnapshot, compare: DSPComboSnapshot? = nil) -> DSPExplainerPlot {
        let key = PlotCacheKey(primary: KernelKey(snap), compare: compare.map(KernelKey.init))
        if let hit = plotCache.value(for: key) {
            return hit
        }
        var plot = makeBase(snap)
        if let compare, kernelsDiffer(snap, compare), let extra = compareTrace(compare) {
            plot.traces.append(extra)
            plot.caption = "Blue is current. Purple is the compare interpolator. Each marker is that path’s peak."
            plot.help = "Two interpolators on the same Source rate clock. Peaks line up in time after pad."
        } else if compare != nil {
            plot.caption = "Same kernel on both interpolators. Teal fill is current; purple fill is compare catching up."
        }
        let computedPlot = plot
        plotCache.store(computedPlot, for: key)
        return computedPlot
    }

    private static func kernelsDiffer(_ a: DSPComboSnapshot, _ b: DSPComboSnapshot) -> Bool {
        a.phase != b.phase
            || a.taps != b.taps
            || a.passband != b.passband
            || a.allowImaging != b.allowImaging
            || a.prototype != b.prototype
            || a.phaseMath != b.phaseMath
            || a.hybridSplit != b.hybridSplit
            || a.convolve != b.convolve
    }

    private static func compareTrace(_ snap: DSPComboSnapshot) -> DSPExplainerTrace? {
        let n = 129
        let L = max(2, min(4, max(snap.multiplier, 1)))
        let kernel = DSPSincKernel.make(
            length: n,
            multiplier: L,
            phase: snap.phase,
            passband: snap.passband,
            allowImaging: snap.allowImaging,
            prototype: snap.prototype,
            phaseMath: snap.phaseMath
        )
        return DSPExplainerTrace(samples: kernel, color: DSPExplainerInk.kernelB, label: snap.phase.explainerPickerLabel, lineWidth: 1.3)
    }

    private static func makeBase(_ snap: DSPComboSnapshot) -> DSPExplainerPlot {
        let n = 129
        let L = max(2, min(4, max(snap.multiplier, 1)))
        let phase = snap.phase
        let conv = DSPCompatible.clampConvolve(snap.convolve, phase: phase)
        let half = conv.appliesHalfband(phase: phase, multiplier: max(snap.multiplier, 1))
        let bandwidth = conv.appliesBandwidthMix(phase: phase, multiplier: max(snap.multiplier, 1))

        if !snap.enabled {
            var impulse = Array(repeating: 0.0, count: n)
            impulse[0] = 1
            return DSPExplainerPlot(
                traces: [DSPExplainerTrace(
                    samples: impulse,
                    color: DSPExplainerInk.kernel,
                    label: "Tap click — no filter"
                )],
                peakFraction: 0,
                caption: "Not the music. A click with DSP off — it comes out now.",
                help: nil
            )
        }

        if half {
            let lin = DSPSincKernel.make(length: n, multiplier: L, phase: .linear)
            return plot(
                traces: [DSPExplainerTrace(
                    samples: lin,
                    color: DSPExplainerInk.kernel,
                    label: loc("Halfband (centred)")
                )],
                peakFraction: DSPSincKernel.DelayVisual(tapCount: n, peakIndex: (n - 1) / 2).peakFraction,
                dual: false
            )
        }
        if bandwidth {
            let minp = DSPSincKernel.make(length: n, multiplier: L, phase: .minimum)
            return plot(
                traces: [DSPExplainerTrace(
                    samples: minp,
                    color: DSPExplainerInk.kernelB,
                    label: "Min-phase (tones + hits)"
                )],
                peakFraction: Double(DSPSincKernel.peakIndex(minp)) / Double(n - 1),
                dual: false
            )
        }
        if phase.usesDualInterpolators {
            let lin = DSPSincKernel.make(length: n, multiplier: L, phase: .linear)
            let minp = DSPSincKernel.make(length: n, multiplier: L, phase: .minimum)
            let aligned = align(minp, toPeakAt: DSPSincKernel.peakIndex(lin))
            let names = dualLabels(phase: phase, split: snap.hybridSplit)
            let combined = DSPSincKernel.clickCombined(linear: lin, alignedMin: aligned)
            return plot(
                traces: [
                    DSPExplainerTrace(samples: lin, color: DSPExplainerInk.kernel, label: names.linear, lineWidth: 1.3),
                    DSPExplainerTrace(samples: aligned, color: DSPExplainerInk.kernelB, label: names.minPhase, lineWidth: 1.3),
                    DSPExplainerTrace(
                        samples: combined,
                        color: DSPExplainerInk.combined,
                        label: "Combined (this click)",
                        lineWidth: 2.3
                    ),
                ],
                peakFraction: 0.5,
                dual: true
            )
        }
        let kernel = DSPSincKernel.make(
            length: n,
            multiplier: L,
            phase: phase,
            passband: snap.passband,
            allowImaging: snap.allowImaging,
            prototype: snap.prototype,
            phaseMath: snap.phaseMath
        )
        let peak = DSPSincKernel.peakIndex(kernel)
        return plot(
            traces: [DSPExplainerTrace(
                samples: kernel,
                color: DSPExplainerInk.kernel,
                label: snap.phase.explainerPickerLabel
            )],
            peakFraction: Double(peak) / Double(max(n - 1, 1)),
            dual: false
        )
    }

    private static func plot(
        traces: [DSPExplainerTrace],
        peakFraction: Double,
        dual: Bool
    ) -> DSPExplainerPlot {
        let caption = if dual, traces.count >= 2 {
            "Not stereo and not left/right. Blue and purple are the two paths. The heavier line is this click: wait follows linear; the hit leans min-phase. A held tone would stay on blue."
        } else {
            "Not the music. One click through this filter. Left of the dashed line is waiting or pre-echo; the peak is when you hear that click; right is ring."
        }
        return DSPExplainerPlot(
            traces: traces,
            peakFraction: peakFraction,
            caption: caption,
            help: dual ? "Heavier line is this click, not a 50/50 blend." : nil
        )
    }

    private static func dualLabels(
        phase: DSPPhase,
        split: DSPHybridSplit
    ) -> (linear: String, minPhase: String) {
        switch phase {
        case .hybridBands:
            switch split {
            case .complementary:
                ("Linear-phase · lows", "Min-phase · highs")
            case .hpss:
                ("Linear-phase · tones", "Min-phase · hits")
            @unknown default:
                ("Linear-phase · lows", "Min-phase · highs")
            }
        case .hybridTransient:
            switch split {
            case .complementary:
                ("Linear-phase · tones", "Min-phase · hits")
            case .hpss:
                ("Linear-phase · harmonic", "Min-phase · percussive")
            @unknown default:
                ("Linear-phase · tones", "Min-phase · hits")
            }
        default:
            ("Linear-phase", "Min-phase")
        }
    }

    private static func align(_ samples: [Double], toPeakAt target: Int) -> [Double] {
        let peak = DSPSincKernel.peakIndex(samples)
        let shift = target - peak
        if shift == 0 { return samples }
        if shift > 0 {
            let pad = min(shift, samples.count)
            return Array(repeating: 0, count: pad) + Array(samples.dropLast(pad))
        }
        let drop = min(-shift, samples.count)
        return Array(samples.dropFirst(drop)) + Array(repeating: 0, count: drop)
    }
}
