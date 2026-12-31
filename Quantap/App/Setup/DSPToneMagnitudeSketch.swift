import AppKit
import SwiftUI

private final class MagnitudeTraceCache {
    var curve: DSPToneCurve?
    var sampleRate: Double = 0
    var minHz: Double = 0
    var maxHz: Double = 0
    var count: Int = 0
    var trace: [(hz: Double, db: Double)] = []

    func resolve(
        curve: DSPToneCurve,
        sampleRate: Double,
        minHz: Double,
        maxHz: Double,
        count: Int = 160
    ) -> [(hz: Double, db: Double)] {
        if self.curve == curve,
           self.sampleRate == sampleRate,
           self.minHz == minHz,
           self.maxHz == maxHz,
           self.count == count {
            return trace
        }
        let built = DSPToneResponse.magnitudeTrace(curve, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz, count: count)
        self.curve = curve
        self.sampleRate = sampleRate
        self.minHz = minHz
        self.maxHz = maxHz
        self.count = count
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
    var allowGraphicDrag: Bool = false
    var onDragGraphicNodes: (([(Int, Double)]) -> Void)?

    @Environment(\.dashboardPanelExpanded) private var panelExpanded
    @State private var dragIndex: Int? = nil
    @State private var dragStartBand: DSPToneBand? = nil
    @State private var dragStartQ: Double? = nil
    @State private var dragDidMove = false
    @State private var lastGraphicDragIndex: Int? = nil
    @State private var lastGraphicDragDb: Double? = nil
    @State private var activeGraphicDragHUD: (hz: Double, db: Double)? = nil
    @State private var isOptionDrag = false
    @State private var playbackCache = MagnitudeTraceCache()
    @State private var previewCache = MagnitudeTraceCache()
    @State private var ghostCache = MagnitudeTraceCache()
    @State private var soloCache = MagnitudeTraceCache()

    private var magnitudeHelp: (title: String, text: String) {
        if curve.usesConvolution {
            return (
                loc("Convolution magnitude"),
                loc("Log Hz, dB magnitude from the imported IR (left ear) × Trim. Off and PEQ Bypass stay a flat 0 dB.")
            )
        }
        if curve.usesGraphicEQ {
            return (
                loc("GraphicEQ magnitude"),
                loc("Log Hz, dB magnitude. GraphicEQ is the imported polyline. Dashed line is without trim; solid is what Source gets. Off and PEQ Bypass stay a flat 0 dB.")
            )
        }
        return (
            loc("PEQ magnitude"),
            loc("Log Hz, dB magnitude. Parametric dots are band centres — drag Fc/gain; ⌥-drag for Q. Dashed line is the bands without trim; solid line is what Source gets. Off and PEQ Bypass stay a flat 0 dB.")
        )
    }

    var body: some View {
        GeometryReader { geo in
            Canvas { context, size in
                draw(context: &context, size: size)
            }
            .gesture(bandDragGesture(size: geo.size))
            .simultaneousGesture(bandResetTapGesture(size: geo.size))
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

    private func bandDragGesture(size: CGSize) -> some Gesture {
        DragGesture(minimumDistance: 0)
            .onChanged { value in
                handleBandDrag(value: value, size: size)
            }
            .onEnded { _ in
                dragIndex = nil
                dragStartBand = nil
                dragStartQ = nil
                dragDidMove = false
                isOptionDrag = false
                lastGraphicDragIndex = nil
                lastGraphicDragDb = nil
                activeGraphicDragHUD = nil
            }
    }

    private func nearestGraphicNodeIndex(hz: Double) -> Int? {
        guard !curve.graphicNodes.isEmpty else { return nil }
        let targetLog = log(max(hz, 1.0))
        var bestIdx = 0
        var bestDist = Double.infinity
        for (i, node) in curve.graphicNodes.enumerated() {
            let dist = abs(log(max(node.hz, 1.0)) - targetLog)
            if dist < bestDist {
                bestDist = dist
                bestIdx = i
            }
        }
        return bestIdx
    }

    private func handleBandDrag(value: DragGesture.Value, size: CGSize) {
        if curve.usesGraphicEQ {
            guard allowGraphicDrag, !curve.graphicNodes.isEmpty, let onDragGraphicNodes else { return }
            if !dragDidMove {
                guard hypot(value.translation.width, value.translation.height) >= 3 else { return }
                dragDidMove = true
            }
            let minHz = DSPToneBand.minHz
            let maxHz = max(minHz + 1, nyquist)
            let plot = DSPTonePlot(size: size, minHz: minHz, maxHz: maxHz)
            let curX = min(max(value.location.x, plot.leftPad), plot.leftPad + plot.plotW)
            let curY = min(max(value.location.y, plot.topPad), plot.topPad + plot.plotH)
            let curHz = PlotLineCanvas.hz(atFraction: Double((curX - plot.leftPad) / max(plot.plotW, 1)), minHz: minHz, maxHz: maxHz)
            let rawDb = PlotLineCanvas.db(atFraction: Double((curY - plot.topPad) / max(plot.plotH, 1)))
            let curDb = min(max(rawDb - curve.trimDb, DSPToneBand.minGainDb), DSPToneBand.maxGainDb)
            guard let curIdx = nearestGraphicNodeIndex(hz: curHz) else { return }
            var updates: [(Int, Double)] = []
            if let prevIdx = lastGraphicDragIndex, let prevDb = lastGraphicDragDb, prevIdx != curIdx {
                let steps = abs(curIdx - prevIdx)
                let dir = curIdx > prevIdx ? 1 : -1
                for step in 0...steps {
                    let t = Double(step) / Double(steps)
                    updates.append((prevIdx + step * dir, prevDb + (curDb - prevDb) * t))
                }
            } else {
                updates.append((curIdx, curDb))
            }
            lastGraphicDragIndex = curIdx
            lastGraphicDragDb = curDb
            activeGraphicDragHUD = (curve.graphicNodes[curIdx].hz, curDb)
            onDragGraphicNodes(updates)
            return
        }
        guard !curve.usesConvolution else { return }
        let minHz = DSPToneBand.minHz
        let maxHz = max(minHz + 1, nyquist)
        let plot = DSPTonePlot(size: size, minHz: minHz, maxHz: maxHz)
        if dragIndex == nil {
            let trace = resolvedMarkerTrace(minHz: minHz, maxHz: maxHz)
            if let hit = plot.hitTest(value.location, bands: curve.bands, trace: trace),
               curve.bands.indices.contains(hit) {
                dragIndex = hit
                dragStartBand = curve.bands[hit]
                dragStartQ = curve.bands[hit].q
                dragDidMove = false
                isOptionDrag = false
                onSelectBand(hit)
            }
            return
        }
        guard let index = dragIndex,
              let baseBand = dragStartBand,
              curve.bands.indices.contains(index),
              let onDragBand
        else { return }
        if !dragDidMove {
            guard hypot(value.translation.width, value.translation.height) >= 3 else { return }
            dragDidMove = true
        }
        var band = curve.bands[index]
        // Fc = X, gain = Y. Option (⌥) vertical drag adjusts Q.
        if NSEvent.modifierFlags.contains(.option) {
            let baseQ = dragStartQ ?? baseBand.q
            band.q = quantap_dsp_tone_q_from_option_drag(baseQ, Double(value.translation.height))
            isOptionDrag = true
        } else {
            isOptionDrag = false
            let startX = min(max(value.startLocation.x, plot.leftPad), plot.leftPad + plot.plotW)
            let curX = min(max(value.location.x, plot.leftPad), plot.leftPad + plot.plotW)
            let startT = Double((startX - plot.leftPad) / max(plot.plotW, 1))
            let curT = Double((curX - plot.leftPad) / max(plot.plotW, 1))
            let startHz = PlotLineCanvas.hz(atFraction: startT, minHz: minHz, maxHz: maxHz)
            let curHz = PlotLineCanvas.hz(atFraction: curT, minHz: minHz, maxHz: maxHz)
            band.frequency = min(max(baseBand.frequency * (curHz / max(startHz, 1e-6)), minHz), maxHz)
            if band.kind.usesGain {
                let startY = min(max(value.startLocation.y, plot.topPad), plot.topPad + plot.plotH)
                let curY = min(max(value.location.y, plot.topPad), plot.topPad + plot.plotH)
                let startDb = PlotLineCanvas.db(atFraction: Double((startY - plot.topPad) / max(plot.plotH, 1)))
                let curDb = PlotLineCanvas.db(atFraction: Double((curY - plot.topPad) / max(plot.plotH, 1)))
                band.gainDb = min(
                    max(baseBand.gainDb + (curDb - startDb), DSPToneBand.minGainDb),
                    DSPToneBand.maxGainDb
                )
            }
        }
        onDragBand(index, band)
    }

    private func bandResetTapGesture(size: CGSize) -> some Gesture {
        SpatialTapGesture(count: 2)
            .onEnded { value in
                let minHz = DSPToneBand.minHz
                let maxHz = max(minHz + 1, nyquist)
                let plot = DSPTonePlot(size: size, minHz: minHz, maxHz: maxHz)
                if curve.usesGraphicEQ {
                    guard allowGraphicDrag, let onDragGraphicNodes else { return }
                    let curX = min(max(value.location.x, plot.leftPad), plot.leftPad + plot.plotW)
                    let curHz = PlotLineCanvas.hz(atFraction: Double((curX - plot.leftPad) / max(plot.plotW, 1)), minHz: minHz, maxHz: maxHz)
                    guard let idx = nearestGraphicNodeIndex(hz: curHz) else { return }
                    onDragGraphicNodes([(idx, 0.0)])
                    return
                }
                guard !curve.usesConvolution, let onDragBand else { return }
                let trace = resolvedMarkerTrace(minHz: minHz, maxHz: maxHz)
                guard let index = plot.hitTest(value.location, bands: curve.bands, trace: trace),
                      curve.bands.indices.contains(index)
                else { return }
                onSelectBand(index)
                var band = curve.bands[index]
                guard band.kind.usesGain else { return }
                band.gainDb = 0
                onDragBand(index, band)
            }
    }

    private func draw(context: inout GraphicsContext, size: CGSize) {
        let minHz = DSPToneBand.minHz
        let maxHz = max(minHz + 1, nyquist)
        let plot = DSPTonePlot(size: size, minHz: minHz, maxHz: maxHz)
        let zY = plot.y(forDb: 0)
        drawGridLines(plot: plot, minHz: minHz, maxHz: maxHz, zeroY: zY, in: &context)
        drawDbLabels(plot: plot, in: &context)
        let markerTrace = drawTraces(plot: plot, minHz: minHz, maxHz: maxHz, zeroY: zY, in: &context)
        drawSelectedBandOverlay(plot: plot, minHz: minHz, maxHz: maxHz, in: &context)
        drawBandMarkers(plot: plot, markerTrace: markerTrace, in: &context)
        drawPeakAndAxisLabels(plot: plot, maxHz: maxHz, markerTrace: markerTrace, size: size, in: &context)
        if dragDidMove, let index = dragIndex, curve.bands.indices.contains(index) {
            drawDragHUD(band: curve.bands[index], index: index, markerTrace: markerTrace, plot: plot, in: &context)
        } else if let hud = activeGraphicDragHUD {
            drawGraphicDragHUD(hz: hud.hz, db: hud.db, plot: plot, in: &context)
        }
    }

    private func drawGridLines(
        plot: DSPTonePlot,
        minHz: Double,
        maxHz: Double,
        zeroY: CGFloat,
        in context: inout GraphicsContext
    ) {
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

        PlotLineCanvas.stroke(
            &context,
            from: CGPoint(x: plot.leftPad, y: zeroY),
            to: CGPoint(x: plot.leftPad + plot.plotW, y: zeroY),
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
    }

    private func drawDbLabels(plot: DSPTonePlot, in context: inout GraphicsContext) {
        for db in PlotLineCanvas.tonePlotDbTicks {
            let label = db == 0 ? "0" : String(format: "%+.0f", db)
            context.draw(
                Text(label).font(.caption2.monospacedDigit()).foregroundColor(.secondary),
                at: CGPoint(x: plot.leftPad - 4, y: plot.y(forDb: db)),
                anchor: .trailing
            )
        }
    }

    private func drawTraces(
        plot: DSPTonePlot,
        minHz: Double,
        maxHz: Double,
        zeroY: CGFloat,
        in context: inout GraphicsContext
    ) -> [(hz: Double, db: Double)] {
        var preview = curve
        preview.on = true
        let live = curve.on && !abBypass
        let playback: [(hz: Double, db: Double)] = (live && curve.isShaping)
            ? playbackCache.resolve(curve: curve, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz)
            : []
        if live, !playback.isEmpty, abs(curve.trimDb) >= 0.05 {
            let trim = curve.trimDb
            let bandsOnly = playback.map { (hz: $0.hz, db: $0.db - trim) }
            strokeTrace(bandsOnly, on: plot, in: &context, color: .secondary.opacity(0.55), width: 1, dashed: true)
        }
        if let ghost = ghostCurve, ghost.isShaping {
            let ghostTrace = ghostCache.resolve(curve: ghost, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz)
            strokeTrace(ghostTrace, on: plot, in: &context, color: .purple.opacity(0.45), width: 1.2, dashed: true)
        }
        let previewTrace: [(hz: Double, db: Double)]? = (!live && preview.isShaping)
            ? previewCache.resolve(curve: preview, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz)
            : nil
        if live, curve.isShaping {
            fillTrace(playback, on: plot, zeroY: zeroY, in: &context)
            strokeTrace(playback, on: plot, in: &context, color: .blue.opacity(0.95), width: 1.8, dashed: false)
        } else {
            PlotLineCanvas.stroke(
                &context,
                from: CGPoint(x: plot.leftPad, y: zeroY),
                to: CGPoint(x: plot.leftPad + plot.plotW, y: zeroY),
                color: abBypass && curve.on ? Color.orange.opacity(0.95) : Color.blue.opacity(live ? 0.9 : 0.35),
                width: 1.6
            )
            if let parked = previewTrace {
                strokeTrace(parked, on: plot, in: &context, color: .blue.opacity(0.45), width: 1.2, dashed: true)
            }
        }
        if live, curve.isShaping { return playback }
        if let previewTrace { return previewTrace }
        return playback
    }

    private func drawSelectedBandOverlay(
        plot: DSPTonePlot,
        minHz: Double,
        maxHz: Double,
        in context: inout GraphicsContext
    ) {
        guard !curve.usesGraphicEQ, !curve.usesConvolution,
              curve.bands.indices.contains(selectedBand),
              curve.bands[selectedBand].shapes
        else { return }
        let solo = DSPToneCurve(on: true, trimDb: 0, bands: [curve.bands[selectedBand]])
            .clamped(sampleRate: sampleRate)
        let ghost = soloCache.resolve(curve: solo, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz, count: 120)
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

    private func drawBandMarkers(
        plot: DSPTonePlot,
        markerTrace: [(hz: Double, db: Double)],
        in context: inout GraphicsContext
    ) {
        guard !curve.usesGraphicEQ else { return }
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
            let dbAtBand = markerHz.isEmpty ? 0 : plot.interpolateDb(band.frequency, freqs: markerHz, gains: markerDb)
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

    private func drawPeakAndAxisLabels(
        plot: DSPTonePlot,
        maxHz: Double,
        markerTrace: [(hz: Double, db: Double)],
        size: CGSize,
        in context: inout GraphicsContext
    ) {
        let live = curve.on && !abBypass
        if live, curve.isShaping, let peak = markerTrace.max(by: { $0.db < $1.db }), abs(peak.db) >= 0.15 {
            let label = String(format: "peak %+.1f dB", peak.db)
            let color: Color = peak.db > 0.4 ? .orange : .secondary
            var pt = CGPoint(x: plot.x(forHz: peak.hz), y: plot.y(forDb: peak.db) - 8)
            pt.x = min(max(pt.x, plot.leftPad + 36), plot.leftPad + plot.plotW - 8)
            pt.y = max(pt.y, plot.topPad + 2)
            context.draw(Text(label).font(.caption2.monospacedDigit()).foregroundColor(color), at: pt, anchor: .bottom)
        }
        let ticks: [(Double, String)] = [(20, "20"), (100, "100"), (1_000, "1k"), (10_000, "10k"), (20_000, "20k")]
        for (f, label) in ticks where f <= maxHz {
            let tx = min(plot.x(forHz: f), plot.leftPad + plot.plotW - 10)
            context.draw(Text(label).font(.caption2).foregroundColor(.secondary), at: CGPoint(x: tx, y: size.height - 6), anchor: .bottom)
        }
        let nx = plot.x(forHz: nyquist)
        context.draw(
            Text("Nyquist").font(.caption2).foregroundColor(.orange.opacity(0.9)),
            at: CGPoint(x: min(nx, plot.leftPad + plot.plotW), y: 4),
            anchor: .topTrailing
        )
    }

    private func resolvedMarkerTrace(minHz: Double, maxHz: Double) -> [(hz: Double, db: Double)] {
        let live = curve.on && !abBypass
        if live, curve.isShaping {
            return playbackCache.resolve(curve: curve, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz)
        }
        var preview = curve
        preview.on = true
        if !live, preview.isShaping {
            return previewCache.resolve(curve: preview, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz)
        }
        return []
    }

    private func drawDragHUD(
        band: DSPToneBand,
        index: Int,
        markerTrace: [(hz: Double, db: Double)],
        plot: DSPTonePlot,
        in context: inout GraphicsContext
    ) {
        let px = plot.x(forHz: band.frequency)
        let dbAtBand = markerTrace.isEmpty
            ? (band.kind.usesGain ? band.gainDb : 0)
            : plot.interpolateDb(band.frequency, trace: markerTrace)
        let py = plot.y(forDb: dbAtBand)
        let hzLabel = band.frequency >= 1_000
            ? String(format: "%.2f kHz", band.frequency / 1_000)
            : String(format: "%.0f Hz", band.frequency)
        let gainPart = band.kind.usesGain ? String(format: " · %+.1f dB", band.gainDb) : ""
        let qPrefix = isOptionDrag ? " · [Q " : " · Q "
        let qSuffix = isOptionDrag ? "]" : ""
        let label = "B\(index + 1) \(hzLabel)\(gainPart)\(qPrefix)\(String(format: "%.2f", band.q))\(qSuffix)"
        let pillW = CGFloat(max(label.count * 6 + 16, 120))
        let pillH: CGFloat = 18
        let cx = min(max(px, plot.leftPad + pillW * 0.5 + 4), plot.leftPad + plot.plotW - pillW * 0.5 - 4)
        let cy = py > plot.topPad + 30 ? py - 20 : py + 20
        let rect = CGRect(x: cx - pillW * 0.5, y: cy - pillH * 0.5, width: pillW, height: pillH)
        let pill = Path(roundedRect: rect, cornerRadius: 5)
        context.fill(pill, with: .color(Color(nsColor: .windowBackgroundColor).opacity(0.92)))
        context.stroke(pill, with: .color(PlotLineCanvas.tonePlotBandColor(index).opacity(0.75)), lineWidth: 1)
        context.draw(
            Text(label).font(.caption2.monospacedDigit()).foregroundColor(.primary),
            at: CGPoint(x: cx, y: cy),
            anchor: .center
        )
    }

    private func drawGraphicDragHUD(
        hz: Double,
        db: Double,
        plot: DSPTonePlot,
        in context: inout GraphicsContext
    ) {
        let px = plot.x(forHz: hz)
        let py = plot.y(forDb: db + curve.trimDb)
        let hzLabel = hz >= 1_000
            ? String(format: "%.2f kHz", hz / 1_000)
            : String(format: "%.0f Hz", hz)
        let label = String(format: "GEQ %@ · %+.1f dB", hzLabel, db)
        let pillW = CGFloat(max(label.count * 6 + 16, 120))
        let pillH: CGFloat = 18
        let cx = min(max(px, plot.leftPad + pillW * 0.5 + 4), plot.leftPad + plot.plotW - pillW * 0.5 - 4)
        let cy = py > plot.topPad + 30 ? py - 20 : py + 20
        let rect = CGRect(x: cx - pillW * 0.5, y: cy - pillH * 0.5, width: pillW, height: pillH)
        let pill = Path(roundedRect: rect, cornerRadius: 5)
        context.fill(pill, with: .color(Color(nsColor: .windowBackgroundColor).opacity(0.92)))
        context.stroke(pill, with: .color(Color.accentColor.opacity(0.75)), lineWidth: 1)
        context.draw(
            Text(label).font(.caption2.monospacedDigit()).foregroundColor(.primary),
            at: CGPoint(x: cx, y: cy),
            anchor: .center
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
