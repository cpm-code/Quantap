import SwiftUI

struct StageStatusView: View {
    var session: StreamSession
    @Environment(\.hopCardModel) private var envHopCards
    @Environment(\.musicController) private var envMusic
    @State private var rowWidth: CGFloat = 0

    private var hopCards: SessionHopCardModel {
        envHopCards ?? session.hopCards
    }

    private var music: SessionMusicController {
        envMusic ?? session.music
    }

    var body: some View {
        WeightedHStack(spacing: 12) {
            musicCard
                .cardWeight(
                    MusicCardArtChrome.hopRowWeight(rowsEmpty: true, hasAccessory: false)
                )
            WeightedHStack(spacing: 8) {
                tapCard
                    .cardWeight(hopCards.isHopCardLayoutCollapsed(.tap) ? 0 : 1)
                dspCard
                    .cardWeight(hopCards.isHopCardLayoutCollapsed(.dsp) ? 0 : 1)
            }
            .cardWeight(processGroupWeight)
            if showsOutputGroup {
                WeightedHStack(spacing: 8) {
                    if session.showsHTTPOut {
                        httpOutCard
                            .cardWeight(hopCards.isHopCardLayoutCollapsed(.httpTx) ? 0 : 1)
                    }
                    if session.showsHTTPIn {
                        httpInCard
                            .cardWeight(hopCards.isHopCardLayoutCollapsed(.httpRx) ? 0 : 1)
                    }
                    if session.showsDAC {
                        dacCard
                            .cardWeight(hopCards.isHopCardLayoutCollapsed(.dac) ? 0 : 1)
                    }
                }
                .cardWeight(outputGroupWeight)
            }
        }
        .frame(maxWidth: .infinity, alignment: .topLeading)
        .dashboardSnap()
        .onGeometryChange(for: CGFloat.self) { proxy in
            proxy.size.width
        } action: { width in
            if width != rowWidth {
                rowWidth = width
            }
            refreshOverflowHide(totalWidth: width)
        }
        .onChange(of: hopCards.collapsedHopCards) { _, _ in refreshOverflowHide() }
        .onChange(of: session.showsHTTPOut) { _, _ in refreshOverflowHide() }
        .onChange(of: session.showsHTTPIn) { _, _ in refreshOverflowHide() }
        .onChange(of: session.showsDAC) { _, _ in refreshOverflowHide() }
    }

    private var hopCardPresent: Set<HopCardSlot> {
        var present: Set<HopCardSlot> = [.music, .tap, .dsp]
        if session.showsHTTPOut { present.insert(.httpTx) }
        if session.showsHTTPIn { present.insert(.httpRx) }
        if session.showsDAC { present.insert(.dac) }
        return present
    }

    private var showsOutputGroup: Bool {
        session.showsHTTPOut || session.showsHTTPIn || session.showsDAC
    }

    private func refreshOverflowHide(totalWidth: CGFloat? = nil) {
        let next = HopCardOverflow.hideMask(
            totalWidth: totalWidth ?? rowWidth,
            present: hopCardPresent,
            userCollapsed: hopCards.collapsedHopCards,
            musicHugWidth: MusicCardArtChrome.hugWidth
        )
        if next != hopCards.overflowHiddenHopCards {
            hopCards.overflowHiddenHopCards = next
        }
    }

    var musicCard: some View {
        StageCardScope { musicCardBody }
    }

    private var musicCardBody: some View {
        let controlsVerified = music.lastMusicPlaybackSnapshot?.controlsVerified ?? false
        let card = MusicCardBody.make(
            musicPlaying: music.musicPlaying,
            trackKnown: CaptureChrome.musicTrackKnown(cardName: session.musicCardTrackName),
            conflicts: music.musicPlaybackConflicts,
            controlsVerified: controlsVerified
        )
        let status = card.status
        let settings = card.settings
        return StageCard(
            title: session.captureSourceName,
            systemImage: DashboardSymbol.music,
            status: status.label,
            statusColor: musicColor(for: status),
            statusHelp: status.help,
            format: card.format,
            showsRateDepth: card.showsRateDepth,
            rows: card.rows,
            rateOriginBadge: card.rateOriginBadge,
            extraBadge: settings.badge,
            extraBadgeColor: settings.usesClearTone ? .green : .orange,
            extraBadgeHelp: MusicCardSettingsChrome.help(
                conflicts: music.musicPlaybackConflicts,
                controlsVerified: controlsVerified
            ),
            meter: nil,
            artwork: AnyView(MusicCardCover(session: session)),
            collapsed: hopCards.isHopCardLayoutCollapsed(.music),
            onToggleCollapsed: { hopCards.toggleHopCardCollapsed(.music) }
        )
    }

    private var processGroupWeight: CGFloat {
        groupWeight(for: [.tap, .dsp], present: { _ in true })
    }

    private var outputGroupWeight: CGFloat {
        groupWeight(
            for: [.httpTx, .httpRx, .dac],
            present: { slot in
                switch slot {
                case .httpTx: session.showsHTTPOut
                case .httpRx: session.showsHTTPIn
                case .dac: session.showsDAC
                default: false
                }
            }
        )
    }

    private func groupWeight(
        for slots: [HopCardSlot],
        present: (HopCardSlot) -> Bool
    ) -> CGFloat {
        var shown = 0
        var collapsed = 0
        for slot in slots where present(slot) {
            shown += 1
            if hopCards.isHopCardLayoutCollapsed(slot) { collapsed += 1 }
        }
        return HopCardSlice.groupWeight(shown: shown, collapsed: collapsed)
    }

    func stageMeter(_ hop: LiveMeterHop) -> AnyView? {
        guard hopCards.isStageMeterEnabled(hop) else { return nil }
        return AnyView(LiveHopMeterView(store: session.meterStore, hop: hop, compact: true).accessibilityLabel("\(hop.title) levels"))
    }

    func stageMeterDot(_ hop: LiveMeterHop) -> AnyView? {
        let cardHidden = HopCardSlot(rawValue: hop.rawValue).map(hopCards.isHopCardLayoutCollapsed) ?? false
        guard !hopCards.isStageMeterEnabled(hop) || cardHidden else { return nil }
        return AnyView(LiveHopMeterDotView(store: session.meterStore, hop: hop))
    }

    private func musicColor(for status: MusicCardStatusChrome) -> Color {
        if status.isUnknownTrackTone { return .gray }
        return status.usesPlayingTone ? .green : .orange
    }
}

extension StageStatusView {
    var dspDelayRow: String {
        let current: String = {
            if session.telemetry.dspDelayRemainingSeconds >= 0.05 {
                return "\(DSPSincKernel.DelayVisual.formatSeconds(session.telemetry.dspDelayRemainingSeconds)) left"
            }
            if session.telemetry.dspDelaySeconds < 0.015 {
                return "Tracks Music"
            }
            return DSPSincKernel.DelayVisual.formatSeconds(session.telemetry.dspDelaySeconds)
        }()
        guard let compare = session.dspAB.dspABCompareFillLane else { return current }
        let other: String = {
            if compare.remainingSeconds >= 0.05 {
                return "\(DSPSincKernel.DelayVisual.formatSeconds(compare.remainingSeconds)) left"
            }
            if compare.delaySeconds < 0.015 {
                return "Tracks Music"
            }
            return DSPSincKernel.DelayVisual.formatSeconds(compare.delaySeconds)
        }()
        if current == other { return "\(current) · both" }
        return "\(current) · \(compare.name) \(other)"
    }

    var dspOutputBitsPicker: some View {
        let title = DSPOutputDepth.cardLabel
        let choices = session.dspOutPickerChoices
        let ceiling = session.dspOutputCeiling
        let followed = DSPOutputDepth.following(rendererMax: ceiling)
        let depthHelp = OutputRouter.chainDepthHelp(
            Int32(quantapChainDepthHandoff),
            detail: session.allowedDSPOutputBits.contains(32)
                ? "Auto is the best emit this path can take (32 when the sink lists it, else 24). Manual 24 is fine on a 32-bit Wire. 32 only when the sink lists 32."
                : "Auto is 24 on this 24-bit endpoint. 32 is not offered."
        )
        let emptyHelp = "This endpoint is 16-bit only. DSP cannot emit 24 or 32 into a 16-bit pipe."
        return StageCardLabeledRow(title: title) {
            Group {
                if choices.isEmpty {
                    Text("—")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .infoHover(emptyHelp, title: title)
                        .accessibilityLabel(title)
                } else {
                    WireBitSegments(
                        selection: session.dspOutPickerSelection,
                        followed: session.dspOutFollowsSink ? followed : nil,
                        choices: choices,
                        label: { bits in
                            DSPOutputDepth.pickerLabel(
                                bits,
                                followed: session.dspOutFollowsSink ? followed : nil
                            )
                        },
                        isFollow: DSPOutputDepth.isFollow,
                        enabled: { DSPOutputDepth.isEnabled($0, rendererMax: session.rendererMaxBitDepth) },
                        onSelect: { bits in
                            MainActor.assumeIsolated { session.setDSPOutputBits(bits) }
                        }
                    )
                    .fixedSize(horizontal: true, vertical: true)
                    .infoHover(depthHelp, title: title)
                    .accessibilityLabel(title)
                }
            }
        }
    }

    var dspLimitCeilingPicker: some View {
        let title = "Limit"
        return stageMetricRow(title: title, help: session.dsp.dspLimitCeiling.whatItIs) {
            EnumMiniMetricSegments(
                selection: session.dsp.dspLimitCeiling,
                title: \.shortPickerLabel,
                onSelect: { value in Task { @MainActor in session.setDSPLimitCeiling(value) } }
            )
        }
    }

    var dspCard: some View {
        StageCardScope { self.dspCardBody }
    }

    private var dspCardBody: some View {
        let hop = session.dspHop
        let story = session.dsp.dspHearingStory(session.dsp.dspComboSnapshot)
        let dither = hop.isOn
            ? DSPLastStage.cardRow(multiplier: session.dsp.upsampleMultiplier)
            : "—"
        let stalled = MixHuntChrome.silencePaint(session.telemetry.sourceToSinkSilence, card: Int32(quantapSilenceCardDSP))
        return StageCard(
            title: "DSP",
            systemImage: DashboardSymbol.dsp,
            status: hop.isOn ? stalled?.label ?? session.dspAB.dspABCardStatus : "Idle",
            statusColor: hop.isOn
                ? stalled?.tone.color ?? (session.dspAB.dspABBypass || session.dspAB.dspABSecondInterpolatorLive
                    ? .orange
                    : .blue)
                : .secondary,
            statusHelp: hop.isOn ? stalled?.help : nil,
            format: hop.isOn ? session.dspOutputFormat : nil,
            hopLanes: dspHopLanes(hop),
            rateCaption: hop.isOn ? "Sample rate · \(session.dsp.upsampleMultiplier)×" : nil,
            rows: [
                (DSPABCopy.outlineTitle, hop.isOn ? session.dspAB.dspABModeRow : "—"),
                ("Filter", hop.isOn ? story.pipelineFilter : "—"),
                ("Delay", hop.isOn ? dspDelayRow : "—"),
                ("Dither", dither),
            ],
            extraBadge: hop.isOn ? session.dspAB.dspABCardBadge : nil,
            extraBadgeColor: session.dspAB.dspABBypass
                || session.dspAB.dspABSecondInterpolatorLive
                || session.dspAB.dspToneABBypass ? .orange : .blue,
            extraBadgeHelp: hop.isOn ? session.dspAB.dspABCardBadgeHelp : nil,
            accessory: hop.isOn
                ? AnyView(
                    VStack(alignment: .leading, spacing: 6) {
                        StageCardLabeledRow(title: "Kernel") { DSPTapFillView(
                            store: session.meterStore,
                            multiplier: session.resolvedDSPLiveL(),
                            peakFraction: session.telemetry.dspPeakFraction,
                            delaySeconds: session.telemetry.dspDelaySeconds,
                            remainingSeconds: session.telemetry.dspDelayRemainingSeconds,
                            tapCount: session.dsp.upsampleFilterLength,
                            compact: true,
                            compare: session.dspAB.dspABCompareFillLane
                        ) }
                        if let lane = session.dspAB.dspABCompareFillLane {
                            Text("Teal \(session.dspAB.dspABLiveName) · purple \(lane.name)")
                                .font(.caption2)
                                .foregroundStyle(.secondary)
                                .lineLimit(1)
                        }
                        dspOutputBitsPicker
                        dspLimitCeilingPicker
                    }
                )
                : nil,
            meter: hop.isOn ? stageMeter(.dsp) : nil,
            metersOn: hop.isOn ? hopCards.isStageMeterEnabled(.dsp) : nil,
            onToggleMeters: hop.isOn ? { hopCards.toggleStageMeter(.dsp) } : nil,
            meterDot: hop.isOn ? stageMeterDot(.dsp) : nil,
            headerAccessory: hop.isOn ? DSPHearingCardBadge.crossfeedHeader(story.chips) : nil,
            collapsed: hopCards.isHopCardLayoutCollapsed(.dsp),
            onToggleCollapsed: { hopCards.toggleHopCardCollapsed(.dsp) }
        )
    }
}

extension StageStatusView {
    func dspHopLanes(_ hop: DSPHop) -> [HopLane] {
        [
            HopLane.ingest(StageHandoff(width: hop.input, rate: hop.inputRate, help: hop.inputHelp), id: .dspIn),
            HopLane(id: .dspProcess, caption: "Process", width: hop.process.label, help: hop.processHelp),
            HopLane.given(hop.given, id: .dspOut),
        ]
    }
}

struct StageCardScope<Content: View>: View {
    @ViewBuilder let content: () -> Content
    var body: some View {
        content()
    }
}
