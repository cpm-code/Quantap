import AppKit
import SwiftUI

/// Single reversible switch between Liquid Glass and classic chrome; never used on the audio path.
enum QuantapChrome {
    static let defaultsKey = "quantap.liquidGlassChrome"
    static let defaultPrefersGlass = true
    static let classicCardOpacity: Double = 0.35

    enum Symbol {
        static let menuBar: CGFloat = 12
        static let cardHeader: CGFloat = 12
        static let panel: CGFloat = 13
        static let statusBadge: CGFloat = 11
    }

    enum Radius {
        static let card: CGFloat = 12
        static let hopSlice: CGFloat = 10
        static let panel: CGFloat = 12
        static let setupBlock: CGFloat = 10
        static let guide: CGFloat = 10
    }

    static var prefersGlass: Bool {
        get {
            if AppSettingsStore.defaults.object(forKey: defaultsKey) == nil {
                return defaultPrefersGlass
            }
            return AppSettingsStore.defaults.bool(forKey: defaultsKey)
        }
        set {
            AppSettingsStore.defaults.set(newValue, forKey: defaultsKey)
        }
    }

    static var glassAPIAvailable: Bool {
        if #available(macOS 26.0, *) { return true }
        return false
    }

    enum FillMode: String, Equatable, Sendable {
        case classic
        case material
        case glass
    }

    static func fillMode(prefersGlass: Bool, glassAPIAvailable: Bool) -> FillMode {
        guard prefersGlass else { return .classic }
        return glassAPIAvailable ? .glass : .material
    }

    static var setupToggleTitle: String {
        "Liquid Glass chrome"
    }

    static var setupToggleHelp: String {
        "Dashboard, Notes, Setup, and menu-bar materials. Off restores the classic fill. Does not affect audio."
    }
}

private struct QuantapPrefersGlassKey: EnvironmentKey {
    static let defaultValue = QuantapChrome.defaultPrefersGlass
}

extension EnvironmentValues {
    var quantapPrefersGlass: Bool {
        get { self[QuantapPrefersGlassKey.self] }
        set { self[QuantapPrefersGlassKey.self] = newValue }
    }
}

/// Install at each Scene / panel root so `@AppStorage` flips propagate without a restart.
struct QuantapChromeRootModifier: ViewModifier {
    @AppStorage(QuantapChrome.defaultsKey) private var prefersGlass = QuantapChrome.defaultPrefersGlass

    func body(content: Content) -> some View {
        content.environment(\.quantapPrefersGlass, prefersGlass)
    }
}

extension View {
    func quantapChromeRoot() -> some View {
        modifier(QuantapChromeRootModifier())
    }

    func quantapChromeCard(
        cornerRadius: CGFloat,
        style: RoundedCornerStyle = .circular
    ) -> some View {
        modifier(QuantapChromeCardModifier(cornerRadius: cornerRadius, style: style))
    }
}

private struct QuantapChromeCardModifier: ViewModifier {
    @Environment(\.quantapPrefersGlass) private var prefersGlass
    var cornerRadius: CGFloat
    var style: RoundedCornerStyle

    func body(content: Content) -> some View {
        let shape = RoundedRectangle(cornerRadius: cornerRadius, style: style)
        switch QuantapChrome.fillMode(
            prefersGlass: prefersGlass,
            glassAPIAvailable: QuantapChrome.glassAPIAvailable
        ) {
        case .classic:
            content.background(.quaternary.opacity(QuantapChrome.classicCardOpacity), in: shape)
        case .material:
            content.background(.ultraThinMaterial, in: shape)
        case .glass:
            glassCard(content, shape: shape)
        }
    }

    @ViewBuilder
    private func glassCard(_ content: some View, shape: RoundedRectangle) -> some View {
        if #available(macOS 26.0, *) {
            content.glassEffect(.regular, in: shape)
        } else {
            content.background(.ultraThinMaterial, in: shape)
        }
    }
}

struct QuantapChromeFill: View {
    @Environment(\.quantapPrefersGlass) private var prefersGlass
    var cornerRadius: CGFloat
    var style: RoundedCornerStyle = .circular

    var body: some View {
        let shape = RoundedRectangle(cornerRadius: cornerRadius, style: style)
        switch QuantapChrome.fillMode(
            prefersGlass: prefersGlass,
            glassAPIAvailable: QuantapChrome.glassAPIAvailable
        ) {
        case .classic:
            shape.fill(.quaternary.opacity(QuantapChrome.classicCardOpacity))
        case .material:
            shape.fill(.ultraThinMaterial)
        case .glass:
            glassFill(shape)
        }
    }

    @ViewBuilder
    private func glassFill(_ shape: RoundedRectangle) -> some View {
        if #available(macOS 26.0, *) {
            shape.fill(.clear).glassEffect(.regular, in: shape)
        } else {
            shape.fill(.ultraThinMaterial)
        }
    }
}

/// NSHostingView min/max sizing remeasures the SwiftUI tree on every
/// constraint pass. Drop those two options once; keep intrinsic size.
@MainActor
protocol HostingMinSizeDrop {
    func dropMinMaxSizing()
}

extension NSHostingView: HostingMinSizeDrop {
    func dropMinMaxSizing() {
        sizingOptions.subtract([.minSize, .maxSize])
    }
}

@MainActor
enum HostingMinSizeFence {
    static func apply(in root: NSView) -> Bool {
        if let drop = root as? HostingMinSizeDrop {
            drop.dropMinMaxSizing()
            return true
        }
        for subview in root.subviews where apply(in: subview) {
            return true
        }
        return false
    }
}
