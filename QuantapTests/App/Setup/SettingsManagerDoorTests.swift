@testable import Quantap
import Testing

extension SettingsManagerTests {
    @Test func localDACEndpointRecordForgetAndClearAll() {
        var rows = LocalDACEndpointRecord.setting([:], uid: "ka3", patch: LocalDACEndpointRecord(wireBits: 24))
        rows = LocalDACEndpointRecord.setting(
            rows,
            uid: "ua2",
            patch: LocalDACEndpointRecord(wireBits: 32)
        )
        #expect(LocalDACEndpointRecord.forget(rows, uid: "") == rows)
        let one = LocalDACEndpointRecord.forget(rows, uid: "ka3")
        #expect(one["ka3"] == nil)
        #expect(one["ua2"]?.wireBits == 32)
        #expect(LocalDACEndpointRecord.clearAll(rows) == [:])
        #expect(LocalDACEndpointRecord.clearAll([:]) == [:])
    }

    @Test func dACVolumeModeStoreForgetAndClearAll() {
        let modes = ["ka3": "hardware", "ua2": "software"]
        #expect(DACVolumeModeStore.forget(modes, uid: "") == modes)
        #expect(DACVolumeModeStore.forget(modes, uid: "ka3") == ["ua2": "software"])
        #expect(DACVolumeModeStore.clearAll(modes) == [:])
    }

    @Test func clearTrackSampleRateHistoryWipesStoreAndLeavesDefaults() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        for key in SettingsManager.neverClearKeys {
            defaults.set("keep-\(key)", forKey: key)
        }
        defaults.set(0.5, forKey: "outputVolume")
        defaults.set(Data([1, 2, 3]), forKey: SettingsManager.localDACEndpointKey)

        let temp = FileManager.default.temporaryDirectory
            .appendingPathComponent("settings-track-rate-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: temp, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: temp) }
        let store = TrackRateStore(url: temp.appendingPathComponent(TrackRateStore.fileName))
        let id = try #require(TrackRateIdentity.make(persistentID: "clear-me", trackKey: nil))
        #expect(store.remember(id, rate: .hz96000))
        #expect(store.lookup(id) == .hz96000)

        let result = SettingsManager.apply(.clearTrackSampleRateHistory, defaults: defaults, trackRateStore: store)
        #expect(result.action == .clearTrackSampleRateHistory)
        #expect(result.didMutate)
        #expect(result.removedKeys == [TrackRateStore.fileName])
        #expect(store.lookup(id) == nil, "rows wiped")
        #expect(defaults.double(forKey: "outputVolume") == 0.5, "UserDefaults untouched")
        #expect(defaults.data(forKey: SettingsManager.localDACEndpointKey) != nil)
        for key in SettingsManager.neverClearKeys {
            #expect(defaults.string(forKey: key) == "keep-\(key)", "\(key)")
        }

        let emptyAgain = SettingsManager.apply(.clearTrackSampleRateHistory, defaults: defaults, trackRateStore: store)
        #expect(emptyAgain.didMutate, "empty DB clear still succeeds")
        #expect(emptyAgain.removedKeys == [TrackRateStore.fileName])
        #expect(store.lookup(id) == nil)
    }

    @Test func clearTrackSampleRateHistoryMissingFileSucceeds() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let temp = FileManager.default.temporaryDirectory
            .appendingPathComponent("settings-track-rate-miss-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: temp, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: temp) }
        let url = temp.appendingPathComponent(TrackRateStore.fileName)
        #expect(!(FileManager.default.fileExists(atPath: url.path)))
        let store = TrackRateStore(url: url)
        let result = SettingsManager.apply(.clearTrackSampleRateHistory, defaults: defaults, trackRateStore: store)
        #expect(result.didMutate)
        #expect(result.removedKeys == [TrackRateStore.fileName])
        #expect(!(FileManager.default.fileExists(atPath: url.path)), "missing file must not create a DB on clear")
    }

    @Test func clearCurrentTrackSampleRatePresentAbsentInvalid() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        defaults.set(0.5, forKey: "outputVolume")

        let temp = FileManager.default.temporaryDirectory
            .appendingPathComponent("settings-track-rate-one-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: temp, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: temp) }
        let store = TrackRateStore(url: temp.appendingPathComponent(TrackRateStore.fileName))
        let keep = try #require(TrackRateIdentity.make(persistentID: "keep-me", trackKey: nil))
        let drop = try #require(TrackRateIdentity.make(persistentID: "drop-me", trackKey: nil))
        #expect(store.remember(keep, rate: .hz44100))
        #expect(store.remember(drop, rate: .hz96000))

        let invalid = SettingsManager.apply(
            .clearCurrentTrackSampleRate,
            trackIdentity: nil,
            defaults: defaults,
            trackRateStore: store
        )
        #expect(invalid == .noop(.clearCurrentTrackSampleRate))
        #expect(store.lookup(drop) == .hz96000, "nil identity must not wipe rows")

        let present = SettingsManager.apply(
            .clearCurrentTrackSampleRate,
            trackIdentity: drop,
            defaults: defaults,
            trackRateStore: store
        )
        #expect(present.action == .clearCurrentTrackSampleRate)
        #expect(present.didMutate)
        #expect(present.removedKeys == ["\(TrackRateStore.fileName):pid"])
        #expect(store.lookup(drop) == nil, "current TrackId row removed")
        #expect(store.lookup(keep) == .hz44100, "other tracks stay")
        #expect(defaults.double(forKey: "outputVolume") == 0.5)

        let absent = SettingsManager.apply(
            .clearCurrentTrackSampleRate,
            trackIdentity: drop,
            defaults: defaults,
            trackRateStore: store
        )
        #expect(absent.didMutate, "absent row still succeeds")
        #expect(absent.removedKeys == ["\(TrackRateStore.fileName):pid"])
        #expect(store.lookup(drop) == nil)
        #expect(store.lookup(keep) == .hz44100)

        let tk = try #require(
            TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}Song")
        )
        #expect(store.remember(tk, rate: .hz192000))
        let tkClear = SettingsManager.apply(.clearCurrentTrackSampleRate, trackIdentity: tk, defaults: defaults, trackRateStore: store)
        #expect(tkClear.removedKeys == ["\(TrackRateStore.fileName):tk"])
        #expect(store.lookup(tk) == nil)
        #expect(store.lookup(keep) == .hz44100)
    }

    @Test func clearCurrentTrackSampleRateMissingFileSucceeds() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let temp = FileManager.default.temporaryDirectory
            .appendingPathComponent(
                "settings-track-rate-one-miss-\(UUID().uuidString)",
                isDirectory: true
            )
        try FileManager.default.createDirectory(at: temp, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: temp) }
        let url = temp.appendingPathComponent(TrackRateStore.fileName)
        let store = TrackRateStore(url: url)
        let id = try #require(TrackRateIdentity.make(persistentID: "ghost", trackKey: nil))
        let result = SettingsManager.apply(.clearCurrentTrackSampleRate, trackIdentity: id, defaults: defaults, trackRateStore: store)
        #expect(result.didMutate)
        #expect(result.removedKeys == ["\(TrackRateStore.fileName):pid"])
        #expect(!(FileManager.default.fileExists(atPath: url.path)), "missing file must not create a DB on single-key remove")
    }

    @Test func settingsLiveChromeLinesAndGates() {
        #expect(SettingsManagerChrome.title == "Settings")
        #expect(!(SettingsManagerChrome.overview.isEmpty))
        let empty = SettingsLiveFacts(
            musicLabel: nil,
            tapLabel: nil,
            wireLabel: "Auto",
            handoffLabel: "Auto",
            always24: false,
            always32: false,
            useTrackSampleRateHistory: true,
            dspEnabled: false,
            dspMultiplierLabel: "Auto",
            volumeModeLabel: "Software",
            volumePercent: 80,
            dacName: nil,
            dacUID: nil,
            outputModeLabel: "Local DAC",
            remoteProfileKey: nil,
            hasTrackIdentity: false
        )
        let lines = SettingsManagerChrome.liveLines(empty)
        #expect(lines.count == 11)
        #expect(lines.contains("Music  —"))
        #expect(lines.contains("Source  —"))
        #expect(!(lines.contains(where: { $0.hasPrefix("TAP  ") })))
        #expect(lines.contains("DSP  Off"))
        #expect(lines.contains("Always-24  Off"))
        #expect(lines.contains("Always-32  Off"))
        #expect(lines.contains("Track-rate history  On"))
        #expect(lines.contains("Volume  Software · 80%"))
        #expect(lines.contains("DAC  —"))
        #expect(!(SettingsManagerChrome.canForgetCurrentDAC(empty)))
        #expect(!(SettingsManagerChrome.canForgetCurrentRemote(empty)))
        #expect(!(SettingsManagerChrome.canForgetCurrentTrackRate(empty)))

        let live = SettingsLiveFacts(
            musicLabel: "44.1 kHz / 24-bit",
            tapLabel: "44.1 kHz / 24-bit",
            wireLabel: "32",
            handoffLabel: "24",
            always24: true,
            always32: false,
            useTrackSampleRateHistory: false,
            dspEnabled: true,
            dspMultiplierLabel: "4×",
            volumeModeLabel: "Hardware",
            volumePercent: 10,
            dacName: "KA3",
            dacUID: "ka3",
            outputModeLabel: "Local DAC",
            remoteProfileKey: "rendu",
            hasTrackIdentity: true
        )
        let on = SettingsManagerChrome.liveLines(live)
        #expect(on.contains("Music  44.1 kHz / 24-bit"))
        #expect(on.contains("DSP  On · 4×"))
        #expect(on.contains("Always-24  On"))
        #expect(on.contains("Always-32  Off"))
        #expect(on.contains("Track-rate history  Off"))
        #expect(on.contains("DAC  KA3"))
        #expect(SettingsManagerChrome.canForgetCurrentDAC(live))
        #expect(SettingsManagerChrome.canForgetCurrentRemote(live))
        #expect(SettingsManagerChrome.canForgetCurrentTrackRate(live))
        #expect(!(SettingsManagerChrome.canForgetCurrentDAC(
            SettingsLiveFacts(
                musicLabel: nil, tapLabel: nil, wireLabel: "Auto", handoffLabel: "Auto",
                always24: false, always32: false, useTrackSampleRateHistory: true,
                dspEnabled: false, dspMultiplierLabel: "Auto",
                volumeModeLabel: "Software", volumePercent: 80, dacName: "x",
                dacUID: "", outputModeLabel: "Local DAC", remoteProfileKey: "",
                hasTrackIdentity: false
            )
        )))
    }

    static func freshDefaults() throws -> (UserDefaults, String) {
        let suite = "settings-manager-tests.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defaults.removePersistentDomain(forName: suite)
        return (defaults, suite)
    }
}

extension SettingsManagerTests {
    @Test func settingsManagerSessionEffectsUseNativeDoor() {
        let reset = testSettingsManagerPlan(action: .resetListeningDefaults, uid: "", profileKey: "", hasTrackIdentity: false)
        #expect(reset.sessionEffects == Int32(quantapSettingsManagerSessionReloadListeningDefaults))

        let forgetDAC = testSettingsManagerPlan(action: .forgetLocalDAC, uid: "ka3", profileKey: "", hasTrackIdentity: false)
        #expect(forgetDAC.sessionEffects == 0)

        let forgetRemote = testSettingsManagerPlan(
            action: .forgetRemoteRenderer,
            uid: "",
            profileKey: "rendu",
            hasTrackIdentity: false
        )
        #expect(forgetRemote.sessionEffects == Int32(quantapSettingsManagerSessionLoadRendererProfiles))

        let clearAll = testSettingsManagerPlan(action: .clearTrackSampleRateHistory, uid: "", profileKey: "", hasTrackIdentity: false)
        #expect(clearAll.sessionEffects == Int32(quantapSettingsManagerSessionClearGridHuntPendingLock))

        let clearTrackOff = testSettingsManagerPlan(
            action: .clearCurrentTrackSampleRate,
            uid: "",
            profileKey: "",
            hasTrackIdentity: false
        )
        #expect(clearTrackOff.sessionEffects == 0)

        let clearTrackOn = testSettingsManagerPlan(
            action: .clearCurrentTrackSampleRate,
            uid: "",
            profileKey: "",
            hasTrackIdentity: true
        )
        #expect(clearTrackOn.sessionEffects == Int32(quantapSettingsManagerSessionClearGridHuntPendingLock))
    }

    @Test func endpointRecordCrossfeedRoundTripsPerOutput() {
        var rows = LocalDACEndpointRecord.setting([:], uid: "hp", patch: LocalDACEndpointRecord(wireBits: 24))
        rows = LocalDACEndpointRecord.setting(rows, uid: "hp", patch: LocalDACEndpointRecord(crossfeedCode: 7))
        rows = LocalDACEndpointRecord.setting(rows, uid: "spk", patch: LocalDACEndpointRecord(wireBits: 32))
        let back = LocalDACEndpointRecord.records(from: LocalDACEndpointRecord.data(from: rows))
        #expect(back["hp"]?.crossfeedCode == 7)
        #expect(back["hp"]?.wireBits == 24)
        #expect(back["spk"]?.crossfeedCode == nil)
        #expect(back == rows)
        #expect(!(LocalDACEndpointRecord(crossfeedCode: 0).isEmpty))
        #expect(LocalDACEndpointRecord(crossfeedCode: 1) != LocalDACEndpointRecord(crossfeedCode: 2))
    }

    @Test func endpointRecordWithoutCrossfeedKeyRestoresOff() throws {
        let old = try #require(#"{"hp":{"wireBits":24,"dspEnabled":true}}"#.data(using: .utf8))
        let rows = LocalDACEndpointRecord.records(from: old)
        #expect(rows["hp"]?.crossfeedCode == nil)
        #expect(quantap_crossfeed_restore_code(rows["hp"]?.crossfeedCode == nil ? 0 : 1, 0) == 0)
    }

    @Test func crossfeedCodeHelpers() {
        #expect(DSPCrossfeedCode.make(preset: 3, bassCentre: true) == 7)
        #expect(DSPCrossfeedCode.make(preset: 0, bassCentre: true) == 0)
        #expect(DSPCrossfeedCode.preset(6) == 2)
        #expect(DSPCrossfeedCode.bassCentre(5))
        #expect(!(DSPCrossfeedCode.bassCentre(4)))
        #expect(DSPCrossfeedCode.presets.map(\.label) == ["Off", "Subtle", "Natural", "Wide"])
        #expect(DSPCrossfeedCode.presets.map(\.code) == [0, 1, 2, 3])
    }
}

private func testSettingsManagerPlan(
    action: SettingsManagerAction,
    uid: String,
    profileKey: String,
    hasTrackIdentity: Bool
) -> QuantapSettingsManagerPlan {
    var native = QuantapSettingsManagerPlan(mayApply: 0, storageScopes: 0, sessionEffects: 0)
    quantap_settings_manager_plan(
        SettingsManager.settingsActionNativeCode(action),
        uid.isEmpty ? 0 : 1,
        profileKey.isEmpty ? 0 : 1,
        hasTrackIdentity ? 1 : 0,
        &native
    )
    return native
}
