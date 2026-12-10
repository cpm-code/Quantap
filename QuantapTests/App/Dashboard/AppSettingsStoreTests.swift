@testable import Quantap
import QuantapCore
import XCTest

@MainActor
final class AppSettingsStoreTests: XCTestCase {
    private func makeDefaults() -> UserDefaults {
        let suite = "com.quantap.tests.appsettings.\(UUID().uuidString)"
        let defaults = UserDefaults(suiteName: suite)!
        defaults.removePersistentDomain(forName: suite)
        return defaults
    }

    func testPersistenceAndReset() throws {
        let defaults = makeDefaults()
        let store = AppSettingsStore(defaults: defaults)
        XCTAssertEqual(store.prefersGlassChrome, QuantapChrome.defaultPrefersGlass)

        store.prefersGlassChrome = !QuantapChrome.defaultPrefersGlass
        store.panelOrder = [.diagnostics, .outputs, .dsp, .analyser]

        let reloaded = AppSettingsStore(defaults: defaults)
        XCTAssertEqual(reloaded.prefersGlassChrome, !QuantapChrome.defaultPrefersGlass)
        XCTAssertEqual(reloaded.panelOrder, [.diagnostics, .outputs, .dsp, .analyser])

        let data = try reloaded.exportJSON()
        reloaded.resetUIState()
        XCTAssertEqual(reloaded.prefersGlassChrome, QuantapChrome.defaultPrefersGlass)
        XCTAssertEqual(reloaded.panelOrder, DashboardPanelOrder.defaultOrder)

        try reloaded.importJSON(data)
        XCTAssertEqual(reloaded.prefersGlassChrome, !QuantapChrome.defaultPrefersGlass)
        XCTAssertEqual(reloaded.panelOrder, [.diagnostics, .outputs, .dsp, .analyser])

        reloaded.set(42, forKey: "custom.int")
        reloaded.set(true, forKey: "custom.bool")
        reloaded.set("abc", forKey: "custom.str")
        XCTAssertEqual(reloaded.int(forKey: "custom.int"), 42)
        XCTAssertTrue(reloaded.bool(forKey: "custom.bool"))
        XCTAssertEqual(reloaded.string(forKey: "custom.str"), "abc")
        reloaded.removeObject(forKey: "custom.int")
        XCTAssertEqual(reloaded.int(forKey: "custom.int", default: 7), 7)
    }

    func testTopLevelPanelIDMapsAllTopLevelPanels() {
        XCTAssertEqual(DashboardTopLevelPanelID.allCases.map(\.panelID), DashboardPanelID.topLevel)
        for nested in DashboardPanelID.dspNested {
            XCTAssertNil(DashboardTopLevelPanelID(panelID: nested))
        }
    }
}
