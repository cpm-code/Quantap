import AppKit
import Dispatch
import Foundation
import SwiftUI
import UniformTypeIdentifiers

struct AnalyserPanel: View {
    var session: StreamSession
    @Environment(\.analyserModel) private var envAnalyser
    @Environment(\.dspModel) private var envDSP
    @AppStorage(DashboardPanelID.analyser.storageKey) private var analyserExpanded = false

    private var analyser: SessionAnalyserModel {
        envAnalyser ?? session.analyser
    }

    private var dsp: SessionDSPModel {
        envDSP ?? session.dsp
    }

    var body: some View {
        DashboardPanel(
            .analyser,
            title: DashboardPanelID.analyser.displayName,
            systemImage: DashboardSymbol.analyser,
            badge: nil,
            padding: 16,
            defaultExpanded: false,
            accessory: { analyserToggle },
            toolbar: { tallToggle }
        ) {
            VStack(alignment: .leading, spacing: 10) {
                switch AnalyserBody.resolve(runsFFT: analyser.spectrumEnable.runsFFT) {
                case .notice(let notice):
                    DashboardSectionNoticeView(notice: notice)
                case .plot:
                    VStack(alignment: .leading, spacing: 0) {
                        controls
                            .dashboardReveal(expanded: !analyser.spectrumTall, bottomGap: 10)
                        VStack(alignment: .leading, spacing: 10) {
                            SpectrumPlotView(
                                store: session.spectrumStore,
                                mode: analyser.spectrumMode,
                                tall: analyser.spectrumTall,
                                role: .spectrum,
                                kernel: dsp.spectrumKernelChrome,
                                onLockRange: { lo, hi in analyser.lockSpectrumRange(lo: lo, hi: hi) },
                                onResetZoom: { analyser.resetSpectrumZoom() }
                            )
                            .frame(
                                maxWidth: .infinity,
                                minHeight: SpectrumPlotPaint.intrinsicHeight(
                                    isDelta: false,
                                    tall: analyser.spectrumTall
                                )
                            )
                            .infoHover(SpectrumCopy.cursorHelp, title: SpectrumCopy.panelTitle)
                            HStack(alignment: .center, spacing: 8) {
                                Text(SpectrumCopy.bitFloorSubtitle)
                                    .font(.caption2)
                                    .foregroundStyle(.tertiary)
                                    .fixedSize()
                                    .infoHover(
                                        SpectrumCopy.bitFloorSubtitleHelp,
                                        title: "Bit floors"
                                    )
                                legendStatus
                            }
                            .padding(.leading, SpectrumPlotPaint.plotLeadingInset)
                            VStack(alignment: .leading, spacing: 0) {
                                overlayLegend
                                metersReadout
                                    .dashboardReveal(expanded: !analyser.spectrumTall, gap: 10)
                            }
                            deltaPane
                        }
                    }
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
        .onAppear { analyser.setSpectrumPanelShown(analyserExpanded) }
        .onChange(of: analyserExpanded) { _, shown in
            analyser.setSpectrumPanelShown(shown)
        }
    }

    var headerStatus: (title: String, help: String)? {
        let chrome = session.spectrumStore.snapshotChrome()
        guard let title = SpectrumPanelBadge.resolve(chrome) else { return nil }
        return (title, SpectrumCopy.deltaHelp)
    }

    var metersReadout: some View {
        DiagnosticsLiveTickRow(
            monospaced: true,
            lines: 2,
            minHeight: 32,
            alignment: .topLeading,
            warning: { false },
            text: {
                SpectrumCopy.metersLine(
                    session.spectrumStore.snapshotChrome(),
                    metering: analyser.spectrumMode.metering
                )
            },
            hoverTitle: "Meters",
            hoverText: SpectrumCopy.metersHelp
        )
        .padding(.leading, SpectrumPlotPaint.plotLeadingInset)
    }

    var analyserToggle: some View {
        Toggle(isOn: Binding(
            get: { analyser.spectrumEnable.runsFFT },
            set: { on in
                DashboardLayout.snap {
                    analyser.setSpectrumEnable(SpectrumEnable.fromToggle(on))
                }
            }
        )) {
            EmptyView()
        }
        .labelsHidden()
        .toggleStyle(.switch)
        .controlSize(.regular)
        .infoHover(analyser.spectrumEnable.help, title: SpectrumCopy.panelTitle)
        .accessibilityLabel(SpectrumCopy.panelTitle)
    }

    /// Lives in the panel header, outside the controls Tall hides, so Tall can always be undone.
    @ViewBuilder var tallToggle: some View {
        if analyserExpanded, analyser.spectrumEnable.runsFFT {
            let tall = SpectrumCopy.tallToggle(on: analyser.spectrumTall)
            Button {
                DashboardLayout.snap { analyser.setSpectrumTall(!analyser.spectrumTall) }
            } label: {
                Image(systemName: tall.symbol)
            }
            .buttonStyle(.borderless)
            .accessibilityLabel(tall.title)
            .infoHover(SpectrumCopy.tallHelp, title: tall.title)
        }
    }

    var overlayLegend: some View {
        SpectrumLegendWrap(spacing: 6) {
            ForEach(SpectrumLegendItem.allCases, id: \.self) { item in
                if item == .underlay {
                    channelChip
                } else {
                    legendChip(item)
                }
            }
        }
        .padding(.leading, SpectrumPlotPaint.plotLeadingInset)
    }

    var channelChip: some View {
        let channel = analyser.spectrumMode.channel
        return legendChip(
            label: channel.pickerLabel,
            help: SpectrumCopy.channelChipHelp,
            labelWidth: AnalyserChromeMetrics.channelChipWidth,
            swatch: (channel.drawsUnderlay ? SpectrumLegendItem.underlay : .tap).swatch,
            shown: true
        ) {
            DashboardLayout.snap {
                analyser.setSpectrumMode(analyser.spectrumMode.cyclingChannel())
            }
        }
    }

    func legendChip(_ item: SpectrumLegendItem) -> some View {
        let mode = analyser.spectrumMode
        return legendChip(
            label: mode.chipLabel(item),
            help: item.help,
            labelWidth: AnalyserChromeMetrics.legendChipWidth(item),
            swatch: item.swatch,
            shown: mode.shows(item)
        ) {
            DashboardLayout.snap {
                var next = analyser.spectrumMode
                switch item {
                case .peak: next = next.cyclingPeak()
                default: next.legend = next.legend.toggled(item)
                }
                analyser.setSpectrumMode(next)
            }
        }
    }
}

enum AnalyserBody: Equatable {
    case plot
    case notice(DashboardSectionNotice)

    static func resolve(runsFFT: Bool) -> AnalyserBody {
        if runsFFT { return .plot }
        return .notice(DashboardSectionNotice(
            text: SpectrumCopy.offStateHelp,
            symbol: SpectrumCopy.offStateSymbol
        ))
    }
}

struct AnalyserGroupGrowthKey: LayoutValueKey {
    static let defaultValue: CGFloat = 0
}

extension View {
    func analyserGroupGrowth(_ growth: CGFloat) -> some View {
        layoutValue(key: AnalyserGroupGrowthKey.self, value: growth)
    }
}

/// Gives each surround its ideal width, then shares spare width up to `AnalyserGroupGrowthKey` before splitting any remainder.
struct AnalyserGroupRow: Layout {
    var spacing: CGFloat = 8

    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        let ideals = subviews.map { $0.sizeThatFits(.unspecified).width }
        let gaps = spacing * CGFloat(max(subviews.count - 1, 0))
        let width = proposal.width ?? (ideals.reduce(0, +) + gaps)
        let widths = allocated(width: width, ideals: ideals, subviews: subviews)
        let height = zip(subviews, widths).reduce(CGFloat(0)) { tallest, pair in
            max(tallest, pair.0.sizeThatFits(ProposedViewSize(width: pair.1, height: nil)).height)
        }
        return CGSize(width: width, height: height)
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        let ideals = subviews.map { $0.sizeThatFits(.unspecified).width }
        let widths = allocated(width: bounds.width, ideals: ideals, subviews: subviews)
        var x = bounds.minX
        for (subview, width) in zip(subviews, widths) {
            subview.place(at: CGPoint(x: x, y: bounds.minY), proposal: ProposedViewSize(width: width, height: bounds.height))
            x += width + spacing
        }
    }

    private func allocated(width: CGFloat, ideals: [CGFloat], subviews: Subviews) -> [CGFloat] {
        let gaps = spacing * CGFloat(max(subviews.count - 1, 0))
        return Self.widths(
            available: width - gaps,
            ideals: ideals,
            growth: subviews.map { $0[AnalyserGroupGrowthKey.self] }
        )
    }

    static func widths(available: CGFloat, ideals: [CGFloat], growth: [CGFloat]) -> [CGFloat] {
        guard !ideals.isEmpty else { return [] }
        let total = ideals.reduce(0, +)
        guard available > total else {
            let scale = total > 0 ? max(available, 0) / total : 0
            return ideals.map { $0 * scale }
        }
        var widths = ideals
        var spare = available - total
        var open = ideals.indices.filter { growth[$0] > 0 }
        while spare > 0.5, !open.isEmpty {
            let share = spare / CGFloat(open.count)
            for index in open {
                let take = min(share, ideals[index] + growth[index] - widths[index])
                widths[index] += take
                spare -= take
            }
            open.removeAll { widths[$0] >= ideals[$0] + growth[$0] - 0.01 }
        }
        let rest = spare / CGFloat(widths.count)
        return widths.map { $0 + rest }
    }
}
