@testable import Quantap
import XCTest

extension SettingsManagerTests {
    func testLocalDACEndpointRecordForgetAndClearAll() {
        var rows = LocalDACEndpointRecord.setting([:], uid: "ka3", patch: LocalDACEndpointRecord(wireBits: 24))
        rows = LocalDACEndpointRecord.setting(
            rows,
            uid: "ua2",
            patch: LocalDACEndpointRecord(wireBits: 32)
        )
        XCTAssertEqual(LocalDACEndpointRecord.forget(rows, uid: ""), rows)
        let one = LocalDACEndpointRecord.forget(rows, uid: "ka3")
        XCTAssertNil(one["ka3"])
        XCTAssertEqual(one["ua2"]?.wireBits, 32)
        XCTAssertEqual(LocalDACEndpointRecord.clearAll(rows), [:])
        XCTAssertEqual(LocalDACEndpointRecord.clearAll([:]), [:])
    }

    func testDACVolumeModeStoreForgetAndClearAll() {
        let modes = ["ka3": "hardware", "ua2": "software"]
        XCTAssertEqual(DACVolumeModeStore.forget(modes, uid: ""), modes)
        XCTAssertEqual(DACVolumeModeStore.forget(modes, uid: "ka3"), ["ua2": "software"])
        XCTAssertEqual(DACVolumeModeStore.clearAll(modes), [:])
    }

    func testClearTrackSampleRateHistoryWipesStoreAndLeavesDefaults() throws {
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
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "clear-me", trackKey: nil))
        XCTAssertTrue(store.remember(id, rate: .hz96000))
        XCTAssertEqual(store.lookup(id), .hz96000)

        let result = SettingsManager.apply(.clearTrackSampleRateHistory, defaults: defaults, trackRateStore: store)
        XCTAssertEqual(result.action, .clearTrackSampleRateHistory)
        XCTAssertTrue(result.didMutate)
        XCTAssertEqual(result.removedKeys, [TrackRateStore.fileName])
        XCTAssertNil(store.lookup(id), "rows wiped")
        XCTAssertEqual(defaults.double(forKey: "outputVolume"), 0.5, "UserDefaults untouched")
        XCTAssertNotNil(defaults.data(forKey: SettingsManager.localDACEndpointKey))
        for key in SettingsManager.neverClearKeys {
            XCTAssertEqual(defaults.string(forKey: key), "keep-\(key)", key)
        }

        let emptyAgain = SettingsManager.apply(.clearTrackSampleRateHistory, defaults: defaults, trackRateStore: store)
        XCTAssertTrue(emptyAgain.didMutate, "empty DB clear still succeeds")
        XCTAssertEqual(emptyAgain.removedKeys, [TrackRateStore.fileName])
        XCTAssertNil(store.lookup(id))
    }

    func testClearTrackSampleRateHistoryMissingFileSucceeds() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let temp = FileManager.default.temporaryDirectory
            .appendingPathComponent("settings-track-rate-miss-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: temp, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: temp) }
        let url = temp.appendingPathComponent(TrackRateStore.fileName)
        XCTAssertFalse(FileManager.default.fileExists(atPath: url.path))
        let store = TrackRateStore(url: url)
        let result = SettingsManager.apply(.clearTrackSampleRateHistory, defaults: defaults, trackRateStore: store)
        XCTAssertTrue(result.didMutate)
        XCTAssertEqual(result.removedKeys, [TrackRateStore.fileName])
        XCTAssertFalse(FileManager.default.fileExists(atPath: url.path), "missing file must not create a DB on clear")
    }

    func testClearCurrentTrackSampleRatePresentAbsentInvalid() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        defaults.set(0.5, forKey: "outputVolume")

        let temp = FileManager.default.temporaryDirectory
            .appendingPathComponent("settings-track-rate-one-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: temp, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: temp) }
        let store = TrackRateStore(url: temp.appendingPathComponent(TrackRateStore.fileName))
        let keep = try XCTUnwrap(TrackRateIdentity.make(persistentID: "keep-me", trackKey: nil))
        let drop = try XCTUnwrap(TrackRateIdentity.make(persistentID: "drop-me", trackKey: nil))
        XCTAssertTrue(store.remember(keep, rate: .hz44100))
        XCTAssertTrue(store.remember(drop, rate: .hz96000))

        let invalid = SettingsManager.apply(
            .clearCurrentTrackSampleRate,
            trackIdentity: nil,
            defaults: defaults,
            trackRateStore: store
        )
        XCTAssertEqual(invalid, .noop(.clearCurrentTrackSampleRate))
        XCTAssertEqual(store.lookup(drop), .hz96000, "nil identity must not wipe rows")

        let present = SettingsManager.apply(
            .clearCurrentTrackSampleRate,
            trackIdentity: drop,
            defaults: defaults,
            trackRateStore: store
        )
        XCTAssertEqual(present.action, .clearCurrentTrackSampleRate)
        XCTAssertTrue(present.didMutate)
        XCTAssertEqual(present.removedKeys, ["\(TrackRateStore.fileName):pid"])
        XCTAssertNil(store.lookup(drop), "current TrackId row removed")
        XCTAssertEqual(store.lookup(keep), .hz44100, "other tracks stay")
        XCTAssertEqual(defaults.double(forKey: "outputVolume"), 0.5)

        let absent = SettingsManager.apply(
            .clearCurrentTrackSampleRate,
            trackIdentity: drop,
            defaults: defaults,
            trackRateStore: store
        )
        XCTAssertTrue(absent.didMutate, "absent row still succeeds")
        XCTAssertEqual(absent.removedKeys, ["\(TrackRateStore.fileName):pid"])
        XCTAssertNil(store.lookup(drop))
        XCTAssertEqual(store.lookup(keep), .hz44100)

        let tk = try XCTUnwrap(
            TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}Song")
        )
        XCTAssertTrue(store.remember(tk, rate: .hz192000))
        let tkClear = SettingsManager.apply(.clearCurrentTrackSampleRate, trackIdentity: tk, defaults: defaults, trackRateStore: store)
        XCTAssertEqual(tkClear.removedKeys, ["\(TrackRateStore.fileName):tk"])
        XCTAssertNil(store.lookup(tk))
        XCTAssertEqual(store.lookup(keep), .hz44100)
    }

    func testClearCurrentTrackSampleRateMissingFileSucceeds() throws {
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
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "ghost", trackKey: nil))
        let result = SettingsManager.apply(.clearCurrentTrackSampleRate, trackIdentity: id, defaults: defaults, trackRateStore: store)
        XCTAssertTrue(result.didMutate)
        XCTAssertEqual(result.removedKeys, ["\(TrackRateStore.fileName):pid"])
        XCTAssertFalse(FileManager.default.fileExists(atPath: url.path), "missing file must not create a DB on single-key remove")
    }

    func testSettingsLiveChromeLinesAndGates() {
        XCTAssertEqual(SettingsManagerChrome.title, "Settings")
        XCTAssertFalse(SettingsManagerChrome.overview.isEmpty)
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
        XCTAssertEqual(lines.count, 11)
        XCTAssertTrue(lines.contains("Music  —"))
        XCTAssertTrue(lines.contains("Source  —"))
        XCTAssertFalse(lines.contains(where: { $0.hasPrefix("TAP  ") }))
        XCTAssertTrue(lines.contains("DSP  Off"))
        XCTAssertTrue(lines.contains("Always-24  Off"))
        XCTAssertTrue(lines.contains("Always-32  Off"))
        XCTAssertTrue(lines.contains("Track-rate history  On"))
        XCTAssertTrue(lines.contains("Volume  Software · 80%"))
        XCTAssertTrue(lines.contains("DAC  —"))
        XCTAssertFalse(SettingsManagerChrome.canForgetCurrentDAC(empty))
        XCTAssertFalse(SettingsManagerChrome.canForgetCurrentRemote(empty))
        XCTAssertFalse(SettingsManagerChrome.canForgetCurrentTrackRate(empty))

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
        XCTAssertTrue(on.contains("Music  44.1 kHz / 24-bit"))
        XCTAssertTrue(on.contains("DSP  On · 4×"))
        XCTAssertTrue(on.contains("Always-24  On"))
        XCTAssertTrue(on.contains("Always-32  Off"))
        XCTAssertTrue(on.contains("Track-rate history  Off"))
        XCTAssertTrue(on.contains("DAC  KA3"))
        XCTAssertTrue(SettingsManagerChrome.canForgetCurrentDAC(live))
        XCTAssertTrue(SettingsManagerChrome.canForgetCurrentRemote(live))
        XCTAssertTrue(SettingsManagerChrome.canForgetCurrentTrackRate(live))
        XCTAssertFalse(
            SettingsManagerChrome.canForgetCurrentDAC(
                SettingsLiveFacts(
                    musicLabel: nil, tapLabel: nil, wireLabel: "Auto", handoffLabel: "Auto",
                    always24: false, always32: false, useTrackSampleRateHistory: true,
                    dspEnabled: false, dspMultiplierLabel: "Auto",
                    volumeModeLabel: "Software", volumePercent: 80, dacName: "x",
                    dacUID: "", outputModeLabel: "Local DAC", remoteProfileKey: "",
                    hasTrackIdentity: false
                )
            )
        )
    }

    static func freshDefaults() throws -> (UserDefaults, String) {
        let suite = "settings-manager-tests.\(UUID().uuidString)"
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defaults.removePersistentDomain(forName: suite)
        return (defaults, suite)
    }
}

extension SettingsManagerTests {
    func testSettingsManagerSessionEffectsUseNativeDoor() {
        let reset = testSettingsManagerPlan(action: .resetListeningDefaults, uid: "", profileKey: "", hasTrackIdentity: false)
        XCTAssertEqual(reset.sessionEffects, Int32(quantapSettingsManagerSessionReloadListeningDefaults))

        let forgetDAC = testSettingsManagerPlan(action: .forgetLocalDAC, uid: "ka3", profileKey: "", hasTrackIdentity: false)
        XCTAssertEqual(forgetDAC.sessionEffects, 0)

        let forgetRemote = testSettingsManagerPlan(
            action: .forgetRemoteRenderer,
            uid: "",
            profileKey: "rendu",
            hasTrackIdentity: false
        )
        XCTAssertEqual(forgetRemote.sessionEffects, Int32(quantapSettingsManagerSessionLoadRendererProfiles))

        let clearAll = testSettingsManagerPlan(action: .clearTrackSampleRateHistory, uid: "", profileKey: "", hasTrackIdentity: false)
        XCTAssertEqual(clearAll.sessionEffects, Int32(quantapSettingsManagerSessionClearGridHuntPendingLock))

        let clearTrackOff = testSettingsManagerPlan(
            action: .clearCurrentTrackSampleRate,
            uid: "",
            profileKey: "",
            hasTrackIdentity: false
        )
        XCTAssertEqual(clearTrackOff.sessionEffects, 0)

        let clearTrackOn = testSettingsManagerPlan(
            action: .clearCurrentTrackSampleRate,
            uid: "",
            profileKey: "",
            hasTrackIdentity: true
        )
        XCTAssertEqual(clearTrackOn.sessionEffects, Int32(quantapSettingsManagerSessionClearGridHuntPendingLock))
    }

    func testEndpointRecordCrossfeedRoundTripsPerOutput() {
        var rows = LocalDACEndpointRecord.setting([:], uid: "hp", patch: LocalDACEndpointRecord(wireBits: 24))
        rows = LocalDACEndpointRecord.setting(rows, uid: "hp", patch: LocalDACEndpointRecord(crossfeedCode: 7))
        rows = LocalDACEndpointRecord.setting(rows, uid: "spk", patch: LocalDACEndpointRecord(wireBits: 32))
        let back = LocalDACEndpointRecord.records(from: LocalDACEndpointRecord.data(from: rows))
        XCTAssertEqual(back["hp"]?.crossfeedCode, 7)
        XCTAssertEqual(back["hp"]?.wireBits, 24)
        XCTAssertNil(back["spk"]?.crossfeedCode)
        XCTAssertEqual(back, rows)
        XCTAssertFalse(LocalDACEndpointRecord(crossfeedCode: 0).isEmpty)
        XCTAssertNotEqual(LocalDACEndpointRecord(crossfeedCode: 1), LocalDACEndpointRecord(crossfeedCode: 2))
    }

    func testEndpointRecordWithoutCrossfeedKeyRestoresOff() throws {
        let old = try XCTUnwrap(#"{"hp":{"wireBits":24,"dspEnabled":true}}"#.data(using: .utf8))
        let rows = LocalDACEndpointRecord.records(from: old)
        XCTAssertNil(rows["hp"]?.crossfeedCode)
        XCTAssertEqual(quantap_crossfeed_restore_code(rows["hp"]?.crossfeedCode == nil ? 0 : 1, 0), 0)
    }

    func testCrossfeedCodeHelpers() {
        XCTAssertEqual(DSPCrossfeedCode.make(preset: 3, bassCentre: true), 7)
        XCTAssertEqual(DSPCrossfeedCode.make(preset: 0, bassCentre: true), 0)
        XCTAssertEqual(DSPCrossfeedCode.preset(6), 2)
        XCTAssertTrue(DSPCrossfeedCode.bassCentre(5))
        XCTAssertFalse(DSPCrossfeedCode.bassCentre(4))
        XCTAssertEqual(DSPCrossfeedCode.presets.map(\.label), ["Off", "Subtle", "Natural", "Wide"])
        XCTAssertEqual(DSPCrossfeedCode.presets.map(\.code), [0, 1, 2, 3])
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
