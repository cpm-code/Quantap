import SwiftUI

struct DSPHearingLiveCard: View {
    var session: StreamSession
    var snap: DSPComboSnapshot
    @State private var moreDetail = false

    var body: some View {
        let liveSnap = snap.withLiveDelay(remaining: session.telemetry.dspDelayRemainingSeconds)
        let story = session.dsp.dspHearingStory(liveSnap)
        VStack(alignment: .leading, spacing: 8) {
            Text("What you’re hearing")
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)

            DSPHearingGraphic(
                snap: liveSnap,
                fill: session.telemetry.dspKernelFill,
                peakFraction: session.telemetry.dspPeakFraction,
                remainingSeconds: session.telemetry.dspDelayRemainingSeconds,
                compare: session.dspAB.dspABCompareFillLane,
                compareSnap: session.dspAB.dspABCompareSketchSnap
            )
            .accessibilityElement(children: .ignore)
            .accessibilityLabel("Filter click, not the music")
            .accessibilityValue(story.fillCaption.isEmpty ? story.headline : story.fillCaption)

            HStack(spacing: 6) {
                ForEach(story.chips, id: \.self) { chip in
                    Text(chip)
                        .font(.caption.weight(.medium))
                        .padding(.horizontal, 8)
                        .padding(.vertical, 3)
                        .background(.teal.opacity(0.16), in: Capsule())
                }
                Spacer(minLength: 0)
            }
            .lineLimit(1)

            Text(story.headline)
                .font(.callout.weight(.semibold))
                .lineLimit(2)
                .frame(maxWidth: .infinity, minHeight: 44, alignment: .topLeading)
            Text(story.timing)
                .font(.callout)
                .foregroundStyle(.secondary)
                .lineLimit(2)
                .frame(maxWidth: .infinity, minHeight: 40, alignment: .topLeading)
            Text(story.ring)
                .font(.callout)
                .foregroundStyle(.secondary)
                .lineLimit(2)
                .frame(maxWidth: .infinity, minHeight: 40, alignment: .topLeading)
            Text(story.extra.isEmpty ? " " : story.extra)
                .font(.caption)
                .foregroundStyle(.secondary)
                .lineLimit(2)
                .opacity(story.extra.isEmpty ? 0 : 1)
                .frame(maxWidth: .infinity, minHeight: 16, alignment: .topLeading)
                .accessibilityHidden(story.extra.isEmpty)
            Text(story.fillCaption.isEmpty ? " " : story.fillCaption)
                .font(.caption.weight(.medium))
                .foregroundStyle(session.telemetry.dspDelayRemainingSeconds >= 0.05 ? Color.orange : Color.secondary)
                .lineLimit(2)
                .opacity(story.fillCaption.isEmpty ? 0 : 1)
                .frame(maxWidth: .infinity, minHeight: 16, alignment: .topLeading)
                .accessibilityHidden(story.fillCaption.isEmpty)

            VStack(alignment: .leading, spacing: 0) {
                Button {
                    DashboardLayout.snap { moreDetail.toggle() }
                } label: {
                    HStack(spacing: 4) {
                        Image(systemName: DashboardChevron.symbol(expanded: moreDetail))
                            .font(.caption2.weight(.semibold))
                            .foregroundStyle(.tertiary)
                            .frame(width: 10)
                            .contentTransition(.identity)
                        Text("More detail")
                    }
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .font(.caption)
                .accessibilityLabel(moreDetail ? "Hide more detail" : "Show more detail")

                if moreDetail {
                    VStack(alignment: .leading, spacing: 4) {
                        ForEach(Array(DSPComboCopy.make(snap).paragraphs.enumerated()), id: \.offset) { _, paragraph in
                            Text(paragraph)
                                .font(.caption)
                                .foregroundStyle(.secondary)
                                .fixedSize(horizontal: false, vertical: true)
                        }
                    }
                    .padding(.top, 12)
                }
            }
        }
        .padding(12)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(
            RoundedRectangle(cornerRadius: 10)
                .fill(Color(nsColor: .controlBackgroundColor))
        )
        .animation(nil, value: moreDetail)
        .accessibilityElement(children: .contain)
        .accessibilityLabel("What you’re hearing")
    }
}

enum DSPHearingInk {
    static let waiting = Color.orange
    static let ring = Color.teal
    static let kernel = Color.blue
    static let kernelB = Color.purple
    static let combined = Color.primary
    static let fill = Color.primary
}

struct DSPHearingPlot: Sendable {
    var traces: [DSPHearingTrace]
    var peakFraction: Double
    var caption: String
    var help: String?
}

struct DSPHearingTrace: Sendable {
    var samples: [Double]
    var color: Color
    var label: String
    var lineWidth: CGFloat = 1.5
}

extension RendererCapabilities {
    func resolvedMultiplier(mode: DSPMultiplierMode, nativeRate: Double, allowed: [Int]) -> Int {
        resolveMultiplier(typed: 1, factorOrZero: Int32(mode.factor ?? 0), rawMode: 0, nativeRate: nativeRate, allowed: allowed)
    }

    func resolvedMultiplier(mode: Int, nativeRate: Double, allowed: [Int]) -> Int {
        if let typed = DSPMultiplierMode.knownCase(mode) {
            return resolvedMultiplier(mode: typed, nativeRate: nativeRate, allowed: allowed)
        }
        return resolveMultiplier(typed: 0, factorOrZero: 0, rawMode: pipeInt(mode), nativeRate: nativeRate, allowed: allowed)
    }

    func resolveMultiplier(
        typed: Int32,
        factorOrZero: Int32,
        rawMode: Int32,
        nativeRate: Double,
        allowed: [Int]
    ) -> Int {
        let native = StreamFormat.sanitizedRate(nativeRate)
        let allowed32 = allowed.map { pipeInt($0) }
        return allowed32.withUnsafeBufferPointer { allowedBuf in
            formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
                Int(quantap_resolved_multiplier(
                    typed, factorOrZero, rawMode,
                    self.isUnknown ? 1 : 0, self.rates.isEmpty ? 1 : 0,
                    self.pcmRateOpen ? 1 : 0, self.noSharedModes ? 1 : 0,
                    native, allowedBuf.baseAddress, Int32(allowedBuf.count),
                    Int32(DSPEnableGate.minLiveMultiplier),
                    ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount
                ))
            }
        }
    }

    func formatArrays<R>(
        _ body: (
            UnsafePointer<Double>?, Int32,
            UnsafePointer<Double>?, UnsafePointer<Int32>?, Int32,
            UnsafePointer<Int32>?, Int32
        ) -> R
    ) -> R {
        let modeRates = modes.map(\.sampleRate)
        let modeDepths = modes.map { pipeInt($0.bitDepth) }
        let depthBits = bitDepths.map { pipeInt($0) }
        return rates.withUnsafeBufferPointer { rateBuf in
            modeRates.withUnsafeBufferPointer { modeRateBuf in
                modeDepths.withUnsafeBufferPointer { modeDepthBuf in
                    depthBits.withUnsafeBufferPointer { depthBuf in
                        body(
                            rateBuf.baseAddress, Int32(rateBuf.count),
                            modeRateBuf.baseAddress, modeDepthBuf.baseAddress, Int32(modeRateBuf.count),
                            depthBuf.baseAddress, Int32(depthBuf.count)
                        )
                    }
                }
            }
        }
    }

    func dspPointless(nativeRate: Double, allowed: [Int]) -> Bool {
        let native = StreamFormat.sanitizedRate(nativeRate)
        let allowed32 = allowed.map { pipeInt($0) }
        return allowed32.withUnsafeBufferPointer { allowedBuf in
            formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
                quantap_dsp_pointless(
                    self.isUnknown ? 1 : 0, self.rates.isEmpty ? 1 : 0,
                    self.pcmRateOpen ? 1 : 0, self.noSharedModes ? 1 : 0,
                    native, allowedBuf.baseAddress, Int32(allowedBuf.count),
                    ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount
                ) != 0
            }
        }
    }

    var sinkProtocolInfo: String {
        formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
            QuantapCString.fill(4_096) { buf, n in
                _ = quantap_renderer_sink_protocol_info(
                    Int32(channels), modeRates, modeDepths, modeCount,
                    ratesPtr, rateCount, depths, depthCount, buf, n
                )
            }
        }
    }

    static func parse(sinkProtocolInfo raw: String) -> RendererCapabilities {
        var rates = [Double](repeating: 0, count: 64)
        var depths = [Int32](repeating: 0, count: 16)
        var modes = [QuantapStreamMode](repeating: QuantapStreamMode(), count: 256)
        var rateCount: Int32 = 0
        var depthCount: Int32 = 0
        var modeCount: Int32 = 0
        var channels: Int32 = 2
        var pcmOpen: Int32 = 0
        let ok = raw.withCString { cstr in
            rates.withUnsafeMutableBufferPointer { rateBuf in
                depths.withUnsafeMutableBufferPointer { depthBuf in
                    modes.withUnsafeMutableBufferPointer { modeBuf in
                        quantap_renderer_parse_sink_protocol_info(
                            cstr, rateBuf.baseAddress, Int32(rateBuf.count), &rateCount,
                            depthBuf.baseAddress, Int32(depthBuf.count), &depthCount,
                            modeBuf.baseAddress, Int32(modeBuf.count), &modeCount,
                            &channels, &pcmOpen
                        )
                    }
                }
            }
        }
        guard ok != 0 else { return .unknown }
        return RendererCapabilities(
            rates: (0..<Int(rateCount)).map { rates[$0] },
            bitDepths: (0..<Int(depthCount)).map { Int(depths[$0]) },
            channels: Int(channels),
            modes: (0..<Int(modeCount)).map {
                StreamFormat.live(
                    sampleRate: modes[$0].sampleRate,
                    bitDepth: Int(modes[$0].bitDepth),
                    channels: Int(modes[$0].channels)
                )
            },
            pcmRateOpen: pcmOpen != 0
        )
    }
}

@MainActor
enum DSPHearingCardBadge {
    static func crossfeedHeader(_ chips: [String]) -> AnyView? {
        guard chips.contains("Crossfeed") else { return nil }
        return AnyView(
            DashboardCapsuleBadge(text: "Crossfeed", color: .blue, weight: .bold)
                .infoHover("Headphone Crossfeed is on.", title: "Crossfeed")
        )
    }
}
