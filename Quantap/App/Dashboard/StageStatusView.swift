import SwiftUI

struct StageStatusView: View {
    var session: StreamSession
    @State private var rowWidth: CGFloat = 0

    private var hopCards: SessionHopCardModel {
        session.hopCards
    }

    private var music: SessionMusicController {
        session.music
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
            musicPlaying: session.isSourcePlaying,
            trackKnown: CaptureChrome.musicTrackKnown(cardName: session.musicCardTrackName),
            conflicts: music.musicPlaybackConflicts,
            controlsVerified: controlsVerified
        )
        let status = card.status
        let settings = card.settings
        let engine = session.playbackEngine
        let presentation = engine.sourceCardPresentation
        let statusTone = engine.sourceStatusTone
        let resolvedStatusColor: Color = switch statusTone {
        case .fallback: musicColor(for: status)
        case .active: .green
        case .paused: .orange
        case .idle: .gray
        }
        return StageCard(
            title: engine.sourceCardTitle,
            systemImage: engine.sourceCardSystemImage,
            status: engine.sourceStatusLabel(fallback: status.label),
            statusColor: resolvedStatusColor,
            statusHelp: presentation?.statusHelp ?? status.help,
            format: card.format,
            showsRateDepth: card.showsRateDepth,
            rows: card.rows,
            rateOriginBadge: card.rateOriginBadge,
            extraBadge: presentation?.extraBadge ?? (engine.showsSettingsConflictBadge ? settings.badge : nil),
            extraBadgeColor: presentation != nil ? .green : (settings.usesClearTone ? .green : .orange),
            extraBadgeHelp: presentation?.extraBadgeHelp ?? MusicCardSettingsChrome.help(
                conflicts: music.musicPlaybackConflicts,
                controlsVerified: controlsVerified
            ),
            accessory: engine.showsLocalTransportAccessory
                ? LocalFileTransportBar(library: session.localLibrary)
                : nil,
            artwork: MusicCardCover(session: session),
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

    @ViewBuilder
    func stageMeter(_ hop: LiveMeterHop, active: Bool = true) -> some View {
        if active, hopCards.isStageMeterEnabled(hop) {
            LiveHopMeterView(store: session.meterStore, hop: hop, compact: true)
                .accessibilityLabel("\(hop.title) levels")
        }
    }

    func stageMeterDot(_ hop: LiveMeterHop) -> LiveHopMeterDotView? {
        let cardHidden = HopCardSlot(rawValue: hop.rawValue).map(hopCards.isHopCardLayoutCollapsed) ?? false
        guard !hopCards.isStageMeterEnabled(hop) || cardHidden else { return nil }
        return LiveHopMeterDotView(store: session.meterStore, hop: hop)
    }

    private func musicColor(for status: MusicCardStatusChrome) -> Color {
        if status.isUnknownTrackTone { return .gray }
        return status.usesPlayingTone ? .green : .orange
    }
}

extension StageStatusView {
    var dspDelayRow: String {
        let rate = session.analyser.dspDelayPaintRate()
        let h = session.telemetry.dspHealth
        let total = h.totalDelaySeconds(interpolatorSeconds: session.telemetry.dspDelaySeconds, fallbackRate: rate)
        let current = DSPTapFillView.delayText(
            delay: total,
            remaining: session.telemetry.dspDelayRemainingSeconds
        )
        guard let compare = session.dspAB.dspABCompareFillLane else { return current }
        let compareEQ = session.dspAB.dspABCompareTarget.isPEQOff ? 0 : h.eqDelaySeconds(fallbackRate: rate)
        let otherTotal = max(0, compare.delaySeconds) + compareEQ + h.limiterDelaySeconds(fallbackRate: rate)
        let other = DSPTapFillView.delayText(
            delay: otherTotal,
            remaining: compare.remainingSeconds
        )
        if current == other { return loc("\(current) · both") }
        return "\(current) · \(compare.name) \(other)"
    }

    var dspDelayHelp: String {
        let rate = session.analyser.dspDelayPaintRate()
        let h = session.telemetry.dspHealth
        let filterSec = max(0, session.telemetry.dspDelaySeconds)
        let eqSec = h.eqDelaySeconds(fallbackRate: rate)
        let limitSec = h.limiterDelaySeconds(fallbackRate: rate)
        let total = filterSec + eqSec + limitSec
        var parts = [loc("Filter \(DSPSincKernel.DelayVisual.formatSeconds(filterSec))")]
        if eqSec > 0 {
            parts.append("\(session.dsp.dspTone.shortBadge) \(DSPSincKernel.DelayVisual.formatSeconds(eqSec))")
        }
        if limitSec > 0 {
            parts.append(loc("Limiter \(DSPSincKernel.DelayVisual.formatSeconds(limitSec))"))
        }
        return loc("Total DSP delay: \(DSPSincKernel.DelayVisual.formatSeconds(total)) (\(parts.joined(separator: " · "))).")
    }

    var dspOutputBitsPicker: some View {
        let title = DSPOutputDepth.cardLabel
        let choices = session.dspOutPickerChoices
        let baseHelp = DSPOutputDepth.pickerHelp(
            choicesEmpty: choices.isEmpty,
            allows32: session.allowedDSPOutputBits.contains(32)
        )
        let help = choices.isEmpty
            ? baseHelp
            : OutputRouter.chainDepthHelp(Int32(quantapChainDepthHandoff), detail: baseHelp)
        return StageCardLabeledRow(title: title) {
            Group {
                if choices.isEmpty {
                    Text("—")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .infoHover(help, title: title)
                        .accessibilityLabel(title)
                } else {
                    DSPOutputBitsSegments(session: session, choices: choices, regular: false)
                        .fixedSize(horizontal: true, vertical: true)
                        .infoHover(help, title: title)
                        .accessibilityLabel(title)
                }
            }
        }
    }

    var dspLimitCeilingPicker: some View {
        let title = loc("Limit")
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
        let story = session.dsp.dspExplainerStory(session.dsp.dspComboSnapshot)
        let dither = if !hop.isOn {
            "—"
        } else if session.dspAB.dspABEffectiveOutput == Int32(quantapDSPABOutputHold) {
            loc("Off (Hold)")
        } else {
            DSPLastStage.cardRow(multiplier: session.dsp.upsampleMultiplier)
        }
        let stalled = MixHuntChrome.silencePaint(session.telemetry.sourceToSinkSilence, card: Int32(quantapSilenceCardDSP))
        let delayLabel = loc("Delay")
        return StageCard(
            title: "DSP",
            systemImage: DashboardSymbol.dsp,
            status: hop.isOn ? stalled?.label ?? session.dspAB.dspABCardStatus : loc("Idle"),
            statusColor: hop.isOn
                ? stalled?.tone.color ?? (session.dspAB.dspABBypass || session.dspAB.dspABSecondInterpolatorLive
                    ? .orange
                    : .blue)
                : .secondary,
            statusHelp: hop.isOn ? stalled?.help : nil,
            format: hop.isOn ? session.dspOutputFormat : nil,
            hopLanes: dspHopLanes(hop),
            rateCaption: hop.isOn ? loc("Sample rate · \(session.dsp.upsampleMultiplier)×") : nil,
            liveRows: [
                StageCardRow(DSPABCopy.outlineTitle, hop.isOn ? session.dspAB.dspABModeRow : "—"),
                StageCardRow(loc("Filter"), hop.isOn ? story.pipelineFilter : "—"),
                StageCardRow(delayLabel, live: { hop.isOn ? dspDelayRow : "—" }),
                StageCardRow(loc("Dither"), dither),
            ],
            rowHelps: hop.isOn ? [delayLabel: dspDelayHelp] : [:],
            extraBadge: hop.isOn ? session.dspAB.dspABCardBadge : nil,
            extraBadgeColor: session.dspAB.dspABBypass
                || session.dspAB.dspABSecondInterpolatorLive
                || session.dspAB.dspToneABBypass ? .orange : .blue,
            extraBadgeHelp: hop.isOn ? session.dspAB.dspABCardBadgeHelp : nil,
            accessory: hop.isOn
                ? VStack(alignment: .leading, spacing: 6) {
                    StageCardLabeledRow(title: loc("Kernel")) { DSPCardKernelFillLeaf(session: session) }
                    if session.dspAB.dspABSecondInterpolatorLive {
                        Text("Teal \(session.dspAB.dspABLiveName) · purple \(session.dspAB.dspABCompareName)")
                            .font(.caption2)
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                    }
                    dspOutputBitsPicker
                    dspLimitCeilingPicker
                }
                : nil,
            meter: stageMeter(.dsp, active: hop.isOn),
            metersOn: hop.isOn ? hopCards.isStageMeterEnabled(.dsp) : nil,
            onToggleMeters: hop.isOn ? { hopCards.toggleStageMeter(.dsp) } : nil,
            meterDot: hop.isOn ? stageMeterDot(.dsp) : nil,
            headerAccessory: DSPExplainerCardBadge.dspHeader(
                story.chips,
                loudnessActive: session.dsp.dspLoudnessEnabled && session.showsDAC,
                loudnessHelp: { DSPSetupView.loudnessStatusLine(session: session) },
                toneSource: hop.isOn ? dspToneSourceBadge : nil,
                active: hop.isOn
            ),
            collapsed: hopCards.isHopCardLayoutCollapsed(.dsp),
            onToggleCollapsed: { hopCards.toggleHopCardCollapsed(.dsp) }
        )
    }

    private var dspToneSourceBadge: ToneSourceBadge? {
        let listeningBPreset = session.dspAB.abEffectiveListenIsB && session.dspAB.dspABPEQSlot == .preset
        let bypassed = if session.dspAB.abEffectiveListenIsB {
            switch session.dspAB.dspABPEQSlot {
            case .bypass: true
            case .preset: false
            case .live: session.dspAB.dspToneABBypass
            }
        } else {
            session.dspAB.dspToneABBypass
        }
        guard !bypassed, listeningBPreset || session.dsp.dspTone.on else { return nil }
        let matched: DSPToneUserConfig? = if listeningBPreset, let id = session.dspAB.dspABPEQPresetID {
            session.dsp.dspToneUserConfigs.first { $0.id == id }
        } else {
            session.dsp.matchedDSPToneUserConfig
        }
        guard let matched else { return nil }
        switch matched.sourceKind {
        case "opra":
            return ToneSourceBadge(
                logoName: "OPRALogo",
                title: "OPRA",
                help: loc("Unmodified OPRA preset: \(matched.displayLabelWithKind).")
            )
        case "autoeq":
            return ToneSourceBadge(
                logoName: "AutoEQLogo",
                title: "AutoEq",
                help: loc("Unmodified AutoEq preset: \(matched.displayLabelWithKind).")
            )
        default:
            return nil
        }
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

private struct DSPCardKernelFillLeaf: View {
    var session: StreamSession

    var body: some View {
        DSPTapFillView(session: session)
    }
}
