import AppKit
import SwiftUI

/// Left icon: TAP grid. Middle icon: play endpoint. Right icon: DAC integer or float.
@MainActor
enum MenuBarStatusImage {
    /// Classic badge size (flag off). Glass uses a slightly taller system-like pad.
    static var pointSize: NSSize {
        QuantapChrome.prefersGlass ? NSSize(width: 60, height: 22) : NSSize(width: 58, height: 20)
    }

    static var symbolPoint: CGFloat {
        QuantapChrome.prefersGlass ? QuantapChrome.Symbol.menuBar : 11
    }

    static func image(
        grid: MenuBarStatus.Grid,
        rate: MenuBarStatus.Rate,
        client: MenuBarStatus.Client,
        rateSymbol: String,
        clientSymbol: String = DashboardSymbol.dac,
        clientTone: CaptureChrome.Tone? = nil,
        allGreen: Bool? = nil,
        darkMenu: Bool
    ) -> NSImage {
        let green = allGreen ?? MenuBarStatus.allGreen(grid: grid, rate: rate, client: client)
        let sinkTone = clientTone ?? client.tone
        let border = green ? NSColor.systemGreen : NSColor.labelColor
        let scale: CGFloat = 2
        let pixelWidth = max(1, Int((pointSize.width * scale).rounded()))
        let pixelHeight = max(1, Int((pointSize.height * scale).rounded()))
        let made = NSImage(size: pointSize)
        if let rep = NSBitmapImageRep(
            bitmapDataPlanes: nil,
            pixelsWide: pixelWidth,
            pixelsHigh: pixelHeight,
            bitsPerSample: 8,
            samplesPerPixel: 4,
            hasAlpha: true,
            isPlanar: false,
            colorSpaceName: .deviceRGB,
            bytesPerRow: 0,
            bitsPerPixel: 0
        ) {
            rep.size = pointSize
            NSGraphicsContext.saveGraphicsState()
            if let ctx = NSGraphicsContext(bitmapImageRep: rep) {
                NSGraphicsContext.current = ctx
                let appearance = NSAppearance(named: darkMenu ? .darkAqua : .aqua)
                let drawFrame = {
                    draw(
                        symbols: [(DashboardSymbol.tap, grid.tone), (rateSymbol, rate.tone), (clientSymbol, sinkTone)],
                        border: border,
                        in: NSRect(origin: .zero, size: pointSize)
                    )
                }
                if let appearance {
                    appearance.performAsCurrentDrawingAppearance(drawFrame)
                } else {
                    drawFrame()
                }
                ctx.flushGraphics()
            }
            NSGraphicsContext.restoreGraphicsState()
            made.addRepresentation(rep)
        }
        made.isTemplate = false
        return made
    }

    static func nsColor(_ tone: CaptureChrome.Tone) -> NSColor {
        switch tone {
        case .secondary, .gray: .systemGray
        case .orange: .systemOrange
        case .yellow: .systemYellow
        case .green: .systemGreen
        case .blue: .systemBlue
        case .red: .systemRed
        }
    }

    private static func draw(
        symbols: [(String, CaptureChrome.Tone)],
        border borderColor: NSColor,
        in rect: NSRect
    ) {
        let border = rect.insetBy(dx: 0.75, dy: 0.75)
        let radius: CGFloat = QuantapChrome.prefersGlass ? 5 : 4
        let frame = NSBezierPath(roundedRect: border, xRadius: radius, yRadius: radius)
        borderColor.setStroke()
        frame.lineWidth = QuantapChrome.prefersGlass ? 0.75 : 1
        frame.stroke()
        let images = symbols.compactMap { tinted($0.0, color: nsColor($0.1)) }
        let gap: CGFloat = QuantapChrome.prefersGlass ? 4 : 3
        let content = border.insetBy(dx: QuantapChrome.prefersGlass ? 4 : 3, dy: QuantapChrome.prefersGlass ? 2 : 1.5)
        let total = images.reduce(CGFloat(0)) { $0 + $1.size.width } + gap * CGFloat(max(images.count - 1, 0))
        var x = content.minX + (content.width - total) / 2
        for image in images {
            let y = content.minY + (content.height - image.size.height) / 2
            image.draw(in: NSRect(x: x, y: y, width: image.size.width, height: image.size.height))
            x += image.size.width + gap
        }
    }

    private static func tinted(_ name: String, color: NSColor) -> NSImage? {
        let config = NSImage.SymbolConfiguration(pointSize: symbolPoint, weight: .semibold)
            .applying(NSImage.SymbolConfiguration(paletteColors: [color]))
        guard let image = NSImage(systemSymbolName: name, accessibilityDescription: nil)?
            .withSymbolConfiguration(config) else { return nil }
        image.isTemplate = false
        return image
    }
}

/// AppKit status-bar owner; avoids SwiftUI `MenuBarExtra` replicant appearance KVO loops.
@MainActor
final class MenuBarStatusController: NSObject, NSPopoverDelegate {
    static let shared = MenuBarStatusController()

    private struct StatusKey: Equatable {
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var grid: MenuBarStatus.Grid
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var rate: MenuBarStatus.Rate
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var client: MenuBarStatus.Client
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var rateSymbol: String
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var clientSymbol: String
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var clientTone: CaptureChrome.Tone
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var sampleRate: Double
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var holdCause: LocalDACHoldCause
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var darkMenu: Bool
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var prefersGlass: Bool
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var showsDAC: Bool
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var rendererName: String
        // periphery:ignore - StatusKey diff key via synthesized Equatable
        var allGreen: Bool
    }

    private var statusItem: NSStatusItem?
    private var popover: NSPopover?
    private weak var session: StreamSession?
    private var lastKey: StatusKey?
    private var observingTheme = false

    func install(session: StreamSession) {
        self.session = session
        if statusItem == nil {
            let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
            if let button = item.button {
                button.target = self
                button.action = #selector(togglePopover)
                button.imagePosition = .imageOnly
            }
            statusItem = item
        }
        if popover == nil {
            let pop = NSPopover()
            pop.behavior = .transient
            pop.delegate = self
            popover = pop
        }
        if !observingTheme {
            observingTheme = true
            DistributedNotificationCenter.default().addObserver(
                self,
                selector: #selector(interfaceThemeDidChange(_:)),
                name: Notification.Name("AppleInterfaceThemeChangedNotification"),
                object: nil
            )
        }
        sync()
    }

    private func makePopoverContentViewController(for session: StreamSession) -> NSViewController {
        let hosting = NSHostingController(
            rootView: MenuBarPopoverView(session: session) { [weak self] in
                self?.popover?.performClose(nil)
                self?.activateApp()
            }
            .quantapSessionEnvironment(session)
            .quantapChromeRoot()
        )
        hosting.sizingOptions = .preferredContentSize
        return hosting
    }

    @objc private func interfaceThemeDidChange(_: Notification) {
        sync()
    }

    func popoverDidClose(_ notification: Notification) {
        popover?.contentViewController = nil
    }

    @objc private func togglePopover() {
        if NSApp.currentEvent?.modifierFlags.contains(.option) == true {
            activateApp()
            return
        }
        guard let button = statusItem?.button, let popover, let session else {
            activateApp()
            return
        }
        if popover.isShown {
            popover.performClose(nil)
        } else {
            popover.contentViewController = makePopoverContentViewController(for: session)
            popover.show(relativeTo: button.bounds, of: button, preferredEdge: .minY)
        }
    }

    @objc private func activateApp() {
        if let session {
            VolumeArrowKeyFocus.shared.bind(session)
        }
        if let dashboard = NSApp.windows.first(where: {
            MusicInsightWindow.isDashboard(title: $0.title, identifier: $0.identifier?.rawValue)
        }) {
            if dashboard.isMiniaturized {
                dashboard.deminiaturize(nil)
            }
            dashboard.makeKeyAndOrderFront(nil)
        }
        NSApp.activate()
    }

    func sync(chrome preloaded: CaptureChrome? = nil) {
        guard let button = statusItem?.button, let session else { return }
        let chrome = preloaded ?? session.captureChrome
        let grid = session.menuBarGrid(chrome: chrome)
        let sampleRate = session.menuBarSampleRate(chrome: chrome)
        let rate = session.menuBarRate(sampleRate: sampleRate)
        let showsDAC = session.showsDAC
        let client = session.menuBarClient
        let rateSymbol = session.lan.outputMode.systemImage
        let clientSymbol = OutputSinkChrome.menuBarClientSymbol(showsDAC: showsDAC)
        let clientTone = OutputSinkChrome.menuBarClientTone(
            showsDAC: showsDAC,
            remoteSelected: session.outputSinkFacts.remoteSelected,
            client: client
        )
        let holdCause = chrome.holdCause
        let darkMenu = NSApp.effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
        let rendererName = session.lan.selectedRenderer?.name ?? ""
        let allGreen = OutputSinkChrome.menuBarAllGreen(
            showsDAC: showsDAC,
            remoteSelected: session.outputSinkFacts.remoteSelected,
            grid: grid,
            rate: rate,
            client: client
        )
        let key = StatusKey(
            grid: grid,
            rate: rate,
            client: client,
            rateSymbol: rateSymbol,
            clientSymbol: clientSymbol,
            clientTone: clientTone,
            sampleRate: sampleRate,
            holdCause: holdCause,
            darkMenu: darkMenu,
            prefersGlass: QuantapChrome.prefersGlass,
            showsDAC: showsDAC,
            rendererName: rendererName,
            allGreen: allGreen
        )
        guard key != lastKey else { return }
        lastKey = key
        button.image = MenuBarStatusImage.image(
            grid: grid,
            rate: rate,
            client: client,
            rateSymbol: rateSymbol,
            clientSymbol: clientSymbol,
            clientTone: clientTone,
            allGreen: allGreen,
            darkMenu: darkMenu
        )
        button.setAccessibilityLabel(
            OutputSinkChrome.menuBarAccessibility(
                grid: grid,
                rate: rate,
                sampleRate: sampleRate,
                client: client,
                holdCause: holdCause,
                showsDAC: showsDAC,
                remoteSelected: session.outputSinkFacts.remoteSelected,
                rendererName: rendererName
            )
        )
    }

    func teardown() {
        popover?.performClose(nil)
        popover = nil
        if let statusItem {
            NSStatusBar.system.removeStatusItem(statusItem)
            self.statusItem = nil
        }
        if observingTheme {
            DistributedNotificationCenter.default().removeObserver(
                self,
                name: Notification.Name("AppleInterfaceThemeChangedNotification"),
                object: nil
            )
            observingTheme = false
        }
        lastKey = nil
        session = nil
    }
}
