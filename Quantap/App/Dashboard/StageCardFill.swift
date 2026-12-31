import SwiftUI

enum SyncFillSmooth {
    static let seconds = 0.80
    static let gapHoldSeconds = 0.12

    static func step(shown: Double, sample: Double, dt: Double, primed: Bool) -> (shown: Double, primed: Bool) {
        var next = shown
        var primedOut: Int32 = primed ? 1 : 0
        quantap_sync_fill_smooth_step(&next, &primedOut, sample, dt, seconds, gapHoldSeconds)
        return (next, primedOut != 0)
    }
}

final class SyncFillSmoothState {
    private var shown = 0.0
    private var primed = false
    private var hasClock = false
    private var lastTime = 0.0

    func push(_ sample: Double, now: Double) -> Double {
        var primedOut: Int32 = primed ? 1 : 0
        var clock: Int32 = hasClock ? 1 : 0
        let next = quantap_sync_fill_smooth_push(
            &shown, &primedOut, &clock, &lastTime, sample, now, SyncFillSmooth.seconds, SyncFillSmooth.gapHoldSeconds
        )
        primed = primedOut != 0
        hasClock = clock != 0
        return next
    }
}

struct SyncBufferFillView: View {
    var store: VUMeterStore
    var targetSeconds: Double
    var offsetMs: Double

    var body: some View {
        FillBarRepresentable(smoothedLanes: { smooth in
            let snap = store.snapshot()
            let seconds = smooth.push(snap.seconds, now: CACurrentMediaTime())
            let fill = DelayFillPaint.syncFill(seconds: seconds, target: targetSeconds)
            let filling = targetSeconds - seconds >= 0.02
            return [FillBarLane(
                fill: fill,
                peak: 1,
                showWait: false,
                fillColor: filling ? FillBarMesh.orange : FillBarMesh.teal,
                waitColor: .init(0, 0, 0, 0),
                marker: FillBarMesh.ink
            )]
        })
        .frame(height: 10)
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("Sync buffer")
        .accessibilityValue(caption(seconds: store.snapshot().seconds))
        .infoHover(
            loc("Network playback starts once the buffer reaches the marker (your \(Int(offsetMs.rounded())) ms sync delay + DSP cushion)."),
            title: loc("Sync buffer")
        )
    }

    private func caption(seconds: Double) -> String {
        if targetSeconds - seconds >= 0.02 {
            return "\(healthSecondsAsMillisecondsLabel(seconds)) of \(healthSecondsAsMillisecondsLabel(targetSeconds))"
        }
        return "live \(healthSecondsAsMillisecondsLabel(seconds))"
    }
}

struct DSPTapFillView: View {
    var store: VUMeterStore
    var multiplier: Int
    var peakFraction: Double
    var delaySeconds: Double
    var remainingSeconds: Double
    var tapCount: Int
    var compact: Bool = false
    var compare: DSPDelayFillLane?

    @MainActor
    init(session: StreamSession, compact: Bool = true) {
        store = session.meterStore
        multiplier = session.resolvedDSPLiveL()
        peakFraction = session.telemetry.dspPeakFraction
        delaySeconds = session.telemetry.dspDelaySeconds
        remainingSeconds = session.telemetry.dspDelayRemainingSeconds
        tapCount = session.dsp.upsampleFilterLength
        self.compact = compact
        compare = session.dspAB.dspABCompareFillLane
    }

    var body: some View {
        VStack(alignment: .leading, spacing: compact ? 3 : 5) {
            FillBarRepresentable {
                let frames = store.delayFramesSnapshot()
                let live = frames.dspOn
                let L = DelayFillPaint.resolvedMultiplier(live: frames.multiplier, fallback: multiplier)
                var lanes = [kernelLane(
                    fill: live ? DelayFillPaint.fraction(frames: frames.tapFrames, multiplier: L, taps: tapCount) : 0,
                    peak: peakFraction,
                    fillColor: remainingSeconds >= 0.05 ? FillBarMesh.orange : FillBarMesh.teal,
                    waitColor: FillBarMesh.orangeWait,
                    marker: FillBarMesh.ink
                )]
                if let compare {
                    lanes.append(kernelLane(
                        fill: live ? DelayFillPaint.fraction(frames: frames.compareFrames, multiplier: L, taps: compare.tapCount) : 0,
                        peak: compare.peakFraction,
                        fillColor: compare.remainingSeconds >= 0.05 ? FillBarMesh.orange : FillBarMesh.purple,
                        waitColor: FillBarMesh.purpleWait,
                        marker: FillBarMesh.purple
                    ))
                }
                return lanes
            }
            .frame(height: compact ? (compare == nil ? 10 : 18) : (compare == nil ? 16 : 24))
            if !compact {
                HStack(spacing: 6) {
                    Text("t = 0")
                    Spacer(minLength: 4)
                    Text(caption)
                        .foregroundStyle(
                            remainingSeconds >= 0.05 || (compare?.remainingSeconds ?? 0) >= 0.05
                                ? Color.orange
                                : Color.secondary
                        )
                        .lineLimit(2)
                        .minimumScaleFactor(0.8)
                    Spacer(minLength: 4)
                    Text(tapCaption)
                }
                .font(.caption2.monospacedDigit())
                .foregroundStyle(.secondary)
            }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(compare == nil ? "Kernel delay line" : "Kernel delay lines, current and compare")
        .accessibilityValue(caption)
        .infoHover(
            compare == nil
                ? loc("Audio fills from left to right. Playback begins when the bar reaches the peak marker; the rest shows the filter's trailing tail.")
                : loc("Two interpolators. Teal is current; purple is \(compare?.name ?? loc("compare")). Markers are each peak."),
            title: loc("Kernel delay")
        )
    }

    private func kernelLane(fill: Double, peak: Double, fillColor: SIMD4<Float>, waitColor: SIMD4<Float>, marker: SIMD4<Float>) -> FillBarLane {
        FillBarLane(fill: fill, peak: peak, showWait: true, fillColor: fillColor, waitColor: waitColor, marker: marker)
    }

    private var tapCaption: String {
        if let compare, compare.tapCount != tapCount {
            return "\(DSPSincKernel.TapLength.shortLabel(tapCount)) / \(DSPSincKernel.TapLength.shortLabel(compare.tapCount))"
        }
        return DSPSincKernel.TapLength.shortLabel(tapCount)
    }

    private var caption: String {
        if let compare {
            return "\(laneCaption(name: "Current", delay: delaySeconds, remaining: remainingSeconds)) · \(laneCaption(name: compare.name, delay: compare.delaySeconds, remaining: compare.remainingSeconds))"
        }
        return laneCaption(name: nil, delay: delaySeconds, remaining: remainingSeconds)
    }

    static func delayText(delay: Double, remaining: Double, verbose: Bool = false) -> String {
        if remaining >= 0.05 {
            let left = "\(DSPSincKernel.DelayVisual.formatSeconds(remaining)) left"
            return verbose ? "\(left) · \(DSPSincKernel.DelayVisual.formatSeconds(delay))" : left
        }
        if delay < 0.015 {
            return "On time"
        }
        let formatted = DSPSincKernel.DelayVisual.formatSeconds(delay)
        return verbose ? "Delay \(formatted)" : formatted
    }

    private func laneCaption(name: String?, delay: Double, remaining: Double) -> String {
        let body = Self.delayText(delay: delay, remaining: remaining, verbose: true)
        return name.map { "\($0) \(body)" } ?? body
    }
}

struct ScrubActivityDot: View {
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var dim = false

    var body: some View {
        Circle()
            .fill(Color.orange)
            .frame(width: 5, height: 5)
            .opacity(reduceMotion ? 1 : (dim ? 0.2 : 1))
            .onAppear {
                guard !reduceMotion else { return }
                withAnimation(.easeInOut(duration: 0.45).repeatForever(autoreverses: true)) { dim = true }
            }
            .infoHover(
                loc("Audio did not match an exact 16- or 24-bit integer grid (likely resampled or volume-adjusted upstream)."),
                title: loc("Non-bit-perfect sample")
            )
            .accessibilityLabel("Non-bit-perfect sample")
    }
}

struct LossyIntroActivityDot: View {
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var dim = false

    var body: some View {
        Circle()
            .fill(Color.purple)
            .frame(width: 5, height: 5)
            .opacity(reduceMotion ? 1 : (dim ? 0.25 : 1))
            .onAppear {
                guard !reduceMotion else { return }
                withAnimation(.easeInOut(duration: 0.6).repeatForever(autoreverses: true)) { dim = true }
            }
            .infoHover(
                loc("Playing Apple Music’s brief lossy intro until lossless audio arrives."),
                title: loc("Lossy intro")
            )
            .accessibilityLabel("Lossy intro riding lock")
    }
}

struct HopLane: Equatable, Identifiable {
    var id: HopLaneID
    var caption: String?
    var width: String
    var rate: String?
    var dialect: String?
    var signal: String?
    var scrubDot: Bool = false
    var lossyIntroDot: Bool = false
    var color: Color?
    var help: String?

    var hoverTitle: String {
        (caption?.isEmpty == false) ? caption! : id.hoverTitle
    }

    static func ingest(_ handoff: StageHandoff, id: HopLaneID, showRate: Bool = true) -> HopLane {
        HopLane(id: id, width: handoff.width.significantBitsLabel, rate: showRate ? handoff.rate : nil, help: handoff.help)
    }

    static func given(_ handoff: StageHandoff, id: HopLaneID, showRate: Bool = true) -> HopLane {
        HopLane(id: id, caption: "Handoff", width: handoff.width.significantBitsLabel, rate: showRate ? handoff.rate : nil, help: handoff.help)
    }
}

extension StageCard {
    var rateBlock: some View {
        HStack(alignment: .firstTextBaseline, spacing: 8) {
            VStack(alignment: .leading, spacing: 1) {
                Text(format?.rateLabel ?? "—")
                    .font(.system(size: StageCardMetrics.hopHeroSize, weight: .semibold, design: .rounded))
                    .minimumScaleFactor(0.7)
                    .lineLimit(1)
                Text(rateCaption ?? loc("Sample rate"))
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
            hopHeroRule
            if hopLanes.isEmpty {
                bitDepthColumnView
            } else {
                hopLanesView
                Spacer(minLength: 0)
            }
        }
        .frame(minHeight: hasArtwork ? nil : 48, alignment: .topLeading)
    }

    var meterSlot: some View {
        Group {
            if metersOn == true {
                meter
            } else if metersOn == false {
                Color.clear
                    .contentShape(Rectangle())
                    .onTapGesture { onToggleMeters?() }
                    .infoHover(loc("Show VU meters"))
            } else {
                Color.clear
            }
        }
        .frame(maxWidth: .infinity, minHeight: StageCardMetrics.meterHeight, maxHeight: StageCardMetrics.meterHeight, alignment: .top)
    }

    var detailRows: some View {
        VStack(alignment: .leading, spacing: 4) {
            ForEach(rows, id: \.label) { row in
                StageCardRowView(
                    row: row,
                    help: rowHelps[row.label],
                    accentSuffix: rowAccentSuffixes[row.label]
                )
            }
            if hasAccessory {
                accessory
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    @ViewBuilder
    var bitDepthLabels: some View {
        let depthColor: Color = bitDepthCaption != nil ? bitDepthCaptionColor : .primary
        VStack(alignment: .leading, spacing: 1) {
            Text(bitDepthText ?? (showBitDepth ? (format?.depthLabel ?? "—") : "—"))
                .font(.system(size: StageCardMetrics.hopHeroSize, weight: .semibold, design: .rounded))
                .foregroundStyle(depthColor)
                .minimumScaleFactor(0.7)
                .lineLimit(1)
            Text(bitDepthCaption ?? "Bit depth")
                .font(.caption2)
                .foregroundStyle(bitDepthCaption != nil ? bitDepthCaptionColor : .secondary)
                .lineLimit(1)
                .minimumScaleFactor(0.8)
        }
    }

    var hopHeroRule: some View {
        Text("|")
            .font(.system(size: StageCardMetrics.hopHeroSize, weight: .regular, design: .rounded))
            .foregroundStyle(.tertiary)
            .accessibilityHidden(true)
    }

    var hopLanesView: some View {
        HStack(alignment: .firstTextBaseline, spacing: 8) {
            ForEach(Array(hopLanes.enumerated()), id: \.element.id) { index, lane in
                if index > 0 {
                    hopFlowMark
                }
                hopLaneColumn(lane)
            }
        }
    }

    var hopFlowMark: some View {
        Image(systemName: "chevron.right")
            .font(.system(size: 12, weight: .semibold))
            .foregroundStyle(.tertiary)
            .frame(height: StageCardMetrics.hopHeroSize)
            .alignmentGuide(.firstTextBaseline) { d in d[.bottom] - 4 }
            .accessibilityHidden(true)
    }

    @ViewBuilder
    func hopLaneColumn(_ lane: HopLane) -> some View {
        let stack = VStack(alignment: .leading, spacing: 1) {
            Text(lane.width)
                .font(.system(size: StageCardMetrics.hopHeroSize, weight: .semibold, design: .rounded))
                .foregroundStyle(lane.color ?? .primary)
                .lineLimit(1)
                .minimumScaleFactor(0.7)
                .overlay(alignment: .topTrailing) {
                    if lane.scrubDot || lane.lossyIntroDot {
                        HStack(spacing: 2) {
                            if lane.scrubDot {
                                ScrubActivityDot()
                            }
                            if lane.lossyIntroDot {
                                LossyIntroActivityDot()
                            }
                        }
                        .offset(x: lane.scrubDot && lane.lossyIntroDot ? 9 : 5, y: 2)
                    }
                }
            if let rate = lane.rate {
                Text(rate)
                    .font(.caption2.weight(.semibold))
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
            if let dialect = lane.dialect {
                Text(dialect)
                    .font(.caption2.monospaced())
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .minimumScaleFactor(0.8)
            }
            if let signal = lane.signal {
                Text(signal)
                    .font(.caption2.weight(.semibold))
                    .foregroundStyle(lane.color ?? .secondary)
                    .lineLimit(1)
                    .minimumScaleFactor(0.8)
            }
            if let caption = lane.caption {
                Text(caption)
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .minimumScaleFactor(0.8)
            }
        }
        if let help = lane.help {
            stack.infoHover(help, title: lane.hoverTitle)
        } else {
            stack
        }
    }

    @ViewBuilder
    var bitDepthColumnView: some View {
        if let bitDepthHelp {
            bitDepthLabels.infoHover(bitDepthHelp)
        } else {
            bitDepthLabels
        }
    }
}
