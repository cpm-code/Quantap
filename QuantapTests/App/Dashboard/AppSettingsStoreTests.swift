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

    @Test func dashboardChromeStateSharesPanelOrderWithSettingsStore() throws {
        let defaults = makeDefaults()
        let store = AppSettingsStore(defaults: defaults)
        let chrome = DashboardChromeState(settings: store)
        #expect(chrome.panelOrder == store.panelOrder)

        let first = try #require(chrome.panelOrder.first)
        chrome.apply(first, .down)
        #expect(chrome.panelOrder == store.panelOrder)
        #expect(store.panelOrder.first != first)

        store.resetUIState()
        #expect(chrome.panelOrder == DashboardPanelOrder.defaultOrder)
    }

    @Test func importJSONCorruptIsAtomicAndValidSanitizesOrder() throws {
        let suiteName = "quantap.tests.settings.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suiteName))
        defaults.removePersistentDomain(forName: suiteName)
        defer { defaults.removePersistentDomain(forName: suiteName) }

        let store = AppSettingsStore(defaults: defaults)
        store.prefersGlassChrome = true
        let customOrder: [DashboardPanelID] = [.tone, .dsp] + DashboardPanelOrder.defaultOrder.filter { $0 != .tone && $0 != .dsp }
        store.panelOrder = customOrder

        #expect(throws: Error.self) {
            try store.importJSON(Data("{not-json".utf8))
        }
        #expect(store.prefersGlassChrome == true)
        #expect(store.panelOrder == customOrder)

        let valid = """
        {"prefersGlassChrome":false,"panelOrder":["outputs","outputs","bogus","analyser"]}
        """
        try store.importJSON(Data(valid.utf8))
        #expect(store.prefersGlassChrome == false)
        #expect(store.panelOrder.first == .outputs)
        #expect(store.panelOrder.contains(.analyser))
        #expect(Set(store.panelOrder).count == DashboardPanelOrder.defaultOrder.count)
    }

    @Test func wrongTypeDefaultsFallbackAndPanelDropReset() throws {
        let suiteName = "quantap.tests.settings.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suiteName))
        defaults.removePersistentDomain(forName: suiteName)
        defer { defaults.removePersistentDomain(forName: suiteName) }

        let store = AppSettingsStore(defaults: defaults)
        defaults.set("not-a-bool", forKey: "b")
        defaults.set("not-an-int", forKey: "i")
        defaults.set("not-a-double", forKey: "d")
        #expect(store.bool(forKey: "b", default: true) == true)
        #expect(store.int(forKey: "i", default: 42) == 42)
        #expect(store.double(forKey: "d", default: 3.5) == 3.5)

        store.dropPanel(sourceRaw: DashboardPanelID.outputs.rawValue, onto: .dsp)
        #expect(store.panelOrder != DashboardPanelOrder.defaultOrder)
        store.resetPanelOrder()
        #expect(store.panelOrder == DashboardPanelOrder.defaultOrder)
    }
}
