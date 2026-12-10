import AppKit
import QuartzCore
import SwiftUI

enum DashboardSymbol {
    static let outputs = "dot.radiowaves.left.and.right"
    static let localDAC = "memorychip"
    static let localRenderer = "dot.radiowaves.left.and.right"
    static let remoteRenderer = "dot.radiowaves.up.forward"
    static let network = "network"
    static let networkMissing = "network.slash"
    static let wifi = "wifi"
    static let wifiMissing = "wifi.slash"
    static let findRenderers = "antenna.radiowaves.left.and.right"
    static let refreshDevices = "arrow.clockwise"
    static let setup = "gearshape"
    static let start = "play.fill"
    static let stop = "stop.fill"
    static let loopback = "arrow.triangle.2.circlepath"
    static let musicLog = "music.note.list"
    static let diagnostics = "chart.bar.xaxis"
    static let tapProbe = "doc.text"
    static let analyser = "chart.xyaxis.line"
    static let analyserCompare = "arrow.left.arrow.right"
    static let music = "music.note"
    static let tap = "waveform"
    static let dsp = "waveform.path.ecg"
    static let abCompare = "arrow.left.arrow.right"
    static let dspOutput = "speaker.wave.2"
    static let tone = "headphones"
    static let crossfeed = "ear"
    static let httpOut = "arrow.up.right"
    static let httpIn = "arrow.down.left"
    static let dac = "memorychip"
    static let selected = "checkmark.circle.fill"
    static let reorder = "line.3.horizontal"

    static func network(adapterImage: String, missing: Bool) -> String {
        if !missing { return adapterImage }
        if adapterImage == wifi { return wifiMissing }
        return networkMissing
    }
}

enum DashboardChrome {
    static let controlSize: ControlSize = .small
    static let headerControlSize: ControlSize = .regular
}

struct DashboardPanelReorderKey: EnvironmentKey {
    static let defaultValue: DashboardPanelReorder? = nil
}

extension EnvironmentValues {
    var dashboardPanelReorder: DashboardPanelReorder? {
        get { self[DashboardPanelReorderKey.self] }
        set { self[DashboardPanelReorderKey.self] = newValue }
    }
}

struct DashboardPanelExpandedKey: EnvironmentKey {
    static let defaultValue = true
}

extension EnvironmentValues {
    var dashboardPanelExpanded: Bool {
        get { self[DashboardPanelExpandedKey.self] }
        set { self[DashboardPanelExpandedKey.self] = newValue }
    }
}

struct DashboardPanel<Accessory: View, Toolbar: View, Content: View>: View {
    private let title: String
    private let systemImage: String?
    private let badge: String?
    private let badgeColor: Color
    private let badgeHelp: String?
    private let boxed: Bool
    private let padding: CGFloat
    private let cornerRadius: CGFloat
    private let titleFont: Font
    private let titleColumnWidth: CGFloat?
    private let accessory: Accessory
    private let toolbar: Toolbar
    private let content: () -> Content
    private let id: DashboardPanelID
    @Environment(\.dashboardPanelReorder) private var reorder
    @AppStorage private var expanded: Bool

    init(
        _ id: DashboardPanelID,
        title: String,
        systemImage: String? = nil,
        badge: String? = nil,
        badgeColor: Color = .blue,
        badgeHelp: String? = nil,
        boxed: Bool = true,
        padding: CGFloat = 16,
        cornerRadius: CGFloat = QuantapChrome.Radius.panel,
        titleFont: Font = DashboardHeaderLayout.titleFont,
        titleColumnWidth: CGFloat? = nil,
        defaultExpanded: Bool = true,
        @ViewBuilder accessory: () -> Accessory,
        @ViewBuilder toolbar: () -> Toolbar,
        @ViewBuilder content: @escaping () -> Content
    ) {
        self.title = title
        self.systemImage = systemImage
        self.badge = badge
        self.badgeColor = badgeColor
        self.badgeHelp = badgeHelp
        self.boxed = boxed
        self.padding = padding
        self.cornerRadius = cornerRadius
        self.titleFont = titleFont
        self.titleColumnWidth = titleColumnWidth
        self.accessory = accessory()
        self.toolbar = toolbar()
        self.content = content
        self.id = id
        _expanded = AppStorage(wrappedValue: defaultExpanded, id.storageKey)
    }

    var body: some View {
        DisclosureGroup(isExpanded: $expanded) {
            if expanded {
                Group {
                    if isNested {
                        content().font(.body)
                    } else {
                        content()
                    }
                }
                .padding(.top, isNested
                    ? DashboardHeaderLayout.nestedContentTopGap
                    : DashboardHeaderLayout.contentTopGap)
                .textSelection(.enabled)
                .environment(\.dashboardPanelExpanded, expanded)
            }
        } label: {
            headerBar
                .fixedSize(horizontal: false, vertical: true)
        }
        .font(.system(
            size: isNested
                ? DashboardHeaderLayout.nestedExpanderPointSize
                : DashboardHeaderLayout.expanderPointSize,
            weight: .semibold
        ))
        .padding(.horizontal, boxed ? padding : 0)
        .padding(.vertical, boxed
            ? DashboardHeaderLayout.closedVerticalPadding
            : DashboardHeaderLayout.nestedClosedVerticalPadding)
        .frame(maxWidth: .infinity, alignment: .topLeading)
        .background {
            if boxed {
                QuantapChromeFill(cornerRadius: cornerRadius)
            }
        }
    }

    private var headerBar: some View {
        HStack(alignment: .center, spacing: 10) {
            expanderTitle
            accessory
            HStack(alignment: .center, spacing: 8) {
                toolbar
            }
            .controlSize(DashboardChrome.controlSize)
            Spacer(minLength: 8)
                .allowsHitTesting(false)
            if showsReorderGrip {
                reorderGrip
            }
        }
        .frame(maxWidth: .infinity, minHeight: DashboardHeaderLayout.headerMinHeight, alignment: .leading)
        .contextMenu { reorderMenu }
    }

    private var expanderTitle: some View {
        Button {
            expanded.toggle()
        } label: {
            titleLabel
                .frame(width: titleColumnWidth, alignment: .leading)
                .padding(.leading, DashboardHeaderLayout.expanderContentGap)
                .frame(
                    minHeight: isNested
                        ? DashboardHeaderLayout.nestedHeaderMinHeight
                        : DashboardHeaderLayout.headerMinHeight,
                    alignment: .center
                )
                .padding(.leading, DashboardHeaderLayout.expanderHitLeading)
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .padding(.leading, -DashboardHeaderLayout.expanderHitLeading)
    }

    private var isNested: Bool {
        !boxed
    }

    private var showsReorderGrip: Bool {
        reorder != nil && id.isTopLevel
    }

    private var reorderGrip: some View {
        Image(systemName: DashboardSymbol.reorder)
            .font(.system(size: 11, weight: .semibold))
            .foregroundStyle(.tertiary)
            .frame(width: 14, height: DashboardHeaderLayout.headerMinHeight)
            .contentShape(Rectangle())
            .draggable(id.rawValue)
            .infoHover(
                "Drag to move this card. Control-click for Move up / Move down.",
                title: "Reorder"
            )
            .accessibilityElement(children: .ignore)
            .accessibilityLabel("Reorder \(title)")
            .accessibilityHint("Drag, or use the actions to move this card.")
            .modifier(ReorderAccessibilityActions(id: id, reorder: reorder))
    }

    @ViewBuilder
    private var reorderMenu: some View {
        if let reorder, id.isTopLevel {
            ForEach(DashboardPanelMove.allCases, id: \.rawValue) { move in
                Button(move.title) { reorder.move(id, move) }
                    .disabled(!reorder.canMove(id, move))
            }
            Divider()
            Button("Reset Panel Order") { reorder.reset() }
        }
    }

    private var titleLabel: some View {
        HStack(spacing: 6) {
            if let systemImage {
                DashboardIcon(
                    name: systemImage,
                    size: isNested
                        ? DashboardHeaderLayout.nestedTitleIconSize
                        : DashboardHeaderLayout.titleIconSize
                )
            }
            Text(title)
                .font(isNested ? DashboardHeaderLayout.nestedTitleFont : titleFont)
                .foregroundStyle(Color.secondary)
            if let badge {
                DashboardCapsuleBadge(text: badge, color: badgeColor)
                    .infoHover(badgeHelp ?? badge, title: badge)
            }
        }
        .accessibilityAddTraits(.isHeader)
        .accessibilityLabel(badge.map { "\(title), \($0)" } ?? title)
    }
}

extension DashboardPanel where Accessory == EmptyView {
    init(
        _ id: DashboardPanelID,
        title: String,
        systemImage: String? = nil,
        boxed: Bool = true,
        padding: CGFloat = 16,
        cornerRadius: CGFloat = QuantapChrome.Radius.panel,
        titleFont: Font = DashboardHeaderLayout.titleFont,
        defaultExpanded: Bool = true,
        @ViewBuilder toolbar: () -> Toolbar,
        @ViewBuilder content: @escaping () -> Content
    ) {
        self.init(
            id,
            title: title,
            systemImage: systemImage,
            boxed: boxed,
            padding: padding,
            cornerRadius: cornerRadius,
            titleFont: titleFont,
            defaultExpanded: defaultExpanded,
            accessory: { EmptyView() },
            toolbar: toolbar,
            content: content
        )
    }
}

extension DashboardPanel where Toolbar == EmptyView {
    init(
        _ id: DashboardPanelID,
        title: String,
        systemImage: String? = nil,
        boxed: Bool = true,
        padding: CGFloat = 16,
        cornerRadius: CGFloat = QuantapChrome.Radius.panel,
        titleFont: Font = DashboardHeaderLayout.titleFont,
        defaultExpanded: Bool = true,
        @ViewBuilder accessory: () -> Accessory,
        @ViewBuilder content: @escaping () -> Content
    ) {
        self.init(
            id,
            title: title,
            systemImage: systemImage,
            boxed: boxed,
            padding: padding,
            cornerRadius: cornerRadius,
            titleFont: titleFont,
            defaultExpanded: defaultExpanded,
            accessory: accessory,
            toolbar: { EmptyView() },
            content: content
        )
    }
}

extension DashboardPanel where Accessory == EmptyView, Toolbar == EmptyView {
    init(
        _ id: DashboardPanelID,
        title: String,
        systemImage: String? = nil,
        badge: String? = nil,
        badgeColor: Color = .blue,
        badgeHelp: String? = nil,
        boxed: Bool = true,
        padding: CGFloat = 16,
        cornerRadius: CGFloat = QuantapChrome.Radius.panel,
        titleFont: Font = DashboardHeaderLayout.titleFont,
        defaultExpanded: Bool = true,
        @ViewBuilder content: @escaping () -> Content
    ) {
        self.init(
            id,
            title: title,
            systemImage: systemImage,
            badge: badge,
            badgeColor: badgeColor,
            badgeHelp: badgeHelp,
            boxed: boxed,
            padding: padding,
            cornerRadius: cornerRadius,
            titleFont: titleFont,
            defaultExpanded: defaultExpanded,
            accessory: { EmptyView() },
            toolbar: { EmptyView() },
            content: content
        )
    }
}

struct ReorderAccessibilityActions: ViewModifier {
    var id: DashboardPanelID
    var reorder: DashboardPanelReorder?

    func body(content: Content) -> some View {
        Self.decorated(AnyView(content), id: id, reorder: reorder)
    }

    private static func decorated(
        _ base: AnyView,
        id: DashboardPanelID,
        reorder: DashboardPanelReorder?
    ) -> AnyView {
        guard let reorder else { return base }
        var view = base
        for move in reorder.availableMoves(id) {
            view = AnyView(
                view.accessibilityAction(named: Text(move.title)) {
                    reorder.move(id, move)
                }
            )
        }
        return view
    }
}
