import SwiftUI

struct DSPHearingLiveCard: View {
    var session: StreamSession
    var snap: DSPComboSnapshot
    @State private var moreDetail = false

    var body: some View {
        let story = session.dsp.dspHearingStory(snap)
        VStack(alignment: .leading, spacing: 8) {
            Text("What you’re hearing")
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)

            DSPHearingLiveGraphicSection(session: session, snap: snap, fallbackHeadline: story.headline)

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
            DSPHearingFillCaptionView(session: session, snap: snap)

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

private struct DSPHearingLiveGraphicSection: View {
    var session: StreamSession
    var snap: DSPComboSnapshot
    var fallbackHeadline: String

    var body: some View {
        let remaining = session.telemetry.dspDelayRemainingSeconds
        let liveSnap = snap.withLiveDelay(remaining: remaining)
        let fillCaption = session.dsp.dspHearingStory(liveSnap).fillCaption
        DSPHearingGraphic(
            snap: liveSnap,
            fill: session.telemetry.dspKernelFill,
            peakFraction: session.telemetry.dspPeakFraction,
            remainingSeconds: remaining,
            compare: session.dspAB.dspABCompareFillLane,
            compareSnap: session.dspAB.dspABCompareSketchSnap
        )
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("Filter click, not the music")
        .accessibilityValue(fillCaption.isEmpty ? fallbackHeadline : fillCaption)
    }
}

private struct DSPHearingFillCaptionView: View {
    var session: StreamSession
    var snap: DSPComboSnapshot

    var body: some View {
        let remaining = session.telemetry.dspDelayRemainingSeconds
        let fillCaption = session.dsp.dspHearingStory(snap.withLiveDelay(remaining: remaining)).fillCaption
        Text(fillCaption.isEmpty ? " " : fillCaption)
            .font(.caption.weight(.medium))
            .foregroundStyle(remaining >= 0.05 ? Color.orange : Color.secondary)
            .lineLimit(2)
            .opacity(fillCaption.isEmpty ? 0 : 1)
            .frame(maxWidth: .infinity, minHeight: 16, alignment: .topLeading)
            .accessibilityHidden(fillCaption.isEmpty)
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

@MainActor
enum DSPHearingCardBadge {
    @ViewBuilder
    static func dspHeader(
        _ chips: [String],
        loudnessActive: Bool,
        loudnessHelp: @escaping () -> String,
        active: Bool = true
    ) -> some View {
        if active {
            if loudnessActive {
                DashboardCapsuleBadge(text: "Loudness", color: .blue, weight: .bold)
                    .infoHover(title: "Loudness", accessibilityHint: "Loudness compensation is on.", loudnessHelp)
            }
            if chips.contains("Crossfeed") {
                DashboardCapsuleBadge(text: "Crossfeed", color: .blue, weight: .bold)
                    .infoHover("Headphone Crossfeed is on.", title: "Crossfeed")
            }
        }
    }
}
