import SwiftUI

struct DSPKernelGuideDetail: View {
    let topic: DSPKernelGuideTopic
    var session: StreamSession

    var body: some View {
        let page = topic.page
        VStack(alignment: .leading, spacing: 16) {
            HStack(alignment: .firstTextBaseline) {
                VStack(alignment: .leading, spacing: 4) {
                    Text(page.title)
                        .font(.title2.weight(.semibold))
                    Text(page.familyLabel)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                Spacer()
                if let phase = topic.phase {
                    Button("Use this kernel") {
                        Task { @MainActor in session.dsp.setDSPPhase(phase) }
                    }
                    .disabled(
                        session.dsp.dspPhase == phase
                            || !DSPCompatible.kernelApplies(
                                convolve: session.dsp.dspConvolve,
                                phase: session.dsp.dspPhase,
                                multiplier: session.dspSettings.soloClampMultiplier
                            )
                    )
                    .infoHover(
                        DSPCompatible.kernelApplies(
                            convolve: session.dsp.dspConvolve,
                            phase: session.dsp.dspPhase,
                            multiplier: session.dspSettings.soloClampMultiplier
                        )
                            ? "Sets Kernel to this interpolator."
                            : "Switch Structure to Polyphase FFT first. Halfband and Transient bandwidth ignore Kernel.",
                        title: "Use this kernel"
                    )
                } else if topic == .soloDelta {
                    Button(session.dsp.dspSoloDelta ? "Solo delta is on" : "Solo the delta") {
                        Task { @MainActor in session.dsp.applyDSPSoloDelta(true) }
                    }
                    .disabled(
                        session.dsp.dspSoloDelta && session.dsp.dspConvolve.showsSoloDelta(
                            phase: session.dsp.dspPhase,
                            multiplier: session.dspSettings.soloClampMultiplier
                        )
                    )
                }
            }

            let traces = topic.traces
            if !traces.isEmpty {
                VStack(alignment: .leading, spacing: 8) {
                    Text("One click through the filter (not stereo, not the music)")
                        .font(.caption.weight(.semibold))
                        .foregroundStyle(.secondary)
                    DSPImpulseSketch(traces: traces)
                        .frame(height: 148)
                        .padding(12)
                        .quantapChromeCard(cornerRadius: QuantapChrome.Radius.guide)
                    if traces.contains(where: { !$0.label.isEmpty }) {
                        HStack(spacing: 14) {
                            ForEach(Array(traces.enumerated()), id: \.offset) { _, trace in
                                HStack(spacing: 6) {
                                    Capsule()
                                        .fill(trace.color)
                                        .frame(width: 12, height: 3)
                                    Text(trace.label)
                                }
                            }
                        }
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                    }
                    if !page.irCaption.isEmpty {
                        Text(page.irCaption)
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                }
            }

            Text(page.what)
                .fixedSize(horizontal: false, vertical: true)

            if !page.delay.hasPrefix("N/A") {
                Grid(alignment: .leading, horizontalSpacing: 20, verticalSpacing: 10) {
                    fact("Delay", page.delay)
                    fact("vs Music", page.delayVsMusic)
                    fact("Pre-ring", page.preRing)
                    fact("Post-ring", page.postRing)
                    fact("|H(f)|", page.frequency)
                }
            }

            HStack(alignment: .top, spacing: 16) {
                guideColumn(title: "Use it when", body: page.when, tint: .green)
                guideColumn(title: "Downside", body: page.down, tint: .orange)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    private func fact(_ label: String, _ value: String) -> some View {
        GridRow {
            Text(label)
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
                .frame(width: 88, alignment: .leading)
            Text(value)
                .font(.callout)
                .fixedSize(horizontal: false, vertical: true)
        }
    }

    private func guideColumn(title: String, body: String, tint: Color) -> some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(title)
                .font(.caption.weight(.semibold))
                .foregroundStyle(tint)
            Text(body)
                .font(.callout)
                .fixedSize(horizontal: false, vertical: true)
        }
        .padding(12)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(tint.opacity(0.08), in: RoundedRectangle(cornerRadius: 10))
    }
}

struct DSPImpulseSketch: View {
    let traces: [DSPKernelGuideTrace]

    var body: some View {
        Canvas { context, size in
            let midY = size.height * 0.55
            PlotLineCanvas.stroke(
                &context,
                from: CGPoint(x: 8, y: midY),
                to: CGPoint(x: size.width - 8, y: midY),
                color: Color.secondary.opacity(0.35),
                width: 1
            )

            let peakX = traces.first.flatMap(\.peakFraction).map { 8 + (size.width - 16) * $0 }
            if let peakX {
                PlotLineCanvas.stroke(
                    &context,
                    from: CGPoint(x: peakX, y: 6),
                    to: CGPoint(x: peakX, y: size.height - 6),
                    color: Color.secondary.opacity(0.25),
                    width: 1,
                    dashOn: 3,
                    dashOff: 3
                )
            }

            for trace in traces {
                guard !trace.samples.isEmpty, trace.samples.allSatisfy(\.isFinite) else { continue }
                let maxAbs = max(trace.samples.map { abs($0) }.max() ?? 1, 1e-9)
                let amp = size.height * 0.42
                var points: [CGPoint] = []
                points.reserveCapacity(trace.samples.count)
                for (i, y) in trace.samples.enumerated() {
                    let x = 8 + CGFloat(i) / CGFloat(max(trace.samples.count - 1, 1)) * (size.width - 16)
                    let py = midY - CGFloat(y / maxAbs) * amp
                    points.append(CGPoint(x: x, y: py))
                }
                PlotLineCanvas.stroke(&context, points: points, color: trace.color, width: trace.lineWidth)
            }

            context.draw(Text("t = 0").font(.caption2).foregroundColor(.secondary), at: CGPoint(x: 28, y: size.height - 10))
            context.draw(Text("N/2").font(.caption2).foregroundColor(.secondary), at: CGPoint(x: size.width * 0.5, y: 12))
        }
        .accessibilityLabel("Impulse: one click through the filter")
    }
}

/// In-app kernel guide: schematic IRs from `DSPSincKernel` plus delay / ring tradeoffs.
struct DSPKernelGuideView: View {
    var session: StreamSession
    @Environment(\.dismiss) private var dismiss
    @State private var topic: DSPKernelGuideTopic?

    init(session: StreamSession) {
        self.session = session
        _topic = State(initialValue: .phase(session.dsp.dspPhase))
    }

    var body: some View {
        NavigationSplitView {
            List(DSPKernelGuideTopic.all, selection: $topic) { item in
                VStack(alignment: .leading, spacing: 2) {
                    HStack {
                        Text(item.title)
                        if item.isDefault {
                            Text("Default")
                                .font(.caption2.weight(.semibold))
                                .padding(.horizontal, 6)
                                .padding(.vertical, 1)
                                .background(.teal.opacity(0.18), in: Capsule())
                        }
                        if item.matchesLive(
                            isUpsampling: session.dsp.isUpsamplingEnabled,
                            taps: session.dsp.upsampleFilterLength,
                            phase: session.dsp.dspPhase,
                            soloDelta: session.dsp.dspSoloDelta,
                            passband: session.dsp.dspPassband,
                            allowImaging: session.dsp.dspAllowImaging,
                            dither: session.dsp.dspDither,
                            prototype: session.dsp.dspPrototype,
                            phaseMath: session.dsp.dspPhaseMath,
                            hybridSplit: session.dsp.dspHybridSplit,
                            convolve: session.dsp.dspConvolve,
                            multiplier: session.dspSettings.soloClampMultiplier
                        ) {
                            Text("Live")
                                .font(.caption2.weight(.semibold))
                                .padding(.horizontal, 6)
                                .padding(.vertical, 1)
                                .background(.green.opacity(0.18), in: Capsule())
                        }
                    }
                    Text(item.familyLabel)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                .tag(item)
            }
            .navigationTitle("Kernel")
            .listStyle(.sidebar)
            .frame(minWidth: 220)
        } detail: {
            ScrollView {
                if let topic {
                    DSPKernelGuideDetail(topic: topic, session: session)
                        .padding(20)
                }
            }
            .navigationTitle(topic?.title ?? "Kernel")
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Done") { dismiss() }
                }
            }
        }
        .frame(minWidth: 840, minHeight: 560)
    }
}

struct DSPKernelGuideTrace {
    var samples: [Double]
    var color: Color
    var peakFraction: CGFloat?
    var label: String
    var lineWidth: CGFloat = 1.6
}
