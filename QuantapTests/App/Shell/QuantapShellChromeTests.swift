import AppKit
@testable import Quantap
import Testing

@MainActor
final class QuantapShellChromeTests {
    private var prior: Any?

    init() {
        prior = UserDefaults.standard.object(forKey: QuantapChrome.defaultsKey)
        UserDefaults.standard.removeObject(forKey: QuantapChrome.defaultsKey)
    }

    isolated deinit {
        if let flag = prior as? Bool {
            UserDefaults.standard.set(flag, forKey: QuantapChrome.defaultsKey)
        } else if prior == nil {
            UserDefaults.standard.removeObject(forKey: QuantapChrome.defaultsKey)
        } else {
            UserDefaults.standard.set(prior, forKey: QuantapChrome.defaultsKey)
        }
    }

    @Test func defaultsAndPrefersGlassNormalAndOutliers() {
        #expect(QuantapChrome.defaultsKey == "quantap.liquidGlassChrome")
        #expect(abs((QuantapChrome.classicCardOpacity) - 0.35) <= 0.000_1)
        #expect(QuantapChrome.defaultPrefersGlass)
        UserDefaults.standard.removeObject(forKey: QuantapChrome.defaultsKey)
        #expect(QuantapChrome.prefersGlass)
        QuantapChrome.prefersGlass = false
        #expect(!(QuantapChrome.prefersGlass))
        #expect(UserDefaults.standard.bool(forKey: QuantapChrome.defaultsKey) == false)
        QuantapChrome.prefersGlass = true
        #expect(QuantapChrome.prefersGlass)
    }

    /// Fill mode: flag×API — classic / glass / material.
    @Test func fillModeNormalAndOutliers() {
        let rows: [(Bool, Bool, QuantapChrome.FillMode)] = [
            (false, true, .classic),
            (false, false, .classic),
            (true, true, .glass),
            (true, false, .material),
        ]
        for (prefers, api, want) in rows {
            #expect(QuantapChrome.fillMode(prefersGlass: prefers, glassAPIAvailable: api) == want, "prefers=\(prefers) api=\(api)")
        }
    }

    @Test func setupToggleCopyIsPresent() {
        #expect(!(QuantapChrome.setupToggleTitle.isEmpty))
        #expect(QuantapChrome.setupToggleHelp.localizedCaseInsensitiveContains("audio"))
        #expect(QuantapChrome.setupToggleHelp.localizedCaseInsensitiveContains("classic"))
    }

    @Test func symbolScaleIsConsistent() {
        #expect(abs((QuantapChrome.Symbol.menuBar) - 12) <= 0.01)
        #expect(abs((QuantapChrome.Symbol.cardHeader) - 12) <= 0.01)
        #expect(abs((QuantapChrome.Symbol.panel) - 13) <= 0.01)
        #expect(QuantapChrome.Symbol.statusBadge >= 10)
    }
}

@MainActor
extension QuantapShellChromeTests {
    @Test func sourceStaysOffAudioPath() async {
        let orphan = HoverTrackingNSView(frame: NSRect(x: 0, y: 0, width: 80, height: 20))
        InfoHover.schedule(title: "Loopback", text: "Mix stays at the file rate.", from: orphan)
        #expect(!(InfoHover.isVisible), "a view with no window does not present")

        #expect(LiveScroll.allowsPaint)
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
        let shown = testingExpectation(description: "hover panel")
        Task { @MainActor in
            try? await Task.sleep(nanoseconds: 500_000_000)
            shown.fulfill()
        }
        await testingWait(for: [shown], timeout: 2)
        #expect(InfoHover.isVisible)
        let panel = NSApp.windows.first {
            $0.ignoresMouseEvents && $0.styleMask.contains(.nonactivatingPanel)
        }
        #expect(panel != nil)
        #expect(!(panel?.canBecomeKey ?? true))
        #expect(!(panel?.canBecomeMain ?? true))
        #expect(panel?.animationBehavior == NSWindow.AnimationBehavior.none)
        InfoHover.hide()
        #expect(!(InfoHover.isVisible))
    }

    @Test func emptyTextDoesNotShow() {
        MainActor.assumeIsolated {
            let view = HoverTrackingNSView(frame: NSRect(x: 0, y: 0, width: 80, height: 20))
            InfoHover.schedule(title: "Loopback", text: "   ", from: view)
            #expect(!(InfoHover.isVisible))
            InfoHover.hide()
        }
    }

    @Test func hideWithoutPanelIsSafe() {
        InfoHover.hide()
        #expect(!(InfoHover.isVisible))
    }

    @Test func mayPresentTracksLiveScrollGate() {
        #expect(InfoHover.mayPresent == LiveScroll.allowsPaint)
    }

    @Test func sentenceBalanceNormalAndOutliers() {
        let font = NSFont.systemFont(ofSize: 12)

        let first = "HTTP waits until this bar reaches the marker."
        let broken = "\(first) That cushion is the live delay."
        let breakWidth = measure(first + " That", font: font) + 1
        #expect(InfoHoverText.balance(broken, width: breakWidth, font: font) == "\(first)\nThat cushion is the live delay.")

        let fits = "Short line. OK."
        #expect(InfoHoverText.balance(fits, width: measure(fits, font: font) + 8, font: font) == fits)

        let prefixFirst = "Done."
        let prefixSecond = "Queued PCM past the marker is leftover from a rate switch."
        let prefixText = "\(prefixFirst) \(prefixSecond)"
        let prefixWidth = measure("\(prefixFirst) Queued PCM past", font: font) + 4
        let balanced = InfoHoverText.balance(prefixText, width: prefixWidth, font: font)
        #expect(balanced.hasPrefix("Done. Queued PCM past"), "a long prefix stays on this line: \(balanced)")

        let abbr = "See e.g. the grid.\nNext stays put."
        #expect(InfoHoverText.balance(abbr, width: measure(abbr, font: font), font: font) == abbr)

        let one = "Refresh speakers, DACs, and loopback devices."
        #expect(InfoHoverText.balance(one, width: 40, font: font) == one)
    }

    @Test func menuBarStatusImageIsBitmapBacked() {
        MainActor.assumeIsolated {
            let image = MenuBarStatusImage.image(
                grid: .bitPerfect,
                rate: .capable,
                client: .integer,
                rateSymbol: DashboardSymbol.dac,
                darkMenu: true
            )
            #expect(image.representations.contains { $0 is NSBitmapImageRep })
            #expect(!(image.representations.contains { $0 is NSCustomImageRep }))
        }
    }

    private func measure(_ text: String, font: NSFont) -> CGFloat {
        (text as NSString).size(withAttributes: [.font: font]).width
    }
}
