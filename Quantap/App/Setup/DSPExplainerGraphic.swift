import AppKit
import SwiftUI

struct DSPExplainerGraphic: View {
    var snap: DSPComboSnapshot
    var fill: Double
    var peakFraction: Double
    var remainingSeconds: Double
    var compare: DSPDelayFillLane?
    var compareSnap: DSPComboSnapshot?

    var body: some View {
        let plot = DSPExplainerSketch.make(snap, compare: compareSnap)
        VStack(alignment: .leading, spacing: 8) {
            Text("Filter click — not the music")
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
            Canvas { context, size in
                drawHearingPlot(context: &context, size: size, plot: plot)
            }
            .frame(height: 120)
            .infoHover(plot.help ?? "", title: loc("Kernel"))

            Text(plot.caption)
                .font(.caption)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)

            legendRow(plot: plot)
        }
    }

    private func drawHearingPlot(context: inout GraphicsContext, size: CGSize, plot: DSPExplainerPlot) {
        let inset: CGFloat = 10
        let topPad: CGFloat = 22
        let bottomPad: CGFloat = 22
        let plotW = max(size.width - inset * 2, 1)
        let plotH = max(size.height - topPad - bottomPad, 1)
        let midY = topPad + plotH * 0.58
        let markerFrac = snap.enabled
            ? CGFloat(min(max(peakFraction > 0.0005 ? peakFraction : plot.peakFraction, 0), 1))
            : 0
        let peakX = inset + plotW * markerFrac
        let compareX = compare.map { inset + plotW * CGFloat(min(max($0.peakFraction, 0), 1)) }

        drawHearingBandsAndFill(context: &context, inset: inset, topPad: topPad, plotW: plotW, plotH: plotH, midY: midY, peakX: peakX)
        drawHearingMarkers(context: &context, inset: inset, topPad: topPad, plotW: plotW, plotH: plotH, midY: midY, peakX: peakX, compareX: compareX)
        PlotLineCanvas.strokeImpulseTraces(
            &context,
            traces: plot.traces.map { ($0.samples, $0.color, $0.lineWidth) },
            xStart: inset,
            plotWidth: plotW,
            midY: midY,
            amplitude: plotH * 0.38
        )
        drawHearingLabels(context: &context, size: size, inset: inset, plotW: plotW, peakX: peakX, compareX: compareX)
    }

    private func drawHearingBandsAndFill(
        context: inout GraphicsContext,
        inset: CGFloat,
        topPad: CGFloat,
        plotW: CGFloat,
        plotH: CGFloat,
        midY: CGFloat,
        peakX: CGFloat
    ) {
        if snap.enabled {
            context.fill(Path(CGRect(x: inset, y: topPad, width: max(peakX - inset, 0), height: plotH)), with: .color(DSPExplainerInk.waiting.opacity(0.12)))
            context.fill(Path(CGRect(x: peakX, y: topPad, width: max(inset + plotW - peakX, 0), height: plotH)), with: .color(DSPExplainerInk.ring.opacity(0.10)))
        }
        let fillW = snap.enabled ? plotW * CGFloat(min(max(fill, 0), 1)) : 0
        if fillW > 0 {
            let filling = remainingSeconds >= 0.05
            let rect = CGRect(x: inset, y: midY - (compare == nil ? 3 : 8), width: max(fillW, 2), height: compare == nil ? 6 : 5)
            context.fill(Path(roundedRect: rect, cornerRadius: 2), with: .color(DSPExplainerInk.fill.opacity(filling ? 0.55 : 0.28)))
        }
        if let compare, compare.fill > 0 {
            let compareFillW = plotW * CGFloat(min(max(compare.fill, 0), 1))
            let rect = CGRect(x: inset, y: midY + 2, width: max(compareFillW, 2), height: 5)
            context.fill(Path(roundedRect: rect, cornerRadius: 2), with: .color(DSPExplainerInk.kernelB.opacity(compare.remainingSeconds >= 0.05 ? 0.65 : 0.32)))
        }
    }

    private func drawHearingMarkers(
        context: inout GraphicsContext,
        inset: CGFloat,
        topPad: CGFloat,
        plotW: CGFloat,
        plotH: CGFloat,
        midY: CGFloat,
        peakX: CGFloat,
        compareX: CGFloat?
    ) {
        PlotLineCanvas.stroke(&context, from: CGPoint(x: inset, y: midY), to: CGPoint(x: inset + plotW, y: midY), color: Color.secondary.opacity(0.35), width: 1)
        drawMarkerArrow(context: &context, x: peakX, topPad: topPad, plotH: plotH, color: Color.primary, dashOn: 4, lineOpacity: 0.55, arrowOpacity: 0.75)
        if let compareX {
            drawMarkerArrow(context: &context, x: compareX, topPad: topPad, plotH: plotH, color: DSPExplainerInk.kernelB, dashOn: 3, lineOpacity: 0.7, arrowOpacity: 0.85)
        }
    }

    private func drawMarkerArrow(
        context: inout GraphicsContext,
        x: CGFloat,
        topPad: CGFloat,
        plotH: CGFloat,
        color: Color,
        dashOn: Double,
        lineOpacity: Double,
        arrowOpacity: Double
    ) {
        PlotLineCanvas.stroke(&context, from: CGPoint(x: x, y: topPad), to: CGPoint(x: x, y: topPad + plotH), color: color.opacity(lineOpacity), width: 1.2, dashOn: dashOn, dashOff: 3)
        var arrow = Path()
        arrow.move(to: CGPoint(x: x, y: topPad))
        arrow.addLine(to: CGPoint(x: x - 4, y: topPad + 7))
        arrow.addLine(to: CGPoint(x: x + 4, y: topPad + 7))
        arrow.closeSubpath()
        context.fill(arrow, with: .color(color.opacity(arrowOpacity)))
    }

    private func drawHearingLabels(
        context: inout GraphicsContext,
        size: CGSize,
        inset: CGFloat,
        plotW: CGFloat,
        peakX: CGFloat,
        compareX: CGFloat?
    ) {
        context.draw(Text("Now").font(.caption2.weight(.semibold)).foregroundColor(.secondary), at: CGPoint(x: inset + 18, y: size.height - 8))
        if snap.enabled {
            context.draw(Text("Ring").font(.caption2.weight(.semibold)).foregroundColor(DSPExplainerInk.ring), at: CGPoint(x: inset + plotW - 18, y: size.height - 8))
        }
        let musicX = min(max(peakX, inset + 70), inset + plotW - 8)
        context.draw(Text(snap.enabled ? "You hear audio" : "Source").font(.caption2.weight(.semibold)).foregroundColor(.primary), at: CGPoint(x: musicX, y: 10))
        if let compare, let compareX, abs(compareX - peakX) > 36 {
            let labelX = min(max(compareX, inset + 70), inset + plotW - 8)
            context.draw(Text(compare.name).font(.caption2.weight(.semibold)).foregroundColor(DSPExplainerInk.kernelB), at: CGPoint(x: labelX, y: 10))
        }
    }

    private func legendRow(plot: DSPExplainerPlot) -> some View {
        HStack(alignment: .top, spacing: 20) {
            if snap.enabled {
                VStack(alignment: .leading, spacing: 4) {
                    Text("Bands (wait / ring)")
                        .font(.caption2.weight(.semibold))
                        .foregroundStyle(.tertiary)
                    legendFill(DSPExplainerInk.waiting.opacity(0.85), "Waiting / pre-echo")
                    legendDash("You hear audio")
                    if compare != nil {
                        legendDash(compare?.name ?? "Compare", color: DSPExplainerInk.kernelB.opacity(0.85))
                    }
                    legendFill(DSPExplainerInk.ring.opacity(0.85), "Ring after the click")
                }
            }
            VStack(alignment: .leading, spacing: 4) {
                Text(plot.traces.count > 1 ? "Lines (filters)" : "Line (filter)")
                    .font(.caption2.weight(.semibold))
                    .foregroundStyle(.tertiary)
                ForEach(Array(plot.traces.enumerated()), id: \.offset) { _, trace in
                    legendLine(trace.color, trace.label)
                }
            }
        }
        .font(.caption2)
        .foregroundStyle(.secondary)
    }

    private func legendFill(_ color: Color, _ title: String) -> some View {
        HStack(spacing: 6) {
            RoundedRectangle(cornerRadius: 2)
                .fill(color)
                .frame(width: 12, height: 8)
            Text(title)
        }
    }

    private func legendDash(_ title: String, color: Color = Color.primary.opacity(0.7)) -> some View {
        HStack(spacing: 6) {
            Canvas { context, size in
                PlotLineCanvas.stroke(
                    &context,
                    from: CGPoint(x: 0, y: size.height / 2),
                    to: CGPoint(x: size.width, y: size.height / 2),
                    color: color,
                    width: 1.2,
                    dashOn: 3,
                    dashOff: 2
                )
            }
            .frame(width: 12, height: 8)
            Text(title)
        }
    }

    private func legendLine(_ color: Color, _ title: String) -> some View {
        HStack(spacing: 6) {
            Capsule()
                .fill(color)
                .frame(width: 12, height: 3)
            Text(title)
        }
    }
}

typealias DSPHop = QuantapDSPHop

extension QuantapDSPHop: Equatable {
    public static func == (lhs: QuantapDSPHop, rhs: QuantapDSPHop) -> Bool {
        lhs.onCode == rhs.onCode && lhs.inputCode == rhs.inputCode && lhs.processCode == rhs.processCode
            && lhs.outputCode == rhs.outputCode && lhs.inputRate == rhs.inputRate && lhs.outputRate == rhs.outputRate
            && lhs.inputHelp == rhs.inputHelp && lhs.processHelp == rhs.processHelp && lhs.outputHelp == rhs.outputHelp
    }

    var isOn: Bool {
        onCode != 0
    }

    var input: HopWidth {
        HopWidth.fromNative(inputCode) ?? .unknown
    }

    var process: HopWidth {
        HopWidth.fromNative(processCode) ?? .unknown
    }

    var output: HopWidth {
        HopWidth.fromNative(outputCode) ?? .unknown
    }

    var inputRate: String? {
        Self.optionalCString(inputRateBuf)
    }

    var outputRate: String? {
        Self.optionalCString(outputRateBuf)
    }

    var inputHelp: String {
        Self.cstring(inputHelpBuf)
    }

    var processHelp: String {
        Self.cstring(processHelpBuf)
    }

    var outputHelp: String {
        Self.cstring(outputHelpBuf)
    }

    static let idle: QuantapDSPHop = {
        var hop = QuantapDSPHop()
        quantap_dsp_hop_idle(&hop)
        return hop
    }()

    static func live(ingest: StageHandoff, playRate: String?, outputBits: Int = 24) -> QuantapDSPHop {
        var hop = QuantapDSPHop()
        quantap_dsp_hop_live(ingest.width.fromNativeCode, ingest.rate, ingest.help, playRate, Int32(outputBits), &hop)
        return hop
    }

    var given: StageHandoff {
        isOn ? .dspQuantized(rate: outputRate, bits: output == .int32 ? 32 : 24) : .none
    }

    fileprivate static func cstring<T>(_ field: T) -> String {
        quantapBridgedFixedCString(field)
    }

    fileprivate static func optionalCString<T>(_ field: T) -> String? {
        let s = quantapBridgedFixedCString(field)
        return s.isEmpty ? nil : s
    }
}
