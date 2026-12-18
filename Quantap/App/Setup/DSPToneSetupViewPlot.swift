import AppKit
import SwiftUI

struct DSPToneBandRow: View, Equatable {
    let index: Int
    var band: DSPToneBand
    var nyquist: Double
    var selected: Bool
    var soloed: Bool = false
    var onSelect: () -> Void
    var onChange: (DSPToneBand) -> Void

    static func == (lhs: DSPToneBandRow, rhs: DSPToneBandRow) -> Bool {
        lhs.index == rhs.index
            && lhs.band == rhs.band
            && lhs.nyquist == rhs.nyquist
            && lhs.selected == rhs.selected
            && lhs.soloed == rhs.soloed
    }

    var body: some View {
        let maxHz = max(DSPToneBand.minHz + 1, nyquist * 0.90)
        VStack(alignment: .leading, spacing: 4) {
            bandHeaderRow
            // Always-on Fc · Gain · Q scrubbers (type fields above; fine scrub here).
            bandScrubbersRow(maxHz: maxHz)
            if selected {
                bandTopologyRow
            }
        }
        .padding(.vertical, 3)
        .padding(.horizontal, 6)
        .background {
            if selected {
                RoundedRectangle(cornerRadius: 8)
                    .fill(PlotLineCanvas.tonePlotBandColor(index).opacity(0.12))
            }
        }
        .contentShape(Rectangle())
        .onTapGesture {
            onSelect()
        }
        .opacity(band.enabled ? 1 : 0.45)
    }

    private var bandHeaderRow: some View {
        HStack(spacing: 8) {
            Button(action: onSelect) {
                HStack(spacing: 6) {
                    Circle()
                        .fill(PlotLineCanvas.tonePlotBandColor(index))
                        .frame(width: 8, height: 8)
                    Text("\(index + 1)")
                        .font(.caption.monospacedDigit())
                        .frame(width: 14, alignment: .trailing)
                }
            }
            .buttonStyle(.plain)
            .infoHover("Select this band — the sketch dots match these colours")
            .accessibilityLabel("Select band \(index + 1)")
            Toggle(isOn: bandBinding(\.enabled)) {
                EmptyView()
            }
            .toggleStyle(.checkbox)
            .controlSize(.small)
            .labelsHidden()
            .infoHover("Enable this band")
            .accessibilityLabel("Enable band \(index + 1)")
            Picker("", selection: bandBinding(\.kind)) {
                ForEach(DSPToneKind.allCases, id: \.self) { kind in
                    Text(kind.pickerLabel).tag(kind)
                }
            }
            .pickerStyle(.menu)
            .labelsHidden()
            .frame(width: 108, alignment: .leading)
            .accessibilityLabel("Band \(index + 1) filter type")
            TextField("Hz", value: bandBinding(\.frequency), format: .number.precision(.fractionLength(0...1)))
                .textFieldStyle(.roundedBorder)
                .font(.caption.monospacedDigit())
                .frame(width: 72)
                .textEntryFocusGate("peqBandHz.\(index)")
                .infoHover("Hz — type a room mode exactly", title: "Frequency")
            bandGainField
            TextField("Q", value: clampedBinding(\.q, min: DSPToneBand.minQ, max: DSPToneBand.maxQ), format: .number.precision(.fractionLength(0...2)))
                .textFieldStyle(.roundedBorder)
                .font(.caption.monospacedDigit())
                .multilineTextAlignment(.trailing)
                .frame(width: 52)
                .textEntryFocusGate("peqBandQ.\(index)")
                .infoHover("Filter Q / width", title: "Q")
            Text(topologyBadge)
                .font(.caption2.weight(.semibold))
                .foregroundStyle(.tertiary)
                .frame(width: 12)
                .infoHover(topologyHelp, title: "Design")
        }
    }

    @ViewBuilder
    private var bandGainField: some View {
        if band.kind.usesGain {
            TextField("dB", value: clampedBinding(\.gainDb, min: DSPToneBand.minGainDb, max: DSPToneBand.maxGainDb), format: .number.precision(.fractionLength(0...1)))
                .textFieldStyle(.roundedBorder)
                .font(.caption.monospacedDigit())
                .foregroundStyle(gainColor)
                .multilineTextAlignment(.trailing)
                .frame(width: 58)
                .textEntryFocusGate("peqBandGain.\(index)")
                .infoHover("Gain in dB", title: "Gain")
            if abs(band.gainDb) >= 0.05 {
                Button {
                    var next = band
                    next.gainDb = 0
                    onChange(next)
                } label: {
                    Image(systemName: "arrow.counterclockwise")
                        .font(.caption2)
                }
                .buttonStyle(.borderless)
                .infoHover("Reset band gain to 0 dB", title: "Zero gain")
                .accessibilityLabel("Zero band \(index + 1) gain")
            }
        } else {
            Text("—")
                .font(.caption)
                .foregroundStyle(.tertiary)
                .frame(width: 58, alignment: .trailing)
        }
    }

    private func bandScrubbersRow(maxHz: Double) -> some View {
        HStack(spacing: 10) {
            Text("Fc").font(.caption2).foregroundStyle(.secondary).frame(width: 16, alignment: .leading)
            Slider(
                value: Binding(
                    get: { PlotLineCanvas.log10Hz(max(band.frequency, DSPToneBand.minHz)) },
                    set: { var next = band; next.frequency = quantap_dsp_tone_hz_from_log10($0); onChange(next) }
                ),
                in: PlotLineCanvas.log10Hz(DSPToneBand.minHz)...PlotLineCanvas.log10Hz(maxHz)
            )
            .controlSize(.mini)
            .infoHover("Frequency")
            .accessibilityLabel("Band \(index + 1) frequency")
            if band.kind.usesGain {
                Text("G").font(.caption2).foregroundStyle(.secondary).frame(width: 12, alignment: .leading)
                Slider(value: bandBinding(\.gainDb), in: DSPToneBand.minGainDb...DSPToneBand.maxGainDb)
                    .controlSize(.mini)
                    .infoHover("Gain")
                    .accessibilityLabel("Band \(index + 1) gain")
            }
            Text("Q").font(.caption2).foregroundStyle(.secondary).frame(width: 12, alignment: .leading)
            Slider(value: bandBinding(\.q), in: DSPToneBand.minQ...DSPToneBand.maxQ)
                .controlSize(.mini)
                .infoHover("Q / width")
                .accessibilityLabel("Band \(index + 1) Q")
            if soloed {
                Text("SOLO").font(.caption2.weight(.bold)).foregroundStyle(.orange)
            }
        }
    }

    @ViewBuilder
    private var bandTopologyRow: some View {
        if band.kind.usesTopology {
            Picker("Design", selection: bandBinding(\.topology)) {
                Text(DSPToneTopology.cookbook.pickerLabel).tag(DSPToneTopology.cookbook)
                Text(DSPToneTopology.analogMatched.pickerLabel).tag(DSPToneTopology.analogMatched)
            }
            .pickerStyle(.segmented)
            .controlSize(.mini)
            .infoHover("Cookbook is RBJ. Analog-matched tracks analog |H|.", title: "Design")
        } else if band.kind == .notch || band.kind == .bandStop || band.kind == .bandPass {
            Text("Cookbook — analog-matched is not defined for this kind.")
                .font(.caption2)
                .foregroundStyle(.secondary)
        }
    }

    private func bandBinding<T>(_ keyPath: WritableKeyPath<DSPToneBand, T>) -> Binding<T> {
        Binding(
            get: { band[keyPath: keyPath] },
            set: { var next = band; next[keyPath: keyPath] = $0; onChange(next) }
        )
    }

    private func clampedBinding(
        _ keyPath: WritableKeyPath<DSPToneBand, Double>,
        min minVal: Double,
        max maxVal: Double
    ) -> Binding<Double> {
        Binding(
            get: { band[keyPath: keyPath] },
            set: {
                var next = band
                next[keyPath: keyPath] = Swift.min(Swift.max($0, minVal), maxVal)
                onChange(next)
            }
        )
    }

    private var topologyBadge: String {
        band.kind.usesTopology && band.topology == .analogMatched ? "A" : "C"
    }

    private var topologyHelp: String {
        if !band.kind.usesTopology { return "\(band.kind.pickerLabel) is Cookbook (RBJ)." }
        return band.topology == .analogMatched ? "Analog-matched" : "Cookbook (RBJ)"
    }

    private var gainColor: Color {
        if band.gainDb > 0.05 { return .blue }
        if band.gainDb < -0.05 { return .orange }
        return .secondary
    }
}

enum PlotLineCanvas {
    static func stroke(
        _ context: inout GraphicsContext,
        from start: CGPoint,
        to end: CGPoint,
        color: Color,
        width: CGFloat,
        dashOn: Double = 0,
        dashOff: Double = 0
    ) {
        var path = Path()
        path.move(to: start)
        path.addLine(to: end)
        if dashOn > 0, dashOff > 0 {
            context.stroke(path, with: .color(color), style: StrokeStyle(lineWidth: width, dash: [CGFloat(dashOn), CGFloat(dashOff)]))
        } else {
            context.stroke(path, with: .color(color), lineWidth: width)
        }
    }

    static func stroke(
        _ context: inout GraphicsContext,
        points: [CGPoint],
        color: Color,
        width: CGFloat,
        dashOn: Double = 0,
        dashOff: Double = 0
    ) {
        let runs = PlotLineStroke.runs(
            points: points.map { (x: Double($0.x), y: Double($0.y)) },
            dashOn: dashOn,
            dashOff: dashOff
        )
        guard !runs.isEmpty else { return }
        var path = Path()
        var open = false
        var last = CGPoint.zero
        let dashed = dashOn > 0 && dashOff > 0
        for run in runs {
            let start = CGPoint(x: run.x0, y: run.y0)
            let end = CGPoint(x: run.x1, y: run.y1)
            if dashed || !open || hypot(start.x - last.x, start.y - last.y) > 0.01 {
                path.move(to: start)
            }
            path.addLine(to: end)
            last = end
            open = true
        }
        context.stroke(path, with: .color(color), lineWidth: width)
    }

    static func strokeImpulseTraces(
        _ context: inout GraphicsContext,
        traces: [(samples: [Double], color: Color, lineWidth: CGFloat)],
        xStart: CGFloat,
        plotWidth: CGFloat,
        midY: CGFloat,
        amplitude: CGFloat
    ) {
        for trace in traces {
            guard !trace.samples.isEmpty, trace.samples.allSatisfy(\.isFinite) else { continue }
            let maxAbs = max(trace.samples.map { abs($0) }.max() ?? 1, 1e-9)
            var points: [CGPoint] = []
            points.reserveCapacity(trace.samples.count)
            for (i, y) in trace.samples.enumerated() {
                let x = xStart + CGFloat(i) / CGFloat(max(trace.samples.count - 1, 1)) * plotWidth
                let py = midY - CGFloat(y / maxAbs) * amplitude
                points.append(CGPoint(x: x, y: py))
            }
            stroke(&context, points: points, color: trace.color, width: trace.lineWidth)
        }
    }
}

extension PlotLineCanvas {
    static var tonePlotMinDb: Double {
        quantap_dsp_tone_plot_min_db()
    }

    static var tonePlotMaxDb: Double {
        quantap_dsp_tone_plot_max_db()
    }

    static let tonePlotMajorHz: [Double] = QuantapCBuffer.fill(4, default: 0) {
        quantap_dsp_tone_plot_major_hz($0, $1)
    }

    static let tonePlotMinorHz: [Double] = QuantapCBuffer.fill(8, default: 0) {
        quantap_dsp_tone_plot_minor_hz($0, $1)
    }

    static let tonePlotDbTicks: [Double] = QuantapCBuffer.fill(8, default: 0) {
        quantap_dsp_tone_plot_db_ticks($0, $1)
    }

    static func hz(atFraction t: Double, minHz: Double, maxHz: Double) -> Double {
        quantap_dsp_tone_plot_hz_at_fraction(t, minHz, maxHz)
    }

    static func db(atFraction t: Double) -> Double {
        quantap_dsp_tone_plot_db_at_fraction(t)
    }

    static func log10Hz(_ hz: Double) -> Double {
        quantap_dsp_tone_log10_hz(hz)
    }

    static func tonePlotBandColor(_ index: Int) -> Color {
        var hue = 0.0
        var saturation = 0.0
        var brightness = 0.0
        quantap_dsp_tone_plot_band_hsb(Int32(index), &hue, &saturation, &brightness)
        return Color(hue: hue, saturation: saturation, brightness: brightness)
    }
}

struct DSPTonePlot {
    let size: CGSize
    let minHz: Double
    let maxHz: Double
    let leftPad: CGFloat = 30
    let inset: CGFloat = 10
    let topPad: CGFloat = 18
    let bottomPad: CGFloat = 20

    var plotW: CGFloat {
        max(size.width - leftPad - inset, 1)
    }

    var plotH: CGFloat {
        max(size.height - topPad - bottomPad, 1)
    }

    func x(forHz f: Double) -> CGFloat {
        leftPad + plotW * CGFloat(quantap_dsp_tone_plot_log_fraction(f, minHz, maxHz))
    }

    func y(forDb db: Double) -> CGFloat {
        topPad + plotH * (1 - CGFloat(quantap_dsp_tone_plot_db_fraction(db)))
    }

    func interpolateDb(_ hz: Double, freqs: [Double], gains: [Double]) -> Double {
        DSPToneGraphicNode.interpolateDb(hz, freqs: freqs, gains: gains)
    }

    func interpolateDb(_ hz: Double, trace: [(hz: Double, db: Double)]) -> Double {
        guard !trace.isEmpty else { return 0 }
        var freqs: [Double] = []
        var gains: [Double] = []
        freqs.reserveCapacity(trace.count)
        gains.reserveCapacity(trace.count)
        for sample in trace {
            freqs.append(sample.hz)
            gains.append(sample.db)
        }
        return DSPToneGraphicNode.interpolateDb(hz, freqs: freqs, gains: gains)
    }

    func dotY(for band: DSPToneBand, freqs: [Double], gains: [Double]) -> CGFloat {
        let db = freqs.isEmpty
            ? (band.kind.usesGain ? band.gainDb : 0)
            : interpolateDb(band.frequency, freqs: freqs, gains: gains)
        return y(forDb: db)
    }

    func hitTest(_ point: CGPoint, bands: [DSPToneBand], trace: [(hz: Double, db: Double)] = []) -> Int? {
        let candidates = bands.enumerated().filter { $0.element.shapes || $0.element.enabled }
        guard !candidates.isEmpty else { return nil }
        var freqs: [Double] = []
        var gains: [Double] = []
        if !trace.isEmpty {
            freqs.reserveCapacity(trace.count)
            gains.reserveCapacity(trace.count)
            for sample in trace {
                freqs.append(sample.hz)
                gains.append(sample.db)
            }
        }
        var bestIndex: Int?
        var bestDist = CGFloat.greatestFiniteMagnitude
        for candidate in candidates {
            let px = x(forHz: candidate.element.frequency)
            let py = dotY(for: candidate.element, freqs: freqs, gains: gains)
            let dist = hypot(px - point.x, py - point.y)
            if dist < bestDist {
                bestDist = dist
                bestIndex = candidate.offset
            }
        }
        guard bestDist < 20 else { return nil }
        return bestIndex
    }
}
