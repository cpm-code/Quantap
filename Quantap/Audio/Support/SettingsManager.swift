import CoreAudio
import Foundation

enum SettingsManagerAction: Equatable, Hashable, CaseIterable, Sendable {
    case resetListeningDefaults
    case forgetLocalDAC
    case forgetAllLocalDACs
    case forgetRemoteRenderer
    case forgetAllRemoteRenderers
    case clearTrackSampleRateHistory
    case clearCurrentTrackSampleRate
}

enum SettingsManager {
    static var neverClearKeys: Set<String> {
        Set(keys(Int32(quantapSettingsManagerKeysNeverClear)))
    }

    static var listeningKeys: [String] {
        keys(Int32(quantapSettingsManagerKeysListening))
    }

    static var retiredListeningKeys: [String] {
        keys(Int32(quantapSettingsManagerKeysRetiredListening))
    }

    static var localDACEndpointKey: String {
        namedKey(Int32(quantapSettingsManagerKeyLocalDACEndpoint))
    }

    static var volumeModeByUIDKey: String {
        namedKey(Int32(quantapSettingsManagerKeyVolumeModeByUID))
    }

    static var selectedMonitorUIDKey: String {
        namedKey(Int32(quantapSettingsManagerKeySelectedMonitorUID))
    }

    static var ignoredUnknownDACKey: String {
        namedKey(Int32(quantapSettingsManagerKeyIgnoredUnknownDAC))
    }

    static var quietStartUnknownDACKey: String {
        namedKey(Int32(quantapSettingsManagerKeyQuietStartUnknownDAC))
    }

    static var ackedUnknownDACKey: String {
        namedKey(Int32(quantapSettingsManagerKeyAckedUnknownDAC))
    }

    static var rendererProfilesKey: String {
        namedKey(Int32(quantapSettingsManagerKeyRendererProfiles))
    }

    static var lastRemoteRendererProfileKey: String {
        namedKey(Int32(quantapSettingsManagerKeyLastRemoteRendererProfile))
    }

    static func title(for action: SettingsManagerAction) -> String {
        QuantapCString.fill(64) { buf, cap in
            quantap_settings_manager_action_title(settingsActionNativeCode(action), buf, cap)
        }
    }

    static func help(for action: SettingsManagerAction) -> String {
        QuantapCString.fill(320) { buf, cap in
            quantap_settings_manager_action_help(settingsActionNativeCode(action), buf, cap)
        }
    }

    static func dashboardExpandedKeys() -> [String] {
        keys(Int32(quantapSettingsManagerKeysDashboardExpanded))
    }

    static func apply(
        _ action: SettingsManagerAction,
        uid: String = "",
        profileKey: String = "",
        trackIdentity: TrackRateIdentity? = nil,
        defaults: UserDefaults,
        trackRateStore: TrackRateStore? = nil,
        plan: QuantapSettingsManagerPlan? = nil
    ) -> SettingsManagerResult {
        let doorPlan = plan ?? settingsPlan(
            action: action,
            uid: uid,
            profileKey: profileKey,
            hasTrackIdentity: trackIdentity != nil
        )
        guard doorPlan.mayApply != 0 else {
            return .noop(action)
        }
        var ops = [QuantapSettingsManagerPrefOp](
            repeating: QuantapSettingsManagerPrefOp(kind: 0, catalogOrKey: 0),
            count: 16
        )
        let n = ops.withUnsafeMutableBufferPointer { buf -> Int32 in
            guard let base = buf.baseAddress else { return 0 }
            return quantap_settings_manager_pref_plan(
                settingsActionNativeCode(action),
                uid.isEmpty ? 0 : 1,
                profileKey.isEmpty ? 0 : 1,
                trackIdentity != nil ? 1 : 0,
                base,
                Int32(buf.count)
            )
        }
        return execute(
            action,
            ops: ops.prefix(Int(n)),
            uid: uid,
            profileKey: profileKey,
            trackIdentity: trackIdentity,
            defaults: defaults,
            store: trackRateStore ?? .shared
        )
    }

    private static func keys(_ catalog: Int32) -> [String] {
        let keyLen = Int(quantapSettingsManagerKeyLen), keyCap = Int(quantapSettingsManagerKeyCap)
        return withUnsafeTemporaryAllocation(of: CChar.self, capacity: keyLen * keyCap) { raw in
            let base = raw.baseAddress!
            base.initialize(repeating: 0, count: raw.count)
            let n = quantap_settings_manager_copy_keys(catalog, base, Int32(keyCap), Int32(keyLen))
            return (0..<Int(n)).map { QuantapCString.decode(base + $0 * keyLen) }
        }
    }

    private static func namedKey(_ code: Int32) -> String {
        QuantapCString.fill(64) { quantap_settings_manager_named_key(code, $0, $1) }
    }

    private static func execute(
        _ action: SettingsManagerAction,
        ops: ArraySlice<QuantapSettingsManagerPrefOp>,
        uid: String,
        profileKey: String,
        trackIdentity: TrackRateIdentity?,
        defaults: UserDefaults,
        store: TrackRateStore
    ) -> SettingsManagerResult {
        var removed: [String] = []
        var didMutate = false
        for op in ops {
            switch op.kind {
            case Int32(quantapSettingsManagerPrefRemoveCatalog):
                for key in keys(op.catalogOrKey) where defaults.object(forKey: key) != nil {
                    defaults.removeObject(forKey: key)
                    removed.append(key)
                }
            case Int32(quantapSettingsManagerPrefRewriteEndpointForgetUID):
                if rewriteEndpointMap(
                    LocalDACEndpointRecord.forget(
                        LocalDACEndpointRecord.records(from: defaults.data(forKey: localDACEndpointKey)),
                        uid: uid
                    ),
                    defaults: defaults
                ) {
                    removed.append(localDACEndpointKey)
                }
            case Int32(quantapSettingsManagerPrefRewriteVolumeModesForgetUID):
                if rewriteVolumeModes(
                    DACVolumeModeStore.forget(
                        DACVolumeModeStore.strings(from: defaults.dictionary(forKey: volumeModeByUIDKey)),
                        uid: uid
                    ),
                    defaults: defaults
                ) {
                    removed.append(volumeModeByUIDKey)
                }
            case Int32(quantapSettingsManagerPrefRemoveUIDFromNamedKey):
                let key = namedKey(op.catalogOrKey)
                if removeUID(uid, key: key, defaults: defaults) {
                    removed.append(key)
                }
            case Int32(quantapSettingsManagerPrefClearNamedKeyIfEqualsUID):
                let key = namedKey(op.catalogOrKey)
                if defaults.string(forKey: key) == uid {
                    defaults.removeObject(forKey: key)
                    removed.append(key)
                }
            case Int32(quantapSettingsManagerPrefDropRendererProfile):
                var profiles = decodeProfiles(defaults.data(forKey: rendererProfilesKey))
                if profiles.removeValue(forKey: profileKey) != nil {
                    writeProfiles(profiles, defaults: defaults)
                    removed.append(rendererProfilesKey)
                }
            case Int32(quantapSettingsManagerPrefClearNamedKeyIfEqualsProfile):
                let key = namedKey(op.catalogOrKey)
                if defaults.string(forKey: key) == profileKey {
                    defaults.removeObject(forKey: key)
                    removed.append(key)
                }
            case Int32(quantapSettingsManagerPrefTrackRateClearAll):
                let ok = store.clearAll()
                if ok { removed.append(TrackRateStore.fileName) }
                didMutate = didMutate || ok
            case Int32(quantapSettingsManagerPrefTrackRateRemoveOne):
                guard let identity = trackIdentity else { break }
                let ok = store.remove(identity)
                if ok { removed.append("\(TrackRateStore.fileName):\(identity.keyKindLabel)") }
                didMutate = didMutate || ok
            default:
                break
            }
        }
        let unique = Array(Set(removed)).sorted()
        if !unique.isEmpty { didMutate = true }
        return SettingsManagerResult(action: action, removedKeys: unique, didMutate: didMutate)
    }

    private static func rewriteEndpointMap(
        _ records: [String: LocalDACEndpointRecord],
        defaults: UserDefaults
    ) -> Bool {
        let had = defaults.data(forKey: localDACEndpointKey)
        if records.isEmpty {
            guard had != nil else { return false }
            defaults.removeObject(forKey: localDACEndpointKey)
            return true
        }
        let data = LocalDACEndpointRecord.data(from: records)
        if had == data { return false }
        defaults.set(data, forKey: localDACEndpointKey)
        return true
    }

    private static func rewriteVolumeModes(
        _ modes: [String: String],
        defaults: UserDefaults
    ) -> Bool {
        let had = defaults.dictionary(forKey: volumeModeByUIDKey)
        if modes.isEmpty {
            guard had != nil else { return false }
            defaults.removeObject(forKey: volumeModeByUIDKey)
            return true
        }
        if DACVolumeModeStore.strings(from: had) == modes { return false }
        defaults.set(modes, forKey: volumeModeByUIDKey)
        return true
    }

    private static func removeUID(_ uid: String, key: String, defaults: UserDefaults) -> Bool {
        guard var list = defaults.stringArray(forKey: key), list.contains(uid) else {
            return false
        }
        list.removeAll { $0 == uid }
        if list.isEmpty {
            defaults.removeObject(forKey: key)
        } else {
            defaults.set(list, forKey: key)
        }
        return true
    }

    private static func decodeProfiles(_ data: Data?) -> [String: RendererProfile] {
        RendererProfile.decodeMap(from: data)
    }

    private static func writeProfiles(
        _ profiles: [String: RendererProfile],
        defaults: UserDefaults
    ) {
        if profiles.isEmpty {
            defaults.removeObject(forKey: rendererProfilesKey)
            return
        }
        defaults.set(RendererProfile.encodeMap(profiles) ?? Data(), forKey: rendererProfilesKey)
    }
}
