import AppKit
import QuartzCore
import SwiftUI

@MainActor
enum DashboardLayout {
    static func snap(_ body: () -> Void) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        NSAnimationContext.beginGrouping()
        NSAnimationContext.current.duration = 0
        NSAnimationContext.current.allowsImplicitAnimation = false
        defer {
            NSAnimationContext.endGrouping()
            CATransaction.commit()
        }
        var transaction = Transaction()
        transaction.animation = nil
        transaction.disablesAnimations = true
        withTransaction(transaction, body)
    }
}

struct DashboardIcon: View {
    var name: String
    var size: CGFloat = 13
    var color: AnyShapeStyle

    init(name: String, size: CGFloat = 13, color: some ShapeStyle = .secondary) {
        self.name = name
        self.size = size
        self.color = AnyShapeStyle(color)
    }

    var body: some View {
        Image(systemName: name)
            .font(.system(size: size, weight: .semibold))
            .symbolRenderingMode(.hierarchical)
            .foregroundStyle(color)
    }
}

enum DashboardHeaderLayout {
    static let titleIconSize: CGFloat = 17
    static let titleIconWidth: CGFloat = 24
    static let topLevelTitleWidth: CGFloat = 148
    static let titleFont: Font = .title3.weight(.semibold)
    static let headerMinHeight: CGFloat = 28
    static let closedVerticalPadding: CGFloat = 6
    static let contentTopGap: CGFloat = 8
    static let expanderPointSize: CGFloat = 16
    static let expanderContentGap: CGFloat = 8
    static let expanderHitLeading: CGFloat = 20
    static let nestedSectionTitleWidth: CGFloat = 168

    static let nestedTitleFont: Font = .headline
    static let nestedTitleIconSize: CGFloat = 15
    static let nestedTitleIconWidth: CGFloat = 20
    static let nestedExpanderPointSize: CGFloat = 14
    static let nestedHeaderMinHeight: CGFloat = 24
    static let nestedContentTopGap: CGFloat = 6
    static let nestedClosedVerticalPadding: CGFloat = 2
}

enum DiagMetricsGrid {
    static let widths: [CGFloat] = [96, 50, 50, 50, 44, 44, 44, 56, 188]
    static let columns = Int(QUANTAP_TIMING_GRID_COLS)
    static let dash = "—"
    static let headers: [String] = (0..<columns).map { TimingGridView.header($0) }

    static func us(_ value: Double?, on: Bool = true) -> String {
        guard on, let value else { return dash }
        return String(format: "%.0f", value)
    }

    static func pct(_ value: Double?, on: Bool = true) -> String {
        guard on, let value else { return dash }
        return String(format: "%.1f", value)
    }

    static func cells(
        name: String,
        avgUs: Double? = nil, maxUs: Double? = nil, sessUs: Double? = nil,
        avgPct: Double? = nil, maxPct: Double? = nil, sessPct: Double? = nil,
        delayMs: Double? = nil, note: String = ""
    ) -> [String] {
        [
            name, us(avgUs), us(maxUs), us(sessUs),
            pct(avgPct), pct(maxPct), pct(sessPct),
            delayMs.map { String(format: "%.1f", $0) } ?? dash, note,
        ]
    }

    static func otherCells(usedUs: Double?, usedPct: Double?, periodUs: Double?) -> [String] {
        let restPct = usedPct.map { min(max(100 - $0, 0), 100) }
        let restUs: Double? = if let periodUs, let usedUs {
            max(periodUs - usedUs, 0)
        } else {
            nil
        }
        return cells(name: "Other", avgUs: restUs, avgPct: restPct)
    }

    static func line(_ cells: [String], kind: Int, warn: Bool) -> some View {
        HStack(spacing: 6) {
            ForEach(cells.indices, id: \.self) { col in
                Text(cells[col]).frame(
                    width: col < widths.count ? widths[col] : nil,
                    alignment: col == 0 || col >= widths.count ? .leading : .trailing
                )
            }
        }
        .fontWeight(kind == quantapTimingGridKindStage || kind == quantapTimingGridKindOther ? .regular : .semibold)
        .foregroundStyle(
            warn ? Color.orange
                : kind == quantapTimingGridKindStage ? Color.primary : Color.secondary
        )
        .padding(.vertical, kind == quantapTimingGridKindSummary ? 1 : 0)
        .background(kind == quantapTimingGridKindSummary ? Color.secondary.opacity(0.1) : Color.clear)
    }
}

struct DashboardCapsuleBadge: View {
    var text: String
    var color: Color
    var weight: Font.Weight = .bold
    var font: Font = .caption2
    var horizontalPadding: CGFloat = 6
    var verticalPadding: CGFloat = 2
    var fillOpacity: CGFloat = 0.16
    var reservedTitles: [String]?

    var body: some View {
        Group {
            if let reservedTitles {
                ReservedWidthText(text, reserving: reservedTitles)
            } else {
                Text(text)
            }
        }
        .font(font.weight(weight))
        .foregroundStyle(color)
        .padding(.horizontal, horizontalPadding)
        .padding(.vertical, verticalPadding)
        .background(color.opacity(fillOpacity), in: Capsule())
        .lineLimit(1)
        .fixedSize(horizontal: reservedTitles == nil, vertical: false)
    }
}

struct DashboardCaptionRow: View {
    var label: String
    var value: String
    var labelWidth: CGFloat
    var labelSpacing: CGFloat = 4
    var help: String?
    var valueSelection = false
    var accentSuffix: String?

    var body: some View {
        let line = HStack(alignment: .firstTextBaseline, spacing: labelSpacing) {
            Text(label)
                .font(.caption)
                .foregroundStyle(.secondary)
                .frame(width: labelWidth, alignment: .leading)
            valueText
                .lineLimit(1)
                .truncationMode(.tail)
                .minimumScaleFactor(0.75)
                .frame(maxWidth: .infinity, alignment: .leading)
        }
        if let help, !help.isEmpty {
            line.infoHover(help, title: label)
        } else {
            line
        }
    }

    @ViewBuilder private var valueText: some View {
        let text = paintedValue
        if valueSelection {
            text.textSelection(.enabled)
        } else {
            text.textSelection(.disabled)
        }
    }

    private var paintedValue: Text {
        let font = Font.caption.monospaced()
        guard let accentSuffix, !accentSuffix.isEmpty, value.hasSuffix(accentSuffix) else {
            return Text(value).font(font)
        }
        let head = String(value.dropLast(accentSuffix.count))
        return Text(head).font(font) + Text(accentSuffix).font(font).foregroundStyle(.blue)
    }
}

struct DiagnosticsLiveTickRow: View {
    var fontSize: CGFloat = 11
    var monospaced: Bool
    var lines: Int
    var minHeight: CGFloat
    var minWidth: CGFloat?
    var fitsText = false
    var alignment: Alignment
    var warning: () -> Bool
    var text: () -> String
    var hoverTitle: String?
    var hoverText: String?

    var body: some View {
        let tick = LiveTickText(
            fontSize: fontSize,
            monospaced: monospaced,
            lines: lines,
            fitsText: fitsText,
            warning: warning,
            text: text
        )
        .frame(
            minWidth: minWidth,
            maxWidth: minWidth == nil ? .infinity : nil,
            minHeight: minHeight,
            alignment: alignment
        )
        if let hoverTitle, let hoverText {
            tick.infoHover(hoverText, title: hoverTitle)
        } else {
            tick
        }
    }
}

@MainActor
enum DashboardNestedSection {
    static func panel<Accessory: View, Toolbar: View, Content: View>(
        _ id: DashboardPanelID,
        title: String? = nil,
        systemImage: String? = nil,
        spacing: CGFloat = 6,
        defaultExpanded: Bool = true,
        @ViewBuilder accessory: () -> Accessory,
        @ViewBuilder toolbar: () -> Toolbar,
        @ViewBuilder content: @escaping () -> Content
    ) -> some View {
        DashboardPanel(
            id,
            title: title ?? id.displayName,
            systemImage: systemImage ?? id.diagnosticsSymbol,
            boxed: false,
            padding: 0,
            titleColumnWidth: DashboardHeaderLayout.nestedSectionTitleWidth,
            defaultExpanded: defaultExpanded,
            accessory: accessory,
            toolbar: toolbar
        ) {
            VStack(alignment: .leading, spacing: spacing, content: content)
                .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    static func panel<Content: View>(
        _ id: DashboardPanelID,
        title: String? = nil,
        systemImage: String? = nil,
        spacing: CGFloat = 6,
        defaultExpanded: Bool = true,
        @ViewBuilder content: @escaping () -> Content
    ) -> some View {
        panel(
            id, title: title, systemImage: systemImage, spacing: spacing, defaultExpanded: defaultExpanded,
            accessory: { EmptyView() }, toolbar: { EmptyView() }, content: content
        )
    }
}

private struct DashboardSecondaryCaptionStyle: ViewModifier {
    var useCaption2: Bool
    var minHeight: CGFloat?
    var color: Color = .secondary

    func body(content: Content) -> some View {
        let text = content
            .font(useCaption2 ? .caption2 : .caption)
            .foregroundStyle(color)
        if let minHeight {
            text.frame(maxWidth: .infinity, minHeight: minHeight, alignment: .leading)
        } else {
            text
        }
    }
}

extension View {
    func dashboardSecondaryCaption(
        minHeight: CGFloat? = nil,
        useCaption2: Bool = false,
        color: Color = .secondary
    ) -> some View {
        modifier(DashboardSecondaryCaptionStyle(useCaption2: useCaption2, minHeight: minHeight, color: color))
    }

    func dashboardTertiaryCaption2() -> some View {
        font(.caption2).foregroundStyle(.tertiary)
    }

    func dashboardSnap() -> some View {
        transaction { transaction in
            transaction.animation = nil
            transaction.disablesAnimations = true
        }
    }

    func dashboardReveal(expanded: Bool, gap: CGFloat = 0, bottomGap: CGFloat = 0) -> some View {
        let layout = DashboardClipReveal.layout(expanded: expanded, gap: gap, bottomGap: bottomGap)
        return padding(.top, layout.topGap)
            .padding(.bottom, layout.bottomGap)
            .fixedSize(horizontal: false, vertical: true)
            .frame(height: layout.height, alignment: .top)
            .clipped()
            .opacity(layout.opacity)
            .allowsHitTesting(layout.allowsHitTesting)
            .accessibilityHidden(layout.accessibilityHidden)
            .transaction { transaction in
                transaction.animation = nil
                transaction.disablesAnimations = true
            }
    }
}

struct DashboardSectionNoticeView: View {
    var notice: DashboardSectionNotice

    var body: some View {
        HStack(alignment: .firstTextBaseline, spacing: 8) {
            Image(systemName: notice.symbol)
                .font(.caption.weight(.semibold))
                .symbolRenderingMode(.hierarchical)
                .foregroundStyle(notice.urgent ? Color.orange : Color.secondary)
            Text(notice.text)
                .font(.caption)
                .foregroundStyle(notice.urgent ? Color.orange : Color.secondary)
                .fixedSize(horizontal: false, vertical: true)
        }
        .frame(maxWidth: .infinity, minHeight: DashboardReserve.noticeMinHeight, alignment: .leading)
        .accessibilityElement(children: .combine)
        .accessibilityLabel(notice.text)
    }
}

struct ReservedWidthText: View {
    var current: String
    var candidates: [String]
    var alignment: Alignment

    init(_ current: String, reserving candidates: [String], alignment: Alignment = .center) {
        self.current = current
        self.candidates = Self.reserved(current: current, candidates: candidates)
        self.alignment = alignment
    }

    nonisolated static func reserved(current: String, candidates: [String]) -> [String] {
        var seen = Set<String>()
        return (candidates + [current]).filter { seen.insert($0).inserted }
    }

    var body: some View {
        ZStack(alignment: alignment) {
            ForEach(candidates, id: \.self) { title in
                Text(title)
                    .hidden()
                    .accessibilityHidden(true)
            }
            Text(current)
        }
        .lineLimit(1)
    }
}
