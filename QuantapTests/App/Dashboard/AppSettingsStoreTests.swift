@testable import Quantap
import Testing

@MainActor
struct AppSettingsStoreTests {
    private func makeDefaults() -> UserDefaults {
        let suite = "com.quantap.tests.appsettings.\(UUID().uuidString)"
        let defaults = UserDefaults(suiteName: suite)!
        defaults.removePersistentDomain(forName: suite)
        return defaults
    }

    @Test func persistenceAndReset() throws {
        let defaults = makeDefaults()
        let store = AppSettingsStore(defaults: defaults)
        #expect(store.prefersGlassChrome == QuantapChrome.defaultPrefersGlass)

        store.prefersGlassChrome = !QuantapChrome.defaultPrefersGlass
        store.panelOrder = [.diagnostics, .outputs, .dsp, .analyser]

        let reloaded = AppSettingsStore(defaults: defaults)
        #expect(reloaded.prefersGlassChrome == !QuantapChrome.defaultPrefersGlass)
        #expect(reloaded.panelOrder == [.diagnostics, .outputs, .dsp, .analyser])

        let data = try reloaded.exportJSON()
        reloaded.resetUIState()
        #expect(reloaded.prefersGlassChrome == QuantapChrome.defaultPrefersGlass)
        #expect(reloaded.panelOrder == DashboardPanelOrder.defaultOrder)

        try reloaded.importJSON(data)
        #expect(reloaded.prefersGlassChrome == !QuantapChrome.defaultPrefersGlass)
        #expect(reloaded.panelOrder == [.diagnostics, .outputs, .dsp, .analyser])

        reloaded.set(42, forKey: "custom.int")
        reloaded.set(true, forKey: "custom.bool")
        reloaded.set("abc", forKey: "custom.str")
        #expect(reloaded.int(forKey: "custom.int") == 42)
        #expect(reloaded.bool(forKey: "custom.bool"))
        #expect(reloaded.string(forKey: "custom.str") == "abc")
        reloaded.removeObject(forKey: "custom.int")
        #expect(reloaded.int(forKey: "custom.int", default: 7) == 7)
    }

    @Test func topLevelPanelIDMapsAllTopLevelPanels() {
        #expect(DashboardTopLevelPanelID.allCases.map(\.panelID) == DashboardPanelID.topLevel)
        for nested in DashboardPanelID.dspNested {
            #expect(DashboardTopLevelPanelID(panelID: nested) == nil)
        }
    }
}
