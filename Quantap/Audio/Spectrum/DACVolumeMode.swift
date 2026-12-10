import Foundation

enum DACVolumeMode: String, CaseIterable, Identifiable, Sendable {
    case software
    case hardware

    var id: String {
        rawValue
    }

    var pickerLabel: String {
        switch self {
        case .software: "Software"
        case .hardware: "Hardware"
        }
    }

    static func resolved(storedRaw: String?, hardwareAvailable: Bool, unknown: Bool = false, alreadyUsedUSB: Bool = false) -> DACVolumeMode {
        quantap_dac_volume_mode_resolved(hardwareAvailable ? 1 : 0, storedRaw == DACVolumeMode.hardware.rawValue ? 1 : 0, unknown ? 1 : 0, alreadyUsedUSB ? 1 : 0) == quantapDACVolumeModeHardware ? .hardware : .software
    }

    static func isLive(mode: DACVolumeMode, hardwareAvailable: Bool) -> Bool {
        quantap_dac_volume_mode_is_live(mode == .hardware ? 1 : 0, hardwareAvailable ? 1 : 0) != 0
    }
}

enum DACVolumeModeStore {
    static func strings(from raw: [String: Any]?) -> [String: String] {
        guard let raw else { return [:] }
        var out: [String: String] = [:]
        for (key, value) in raw {
            if let text = value as? String, !text.isEmpty {
                out[key] = text
            }
        }
        return out
    }

    static func raw(byUID: [String: String], uid: String, legacyGlobal: String?) -> String? {
        let stored = byUID[uid]
        let source = quantap_dac_volume_store_raw_source(uid.isEmpty ? 0 : 1, (stored?.isEmpty == false) ? 1 : 0, byUID.isEmpty ? 1 : 0, (legacyGlobal?.isEmpty == false) ? 1 : 0)
        switch Int(source) {
        case quantapDACVolumeStoreRawUID:
            return stored
        case quantapDACVolumeStoreRawLegacy:
            return legacyGlobal
        default:
            return nil
        }
    }

    static func shouldDropSessionPick(previousID: AudioObjectID, previousUID: String, id: AudioObjectID, uid: String) -> Bool {
        previousUID.withCString { pUID in
            uid.withCString { nextUID in
                quantap_dac_volume_should_drop_session_pick(previousID, pUID, id, nextUID) != 0
            }
        }
    }

    static func needsRow(byUID: [String: String], uid: String) -> Bool {
        quantap_dac_volume_needs_row(uid.isEmpty ? 0 : 1, byUID[uid] == nil ? 0 : 1) != 0
    }

    static func picker(restored: DACVolumeMode, sessionWantsHardware: Bool) -> DACVolumeMode {
        quantap_dac_volume_picker(restored == .hardware ? 1 : 0, sessionWantsHardware ? 1 : 0) == quantapDACVolumeModeHardware ? .hardware : .software
    }

    private static func mayMutate(uid: String) -> Bool {
        quantap_dac_volume_store_may_mutate(uid.isEmpty ? 0 : 1) != 0
    }

    static func setting(_ byUID: [String: String], uid: String, mode: DACVolumeMode) -> [String: String] {
        guard mayMutate(uid: uid) else { return byUID }
        var next = byUID
        next[uid] = mode.rawValue
        return next
    }

    static func forget(_ byUID: [String: String], uid: String) -> [String: String] {
        guard mayMutate(uid: uid) else { return byUID }
        var next = byUID
        next.removeValue(forKey: uid)
        return next
    }

    static func clearAll(_: [String: String] = [:]) -> [String: String] {
        [:]
    }
}
