@testable import Quantap
import XCTest

final class SettingsManagerTests: XCTestCase {
    func testActionsAreExhaustive() {
        XCTAssertEqual(Int(quantap_settings_manager_action_count()), SettingsManagerAction.allCases.count)
        XCTAssertEqual(
            SettingsManagerAction.allCases,
            [
                .resetListeningDefaults,
                .forgetLocalDAC,
                .forgetAllLocalDACs,
                .forgetRemoteRenderer,
                .forgetAllRemoteRenderers,
                .clearTrackSampleRateHistory,
                .clearCurrentTrackSampleRate,
            ]
        )
        for action in SettingsManagerAction.allCases {
            XCTAssertFalse(SettingsManager.title(for: action).isEmpty, "\(action)")
            XCTAssertFalse(SettingsManager.help(for: action).isEmpty, "\(action)")
        }
        XCTAssertEqual(SettingsManager.title(for: .clearTrackSampleRateHistory), "Clear track sample-rate history")
        XCTAssertTrue(SettingsManager.help(for: .clearTrackSampleRateHistory).contains("grid hunt"))
        XCTAssertFalse(SettingsManager.help(for: .clearTrackSampleRateHistory).contains("Destroy the tap"))
        XCTAssertTrue(SettingsManager.help(for: .clearTrackSampleRateHistory).contains("Source capture"))
        XCTAssertEqual(SettingsManager.title(for: .clearCurrentTrackSampleRate), "Forget this track's sample rate")
        XCTAssertTrue(SettingsManager.help(for: .clearCurrentTrackSampleRate).contains("track Music is identifying"))
        XCTAssertTrue(SettingsManager.help(for: .clearCurrentTrackSampleRate).contains("Source capture"))
        XCTAssertFalse(SettingsManager.help(for: .clearCurrentTrackSampleRate).contains("Destroy the tap"))
        XCTAssertFalse(SettingsManager.help(for: .clearCurrentTrackSampleRate).contains("TAP"), "end-user chrome: Source not TAP")
    }

    func testNeverClearKeysAreDisjointFromListeningAndDeviceMaps() {
        let clearable = Set(SettingsManager.listeningKeys)
            .union(SettingsManager.dashboardExpandedKeys())
            .union([
                SettingsManager.localDACEndpointKey,
                SettingsManager.volumeModeByUIDKey,
                SettingsManager.selectedMonitorUIDKey,
                SettingsManager.ignoredUnknownDACKey,
                SettingsManager.quietStartUnknownDACKey,
                SettingsManager.ackedUnknownDACKey,
                SettingsManager.rendererProfilesKey,
                SettingsManager.lastRemoteRendererProfileKey,
            ])
        XCTAssertTrue(SettingsManager.neverClearKeys.isDisjoint(with: clearable), "never-clear keys must not appear in clearable sets")
        XCTAssertTrue(SettingsManager.neverClearKeys.contains("quantap.processTap.uuid"))
        XCTAssertTrue(SettingsManager.neverClearKeys.contains("quantap.processTap.aggregateUID"))
    }

    func testResetListeningDefaultsClearsPrefsAndKeepsNeverClear() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        for key in SettingsManager.neverClearKeys {
            defaults.set("keep-\(key)", forKey: key)
        }
        defaults.set(0.5, forKey: "outputVolume")
        defaults.set(true, forKey: "always24BitPipe")
        defaults.set(true, forKey: "always32BitPipe")
        defaults.set(false, forKey: "useTrackSampleRateHistory")
        defaults.set(false, forKey: "gaplessSameRateLenientGrid")
        defaults.set(24, forKey: "dspOutputBits")
        defaults.set("debug-junk", forKey: "dspPhase")
        defaults.set(["outputs", "dsp"], forKey: "dashboardPanelOrder")
        defaults.set(true, forKey: DashboardPanelID.dsp.storageKey)
        defaults.set(Data([1, 2, 3]), forKey: "localDACEndpointByUID")
        defaults.set(["dac": "hardware"], forKey: "outputVolumeModeByUID")

        let result = SettingsManager.apply(.resetListeningDefaults, defaults: defaults)
        XCTAssertEqual(result.action, .resetListeningDefaults)
        XCTAssertTrue(result.didMutate)
        XCTAssertTrue(result.removedKeys.contains("outputVolume"))
        XCTAssertTrue(result.removedKeys.contains("always24BitPipe"))
        XCTAssertTrue(result.removedKeys.contains("always32BitPipe"))
        XCTAssertTrue(result.removedKeys.contains("useTrackSampleRateHistory"))
        XCTAssertTrue(result.removedKeys.contains("gaplessSameRateLenientGrid"))
        XCTAssertTrue(result.removedKeys.contains("dashboardPanelOrder"))
        XCTAssertTrue(result.removedKeys.contains(DashboardPanelID.dsp.storageKey))
        XCTAssertNil(defaults.object(forKey: "outputVolume"))
        XCTAssertNil(defaults.object(forKey: "always24BitPipe"))
        XCTAssertNil(defaults.object(forKey: "always32BitPipe"))
        XCTAssertNil(defaults.object(forKey: "useTrackSampleRateHistory"))
        XCTAssertNil(defaults.object(forKey: "gaplessSameRateLenientGrid"))
        XCTAssertNil(defaults.object(forKey: "dspPhase"))
        XCTAssertNil(defaults.object(forKey: "dashboardPanelOrder"))
        XCTAssertNil(defaults.object(forKey: DashboardPanelID.dsp.storageKey))
        // Endpoint maps are forget scopes, not listening reset.
        XCTAssertNotNil(defaults.data(forKey: "localDACEndpointByUID"))
        XCTAssertNotNil(defaults.dictionary(forKey: "outputVolumeModeByUID"))
        for key in SettingsManager.neverClearKeys {
            XCTAssertEqual(defaults.string(forKey: key), "keep-\(key)", key)
        }

        let again = SettingsManager.apply(.resetListeningDefaults, defaults: defaults)
        XCTAssertFalse(again.didMutate)
        XCTAssertEqual(again.removedKeys, [])
    }

    func testUseTrackSampleRateHistoryListeningKeyDefaultOn() {
        XCTAssertTrue(SettingsManager.listeningKeys.contains("useTrackSampleRateHistory"))
        XCTAssertEqual(SetupClearChrome.useHistoryTitle, "Use track sample-rate history")
        XCTAssertFalse(SetupClearChrome.useHistoryDefault)
        XCTAssertEqual(SetupClearChrome.useHistoryDefault, TrackRateRace.historyEnabledDefault)
        XCTAssertTrue(SetupClearChrome.useHistoryHelp.contains("track-rate.sqlite"))
        XCTAssertTrue(SetupClearChrome.useHistoryHelp.contains("Default off"))
        XCTAssertTrue(SetupClearChrome.useHistoryHelp.contains("empty DB"))
        XCTAssertEqual(SetupClearChrome.useHistoryLiveLabel, "Track-rate history")
        XCTAssertFalse(SetupClearChrome.useHistoryHelp.contains("TAP"))
        XCTAssertFalse(SetupClearChrome.useHistoryTitle.contains("TAP"))
    }

    func testRetiredGaplessLenientGridKeyIsPurgedNotWritten() throws {
        XCTAssertFalse(SettingsManager.listeningKeys.contains("gaplessSameRateLenientGrid"))
        XCTAssertEqual(
            SettingsManager.retiredListeningKeys,
            [
                "srcClearOutWindows",
                "audioPathRealtimeEnabled",
                "gaplessSameRateLenientGrid",
                "gridHuntPostCadenceSettleSamples",
                "gridHuntPostCadenceSettleSamples.44100",
                "gridHuntPostCadenceSettleSamples.48000",
                "gridHuntPostCadenceSettleSamples.88200",
                "gridHuntPostCadenceSettleSamples.96000",
                "gridHuntPostCadenceSettleSamples.176400",
                "gridHuntPostCadenceSettleSamples.192000",
                "dashboardPanelExpanded.diagDSP",
                "dashboardPanelExpanded.diagSpectrum",
                "outputVolumeAllowAboveSafety",
                "spectrumComparePair",
                "spectrumTruePeak",
                "spectrumUnderlay",
                "spectrumHopSource",
            ]
        )
        XCTAssertFalse(SettingsManager.listeningKeys.contains("gridHuntPostCadenceSettleSamples"))
        XCTAssertTrue(Set(SettingsManager.retiredListeningKeys).isDisjoint(with: Set(SettingsManager.listeningKeys)))
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        for key in SettingsManager.retiredListeningKeys {
            defaults.set("stale", forKey: key)
        }
        defaults.set("keep", forKey: "useTrackSampleRateHistory")
        StreamSession.purgeRetiredListeningKeys(in: defaults)
        for key in SettingsManager.retiredListeningKeys {
            XCTAssertNil(defaults.object(forKey: key), key)
        }
        XCTAssertEqual(defaults.string(forKey: "useTrackSampleRateHistory"), "keep")
        StreamSession.purgeRetiredListeningKeys(in: defaults)
        XCTAssertEqual(defaults.string(forKey: "useTrackSampleRateHistory"), "keep")
        let reset = SettingsManager.apply(.resetListeningDefaults, defaults: defaults)
        XCTAssertFalse(reset.removedKeys.contains("gaplessSameRateLenientGrid"))
        for key in SettingsManager.retiredListeningKeys {
            XCTAssertNil(defaults.object(forKey: key), "reset must not write \(key)")
        }
    }

    func testForgetLocalDACEmptyUIDIsNoop() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let rows = LocalDACEndpointRecord.setting([:], uid: "ka3", patch: LocalDACEndpointRecord(wireBits: 24))
        defaults.set(LocalDACEndpointRecord.data(from: rows), forKey: SettingsManager.localDACEndpointKey)
        let result = SettingsManager.apply(.forgetLocalDAC, uid: "", defaults: defaults)
        XCTAssertEqual(result, .noop(.forgetLocalDAC))
        XCTAssertEqual(
            LocalDACEndpointRecord.records(from: defaults.data(forKey: SettingsManager.localDACEndpointKey))["ka3"]?.wireBits,
            24
        )
    }

    func testForgetLocalDACRemovesUIDAcrossStores() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        for key in SettingsManager.neverClearKeys {
            defaults.set(true, forKey: key)
        }
        var rows: [String: LocalDACEndpointRecord] = [:]
        rows = LocalDACEndpointRecord.setting(
            rows, uid: "ka3", patch: LocalDACEndpointRecord(wireBits: 24, dspEnabled: true)
        )
        rows = LocalDACEndpointRecord.setting(
            rows, uid: "ua2", patch: LocalDACEndpointRecord(wireBits: 32)
        )
        defaults.set(LocalDACEndpointRecord.data(from: rows), forKey: SettingsManager.localDACEndpointKey)
        defaults.set(["ka3": "hardware", "ua2": "software"], forKey: SettingsManager.volumeModeByUIDKey)
        defaults.set("ka3", forKey: SettingsManager.selectedMonitorUIDKey)
        defaults.set(["ka3", "ua2"], forKey: SettingsManager.ignoredUnknownDACKey)
        defaults.set(["ka3"], forKey: SettingsManager.quietStartUnknownDACKey)
        defaults.set(["ka3", "other"], forKey: SettingsManager.ackedUnknownDACKey)

        let result = SettingsManager.apply(.forgetLocalDAC, uid: "ka3", defaults: defaults)
        XCTAssertTrue(result.didMutate)
        XCTAssertTrue(result.removedKeys.contains(SettingsManager.localDACEndpointKey))
        XCTAssertTrue(result.removedKeys.contains(SettingsManager.volumeModeByUIDKey))
        XCTAssertTrue(result.removedKeys.contains(SettingsManager.selectedMonitorUIDKey))
        let next = LocalDACEndpointRecord.records(from: defaults.data(forKey: SettingsManager.localDACEndpointKey))
        XCTAssertNil(next["ka3"])
        XCTAssertEqual(next["ua2"]?.wireBits, 32)
        XCTAssertEqual(
            DACVolumeModeStore.strings(from: defaults.dictionary(forKey: SettingsManager.volumeModeByUIDKey)),
            ["ua2": "software"]
        )
        XCTAssertNil(defaults.string(forKey: SettingsManager.selectedMonitorUIDKey))
        XCTAssertEqual(defaults.stringArray(forKey: SettingsManager.ignoredUnknownDACKey), ["ua2"])
        XCTAssertNil(defaults.stringArray(forKey: SettingsManager.quietStartUnknownDACKey))
        XCTAssertEqual(defaults.stringArray(forKey: SettingsManager.ackedUnknownDACKey), ["other"])
        for key in SettingsManager.neverClearKeys {
            XCTAssertEqual(defaults.object(forKey: key) as? Bool, true, key)
        }
    }

    func testForgetAllLocalDACsClearsMaps() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        defaults.set(Data([9]), forKey: SettingsManager.localDACEndpointKey)
        defaults.set(["a": "software"], forKey: SettingsManager.volumeModeByUIDKey)
        defaults.set("a", forKey: SettingsManager.selectedMonitorUIDKey)
        defaults.set(["a"], forKey: SettingsManager.ignoredUnknownDACKey)
        defaults.set(true, forKey: "quantap.processTap.uuid")

        let result = SettingsManager.apply(.forgetAllLocalDACs, defaults: defaults)
        XCTAssertTrue(result.didMutate)
        XCTAssertNil(defaults.object(forKey: SettingsManager.localDACEndpointKey))
        XCTAssertNil(defaults.object(forKey: SettingsManager.volumeModeByUIDKey))
        XCTAssertNil(defaults.object(forKey: SettingsManager.selectedMonitorUIDKey))
        XCTAssertNil(defaults.object(forKey: SettingsManager.ignoredUnknownDACKey))
        XCTAssertEqual(defaults.object(forKey: "quantap.processTap.uuid") as? Bool, true)
    }

    func testForgetRemoteRendererBranches() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        XCTAssertEqual(SettingsManager.apply(.forgetRemoteRenderer, profileKey: "", defaults: defaults), .noop(.forgetRemoteRenderer))

        let profiles: [String: RendererProfile] = [
            "rendu": RendererProfile(key: "rendu", name: "Rendu"),
            "other": RendererProfile(key: "other", name: "Other"),
        ]
        try defaults.set(JSONEncoder().encode(profiles), forKey: SettingsManager.rendererProfilesKey)
        defaults.set("rendu", forKey: SettingsManager.lastRemoteRendererProfileKey)

        let one = SettingsManager.apply(.forgetRemoteRenderer, profileKey: "rendu", defaults: defaults)
        XCTAssertTrue(one.didMutate)
        let decoded = try JSONDecoder().decode(
            [String: RendererProfile].self,
            from: XCTUnwrap(defaults.data(forKey: SettingsManager.rendererProfilesKey))
        )
        XCTAssertNil(decoded["rendu"])
        XCTAssertEqual(decoded["other"]?.name, "Other")
        XCTAssertNil(defaults.string(forKey: SettingsManager.lastRemoteRendererProfileKey))

        let all = SettingsManager.apply(.forgetAllRemoteRenderers, defaults: defaults)
        XCTAssertTrue(all.didMutate)
        XCTAssertNil(defaults.object(forKey: SettingsManager.rendererProfilesKey))
    }
}
