import Foundation
import Synchronization

enum QuantapJSON {
    private static let encoder = Mutex(JSONEncoder())
    private static let decoder = Mutex(JSONDecoder())
    private static let iso8601 = Mutex(ISO8601DateFormatter())

    static func encode<T: Encodable>(_ value: T) -> Data? {
        encoder.withLock { try? $0.encode(value) }
    }

    private struct DecodeBox<Value>: @unchecked Sendable { let value: Value? }

    static func decode<T: Decodable>(_ type: T.Type, from data: Data?) -> T? {
        guard let data, !data.isEmpty else { return nil }
        return decoder.withLock { DecodeBox(value: try? $0.decode(type, from: data)) }.value
    }

    static func iso8601String(from date: Date) -> String {
        iso8601.withLock { $0.string(from: date) }
    }

    static func iso8601Date(from raw: String) -> Date? {
        guard !raw.isEmpty else { return nil }
        return iso8601.withLock { $0.date(from: raw) }
    }
}

extension UserDefaults {
    func bool(forKey key: String, default fallback: Bool) -> Bool {
        (object(forKey: key) as? Bool) ?? fallback
    }

    func restore(_ target: inout Bool, forKey key: String) {
        if let stored = object(forKey: key) as? Bool { target = stored }
    }
}

enum DSPEnablePersist {
    static func mayWriteEnabled(fromAutoClamp: Bool) -> Bool {
        !fromAutoClamp
    }
}

enum MonitorDeviceRefreshAction: Equatable, Sendable, CaseIterable {
    case none
    case unplug
    case replug
    case preferredAppearHandshake

    init(cCode: Int32) {
        self = policyFromCode(cCode, unknown: .none)
    }
}

struct SettingsManagerResult: Equatable, Sendable {
    var action: SettingsManagerAction
    var removedKeys: [String]
    var didMutate: Bool

    static func noop(_ action: SettingsManagerAction) -> SettingsManagerResult {
        SettingsManagerResult(action: action, removedKeys: [], didMutate: false)
    }
}

extension SettingsManager {
    static func settingsPlan(
        action: SettingsManagerAction,
        uid: String,
        profileKey: String,
        hasTrackIdentity: Bool
    ) -> QuantapSettingsManagerPlan {
        var native = QuantapSettingsManagerPlan(mayApply: 0, storageScopes: 0, sessionEffects: 0)
        quantap_settings_manager_plan(
            settingsActionNativeCode(action),
            uid.isEmpty ? 0 : 1,
            profileKey.isEmpty ? 0 : 1,
            hasTrackIdentity ? 1 : 0,
            &native
        )
        return native
    }

    static func settingsActionNativeCode(_ action: SettingsManagerAction) -> Int32 {
        switch action {
        case .resetListeningDefaults: Int32(quantapSettingsManagerActionResetListeningDefaults)
        case .forgetLocalDAC: Int32(quantapSettingsManagerActionForgetLocalDAC)
        case .forgetAllLocalDACs: Int32(quantapSettingsManagerActionForgetAllLocalDACs)
        case .forgetRemoteRenderer: Int32(quantapSettingsManagerActionForgetRemoteRenderer)
        case .forgetAllRemoteRenderers: Int32(quantapSettingsManagerActionForgetAllRemoteRenderers)
        case .clearTrackSampleRateHistory: Int32(quantapSettingsManagerActionClearTrackSampleRateHistory)
        case .clearCurrentTrackSampleRate: Int32(quantapSettingsManagerActionClearCurrentTrackSampleRate)
        }
    }
}

extension StreamSession {
    static let localDACEndpointByUIDKey = "localDACEndpointByUID"
}

typealias LocalDACEndpointRecord = QuantapLocalDACEndpointRecord

extension QuantapLocalDACEndpointRecord: Equatable, Codable {
    public static func == (lhs: Self, rhs: Self) -> Bool {
        lhs.wireBits == rhs.wireBits && lhs.dspEnabled == rhs.dspEnabled
            && lhs.dspMultiplierMode == rhs.dspMultiplierMode
            && lhs.dspOutputBits == rhs.dspOutputBits && lhs.volumeScalar == rhs.volumeScalar
            && lhs.crossfeedCode == rhs.crossfeedCode
    }

    var wireBits: Int? {
        get { hasWireBits != 0 ? Int(wireBitsValue) : nil }
        set { hasWireBits = newValue == nil ? 0 : 1; wireBitsValue = Int32(newValue ?? 0) }
    }

    var dspEnabled: Bool? {
        get { hasDSPEnabled != 0 ? dspEnabledFlag != 0 : nil }
        set {
            hasDSPEnabled = newValue == nil ? 0 : 1
            dspEnabledFlag = (newValue ?? false) ? 1 : 0
        }
    }

    var dspMultiplierMode: Int? {
        get { hasDSPMultiplierMode != 0 ? Int(dspMultiplierModeValue) : nil }
        set {
            hasDSPMultiplierMode = newValue == nil ? 0 : 1
            dspMultiplierModeValue = Int32(newValue ?? 0)
        }
    }

    var dspOutputBits: Int? {
        get { hasDSPOutputBits != 0 ? Int(dspOutputBitsValue) : nil }
        set {
            hasDSPOutputBits = newValue == nil ? 0 : 1
            dspOutputBitsValue = Int32(newValue ?? 0)
        }
    }

    var volumeScalar: Double? {
        get { hasVolumeScalar != 0 ? volumeScalarValue : nil }
        set { hasVolumeScalar = newValue == nil ? 0 : 1; volumeScalarValue = newValue ?? 0 }
    }

    /// Headphone crossfeed code for this output; nil means never set (restores Off).
    var crossfeedCode: Int? {
        get { hasCrossfeedCode != 0 ? Int(crossfeedCodeValue) : nil }
        set { hasCrossfeedCode = newValue == nil ? 0 : 1; crossfeedCodeValue = Int32(newValue ?? 0) }
    }

    init(
        wireBits: Int? = nil, dspEnabled: Bool? = nil, dspMultiplierMode: Int? = nil,
        dspOutputBits: Int? = nil, volumeScalar: Double? = nil, crossfeedCode: Int? = nil
    ) {
        self.init()
        self.wireBits = wireBits
        self.dspEnabled = dspEnabled
        self.dspMultiplierMode = dspMultiplierMode
        self.dspOutputBits = dspOutputBits
        self.volumeScalar = volumeScalar
        self.crossfeedCode = crossfeedCode
    }

    var isEmpty: Bool {
        wireBits == nil && dspEnabled == nil && dspMultiplierMode == nil
            && dspOutputBits == nil && volumeScalar == nil && crossfeedCode == nil
    }

    enum CodingKeys: String, CodingKey {
        case wireBits, dspEnabled, dspMultiplierMode, dspOutputBits, volumeScalar, crossfeedCode
    }

    public init(from decoder: Decoder) throws {
        let box = try decoder.container(keyedBy: CodingKeys.self)
        try self.init(
            wireBits: box.decodeIfPresent(Int.self, forKey: .wireBits),
            dspEnabled: box.decodeIfPresent(Bool.self, forKey: .dspEnabled),
            dspMultiplierMode: box.decodeIfPresent(Int.self, forKey: .dspMultiplierMode),
            dspOutputBits: box.decodeIfPresent(Int.self, forKey: .dspOutputBits),
            volumeScalar: box.decodeIfPresent(Double.self, forKey: .volumeScalar),
            crossfeedCode: box.decodeIfPresent(Int.self, forKey: .crossfeedCode)
        )
    }

    public func encode(to encoder: Encoder) throws {
        var box = encoder.container(keyedBy: CodingKeys.self)
        try box.encodeIfPresent(wireBits, forKey: .wireBits)
        try box.encodeIfPresent(dspEnabled, forKey: .dspEnabled)
        try box.encodeIfPresent(dspMultiplierMode, forKey: .dspMultiplierMode)
        try box.encodeIfPresent(dspOutputBits, forKey: .dspOutputBits)
        try box.encodeIfPresent(volumeScalar, forKey: .volumeScalar)
        try box.encodeIfPresent(crossfeedCode, forKey: .crossfeedCode)
    }

    private struct DecodedRecordsCache: Sendable {
        var rawData = Data()
        var records: [String: LocalDACEndpointRecord] = [:]
    }

    private static let decodedCache = Mutex(DecodedRecordsCache())

    static func records(from data: Data?) -> [String: LocalDACEndpointRecord] {
        guard let data, !data.isEmpty else { return [:] }
        if let hit = decodedCache.withLock({ $0.rawData == data ? $0.records : nil }) {
            return hit
        }
        let decoded = QuantapJSON.decode([String: LocalDACEndpointRecord].self, from: data) ?? [:]
        decodedCache.withLock {
            $0.rawData = data
            $0.records = decoded
        }
        return decoded
    }

    static func data(from records: [String: LocalDACEndpointRecord]) -> Data {
        QuantapJSON.encode(records) ?? Data()
    }

    private static func mayTouch(uid: String) -> Bool {
        quantap_local_dac_endpoint_store_may_touch(uid.isEmpty ? 0 : 1) != 0
    }

    private static func maySet(uid: String, patch: LocalDACEndpointRecord) -> Bool {
        quantap_local_dac_endpoint_store_may_set(uid.isEmpty ? 0 : 1, patch.isEmpty ? 0 : 1) != 0
    }

    private static func applyPatch(_ row: inout LocalDACEndpointRecord, _ patch: LocalDACEndpointRecord) {
        withUnsafeMutablePointer(to: &row) { rowPtr in
            withUnsafePointer(to: patch) { patchPtr in
                quantap_local_dac_endpoint_record_apply_patch(rowPtr, patchPtr)
            }
        }
    }

    static func record(in records: [String: LocalDACEndpointRecord], uid: String) -> LocalDACEndpointRecord? {
        guard mayTouch(uid: uid) else { return nil }
        return records[uid]
    }

    static func setting(
        _ records: [String: LocalDACEndpointRecord],
        uid: String,
        patch: LocalDACEndpointRecord
    ) -> [String: LocalDACEndpointRecord] {
        guard maySet(uid: uid, patch: patch) else { return records }
        var next = records
        var row = next[uid] ?? LocalDACEndpointRecord()
        applyPatch(&row, patch)
        next[uid] = row
        return next
    }

    static func forget(
        _ records: [String: LocalDACEndpointRecord],
        uid: String
    ) -> [String: LocalDACEndpointRecord] {
        guard mayTouch(uid: uid) else { return records }
        var next = records
        next.removeValue(forKey: uid)
        return next
    }

    static func clearAll(_: [String: LocalDACEndpointRecord] = [:]) -> [String: LocalDACEndpointRecord] {
        [:]
    }

    static func storedDSPEnabled(record: LocalDACEndpointRecord?, global: Bool?) -> Bool {
        DSPIntentTruth.persistedWantOn(userChoseOff: false, global: global, uidEnabled: record?.dspEnabled)
    }
}
