import AppKit
import AudioToolbox
import CoreAudio
import Foundation
import SwiftUI
import UniformTypeIdentifiers

struct SpectrumLegendWrap: Layout {
    var spacing: CGFloat = 6

    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        let width = proposal.width ?? 640
        let rows = rows(in: width, subviews: subviews)
        let height = rows.reduce(0) { $0 + $1.height } + spacing * CGFloat(max(rows.count - 1, 0))
        return CGSize(width: width, height: height)
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        var y = bounds.minY
        for row in rows(in: bounds.width, subviews: subviews) {
            var x = bounds.minX
            for index in row.indexes {
                let size = subviews[index].sizeThatFits(.unspecified)
                subviews[index].place(
                    at: CGPoint(x: x, y: y),
                    anchor: .topLeading,
                    proposal: ProposedViewSize(size)
                )
                x += size.width + spacing
            }
            y += row.height + spacing
        }
    }

    private func rows(in width: CGFloat, subviews: Subviews) -> [(indexes: [Int], height: CGFloat)] {
        var rows: [(indexes: [Int], height: CGFloat)] = []
        var current: [Int] = []
        var rowWidth: CGFloat = 0
        var rowHeight: CGFloat = 0
        for index in subviews.indices {
            let size = subviews[index].sizeThatFits(.unspecified)
            let next = current.isEmpty ? size.width : rowWidth + spacing + size.width
            if !current.isEmpty, next > width {
                rows.append((current, rowHeight))
                current = [index]
                rowWidth = size.width
                rowHeight = size.height
            } else {
                current.append(index)
                rowWidth = next
                rowHeight = max(rowHeight, size.height)
            }
        }
        if !current.isEmpty {
            rows.append((current, rowHeight))
        }
        return rows
    }
}

extension AnalyserPanel {
    func legendChip(
        label: String,
        help: String,
        labelWidth: CGFloat = 0,
        swatch: (r: Double, g: Double, b: Double),
        shown: Bool,
        toggle: @escaping () -> Void
    ) -> some View {
        let ink = swatch
        return Button(action: toggle) {
            HStack(spacing: 4) {
                Circle()
                    .fill(Color(red: ink.r, green: ink.g, blue: ink.b))
                    .frame(width: 8, height: 8)
                // Reserved for the widest state, so cycling chips never shift their neighbours.
                Text(label)
                    .frame(minWidth: labelWidth, alignment: .leading)
            }
            .font(.caption2)
            .frame(height: 14)
            .foregroundStyle(shown ? Color.primary : Color.secondary)
            .padding(.horizontal, 7)
            .padding(.vertical, 3)
            .background(
                Capsule(style: .continuous)
                    .fill(shown ? Color.primary.opacity(0.08) : Color.clear)
            )
            .overlay(
                Capsule(style: .continuous)
                    .strokeBorder(Color.primary.opacity(shown ? 0.22 : 0.12), lineWidth: 1)
            )
            .contentShape(Capsule(style: .continuous))
            .opacity(shown ? 1 : 0.45)
        }
        .buttonStyle(.plain)
        .textSelection(.disabled)
        .focusable(false)
        .accessibilityLabel(label)
        .accessibilityAddTraits(shown ? .isSelected : [])
        .infoHover(help, title: label)
    }

    var legendStatus: some View {
        // Kernel bands, clock mismatch, comb, last stage and zoom range; empty when the chips say it all.
        DiagnosticsLiveTickRow(
            fontSize: 10,
            monospaced: false,
            lines: 1,
            minHeight: 13,
            alignment: .trailing,
            warning: {
                let chrome = session.spectrumStore.snapshotChrome()
                return chrome.combKind.isComb
                    || SpectrumClockMismatch.resolve(
                        logHz: session.analyser.tapClockFormat().sampleRate,
                        tapRate: chrome.tapSampleRate
                    ).isMismatch
            },
            text: {
                SpectrumCopy.overlayLegendLine(
                    session.spectrumStore.snapshotChrome(),
                    kernel: session.dsp.spectrumKernelChrome,
                    logHz: session.analyser.tapClockFormat().sampleRate,
                    mode: session.analyser.spectrumMode
                )
            },
            hoverTitle: SpectrumCopy.panelTitle,
            hoverText: SpectrumCopy.overlayHelp
        )
    }

    var deltaPane: some View {
        Group {
            if session.dsp.isUpsamplingEnabled {
                DashboardNestedSection.panel(
                    .analyserCompare,
                    systemImage: DashboardSymbol.analyserCompare,
                    spacing: 8,
                    defaultExpanded: false
                ) {
                    DiagnosticsLiveTickRow(
                        monospaced: false,
                        lines: 1,
                        minHeight: 14,
                        alignment: .leading,
                        warning: { false },
                        text: {
                            let title = session.spectrumStore.snapshotChrome().deltaTitle
                            return title.isEmpty ? "Δ · Source − Source" : title
                        },
                        hoverTitle: "Δ",
                        hoverText: SpectrumCopy.deltaHelp
                    )
                    compareChips
                    SpectrumPlotView(
                        store: session.spectrumStore,
                        mode: session.analyser.spectrumMode,
                        tall: false,
                        role: .delta,
                        kernel: session.dsp.spectrumKernelChrome,
                        onLockRange: { lo, hi in session.analyser.lockSpectrumRange(lo: lo, hi: hi) },
                        onResetZoom: { session.analyser.resetSpectrumZoom() }
                    )
                    .frame(
                        maxWidth: .infinity,
                        minHeight: SpectrumPlotPaint.intrinsicHeight(isDelta: true, tall: false)
                    )
                    .infoHover(SpectrumCopy.deltaPaneHelp, title: "Δ")
                    deltaLegend
                }
            }
        }
    }

    var compareChips: some View {
        HStack(spacing: 8) {
            deltaEndPicker("A", keyPath: \.deltaA)
            Text("−")
                .font(.caption.weight(.medium))
                .foregroundStyle(.tertiary)
            deltaEndPicker("B", keyPath: \.deltaB)
            Spacer(minLength: 0)
        }
        .font(.caption)
    }

    func deltaEndPicker(_ title: String, keyPath: WritableKeyPath<SpectrumMode, SpectrumDeltaEnd>) -> some View {
        let end = session.analyser.spectrumMode[keyPath: keyPath]
        return QuantapLabeledMenuPicker(
            title: title,
            selection: Binding(
                get: { session.analyser.spectrumMode[keyPath: keyPath] },
                set: { value in set { $0[keyPath: keyPath] = value } }
            ),
            help: end.help,
            width: AnalyserChromeMetrics.menuWidth(
                SpectrumDeltaEnd.allCases.map(\.menuLabel)
            )
        ) {
            ForEach(SpectrumDeltaEnd.allCases, id: \.self) { item in
                Text(item.menuLabel).tag(item)
            }
        }
    }

    var deltaLegend: some View {
        SpectrumLegendWrap(spacing: 6) {
            ForEach(SpectrumDeltaMark.allCases, id: \.self) { item in
                legendChip(
                    label: item.pickerLabel,
                    help: item.help,
                    swatch: item.swatch,
                    shown: session.analyser.spectrumMode.showsDelta(item)
                ) {
                    var next = session.analyser.spectrumMode
                    next.deltaLegend = next.deltaLegend.toggled(item)
                    session.analyser.setSpectrumMode(next)
                }
            }
        }
        .padding(.leading, SpectrumPlotPaint.plotLeadingInset)
    }

    func set(_ body: (inout SpectrumMode) -> Void) {
        var next = session.analyser.spectrumMode
        body(&next)
        session.analyser.setSpectrumMode(next)
    }

    func exportPNG() {
        guard let rep = SpectrumPlotNSView.exportPNG(
            store: session.spectrumStore,
            mode: session.analyser.spectrumMode,
            kernel: session.dsp.spectrumKernelChrome
        ) else {
            let alert = NSAlert()
            alert.messageText = SpectrumExport.pngFailTitle
            alert.informativeText = SpectrumExport.pngFailMessage
            alert.runModal()
            return
        }
        let panel = NSSavePanel()
        panel.nameFieldStringValue = SpectrumExport.fileName(stamp: Date(), ext: SpectrumExport.pngExtension)
        panel.allowedContentTypes = [.png]
        panel.begin { response in
            guard response == .OK, let url = panel.url, let data = rep.representation(using: .png, properties: [:]) else { return }
            do {
                try data.write(to: url)
            } catch {
                QuantapLog.write(.quiet, .app, .error, "Spectrum PNG export failed: \(error.localizedDescription)")
            }
        }
    }
}
