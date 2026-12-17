import Foundation
import Observation
import os

@MainActor
@Observable
final class SessionGridHuntController {
    @ObservationIgnored weak var session: StreamSession!

    var trackIdentity: TrackRateIdentity?
    @ObservationIgnored var seedIdentity: TrackRateIdentity?
    @ObservationIgnored var parkSeedHz: Double?
    @ObservationIgnored var pendingLockHz: Double?
    @ObservationIgnored var pendingLockAt: Date?
    @ObservationIgnored private let teardownBag = DeinitTeardownBag()
    @ObservationIgnored var pendingSpawn: (() async -> Void)?
    @ObservationIgnored var signalPathHadProvenLock = false

    var useTrackSampleRateHistory = TrackRateRace.historyEnabledDefault
    var orderPreset: GridHuntOrderPreset = .production
    var orderCustom: [GridHuntRate] = GridHuntOrder.productionRates
    var srcClearOutWindows: [String: Int] = [:]

    var gridHuntTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "gridHunt") }
        set { teardownBag.storeTask(newValue, forKey: "gridHunt") }
    }

    var cadenceWaitTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "cadenceWait") }
        set { teardownBag.storeTask(newValue, forKey: "cadenceWait") }
    }

    func restoreStartupSettings(defaults: UserDefaults = AppSettingsStore.defaults) {
        if let stored = defaults.object(forKey: StreamSession.useTrackSampleRateHistoryKey) as? Bool {
            useTrackSampleRateHistory = stored
        }
        let orderLoaded = GridHuntOrder.load(from: defaults)
        orderPreset = orderLoaded.preset
        orderCustom = orderLoaded.custom
        _ = GridHuntOrder.apply(preset: orderLoaded.preset, custom: orderLoaded.custom)
        IOProcAllowance.applyStored(defaults.dictionary(forKey: StreamSession.srcClearOutWindowsKey))
        srcClearOutWindows = IOProcAllowance.snapshot()
    }

    func resetListeningDefaults() {
        useTrackSampleRateHistory = TrackRateRace.historyEnabledDefault
        orderPreset = .production
        orderCustom = GridHuntOrder.productionRates
        _ = GridHuntOrder.apply(preset: .production, custom: orderCustom)
        IOProcAllowance.reset()
        srcClearOutWindows = IOProcAllowance.snapshot()
    }

    func clearPendingLock() {
        pendingLockHz = nil
        pendingLockAt = nil
    }

    func clearHistorySeedAndPendingLock() {
        clearPendingLock()
        parkSeedHz = nil
        seedIdentity = nil
    }

    func cancelRunningTasks() {
        teardownBag.cancelAllTasks()
        pendingSpawn = nil
    }

    func applyPreset(
        _ preset: GridHuntOrderPreset,
        persist: Bool,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) -> Bool {
        guard orderPreset != preset else { return false }
        orderPreset = preset
        if persist {
            defaults.set(preset.rawValue, forKey: StreamSession.gridHuntOrderPresetKey)
        }
        _ = GridHuntOrder.apply(preset: preset, custom: orderCustom)
        return true
    }

    func applyCustomOrder(
        _ order: [GridHuntRate],
        persist: Bool,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) -> Bool {
        guard GridHuntOrder.decodeCustom(order.map { Int($0.rawValue) }) != nil else {
            return false
        }
        orderCustom = order
        orderPreset = .custom
        if persist {
            defaults.set(GridHuntOrderPreset.custom.rawValue, forKey: StreamSession.gridHuntOrderPresetKey)
            defaults.set(order.map(\.rawValue), forKey: StreamSession.gridHuntOrderCustomKey)
        }
        _ = GridHuntOrder.apply(preset: .custom, custom: order)
        return true
    }

    func resetOrderToProduction(
        persist: Bool,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) -> Bool {
        let production = GridHuntOrder.productionRates
        guard !(orderPreset == .production && orderCustom == production) else {
            return false
        }
        orderCustom = production
        orderPreset = .production
        if persist {
            defaults.set(GridHuntOrderPreset.production.rawValue, forKey: StreamSession.gridHuntOrderPresetKey)
            defaults.set(production.map(\.rawValue), forKey: StreamSession.gridHuntOrderCustomKey)
        }
        _ = GridHuntOrder.apply(preset: .production, custom: production)
        return true
    }

    func setIOProcAllowance(
        hz: Double,
        dial: IOProcDial,
        count: Int,
        persist: Bool,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) -> Bool {
        guard GridHuntRate.from(hz: hz) != nil else { return false }
        IOProcAllowance.set(hz: hz, dial: dial, count: count)
        srcClearOutWindows = IOProcAllowance.snapshot()
        if persist {
            defaults.set(srcClearOutWindows, forKey: StreamSession.srcClearOutWindowsKey)
        }
        return true
    }
}
