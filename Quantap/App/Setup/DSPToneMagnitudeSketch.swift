import AppKit
import SwiftUI

private final class GhostTraceCache {
    var curve: DSPToneCurve?
    var sampleRate: Double = 0
    var minHz: Double = 0
    var maxHz: Double = 0
    var trace: [(hz: Double, db: Double)] = []

    func resolve(curve: DSPToneCurve, sampleRate: Double, minHz: Double, maxHz: Double) -> [(hz: Double, db: Double)] {
        if self.curve == curve, self.sampleRate == sampleRate, self.minHz == minHz, self.maxHz == maxHz {
            return trace
        }
        let built = DSPParametricEQ.magnitudeTrace(curve, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz, count: 160)
        self.curve = curve
        self.sampleRate = sampleRate
        self.minHz = minHz
        self.maxHz = maxHz
        trace = built
        return built
    }
}

struct DSPToneMagnitudeSketch: View {
    var curve: DSPToneCurve
    var sampleRate: Double
    var nyquist: Double
    var selectedBand: Int
    var abBypass: Bool = false
    /// Ghost overlay (e.g. last OPRA / preset) under Live.
    var ghostCurve: DSPToneCurve?
    var spectrumStore: SpectrumStore?
    var showLiveSpectrum: Bool = false
    var liveSpectrumOpacity: Double = 0.55
    var onSelectBand: (Int) -> Void
    var onDragBand: ((Int, DSPToneBand) -> Void)?

    @Environment(\.dashboardPanelExpanded) private var panelExpanded
    @State private var dragIndex: Int? = nil
    @State private var dragStartQ: Double? = nil
    @State private var ghostCache = GhostTraceCache()

    private var magnitudeHelp: (title: String, text: String) {
        if curve.usesConvolution {
            return (
                "Convolution magnitude",
                "Log Hz, dB magnitude from the imported IR (left ear) × Trim. Off and PEQ Bypass stay a flat 0 dB."
            )
        }
        if curve.usesGraphicEQ {
            return (
                "GraphicEQ magnitude",
                "Log Hz, dB magnitude. GraphicEQ is the imported polyline. Dashed line is without trim; solid is what Source gets. Off and PEQ Bypass stay a flat 0 dB."
            )
        }
        return (
            "PEQ magnitude",
            "Log Hz, dB magnitude. Parametric dots are band centers — drag Fc/gain; ⌥-drag for Q. Dashed line is the bands without trim; solid line is what Source gets. Off and PEQ Bypass stay a flat 0 dB."
        )
    }

    var body: some View {
        GeometryReader { geo in
            Canvas { context, size in
                draw(context: &context, size: size)
            }
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { value in
                        let plot = DSPTonePlot(size: geo.size, minHz: DSPToneBand.minHz, maxHz: max(DSPToneBand.minHz + 1, nyquist))
                        if dragIndex == nil {
                            dragIndex = plot.hitTest(value.location, bands: curve.bands)
                            if let dragIndex { onSelectBand(dragIndex) }
                        }
                        guard let index = dragIndex,
                              curve.bands.indices.contains(index),
                              let onDragBand
                        else { return }
                        var band = curve.bands[index]
                        // Fc = X, gain = Y. Option (⌥) vertical drag adjusts Q.
                        let minHz = DSPToneBand.minHz
                        let maxHz = max(minHz + 1, nyquist)
                        if NSEvent.modifierFlags.contains(.option) {
                            if dragStartQ == nil { dragStartQ = band.q }
                            let base = dragStartQ ?? band.q
                            let dy = Double(value.translation.height)
                            band.q = quantap_dsp_tone_q_from_option_drag(base, dy)
                        } else {
                            let x = min(max(value.location.x, plot.leftPad), plot.leftPad + plot.plotW)
                            let y = min(max(value.location.y, plot.topPad), plot.topPad + plot.plotH)
                            let t = Double((x - plot.leftPad) / max(plot.plotW, 1))
                            let hz = PlotLineCanvas.hz(atFraction: t, minHz: minHz, maxHz: maxHz)
                            let dbT = Double((y - plot.topPad) / max(plot.plotH, 1))
                            let db = PlotLineCanvas.db(atFraction: dbT)
                            band.frequency = hz
                            if band.kind.usesGain {
                                band.gainDb = db
                            }
                        }
                        onDragBand(index, band)
                    }
                    .onEnded { _ in
                        dragIndex = nil
                        dragStartQ = nil
                    }
            )
        }
        .background(
            ZStack {
                RoundedRectangle(cornerRadius: 10)
                    .fill(Color(nsColor: .controlBackgroundColor))
                if let spectrumStore, showLiveSpectrum {
                    DSPToneLiveSpectrumView(
                        store: spectrumStore,
                        nyquist: nyquist,
                        active: showLiveSpectrum && panelExpanded,
                        opacity: liveSpectrumOpacity
                    )
                    .allowsHitTesting(false)
                    .clipShape(RoundedRectangle(cornerRadius: 10))
                }
            }
        )
        .infoHover(magnitudeHelp.text, title: magnitudeHelp.title)
        .accessibilityLabel(magnitudeHelp.title)
    }

    private func draw(context: inout GraphicsContext, size: CGSize) {
        let minHz = DSPToneBand.minHz
        let maxHz = max(minHz + 1, nyquist)
        let plot = DSPTonePlot(size: size, minHz: minHz, maxHz: maxHz)

        var minorGrid = Path()
        for f in PlotLineCanvas.tonePlotMinorHz where f > minHz && f < maxHz {
            let px = plot.x(forHz: f)
            minorGrid.move(to: CGPoint(x: px, y: plot.topPad))
            minorGrid.addLine(to: CGPoint(x: px, y: plot.topPad + plot.plotH))
        }
        context.stroke(minorGrid, with: .color(Color.secondary.opacity(0.10)), lineWidth: 1)

        var majorGrid = Path()
        for f in PlotLineCanvas.tonePlotMajorHz where f >= minHz && f <= maxHz {
            let px = plot.x(forHz: f)
            majorGrid.move(to: CGPoint(x: px, y: plot.topPad))
            majorGrid.addLine(to: CGPoint(x: px, y: plot.topPad + plot.plotH))
        }
        context.stroke(majorGrid, with: .color(Color.secondary.opacity(0.20)), lineWidth: 1)

        var dbGrid = Path()
        for db in PlotLineCanvas.tonePlotDbTicks {
            let py = plot.y(forDb: db)
            dbGrid.move(to: CGPoint(x: plot.leftPad, y: py))
            dbGrid.addLine(to: CGPoint(x: plot.leftPad + plot.plotW, y: py))
        }
        context.stroke(dbGrid, with: .color(Color.secondary.opacity(0.12)), lineWidth: 1)

        let zY = plot.y(forDb: 0)
        PlotLineCanvas.stroke(
            &context,
            from: CGPoint(x: plot.leftPad, y: zY),
            to: CGPoint(x: plot.leftPad + plot.plotW, y: zY),
            color: Color.secondary.opacity(0.50),
            width: 1
        )

        if maxHz > 20_000 {
            let x20k = plot.x(forHz: 20_000)
            PlotLineCanvas.stroke(
                &context,
                from: CGPoint(x: x20k, y: plot.topPad),
                to: CGPoint(x: x20k, y: plot.topPad + plot.plotH),
                color: Color.secondary.opacity(0.32),
                width: 1,
                dashOn: 3,
                dashOff: 3
            )
        }

        let nx = plot.x(forHz: nyquist)
        PlotLineCanvas.stroke(
            &context,
            from: CGPoint(x: nx, y: plot.topPad),
            to: CGPoint(x: nx, y: plot.topPad + plot.plotH),
            color: Color.orange.opacity(0.45),
            width: 1,
            dashOn: 3,
            dashOff: 3
        )

        for db in PlotLineCanvas.tonePlotDbTicks {
            let label = db == 0 ? "0" : String(format: "%+.0f", db)
            context.draw(
                Text(label).font(.caption2.monospacedDigit()).foregroundColor(.secondary),
                at: CGPoint(x: plot.leftPad - 4, y: plot.y(forDb: db)),
                anchor: .trailing
            )
        }

        var preview = curve
        preview.on = true
        let live = curve.on && !abBypass
        let playback: [(hz: Double, db: Double)] = (live && curve.isShaping)
            ? DSPParametricEQ.magnitudeTrace(
                curve,
                sampleRate: sampleRate,
                minHz: minHz,
                maxHz: maxHz,
                count: 160
            )
            : []
        let bandsOnly: [(hz: Double, db: Double)]? = {
            guard live, !playback.isEmpty, abs(curve.trimDb) >= 0.05 else { return nil }
            let trim = curve.trimDb
            return playback.map { (hz: $0.hz, db: $0.db - trim) }
        }()

        if let bandsOnly {
            strokeTrace(bandsOnly, on: plot, in: &context, color: .secondary.opacity(0.55), width: 1, dashed: true)
        }

        if let ghost = ghostCurve, ghost.isShaping {
            let ghostTrace = ghostCache.resolve(curve: ghost, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz)
            strokeTrace(ghostTrace, on: plot, in: &context, color: .purple.opacity(0.45), width: 1.2, dashed: true)
        }

        let previewTrace: [(hz: Double, db: Double)]? = (!live && preview.isShaping)
            ? DSPParametricEQ.magnitudeTrace(
                preview,
                sampleRate: sampleRate,
                minHz: minHz,
                maxHz: maxHz,
                count: 160
            )
            : nil

        if live, curve.isShaping {
            fillTrace(playback, on: plot, zeroY: zY, in: &context)
            strokeTrace(playback, on: plot, in: &context, color: .blue.opacity(0.95), width: 1.8, dashed: false)
        } else {
            PlotLineCanvas.stroke(
                &context,
                from: CGPoint(x: plot.leftPad, y: zY),
                to: CGPoint(x: plot.leftPad + plot.plotW, y: zY),
                color: abBypass && curve.on ? Color.orange.opacity(0.95) : Color.blue.opacity(live ? 0.9 : 0.35),
                width: 1.6
            )
            if let parked = previewTrace {
                strokeTrace(parked, on: plot, in: &context, color: .blue.opacity(0.45), width: 1.2, dashed: true)
            }
        }

        if !curve.usesGraphicEQ, !curve.usesConvolution,
           curve.bands.indices.contains(selectedBand),
           curve.bands[selectedBand].shapes {
            let solo = DSPToneCurve(on: true, trimDb: 0, bands: [curve.bands[selectedBand]])
                .clamped(sampleRate: sampleRate)
            let ghost = DSPParametricEQ.magnitudeTrace(solo, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz, count: 120)
            strokeTrace(
                ghost,
                on: plot,
                in: &context,
                color: PlotLineCanvas.tonePlotBandColor(selectedBand).opacity(0.55),
                width: 1.1,
                dashed: false
            )
            let hx = plot.x(forHz: curve.bands[selectedBand].frequency)
            PlotLineCanvas.stroke(
                &context,
                from: CGPoint(x: hx, y: plot.topPad),
                to: CGPoint(x: hx, y: plot.topPad + plot.plotH),
                color: PlotLineCanvas.tonePlotBandColor(selectedBand).opacity(0.35),
                width: 1
            )
        }

        let markerTrace: [(hz: Double, db: Double)] = if live, curve.isShaping {
            playback
        } else if let previewTrace {
            previewTrace
        } else {
            playback
        }

        if !curve.usesGraphicEQ {
            var markerHz: [Double] = []
            var markerDb: [Double] = []
            if !markerTrace.isEmpty {
                markerHz.reserveCapacity(markerTrace.count)
                markerDb.reserveCapacity(markerTrace.count)
                for sample in markerTrace {
                    markerHz.append(sample.hz)
                    markerDb.append(sample.db)
                }
            }
            for (index, band) in curve.bands.enumerated() where band.shapes || (band.enabled && selectedBand == index) {
                let px = plot.x(forHz: band.frequency)
                let dbAtBand = markerHz.isEmpty
                    ? 0
                    : plot.interpolateDb(band.frequency, freqs: markerHz, gains: markerDb)
                let py = plot.y(forDb: dbAtBand)
                let selected = index == selectedBand
                let radius: CGFloat = selected ? 5 : 3.4
                let rect = CGRect(x: px - radius, y: py - radius, width: radius * 2, height: radius * 2)
                context.fill(Path(ellipseIn: rect), with: .color(PlotLineCanvas.tonePlotBandColor(index)))
                if selected {
                    context.stroke(
                        Path(ellipseIn: rect.insetBy(dx: -1.5, dy: -1.5)),
                        with: .color(.primary.opacity(0.85)),
                        lineWidth: 1
                    )
                }
            }
        }

        if live, curve.isShaping, let peak = markerTrace.max(by: { $0.db < $1.db }), abs(peak.db) >= 0.15 {
            let label = String(format: "peak %+.1f dB", peak.db)
            let color: Color = peak.db > 0.4 ? .orange : .secondary
            var pt = CGPoint(x: plot.x(forHz: peak.hz), y: plot.y(forDb: peak.db) - 8)
            pt.x = min(max(pt.x, plot.leftPad + 36), plot.leftPad + plot.plotW - 8)
            pt.y = max(pt.y, plot.topPad + 2)
            context.draw(Text(label).font(.caption2.monospacedDigit()).foregroundColor(color), at: pt, anchor: .bottom)
        }

        let ticks: [(Double, String)] = [
            (20, "20"),
            (100, "100"),
            (1_000, "1k"),
            (10_000, "10k"),
            (20_000, "20k"),
        ]
        for (f, label) in ticks where f <= maxHz {
            let tx = min(plot.x(forHz: f), plot.leftPad + plot.plotW - 10)
            context.draw(
                Text(label).font(.caption2).foregroundColor(.secondary),
                at: CGPoint(x: tx, y: size.height - 6),
                anchor: .bottom
            )
        }
        context.draw(
            Text("Nyquist").font(.caption2).foregroundColor(.orange.opacity(0.9)),
            at: CGPoint(x: min(nx, plot.leftPad + plot.plotW), y: 4),
            anchor: .topTrailing
        )
    }

    private func strokeTrace(
        _ points: [(hz: Double, db: Double)],
        on plot: DSPTonePlot,
        in context: inout GraphicsContext,
        color: Color,
        width: CGFloat,
        dashed: Bool
    ) {
        let plotted = points.map { CGPoint(x: plot.x(forHz: $0.hz), y: plot.y(forDb: $0.db)) }
        PlotLineCanvas.stroke(&context, points: plotted, color: color, width: width, dashOn: dashed ? 4 : 0, dashOff: dashed ? 3 : 0)
    }

    private func fillTrace(
        _ points: [(hz: Double, db: Double)],
        on plot: DSPTonePlot,
        zeroY: CGFloat,
        in context: inout GraphicsContext
    ) {
        guard let first = points.first, let last = points.last else { return }
        var path = Path()
        path.move(to: CGPoint(x: plot.x(forHz: first.hz), y: zeroY))
        for sample in points {
            path.addLine(to: CGPoint(x: plot.x(forHz: sample.hz), y: plot.y(forDb: sample.db)))
        }
        path.addLine(to: CGPoint(x: plot.x(forHz: last.hz), y: zeroY))
        path.closeSubpath()
        context.fill(path, with: .color(.blue.opacity(0.10)))
    }
}
