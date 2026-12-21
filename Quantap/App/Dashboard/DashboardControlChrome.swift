import AppKit
import SwiftUI

struct StageCardLabeledRow<Control: View>: View {
    var title: String
    var labelWidth: CGFloat = StageCardMetrics.rowLabelWidth
    @ViewBuilder var control: () -> Control

    var body: some View {
        HStack(alignment: .center, spacing: 4) {
            Text(title)
                .font(.caption)
                .foregroundStyle(.secondary)
                .frame(width: labelWidth, alignment: .leading)
            control()
            Spacer(minLength: 0)
        }
    }
}

struct QuantapLabeledMenuPicker<Value: Hashable, Content: View>: View {
    var title: String
    @Binding var selection: Value
    var help: String
    /// Fixed pop-up width; nil sizes to the current selection.
    var width: CGFloat?
    @ViewBuilder var content: () -> Content

    var body: some View {
        HStack(spacing: 4) {
            Text(title)
                .foregroundStyle(.secondary)
            Picker(title, selection: $selection, content: content)
                .labelsHidden()
                .pickerStyle(.menu)
                .frame(width: width, alignment: .leading)
                .fixedSize(horizontal: width == nil, vertical: false)
        }
        .infoHover(help, title: title)
    }
}

protocol QuantapMenuPickerValue: Hashable, CaseIterable {
    var pickerLabel: String { get }
    var help: String { get }
}

extension StageStatusView {
    @ViewBuilder
    func stageMetricRow<Content: View>(
        title: String,
        help: String,
        accessibilityTitle: String? = nil,
        @ViewBuilder content: @escaping () -> Content
    ) -> some View {
        let voice = accessibilityTitle ?? title
        StageCardLabeledRow(title: title) {
            content()
                .fixedSize(horizontal: true, vertical: true)
                .infoHover(help, title: title)
                .accessibilityLabel(voice)
        }
    }
}

/// The rounded "surround" that groups related controls (DSP setup, Analyser): an upper-case
/// caption title over its controls, inside a separator-stroked rounded rectangle.
struct DashboardControlGroup<Content: View>: View {
    var title: String
    var spacing: CGFloat
    /// Stretch to the row's height so side-by-side groups share one outline height.
    var fillHeight: Bool
    var content: Content

    init(title: String, spacing: CGFloat = 2, fillHeight: Bool = false, @ViewBuilder content: () -> Content) {
        self.title = title
        self.spacing = spacing
        self.fillHeight = fillHeight
        self.content = content()
    }

    var body: some View {
        VStack(alignment: .leading, spacing: spacing) {
            Text(title.uppercased())
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
            content
        }
        .padding(10)
        .frame(maxWidth: .infinity, maxHeight: fillHeight ? .infinity : nil, alignment: .topLeading)
        .overlay(
            RoundedRectangle(cornerRadius: 8)
                .strokeBorder(.separator, lineWidth: 1)
        )
    }
}

enum DSPSectionNotice: Equatable {
    case off
    case oneX
    case blocked(String)
    case autoOff(String)
    case diagnosticHold

    enum Section: CaseIterable, Equatable {
        case interpolator
        case output
        case abCompare
    }

    static let diagnosticHoldText = "Bit tests are running — DSP is held off until Stop."

    func chrome(for section: Section) -> DashboardSectionNotice {
        switch self {
        case .off:
            DashboardSectionNotice(text: Self.offText(section), symbol: "power")
        case .diagnosticHold:
            DashboardSectionNotice(text: Self.diagnosticHoldText, symbol: "pause.circle", urgent: true)
        case .oneX:
            DashboardSectionNotice(text: DSPEnableGate.oneXBanner(), symbol: "info.circle", urgent: false)
        case .blocked(let reason):
            DashboardSectionNotice(text: "DSP is off. \(reason) \(Self.returnText(section))", symbol: "lock", urgent: false)
        case .autoOff(let reason):
            DashboardSectionNotice(
                text: "Quantap turned DSP off — \(reason) \(Self.returnText(section))",
                symbol: "exclamationmark.triangle",
                urgent: true
            )
        }
    }

    static func offText(_ section: Section) -> String {
        switch section {
        case .interpolator: "DSP is off. Turn it on to set the interpolator."
        case .output: "DSP is off. Last-stage bits and limit apply when DSP is on."
        case .abCompare: "DSP is off. Turn it on to compare interpolators, PEQ, Crossfeed, or ABX."
        }
    }

    static func returnText(_ section: Section) -> String {
        switch section {
        case .interpolator: "Interpolator controls return when DSP is on."
        case .output: "Last-stage controls return when DSP is on."
        case .abCompare: "Compare returns when DSP is on."
        }
    }
}

enum DSPSectionBody: Equatable {
    case controls
    case notice(DSPSectionNotice)

    static func resolve(
        enabled: Bool,
        block: DSPEnableBlock?,
        autoOff: String?,
        diagnosticHold: Bool = false
    ) -> DSPSectionBody {
        if diagnosticHold { return .notice(.diagnosticHold) }
        if enabled { return .controls }
        if let autoOff = autoOff?.trimmingCharacters(in: .whitespacesAndNewlines), !autoOff.isEmpty {
            return .notice(.autoOff(autoOff))
        }
        if block == .pointless { return .notice(.blocked(DSPEnableGate.reason(.pointless))) }
        return .notice(.off)
    }

    static func toggleDisabled(allowed _: Bool, enabled _: Bool, diagnosticHold: Bool = false) -> Bool {
        diagnosticHold
    }

    var notice: DSPSectionNotice? {
        switch self {
        case .controls: nil
        case .notice(let notice): notice
        }
    }
}

enum DashboardClipReveal {
    struct Layout: Equatable {
        var topGap: CGFloat
        var bottomGap: CGFloat
        var locksHeight: Bool
        var opacity: Double
        var allowsHitTesting: Bool
        var accessibilityHidden: Bool

        var height: CGFloat? {
            locksHeight ? 0 : nil
        }
    }

    static func layout(expanded: Bool, gap: CGFloat = 0, bottomGap: CGFloat = 0) -> Layout {
        Layout(
            topGap: shownGap(expanded: expanded, gap: gap),
            bottomGap: shownGap(expanded: expanded, gap: bottomGap),
            locksHeight: !expanded,
            opacity: expanded ? 1 : 0,
            allowsHitTesting: expanded,
            accessibilityHidden: !expanded
        )
    }

    private static func shownGap(expanded: Bool, gap: CGFloat) -> CGFloat {
        guard expanded, gap.isFinite, gap > 0 else { return 0 }
        return gap
    }
}

enum DashboardChevron {
    static func symbol(expanded: Bool) -> String {
        expanded ? "chevron.down" : "chevron.right"
    }
}

enum DSPAutoOffNotice: Equatable {
    case endpoint(reason: String)
    case profile(renderer: String)

    var text: String {
        switch self {
        case .endpoint(let reason):
            let trimmed = reason.trimmingCharacters(in: .whitespacesAndNewlines)
            return trimmed.isEmpty ? DSPEnableGate.reason(.pointless) : trimmed
        case .profile(let renderer):
            let name = OutputSinkChrome.named(renderer) ?? "This renderer"
            return "\(name) profile has DSP off."
        }
    }
}

struct CardWeightKey: LayoutValueKey {
    static let defaultValue: CGFloat = 1
}

struct WeightedHStack: Layout {
    struct Cache {
        var weights: [CGFloat] = []
        var hugIdeals: [CGFloat] = []
        var widths: [CGFloat] = []
        var totalWidth: CGFloat = -1
        var heightProposal: CGFloat?
    }

    var spacing: CGFloat = 8

    func makeCache(subviews: Subviews) -> Cache {
        Cache()
    }

    func updateCache(_ cache: inout Cache, subviews: Subviews) {
        cache.totalWidth = -1
    }

    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) -> CGSize {
        guard !subviews.isEmpty else { return .zero }
        if let width = proposal.width {
            let widths = resolvedWidths(totalWidth: width, height: proposal.height, subviews: subviews, cache: &cache)
            var height: CGFloat = 0
            for (index, subview) in subviews.enumerated() {
                let size = subview.sizeThatFits(ProposedViewSize(width: widths[index], height: proposal.height))
                if size.height > height { height = size.height }
            }
            return CGSize(width: width, height: height)
        }
        let sizes = subviews.map { $0.sizeThatFits(proposal) }
        let height = sizes.reduce(CGFloat(0)) { max($0, $1.height) }
        let total = sizes.reduce(CGFloat(0)) { $0 + $1.width }
        let gaps = spacing * CGFloat(max(subviews.count - 1, 0))
        return CGSize(width: total + gaps, height: height)
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) {
        guard !subviews.isEmpty else { return }
        let widths = resolvedWidths(totalWidth: bounds.width, height: bounds.height, subviews: subviews, cache: &cache)
        var x = bounds.minX
        for (index, subview) in subviews.enumerated() {
            subview.place(at: CGPoint(x: x, y: bounds.minY), proposal: ProposedViewSize(width: widths[index], height: bounds.height))
            x += widths[index] + spacing
        }
    }

    private func resolvedWidths(totalWidth: CGFloat, height: CGFloat?, subviews: Subviews, cache: inout Cache) -> [CGFloat] {
        let weights = subviews.map { $0[CardWeightKey.self] }
        let hugIdeals: [CGFloat] = subviews.enumerated().map { index, subview in
            MusicCardArtChrome.isHugHopRowWeight(weights[index])
                ? subview.sizeThatFits(ProposedViewSize(width: nil, height: height)).width
                : 0
        }
        if cache.totalWidth == totalWidth,
           cache.weights == weights,
           cache.hugIdeals == hugIdeals,
           cache.widths.count == subviews.count,
           !weights.contains(where: { MusicCardArtChrome.isHugHopRowWeight($0) }) || cache.heightProposal == height {
            return cache.widths
        }
        let widths = StageCardRowLayout.columnWidths(totalWidth: totalWidth, spacing: spacing, weights: weights, hugIdeals: hugIdeals)
        cache.weights = weights
        cache.hugIdeals = hugIdeals
        cache.widths = widths
        cache.totalWidth = totalWidth
        cache.heightProposal = height
        return widths
    }
}

extension View {
    func cardWeight(_ weight: CGFloat) -> some View {
        layoutValue(key: CardWeightKey.self, value: weight)
    }
}

enum BitExactChrome {
    static let lockHelp = "Locked while bit tests run."

    static func locksInteractiveSettings(_ active: Bool) -> Bool {
        active
    }

    static func volumeNudgeEnabled(
        showsDAC: Bool,
        showsRemote: Bool,
        remoteLoaded: Bool,
        diagnosticHold: Bool
    ) -> Bool {
        guard !locksInteractiveSettings(diagnosticHold) else { return false }
        return RemoteRendererVolumeChrome.commandNudgeEnabled(
            showsDAC: showsDAC,
            showsRemote: showsRemote,
            loaded: remoteLoaded
        )
    }

    static func panicMuteEnabled(showsVolume: Bool, diagnosticHold: Bool) -> Bool {
        showsVolume && !locksInteractiveSettings(diagnosticHold)
    }

    static func abEnabled(canAB: Bool, diagnosticHold: Bool) -> Bool {
        canAB && !locksInteractiveSettings(diagnosticHold)
    }

    static func dspControlsLive(dspOn: Bool, diagnosticHold: Bool) -> Bool {
        dspOn && !locksInteractiveSettings(diagnosticHold)
    }
}

enum LoopbackPickerChrome {
    static let lockedHelp = "The loopback device is locked once System Audio Recording permission is active."

    static func enabled(usesLoopback: Bool, tapMinted: Bool, ioStartArmed: Bool) -> Bool {
        usesLoopback || MixDumpHAL.mayRememberLoopback(tapMinted: tapMinted, ioStartArmed: ioStartArmed)
    }

    static func help(enabled: Bool, routeCaption: String) -> String {
        enabled ? routeCaption : lockedHelp
    }
}

enum DiagnosticsLogCopyChrome {
    static func copyEnabled(visibleCount: Int) -> Bool {
        visibleCount > 0
    }

    static func clearEnabled(eventCount: Int) -> Bool {
        eventCount > 0
    }
}

enum ListenVolumeCommandChrome {
    static func showsRendererNudge(showsDAC: Bool, showsRemote: Bool) -> Bool {
        showsDAC && showsRemote
    }

    static func rendererNudgeEnabled(loaded: Bool) -> Bool {
        loaded
    }

    static func rendererLouderEnabled(loaded: Bool, percent: Int) -> Bool {
        loaded && percent < 100
    }
}

@MainActor
extension Binding where Value: Sendable {
    static func mainActor(
        get: @escaping @MainActor () -> Value,
        set: @escaping @MainActor @Sendable (Value) -> Void
    ) -> Binding<Value> {
        Binding(get: get, set: { v in Task { @MainActor in set(v) } })
    }

    static func snapped(
        get: @escaping @MainActor () -> Value,
        set: @escaping @MainActor (Value) -> Void
    ) -> Binding<Value> {
        Binding(get: get, set: { v in DashboardLayout.snap { set(v) } })
    }
}
