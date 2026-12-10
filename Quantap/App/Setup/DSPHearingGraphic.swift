import AppKit
import SwiftUI

struct DSPHearingGraphic: View {
    var snap: DSPComboSnapshot
    var fill: Double
    var peakFraction: Double
    var remainingSeconds: Double
    var compare: DSPDelayFillLane?
    var compareSnap: DSPComboSnapshot?

    var body: some View {
        let plot = DSPHearingSketch.make(snap, compare: compareSnap)
        VStack(alignment: .leading, spacing: 8) {
            Text("Filter click — not the song")
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
            Canvas { context, size in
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
                let filling = remainingSeconds >= 0.05
                let fillW = snap.enabled
                    ? plotW * CGFloat(min(max(fill, 0), 1))
                    : 0
                let compareFrac = compare.map { CGFloat(min(max($0.peakFraction, 0), 1)) }
                let compareX = compareFrac.map { inset + plotW * $0 }
                let compareFillW = compare.map { plotW * CGFloat(min(max($0.fill, 0), 1)) }
                let compareFilling = (compare?.remainingSeconds ?? 0) >= 0.05

                if snap.enabled {
                    var before = Path()
                    before.addRect(CGRect(x: inset, y: topPad, width: max(peakX - inset, 0), height: plotH))
                    context.fill(before, with: .color(DSPHearingInk.waiting.opacity(0.12)))

                    var after = Path()
                    after.addRect(CGRect(
                        x: peakX,
                        y: topPad,
                        width: max(inset + plotW - peakX, 0),
                        height: plotH
                    ))
                    context.fill(after, with: .color(DSPHearingInk.ring.opacity(0.10)))
                }

                if fillW > 0 {
                    var fillRect = Path()
                    fillRect.addRoundedRect(
                        in: CGRect(
                            x: inset,
                            y: midY - (compare == nil ? 3 : 8),
                            width: max(fillW, 2),
                            height: compare == nil ? 6 : 5
                        ),
                        cornerSize: CGSize(width: 2, height: 2)
                    )
                    context.fill(fillRect, with: .color(DSPHearingInk.fill.opacity(filling ? 0.55 : 0.28)))
                }
                if let compareFillW, compareFillW > 0 {
                    var fillB = Path()
                    fillB.addRoundedRect(
                        in: CGRect(x: inset, y: midY + 2, width: max(compareFillW, 2), height: 5),
                        cornerSize: CGSize(width: 2, height: 2)
                    )
                    context.fill(fillB, with: .color(DSPHearingInk.kernelB.opacity(compareFilling ? 0.65 : 0.32)))
                }

                PlotLineCanvas.stroke(
                    &context,
                    from: CGPoint(x: inset, y: midY),
                    to: CGPoint(x: inset + plotW, y: midY),
                    color: Color.secondary.opacity(0.35),
                    width: 1
                )

                PlotLineCanvas.stroke(
                    &context,
                    from: CGPoint(x: peakX, y: topPad),
                    to: CGPoint(x: peakX, y: topPad + plotH),
                    color: Color.primary.opacity(0.55),
                    width: 1.2,
                    dashOn: 4,
                    dashOff: 3
                )
                var arrow = Path()
                arrow.move(to: CGPoint(x: peakX, y: topPad))
                arrow.addLine(to: CGPoint(x: peakX - 4, y: topPad + 7))
                arrow.addLine(to: CGPoint(x: peakX + 4, y: topPad + 7))
                arrow.closeSubpath()
                context.fill(arrow, with: .color(.primary.opacity(0.75)))

                if let compareX {
                    PlotLineCanvas.stroke(
                        &context,
                        from: CGPoint(x: compareX, y: topPad),
                        to: CGPoint(x: compareX, y: topPad + plotH),
                        color: DSPHearingInk.kernelB.opacity(0.7),
                        width: 1.2,
                        dashOn: 3,
                        dashOff: 3
                    )
                    var arrowB = Path()
                    arrowB.move(to: CGPoint(x: compareX, y: topPad))
                    arrowB.addLine(to: CGPoint(x: compareX - 4, y: topPad + 7))
                    arrowB.addLine(to: CGPoint(x: compareX + 4, y: topPad + 7))
                    arrowB.closeSubpath()
                    context.fill(arrowB, with: .color(DSPHearingInk.kernelB.opacity(0.85)))
                }

                let amp = plotH * 0.38
                for trace in plot.traces {
                    guard !trace.samples.isEmpty, trace.samples.allSatisfy(\.isFinite) else { continue }
                    let maxAbs = max(trace.samples.map { abs($0) }.max() ?? 1, 1e-9)
                    var points: [CGPoint] = []
                    points.reserveCapacity(trace.samples.count)
                    for (i, y) in trace.samples.enumerated() {
                        let x = inset + CGFloat(i) / CGFloat(max(trace.samples.count - 1, 1)) * plotW
                        let py = midY - CGFloat(y / maxAbs) * amp
                        points.append(CGPoint(x: x, y: py))
                    }
                    PlotLineCanvas.stroke(&context, points: points, color: trace.color, width: trace.lineWidth)
                }

                context.draw(
                    Text("Now").font(.caption2.weight(.semibold)).foregroundColor(.secondary),
                    at: CGPoint(x: inset + 18, y: size.height - 8)
                )
                if snap.enabled {
                    context.draw(
                        Text("Ring").font(.caption2.weight(.semibold)).foregroundColor(DSPHearingInk.ring),
                        at: CGPoint(x: inset + plotW - 18, y: size.height - 8)
                    )
                }
                let musicLabel = snap.enabled ? "You hear Music" : "Music"
                let musicX = min(max(peakX, inset + 70), inset + plotW - 8)
                context.draw(
                    Text(musicLabel).font(.caption2.weight(.semibold)).foregroundColor(.primary),
                    at: CGPoint(x: musicX, y: 10)
                )
                if let compare, let compareX {
                    let compareLabel = compare.name
                    let labelX = min(max(compareX, inset + 70), inset + plotW - 8)
                    if abs(compareX - peakX) > 36 {
                        context.draw(
                            Text(compareLabel).font(.caption2.weight(.semibold)).foregroundColor(DSPHearingInk.kernelB),
                            at: CGPoint(x: labelX, y: 10)
                        )
                    }
                }
            }
            .frame(height: 120)
            .infoHover(plot.help ?? "", title: "Kernel")

            Text(plot.caption)
                .font(.caption)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)

            HStack(alignment: .top, spacing: 20) {
                if snap.enabled {
                    VStack(alignment: .leading, spacing: 4) {
                        Text("Bands (wait / ring)")
                            .font(.caption2.weight(.semibold))
                            .foregroundStyle(.tertiary)
                        legendFill(DSPHearingInk.waiting.opacity(0.85), "Waiting / pre-echo")
                        legendDash("You hear Music")
                        if compare != nil {
                            legendDashB(compare?.name ?? "Compare")
                        }
                        legendFill(DSPHearingInk.ring.opacity(0.85), "Ring after the click")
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
    }

    private func legendFill(_ color: Color, _ title: String) -> some View {
        HStack(spacing: 6) {
            RoundedRectangle(cornerRadius: 2)
                .fill(color)
                .frame(width: 12, height: 8)
            Text(title)
        }
    }

    private func legendDashB(_ title: String) -> some View {
        HStack(spacing: 6) {
            Canvas { context, size in
                PlotLineCanvas.stroke(
                    &context,
                    from: CGPoint(x: 0, y: size.height / 2),
                    to: CGPoint(x: size.width, y: size.height / 2),
                    color: DSPHearingInk.kernelB.opacity(0.85),
                    width: 1.2,
                    dashOn: 3,
                    dashOff: 2
                )
            }
            .frame(width: 12, height: 8)
            Text(title)
        }
    }

    private func legendDash(_ title: String) -> some View {
        HStack(spacing: 6) {
            Canvas { context, size in
                PlotLineCanvas.stroke(
                    &context,
                    from: CGPoint(x: 0, y: size.height / 2),
                    to: CGPoint(x: size.width, y: size.height / 2),
                    color: Color.primary.opacity(0.7),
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
