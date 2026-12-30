import AppKit
import Foundation
import SwiftUI

enum QuantapAbout {
    static let copyrightLine = String(localized: "Copyright \u{00A9} 2026 cpm-code.")
    static let licenseSummary = String(localized: "Quantap is free software under the GNU General Public License v3.")
    static let licenseLinkLabel = String(localized: "GPLv3 Terms")
    static let licenseFallbackURL = URL(string: "https://www.gnu.org/licenses/gpl-3.0.html")!
    static let buyMeACoffeeLinkLabel = String(localized: "Buy Me a Coffee")
    static let buyMeACoffeeURL = URL(string: "https://buymeacoffee.com/cpm.code")!
    static let buyMeACoffeeImageName = "BuyMeACoffeeButton"
    static let opraCreditLine = String(localized: "Headphone profiles via OPRA (CC BY-SA 4.0)")
    static let opraLinkLabel = String(localized: "OPRA")
    static let opraLicenseLabel = String(localized: "CC BY-SA 4.0")
    static let opraRepoURL = URL(string: "https://github.com/opra-project/OPRA")!
    static let autoEQCreditLine = String(localized: "Headphone Graphic EQ via AutoEq (MIT)")
    static let autoEQLinkLabel = String(localized: "AutoEq")
    static let autoEQLicenseLabel = String(localized: "MIT")
    static let autoEQRepoURL = URL(string: "https://github.com/jaakkopasanen/AutoEq")!
    static let drFlacCreditLine = String(localized: "FLAC decoding via dr_flac (MIT-0 / Public Domain)")
    static let drFlacLinkLabel = String(localized: "dr_flac")
    static let drFlacLicenseLabel = String(localized: "MIT-0 / Public Domain")
    static let drFlacRepoURL = URL(string: "https://github.com/mackron/dr_libs")!
    static let acknowledgementsLabel = String(localized: "Acknowledgements\u{2026}")
    static let unreadableNote = String(localized: "Version could not be read from the app.")
    static let textEditBundleID = "com.apple.TextEdit"
    static let bundledLicenseName = "LICENSE"
    static let aboutWindowTitle = String(localized: "About Quantap")
    static let aboutWindowIdentifier = "quantap.about"

    static func versionLine(_ version: QuantapVersion?) -> String {
        guard let version else { return String(localized: "Version unreadable") }
        let build = version.aboutBuildLine
        guard !build.isEmpty else { return String(localized: "Version \(version.markedVersion)") }
        return String(localized: "Version \(version.markedVersion) (\(build))")
    }

    static var copyrightParagraph: String {
        "\(copyrightLine) \(licenseSummary) \(opraCreditLine). \(autoEQCreditLine). \(drFlacCreditLine)."
    }

    static func isLicenseActionURL(_ url: URL) -> Bool {
        url.scheme?.caseInsensitiveCompare("quantap") == .orderedSame
            && url.host?.caseInsensitiveCompare("license") == .orderedSame
    }

    enum LicenseOpenTarget: Equatable {
        case bundledTextEdit(URL)
        case web(URL)
    }

    static func bundledLicenseURL(bundle: Bundle = .main) -> URL? {
        bundle.url(forResource: bundledLicenseName, withExtension: nil)
    }

    /// Use a file/https URL rather than `quantap://`, which re-enters the running process via `CFBundleURLTypes`.
    static func licenseCreditsLinkURL(bundle: Bundle = .main) -> URL {
        bundledLicenseURL(bundle: bundle) ?? licenseFallbackURL
    }

    static func licenseOpenTarget(bundle: Bundle) -> LicenseOpenTarget {
        if let local = bundledLicenseURL(bundle: bundle) {
            return .bundledTextEdit(local)
        }
        return .web(licenseFallbackURL)
    }

    enum BundledLicenseOpenPlan: Equatable {
        case textEdit(license: URL, application: URL)
        case defaultApplication(URL)
    }

    static func bundledLicenseOpenPlan(
        licenseURL: URL,
        workspace: NSWorkspace = .shared,
        textEditAppURL: URL? = nil
    ) -> BundledLicenseOpenPlan {
        let applicationURL = textEditAppURL
            ?? workspace.urlForApplication(withBundleIdentifier: textEditBundleID)
        if let applicationURL {
            return .textEdit(license: licenseURL, application: applicationURL)
        }
        return .defaultApplication(licenseURL)
    }

    @MainActor
    static func openBundledLicense(
        _ licenseURL: URL,
        workspace: NSWorkspace = .shared,
        textEditAppURL: URL? = nil
    ) {
        switch bundledLicenseOpenPlan(
            licenseURL: licenseURL,
            workspace: workspace,
            textEditAppURL: textEditAppURL
        ) {
        case .textEdit(let license, let application):
            workspace.open([license], withApplicationAt: application, configuration: NSWorkspace.OpenConfiguration()) { _, _ in }
        case .defaultApplication(let license):
            workspace.open(license)
        }
    }

    @MainActor
    static func openLicense(bundle: Bundle = .main, workspace: NSWorkspace = .shared) {
        switch licenseOpenTarget(bundle: bundle) {
        case .bundledTextEdit(let url):
            openBundledLicense(url, workspace: workspace)
        case .web(let url):
            workspace.open(url)
        }
    }

    struct Link: Equatable, Identifiable {
        var title: String
        var detail: String
        var url: URL
        var id: String {
            title
        }
    }

    static func acknowledgements(bundle: Bundle = .main) -> [Link] {
        [
            Link(title: licenseLinkLabel, detail: String(localized: "Quantap license"), url: licenseCreditsLinkURL(bundle: bundle)),
            Link(title: opraLinkLabel, detail: String(localized: "Headphone profiles, \(opraLicenseLabel)"), url: opraRepoURL),
            Link(title: autoEQLinkLabel, detail: String(localized: "Headphone Graphic EQ by Jaakko Pasanen, \(autoEQLicenseLabel)"), url: autoEQRepoURL),
            Link(title: drFlacLinkLabel, detail: String(localized: "FLAC decoder by David Reid, \(drFlacLicenseLabel)"), url: drFlacRepoURL),
        ]
    }

    struct Content: Equatable {
        var name: String
        var versionLine: String
        var unreadableNote: String?
        var copyrightParagraph: String
        var acknowledgements: [Link]
        var fundingURL: URL
        var fundingLabel: String
    }

    static func content(_ version: QuantapVersion?, bundle: Bundle = .main) -> Content {
        Content(
            name: "Quantap",
            versionLine: versionLine(version),
            unreadableNote: version == nil ? unreadableNote : nil,
            copyrightParagraph: copyrightParagraph,
            acknowledgements: acknowledgements(bundle: bundle),
            fundingURL: buyMeACoffeeURL,
            fundingLabel: buyMeACoffeeLinkLabel
        )
    }

    @MainActor
    static func open(_ link: Link, bundle: Bundle = .main, workspace: NSWorkspace = .shared) {
        if link.url.isFileURL, link.url == bundledLicenseURL(bundle: bundle) {
            openBundledLicense(link.url, workspace: workspace)
        } else {
            workspace.open(link.url)
        }
    }

    @MainActor
    static func orderFront(_ version: QuantapVersion? = QuantapVersion.current()) {
        QuantapAboutWindow.show(content(version))
    }
}

struct QuantapAboutView: View {
    static let iconSide: CGFloat = 148
    static let width: CGFloat = 560
    static let buyMeACoffeeHeight: CGFloat = 26
    static let columnGap: CGFloat = 30

    let content: QuantapAbout.Content
    var onOpenLink: (QuantapAbout.Link) -> Void = { QuantapAbout.open($0) }
    var onOpenURL: (URL) -> Void = { NSWorkspace.shared.open($0) }

    @State private var showsAcknowledgements = false

    var body: some View {
        HStack(alignment: .top, spacing: Self.columnGap) {
            Image(nsImage: NSApp.applicationIconImage)
                .resizable()
                .interpolation(.high)
                .aspectRatio(contentMode: .fit)
                .frame(width: Self.iconSide, height: Self.iconSide)
                .clipShape(RoundedRectangle(cornerRadius: Self.iconSide * 0.225, style: .continuous))
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 0) {
                VStack(alignment: .leading, spacing: 0) {
                    Text(content.name)
                        .font(.system(size: 30, weight: .regular))
                        .padding(.top, 8)
                    Text(content.versionLine)
                        .font(.system(size: 13))
                        .foregroundStyle(.secondary)
                        .textSelection(.enabled)
                        .padding(.top, 6)
                    if let note = content.unreadableNote {
                        Text(note)
                            .font(.system(size: 11))
                            .foregroundStyle(.secondary)
                            .padding(.top, 2)
                    }
                }
                // Fill to the icon height so copyright top sits on the icon bottom line.
                .frame(minHeight: Self.iconSide, alignment: .top)
                Text(content.copyrightParagraph)
                    .font(.system(size: 11))
                    .foregroundStyle(.secondary)
                    .lineSpacing(2)
                    .fixedSize(horizontal: false, vertical: true)
                    .textSelection(.enabled)
                HStack(alignment: .center, spacing: 12) {
                    buyMeACoffee
                    Spacer(minLength: 8)
                    Button(QuantapAbout.acknowledgementsLabel) {
                        showsAcknowledgements.toggle()
                    }
                    .buttonStyle(QuantapQuietButtonStyle())
                    .popover(isPresented: $showsAcknowledgements, arrowEdge: .bottom) {
                        acknowledgements
                    }
                }
                .padding(.top, 20)
            }
        }
        // Top padding is under the titlebar; hosting view already insets by titlebar safe area.
        .padding(EdgeInsets(top: 6, leading: 28, bottom: 22, trailing: 26))
        .frame(width: Self.width, alignment: .topLeading)
    }

    private var buyMeACoffee: some View {
        Button {
            onOpenURL(content.fundingURL)
        } label: {
            if let image = NSImage(named: QuantapAbout.buyMeACoffeeImageName) {
                Image(nsImage: image)
                    .resizable()
                    .interpolation(.high)
                    .aspectRatio(contentMode: .fit)
                    .frame(height: Self.buyMeACoffeeHeight)
            } else {
                Label(content.fundingLabel, systemImage: "cup.and.saucer")
                    .font(.system(size: 11))
                    .foregroundStyle(.secondary)
            }
        }
        .buttonStyle(.plain)
        .infoHover(content.fundingLabel)
        .accessibilityLabel(content.fundingLabel)
    }

    private var acknowledgements: some View {
        VStack(alignment: .leading, spacing: 10) {
            ForEach(content.acknowledgements) { link in
                Button {
                    showsAcknowledgements = false
                    onOpenLink(link)
                } label: {
                    VStack(alignment: .leading, spacing: 1) {
                        Text(link.title)
                            .font(.system(size: 12, weight: .medium))
                            .foregroundStyle(.primary)
                        Text(link.detail)
                            .font(.system(size: 11))
                            .foregroundStyle(.secondary)
                    }
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .infoHover(link.url.absoluteString)
            }
        }
        .padding(14)
        .frame(minWidth: 220, alignment: .leading)
    }
}

struct QuantapQuietButtonStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.system(size: 12))
            .foregroundStyle(.primary.opacity(0.85))
            .padding(.horizontal, 12)
            .padding(.vertical, 5)
            .background(
                RoundedRectangle(cornerRadius: 7, style: .continuous)
                    .fill(Color.primary.opacity(configuration.isPressed ? 0.16 : 0.08))
            )
    }
}

@MainActor
enum QuantapAboutWindow {
    private static var window: NSWindow?

    static func show(_ content: QuantapAbout.Content) {
        let host = NSHostingView(rootView: QuantapAboutView(content: content))
        if let window {
            window.contentView = host
            window.setContentSize(host.fittingSize)
            window.makeKeyAndOrderFront(nil)
            NSApp.activate()
            return
        }
        let panel = NSWindow(
            contentRect: NSRect(origin: .zero, size: host.fittingSize),
            styleMask: [.titled, .closable, .fullSizeContentView],
            backing: .buffered,
            defer: false
        )
        panel.title = QuantapAbout.aboutWindowTitle
        panel.identifier = NSUserInterfaceItemIdentifier(QuantapAbout.aboutWindowIdentifier)
        panel.titleVisibility = .hidden
        panel.titlebarAppearsTransparent = true
        panel.isMovableByWindowBackground = true
        panel.isReleasedWhenClosed = false
        panel.standardWindowButton(.miniaturizeButton)?.isHidden = true
        panel.standardWindowButton(.zoomButton)?.isHidden = true
        panel.contentView = host
        panel.setContentSize(host.fittingSize)
        panel.center()
        window = panel
        panel.makeKeyAndOrderFront(nil)
        NSApp.activate()
    }
}
