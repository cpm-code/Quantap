import Foundation
import Observation

@MainActor
@Observable
final class AppSettingsStore {
    static let shared = AppSettingsStore()
    nonisolated static var defaults: UserDefaults {
        .standard
    }

    enum Key {
        static let prefersGlassChrome = QuantapChrome.defaultsKey
        static let showTestOutput = "showTestOutput"
        static let panelOrder = DashboardPanelOrder.storageKey
    }

    struct ExportPayload: Codable, Equatable, Sendable {
        var prefersGlassChrome: Bool
        var showTestOutput: Bool?
        var panelOrder: [String]
    }

    @ObservationIgnored private let defaults: UserDefaults

    var prefersGlassChrome: Bool {
        didSet {
            defaults.set(prefersGlassChrome, forKey: Key.prefersGlassChrome)
            if self === Self.shared {
                MenuBarStatusController.shared.sync()
            }
        }
    }

    var showTestOutput: Bool {
        didSet { defaults.set(showTestOutput, forKey: Key.showTestOutput) }
    }

    var panelOrder: [DashboardPanelID] {
        didSet { DashboardPanelOrder.save(panelOrder, defaults: defaults) }
    }

    init(defaults: UserDefaults = .standard) {
        self.defaults = defaults
        prefersGlassChrome = defaults.object(forKey: Key.prefersGlassChrome) as? Bool ?? QuantapChrome.defaultPrefersGlass
        showTestOutput = defaults.object(forKey: Key.showTestOutput) as? Bool ?? false
        panelOrder = DashboardPanelOrder.load(defaults: defaults)
    }

    func resetUIState() {
        defaults.removeObject(forKey: Key.prefersGlassChrome)
        defaults.removeObject(forKey: Key.showTestOutput)
        DashboardPanelOrder.reset(defaults: defaults)
        prefersGlassChrome = QuantapChrome.defaultPrefersGlass
        showTestOutput = false
        panelOrder = DashboardPanelOrder.defaultOrder
    }

    func applyPanelMove(_ id: DashboardPanelID, _ action: DashboardPanelMove) {
        commitPanelOrder(DashboardPanelOrder.moved(panelOrder, id: id, action: action))
    }

    func dropPanel(sourceRaw: String?, onto target: DashboardPanelID) {
        commitPanelOrder(DashboardPanelOrder.dropped(panelOrder, sourceRaw: sourceRaw, onto: target))
    }

    func resetPanelOrder() {
        DashboardPanelOrder.reset(defaults: defaults)
        commitPanelOrder(DashboardPanelOrder.defaultOrder)
    }

    private func commitPanelOrder(_ next: [DashboardPanelID]) {
        guard next != panelOrder else { return }
        DashboardLayout.snap {
            panelOrder = next
        }
    }

    func exportJSON() throws -> Data {
        let payload = ExportPayload(
            prefersGlassChrome: prefersGlassChrome,
            showTestOutput: showTestOutput,
            panelOrder: DashboardPanelOrder.encode(panelOrder)
        )
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        return try encoder.encode(payload)
    }

    func importJSON(_ data: Data) throws {
        let payload = try JSONDecoder().decode(ExportPayload.self, from: data)
        prefersGlassChrome = payload.prefersGlassChrome
        showTestOutput = payload.showTestOutput ?? false
        panelOrder = DashboardPanelOrder.resolve(payload.panelOrder)
    }

    func bool(forKey key: String, default fallback: Bool = false) -> Bool {
        defaults.object(forKey: key) as? Bool ?? fallback
    }

    func int(forKey key: String, default fallback: Int = 0) -> Int {
        defaults.object(forKey: key) as? Int ?? fallback
    }

    func double(forKey key: String, default fallback: Double = 0) -> Double {
        defaults.object(forKey: key) as? Double ?? fallback
    }

    func string(forKey key: String) -> String? {
        defaults.string(forKey: key)
    }

    func stringArray(forKey key: String) -> [String]? {
        defaults.stringArray(forKey: key)
    }

    func object(forKey key: String) -> Any? {
        defaults.object(forKey: key)
    }

    func set(_ value: Any?, forKey key: String) {
        defaults.set(value, forKey: key)
    }

    func removeObject(forKey key: String) {
        defaults.removeObject(forKey: key)
    }
}
