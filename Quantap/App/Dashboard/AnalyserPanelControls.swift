import AppKit
import SwiftUI

/// Fixed Analyser widths prevent live plot reflow when selections or values change.
enum AnalyserChromeMetrics {
    static let chipFontSize: CGFloat = 10
    static let toolIconWidth: CGFloat = 16
    /// Fits 52 monospaced 11 pt cells without wrapping.
    static let fftReadoutWidth: CGFloat = 360
    static let plotGrowth: CGFloat = 40
    static let groupSpacing: CGFloat = 8
    static let pickerColumnGap: CGFloat = 12

    static let channelChipWidth: CGFloat = textWidth(
        SpectrumChannel.allCases.map(\.pickerLabel),
        fontSize: chipFontSize
    )
    private static let peakChipWidth: CGFloat = textWidth(
        SpectrumSecondary.allCases.map(\.pickerLabel) + [SpectrumLegendItem.peak.pickerLabel],
        fontSize: chipFontSize
    )
    private static let legendItemWidths: [SpectrumLegendItem: CGFloat] = Dictionary(
        uniqueKeysWithValues: SpectrumLegendItem.allCases.map { item in
            (item, item == .peak ? peakChipWidth : textWidth([item.pickerLabel], fontSize: chipFontSize))
        }
    )

    static func legendChipWidth(_ item: SpectrumLegendItem) -> CGFloat {
        legendItemWidths[item] ?? textWidth([item.pickerLabel], fontSize: chipFontSize)
    }

    static func textWidth(_ labels: [String], fontSize: CGFloat) -> CGFloat {
        let font = NSFont.systemFont(ofSize: fontSize)
        return ceil(labels.map { ($0 as NSString).size(withAttributes: [.font: font]).width }.max() ?? 0)
    }

    private struct MenuWidthKey: Hashable {
        let sizeRaw: UInt
        let labels: [String]
    }

    @MainActor
    private static var menuWidthCache: [MenuWidthKey: CGFloat] = [:]

    @MainActor
    static func menuWidth(_ labels: [String], size: NSControl.ControlSize = .regular) -> CGFloat {
        let key = MenuWidthKey(sizeRaw: size.rawValue, labels: labels)
        if let cached = menuWidthCache[key] { return cached }
        let width = textWidth(labels, fontSize: NSFont.systemFontSize(for: size)) + (size == .small ? 36 : 30)
        menuWidthCache[key] = width
        return width
    }
}

extension AnalyserPanel {
    var controls: some View {
        let gap = AnalyserChromeMetrics.groupSpacing
        let pickerRoom = CGFloat.infinity
        return ViewThatFits(in: .horizontal) {
            AnalyserGroupRow(spacing: gap) {
                displayGroup.analyserGroupGrowth(pickerRoom)
                scaleGroup.analyserGroupGrowth(pickerRoom)
                plotGroup.analyserGroupGrowth(AnalyserChromeMetrics.plotGrowth)
            }
            .fixedSize(horizontal: false, vertical: true)
            VStack(alignment: .leading, spacing: gap) {
                AnalyserGroupRow(spacing: gap) {
                    displayGroup.analyserGroupGrowth(pickerRoom)
                    scaleGroup.analyserGroupGrowth(pickerRoom)
                }
                .fixedSize(horizontal: false, vertical: true)
                plotGroup
            }
            .fixedSize(horizontal: false, vertical: true)
            VStack(alignment: .leading, spacing: gap) {
                displayGroup
                scaleGroup
                plotGroup
            }
            .fixedSize(horizontal: false, vertical: true)
        }
        .controlSize(.small)
        .font(.caption)
    }

    var displayGroup: some View {
        DashboardControlGroup(title: "Display", spacing: 6, fillHeight: true) {
            pickerColumns {
                spectrumModePicker("Window", \.window)
                spectrumModePicker("Smooth", \.smoothing)
            } trailing: {
                spectrumModePicker("Slope", \.slope)
                spectrumModePicker("Avg", \.averaging)
            }
        }
    }

    var scaleGroup: some View {
        DashboardControlGroup(title: "Scale", spacing: 6, fillHeight: true) {
            pickerColumns {
                spectrumModePicker("Meter", \.metering)
                spectrumModePicker("Zoom", \.zoom, help: SpectrumCopy.zoomHelp)
            } trailing: {
                spectrumModePicker("Floor", \.plotFloor, disabled: session.analyser.spectrumMode.metering != .dbfs)
            }
        }
    }

    func pickerColumns(
        @ViewBuilder leading: () -> some View,
        @ViewBuilder trailing: () -> some View
    ) -> some View {
        HStack(alignment: .top, spacing: 0) {
            Grid(alignment: .leading, horizontalSpacing: 4, verticalSpacing: 6) { leading() }
                .fixedSize()
            Grid(alignment: .leading, horizontalSpacing: 4, verticalSpacing: 6) { trailing() }
                .fixedSize()
                .padding(.leading, AnalyserChromeMetrics.pickerColumnGap)
            Spacer(minLength: 0)
        }
    }

    var plotGroup: some View {
        DashboardControlGroup(title: "Plot", spacing: 6, fillHeight: true) {
            plotTools
            usageReadout
        }
    }

    func spectrumModePicker<Value: QuantapMenuPickerValue>(
        _ title: String,
        _ keyPath: WritableKeyPath<SpectrumMode, Value>,
        help helpOverride: String? = nil,
        disabled: Bool = false
    ) -> some View {
        let bound = Binding(
            get: { session.analyser.spectrumMode[keyPath: keyPath] },
            set: { value in set { $0[keyPath: keyPath] = value } }
        )
        let help = helpOverride ?? session.analyser.spectrumMode[keyPath: keyPath].help
        let menuWidth = AnalyserChromeMetrics.menuWidth(Value.allCases.map(\.pickerLabel), size: .small)
        return GridRow {
            Text(title)
                .foregroundStyle(.secondary)
                .gridColumnAlignment(.trailing)
                .infoHover(help, title: title)
            Picker(title, selection: bound) {
                ForEach(Array(Value.allCases), id: \.self) { item in
                    Text(item.pickerLabel).tag(item)
                }
            }
            .labelsHidden()
            .pickerStyle(.menu)
            .frame(width: menuWidth, alignment: .leading)
            .gridColumnAlignment(.leading)
            .infoHover(help, title: title)
            .disabled(disabled)
        }
    }

    func toolIcon(_ symbol: String) -> some View {
        Image(systemName: symbol)
            .frame(width: AnalyserChromeMetrics.toolIconWidth)
    }

    var plotTools: some View {
        HStack(spacing: 6) {
            HStack(spacing: 6) {
                Toggle(isOn: Binding(
                    get: { session.analyser.spectrumMode.hold },
                    set: { session.analyser.setSpectrumHold($0) }
                )) {
                    toolIcon(SpectrumCopy.holdSymbol)
                }
                .toggleStyle(.button)
                .accessibilityLabel("Hold")
                .infoHover(SpectrumCopy.holdHelp, title: "Hold")
                Button { session.analyser.resetSpectrumStatistics() } label: {
                    toolIcon(SpectrumCopy.resetSymbol)
                }
                .accessibilityLabel("Reset")
                .infoHover(SpectrumCopy.resetHelp, title: "Reset")
                Menu {
                    Button("Save CSV…") { session.analyser.exportSpectrumCSV() }
                    Button("Save PNG…") { exportPNG() }
                } label: {
                    toolIcon(SpectrumCopy.exportSymbol)
                }
                .menuIndicator(.hidden)
                .fixedSize()
                .accessibilityLabel("Export")
                .infoHover(SpectrumCopy.exportHelp, title: "Export")
            }
            .buttonStyle(.bordered)
            .disabled(!session.analyser.spectrumEnable.runsFFT)
            Spacer(minLength: 8)
            if let headerStatus {
                DashboardCapsuleBadge(text: headerStatus.title, color: .blue, reservedTitles: SpectrumPanelBadge.reservedTitles)
                    .infoHover(headerStatus.help, title: headerStatus.title)
                    .accessibilityLabel(headerStatus.title)
            }
        }
    }

    var usageReadout: some View {
        HStack(alignment: .top, spacing: 4) {
            Text("FFT")
                .foregroundStyle(.secondary)
            LiveTickText(
                fontSize: 11,
                monospaced: true,
                lines: 2,
                warning: { false },
                text: {
                    let chrome = session.spectrumStore.snapshotChrome()
                    return SpectrumUsagePlan.readout(
                        tapRate: chrome.tapSampleRate,
                        overlayNyquist: chrome.overlayNyquist,
                        dspLive: chrome.dspLive
                    )
                }
            )
            .frame(minWidth: AnalyserChromeMetrics.fftReadoutWidth, idealWidth: AnalyserChromeMetrics.fftReadoutWidth,
                   maxWidth: .infinity, minHeight: 30, alignment: .topLeading)
        }
        .infoHover(SpectrumUsagePlan.help, title: "FFT")
    }
}

extension SpectrumWindow: QuantapMenuPickerValue {}
extension SpectrumSlope: QuantapMenuPickerValue {}
extension SpectrumSmoothing: QuantapMenuPickerValue {}
extension SpectrumAveraging: QuantapMenuPickerValue {}
extension SpectrumMetering: QuantapMenuPickerValue {}
extension SpectrumPlotFloor: QuantapMenuPickerValue {}
extension SpectrumZoom: QuantapMenuPickerValue {}
