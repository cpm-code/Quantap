import AppKit
@testable import Quantap
import XCTest

final class QuantapShellChromeTests: XCTestCase {
    private var prior: Any?

    override func setUp() {
        super.setUp()
        prior = UserDefaults.standard.object(forKey: QuantapChrome.defaultsKey)
        UserDefaults.standard.removeObject(forKey: QuantapChrome.defaultsKey)
    }

    override func tearDown() {
        if let flag = prior as? Bool {
            UserDefaults.standard.set(flag, forKey: QuantapChrome.defaultsKey)
        } else if prior == nil {
            UserDefaults.standard.removeObject(forKey: QuantapChrome.defaultsKey)
        } else {
            UserDefaults.standard.set(prior, forKey: QuantapChrome.defaultsKey)
        }
        super.tearDown()
    }

    func testDefaultsAndPrefersGlassNormalAndOutliers() {
        XCTAssertEqual(QuantapChrome.defaultsKey, "quantap.liquidGlassChrome")
        XCTAssertEqual(QuantapChrome.classicCardOpacity, 0.35, accuracy: 0.000_1)
        XCTAssertTrue(QuantapChrome.defaultPrefersGlass)
        UserDefaults.standard.removeObject(forKey: QuantapChrome.defaultsKey)
        XCTAssertTrue(QuantapChrome.prefersGlass)
        QuantapChrome.prefersGlass = false
        XCTAssertFalse(QuantapChrome.prefersGlass)
        XCTAssertEqual(UserDefaults.standard.bool(forKey: QuantapChrome.defaultsKey), false)
        QuantapChrome.prefersGlass = true
        XCTAssertTrue(QuantapChrome.prefersGlass)
    }

    /// Fill mode: flag×API — classic / glass / material.
    func testFillModeNormalAndOutliers() {
        let rows: [(Bool, Bool, QuantapChrome.FillMode)] = [
            (false, true, .classic),
            (false, false, .classic),
            (true, true, .glass),
            (true, false, .material),
        ]
        for (prefers, api, want) in rows {
            XCTAssertEqual(
                QuantapChrome.fillMode(prefersGlass: prefers, glassAPIAvailable: api),
                want,
                "prefers=\(prefers) api=\(api)"
            )
        }
    }

    func testSetupToggleCopyIsPresent() {
        XCTAssertFalse(QuantapChrome.setupToggleTitle.isEmpty)
        XCTAssertTrue(QuantapChrome.setupToggleHelp.localizedCaseInsensitiveContains("audio"))
        XCTAssertTrue(QuantapChrome.setupToggleHelp.localizedCaseInsensitiveContains("classic"))
    }

    func testSymbolScaleIsConsistent() {
        XCTAssertEqual(QuantapChrome.Symbol.menuBar, 12, accuracy: 0.01)
        XCTAssertEqual(QuantapChrome.Symbol.cardHeader, 12, accuracy: 0.01)
        XCTAssertEqual(QuantapChrome.Symbol.panel, 13, accuracy: 0.01)
        XCTAssertGreaterThanOrEqual(QuantapChrome.Symbol.statusBadge, 10)
    }
}

@MainActor
extension QuantapShellChromeTests {
    func testSourceStaysOffAudioPath() {
        let orphan = HoverTrackingNSView(frame: NSRect(x: 0, y: 0, width: 80, height: 20))
        InfoHover.schedule(title: "Loopback", text: "Mix stays at the file rate.", from: orphan)
        XCTAssertFalse(InfoHover.isVisible, "a view with no window does not present")

        XCTAssertTrue(LiveScroll.allowsPaint)
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 240, height: 80),
            styleMask: [.borderless],
            backing: .buffered,
            defer: false
        )
        let view = HoverTrackingNSView(frame: NSRect(x: 0, y: 0, width: 80, height: 20))
        window.contentView?.addSubview(view)
        defer {
            InfoHover.hide()
            window.orderOut(nil)
        }
        InfoHover.schedule(title: "Loopback", text: "Mix stays at the file rate.", from: view)
        let shown = expectation(description: "hover panel")
        Task { @MainActor in
            try? await Task.sleep(nanoseconds: 500_000_000)
            shown.fulfill()
        }
        wait(for: [shown], timeout: 2)
        XCTAssertTrue(InfoHover.isVisible)
        let panel = NSApp.windows.first {
            $0.ignoresMouseEvents && $0.styleMask.contains(.nonactivatingPanel)
        }
        XCTAssertNotNil(panel)
        XCTAssertFalse(panel?.canBecomeKey ?? true)
        XCTAssertFalse(panel?.canBecomeMain ?? true)
        XCTAssertEqual(panel?.animationBehavior, NSWindow.AnimationBehavior.none)
        InfoHover.hide()
        XCTAssertFalse(InfoHover.isVisible)
    }

    func testEmptyTextDoesNotShow() {
        MainActor.assumeIsolated {
            let view = HoverTrackingNSView(frame: NSRect(x: 0, y: 0, width: 80, height: 20))
            InfoHover.schedule(title: "Loopback", text: "   ", from: view)
            XCTAssertFalse(InfoHover.isVisible)
            InfoHover.hide()
        }
    }

    func testHideWithoutPanelIsSafe() {
        InfoHover.hide()
        XCTAssertFalse(InfoHover.isVisible)
    }

    func testMayPresentTracksLiveScrollGate() {
        XCTAssertEqual(InfoHover.mayPresent, LiveScroll.allowsPaint)
    }

    func testSentenceBalanceNormalAndOutliers() {
        let font = NSFont.systemFont(ofSize: 12)

        let first = "HTTP waits until this bar reaches the marker."
        let broken = "\(first) That cushion is the live delay."
        let breakWidth = measure(first + " That", font: font) + 1
        XCTAssertEqual(InfoHoverText.balance(broken, width: breakWidth, font: font), "\(first)\nThat cushion is the live delay.")

        let fits = "Short line. OK."
        XCTAssertEqual(InfoHoverText.balance(fits, width: measure(fits, font: font) + 8, font: font), fits)

        let prefixFirst = "Done."
        let prefixSecond = "Queued PCM past the marker is leftover from a rate switch."
        let prefixText = "\(prefixFirst) \(prefixSecond)"
        let prefixWidth = measure("\(prefixFirst) Queued PCM past", font: font) + 4
        let balanced = InfoHoverText.balance(prefixText, width: prefixWidth, font: font)
        XCTAssertTrue(balanced.hasPrefix("Done. Queued PCM past"), "a long prefix stays on this line: \(balanced)")

        let abbr = "See e.g. the grid.\nNext stays put."
        XCTAssertEqual(InfoHoverText.balance(abbr, width: measure(abbr, font: font), font: font), abbr)

        let one = "Refresh speakers, DACs, and loopback devices."
        XCTAssertEqual(InfoHoverText.balance(one, width: 40, font: font), one)
    }

    func testMenuBarStatusImageIsBitmapBacked() {
        MainActor.assumeIsolated {
            let image = MenuBarStatusImage.image(
                grid: .bitPerfect,
                rate: .capable,
                client: .integer,
                rateSymbol: DashboardSymbol.dac,
                darkMenu: true
            )
            XCTAssertTrue(image.representations.contains { $0 is NSBitmapImageRep })
            XCTAssertFalse(image.representations.contains { $0 is NSCustomImageRep })
        }
    }

    private func measure(_ text: String, font: NSFont) -> CGFloat {
        (text as NSString).size(withAttributes: [.font: font]).width
    }
}
