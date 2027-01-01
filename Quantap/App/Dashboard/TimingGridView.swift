import AppKit
import SwiftUI

struct TimingGridView: View {
    struct Row: Identifiable, Equatable {
        let id: Int
        let kind: Int
        let warn: Bool
        let cells: [String]
    }

    struct Snapshot: Equatable {
        let title: String
        let caption: String
        let headline: String
        let coreLoad: String
        let total: String
        let counts: String
        let rows: [Row]
    }

    @AppStorage("diagnosticsTimingGridHeight", store: AppSettingsStore.defaults) private var gridHeight = 210.0
    @Environment(\.dashboardPanelExpanded) private var panelExpanded
    // periphery:ignore - bound via $dragStart in TimingGridLiveTable resize gesture
    @State private var dragStart: CGFloat?
    @State private var snapshotState: Snapshot?

    static let countersGlossary =
        "skips: CoreAudio processor overloads on Source or DAC · "
            + "underruns: DAC callback ran out of audio or IO stopped · "
            + "over budget: thread slice exceeded its real-time allowance · "
            + "drops: capture handoff queue overflowed · "
            + "starve: DSP waited for incoming Source samples."

    var body: some View {
        Group {
            if let shown = snapshotState, !shown.rows.isEmpty {
                TimingGridLiveTable(snapshot: shown, gridHeight: $gridHeight, dragStart: $dragStart)
            } else {
                idlePlaceholder(title: snapshotState?.title ?? "Timing · 2 s window")
            }
        }
        .task(id: panelExpanded) {
            guard panelExpanded else { return }
            refreshIfActive()
            while !Task.isCancelled {
                if case .stop = await CancelledWait.sleep(nanoseconds: 500_000_000) { break }
                refreshIfActive()
            }
        }
        .contextMenu {
            Button("Copy Timing Table") {
                QuantapPasteboard.copy(Self.copyText())
            }
            Button("Reset Peaks") {
                Self.resetPeaks()
                refreshIfActive()
            }
        }
    }

    private func refreshIfActive() {
        guard LiveScroll.allowsPaint,
              !NSApp.isHidden,
              SessionChromeCadence.anyDashboardWindowVisible()
        else { return }
        let next = Self.snapshot()
        if !next.rows.isEmpty, next != snapshotState {
            snapshotState = next
        } else if snapshotState == nil {
            snapshotState = next
        }
    }

    private func idlePlaceholder(title: String) -> some View {
        VStack(alignment: .leading, spacing: 3) {
            Text(title)
                .font(.caption.weight(.medium))
                .foregroundStyle(.secondary)
            Text("Idle — press Start or play a Library track to measure per-stage compute (µs / % of block) and audio wait (ms).")
                .font(.caption2)
                .foregroundStyle(.tertiary)
                .fixedSize(horizontal: false, vertical: true)
        }
        .padding(.vertical, 4)
    }

    static func snapshot() -> Snapshot {
        var grid = QuantapTimingGrid()
        let rows = rows(&grid)
        return Snapshot(
            title: quantapBridgedFixedCString(grid.title),
            caption: quantapBridgedFixedCString(grid.caption),
            headline: quantapBridgedFixedCString(grid.headline),
            coreLoad: quantapBridgedFixedCString(grid.coreLoad),
            total: quantapBridgedFixedCString(grid.total),
            counts: quantapBridgedFixedCString(grid.counts),
            rows: rows
        )
    }

    static func rows(_ grid: inout QuantapTimingGrid) -> [Row] {
        let count = Int(quantap_timing_copy_grid(&grid))
        let meta = withUnsafeBytes(of: &grid.rows) { raw in
            raw.bindMemory(to: QuantapTimingGridRow.self).prefix(count).map { (Int($0.kind), $0.warn != 0) }
        }
        return withUnsafePointer(to: &grid) { ptr in
            meta.enumerated().map { index, info in
                Row(id: index, kind: info.0, warn: info.1, cells: (0..<DiagMetricsGrid.columns).map { cell(ptr, index, $0) })
            }
        }
    }

    static func cell(_ grid: UnsafePointer<QuantapTimingGrid>, _ row: Int, _ col: Int) -> String {
        QuantapCString.decode(quantap_timing_grid_cell(grid, Int32(row), Int32(col)))
    }

    nonisolated static func header(_ col: Int) -> String {
        QuantapCString.decode(quantap_timing_grid_header(Int32(col)))
    }

    static func copyText() -> String {
        QuantapCString.fill(8_192) { ptr, cap in
            _ = quantap_timing_copy_text(ptr, cap)
        }
    }

    static func resetPeaks() {
        quantap_timing_reset_peaks()
    }

    @MainActor
    private static var stageHelpCache: [String: String] = [:]

    @MainActor
    static func stageHelp(_ label: String) -> String {
        if let cached = stageHelpCache[label] {
            return cached
        }
        let decoded = label.withCString { cStr in
            QuantapCString.decode(quantap_timing_stage_help(cStr))
        }
        stageHelpCache[label] = decoded
        return decoded
    }
}

private struct TimingGridRows: View, Equatable {
    let rows: [TimingGridView.Row]

    var body: some View {
        VStack(alignment: .leading, spacing: 1) {
            ForEach(rows) { row in
                if row.kind == quantapTimingGridKindSection, row.id > 0 { Divider() }
                rowView(row)
            }
        }
    }

    @ViewBuilder
    private func rowView(_ row: TimingGridView.Row) -> some View {
        let label = row.cells.first ?? ""
        let help = TimingGridView.stageHelp(label)
        if help.isEmpty {
            DiagMetricsGrid.line(row.cells, kind: row.kind, warn: row.warn)
        } else {
            DiagMetricsGrid.line(row.cells, kind: row.kind, warn: row.warn)
                .infoHover(help, title: label)
        }
    }
}

private struct TimingGridLiveTable: View {
    let snapshot: TimingGridView.Snapshot
    @Binding var gridHeight: Double
    @Binding var dragStart: CGFloat?
    @State private var hoveringResize = false

    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            Text(snapshot.title).foregroundStyle(.secondary)
            Text(snapshot.caption)
                .font(.caption2)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
            if !snapshot.headline.isEmpty {
                Text(snapshot.headline).fontWeight(.semibold)
            }
            VStack(alignment: .leading, spacing: 1) {
                DiagMetricsGrid.line(DiagMetricsGrid.headers, kind: -1, warn: false)
                Divider()
                ScrollView(.vertical) {
                    EquatableView(content: TimingGridRows(rows: snapshot.rows))
                }
                .scrollBounceBehavior(.basedOnSize)
                .frame(height: min(max(gridHeight, 56), 392))
                resizeHandle
                Divider()
            }
            .font(.system(size: 11).monospacedDigit())
            .lineLimit(1)
            Text(snapshot.coreLoad).font(.caption.weight(.semibold)).padding(.top, 2)
            Text(snapshot.total).font(.caption)
            Text(snapshot.counts)
                .font(.caption)
                .foregroundStyle(.secondary)
                .infoHover(TimingGridView.countersGlossary, title: loc("Health Counters"))
        }
    }

    private var resizeHandle: some View {
        RoundedRectangle(cornerRadius: 1)
            .fill(Color.secondary.opacity(0.35))
            .frame(maxWidth: .infinity, minHeight: 5, maxHeight: 5)
            .contentShape(Rectangle())
            .onHover { hovering in
                guard hovering != hoveringResize else { return }
                hoveringResize = hovering
                if hovering { NSCursor.resizeUpDown.push() } else { NSCursor.pop() }
            }
            .onDisappear {
                if hoveringResize {
                    hoveringResize = false
                    NSCursor.pop()
                }
            }
            .gesture(
                DragGesture(minimumDistance: 1)
                    .onChanged { value in
                        let start = dragStart ?? gridHeight
                        if dragStart == nil { dragStart = gridHeight }
                        gridHeight = min(max(start + value.translation.height, 56), 392)
                    }
                    .onEnded { _ in dragStart = nil }
            )
            .accessibilityLabel("Timing table height")
            .accessibilityAdjustableAction { direction in
                switch direction {
                case .increment: gridHeight = min(gridHeight + 14, 392)
                case .decrement: gridHeight = max(gridHeight - 14, 56)
                default: break
                }
            }
    }
}
