import Foundation
import Observation

@MainActor
@Observable
final class AppSettingsStore {
    static let shared = AppSettingsStore()
    private nonisolated static let xctestSuiteName = "com.quantap.app.xctest"
    private nonisolated static let isXCTestRun: Bool = {
        let active = ProcessInfo.processInfo.environment["XCTestConfigurationFilePath"] != nil
        if active {
            UserDefaults(suiteName: xctestSuiteName)?.removePersistentDomain(forName: xctestSuiteName)
        }
        return active
    }()

    nonisolated static var defaults: UserDefaults {
        if isXCTestRun, let suite = UserDefaults(suiteName: xctestSuiteName) {
            return suite
        }
        return .standard
    }

    enum Key {
        static let prefersGlassChrome = QuantapChrome.defaultsKey
        static let showTestOutput = "showTestOutput"
    }

    struct ExportPayload: Codable, Equatable, Sendable {
        var prefersGlassChrome: Bool
        var showTestOutput: Bool?
        var panelOrder: [String]
    }

    @ObservationIgnored private let defaults: UserDefaults
    @ObservationIgnored private var suppressPersistence = false
    @ObservationIgnored var onShowTestOutputDisabled: (() -> Void)?

    static func enforceTestOutputVisibility(showTestOutput: Bool, session: StreamSession) {
        if !showTestOutput, session.lan.outputMode == .localRenderer {
            session.output.setOutputMode(.localDAC)
        }
    }

    var prefersGlassChrome: Bool {
        didSet {
            guard !suppressPersistence else { return }
            defaults.set(prefersGlassChrome, forKey: Key.prefersGlassChrome)
            if self === Self.shared {
                MenuBarStatusController.shared.sync()
            }
        }
    }

    var showTestOutput: Bool {
        didSet {
            if !suppressPersistence {
                defaults.set(showTestOutput, forKey: Key.showTestOutput)
            }
            if !showTestOutput {
                onShowTestOutputDisabled?()
            }
        }
    }

    var panelOrder: [DashboardPanelID] {
        didSet {
            guard !suppressPersistence else { return }
            DashboardPanelOrder.save(panelOrder, defaults: defaults)
        }
    }

    init(defaults: UserDefaults = AppSettingsStore.defaults) {
        self.defaults = defaults
        prefersGlassChrome = defaults.object(forKey: Key.prefersGlassChrome) as? Bool ?? QuantapChrome.defaultPrefersGlass
        showTestOutput = defaults.object(forKey: Key.showTestOutput) as? Bool ?? false
        panelOrder = DashboardPanelOrder.load(defaults: defaults)
    }

    func resetUIState() {
        suppressPersistence = true
        defer { suppressPersistence = false }
        defaults.removeObject(forKey: Key.prefersGlassChrome)
        defaults.removeObject(forKey: Key.showTestOutput)
        DashboardPanelOrder.reset(defaults: defaults)
        prefersGlassChrome = QuantapChrome.defaultPrefersGlass
        showTestOutput = false
        panelOrder = DashboardPanelOrder.defaultOrder
        if self === Self.shared {
            MenuBarStatusController.shared.sync()
        }
    }

    func applyPanelMove(_ id: DashboardPanelID, _ action: DashboardPanelMove) {
        commitPanelOrder(DashboardPanelOrder.moved(panelOrder, id: id, action: action))
    }

    func dropPanel(sourceRaw: String?, onto target: DashboardPanelID) {
        commitPanelOrder(DashboardPanelOrder.dropped(panelOrder, sourceRaw: sourceRaw, onto: target))
    }

    func resetPanelOrder() {
        suppressPersistence = true
        defer { suppressPersistence = false }
        DashboardPanelOrder.reset(defaults: defaults)
        panelOrder = DashboardPanelOrder.defaultOrder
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

    func set(_ value: Any?, forKey key: String) {
        defaults.set(value, forKey: key)
    }

    func removeObject(forKey key: String) {
        defaults.removeObject(forKey: key)
    }
}
