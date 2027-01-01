@testable import Quantap
import Testing

struct SettingsManagerTests {
    @Test func actionsAreExhaustive() {
        #expect(Int(quantap_settings_manager_action_count()) == SettingsManagerAction.allCases.count)
        #expect(SettingsManagerAction.allCases == [
            .resetListeningDefaults,
            .forgetLocalDAC,
            .forgetAllLocalDACs,
            .forgetRemoteRenderer,
            .forgetAllRemoteRenderers,
            .clearTrackSampleRateHistory,
            .clearCurrentTrackSampleRate,
        ])
        for action in SettingsManagerAction.allCases {
            #expect(!(SettingsManager.title(for: action).isEmpty), "\(action)")
            #expect(!(SettingsManager.help(for: action).isEmpty), "\(action)")
        }
        #expect(SettingsManager.title(for: .clearTrackSampleRateHistory) == "Clear track sample-rate history")
        #expect(SettingsManager.help(for: .clearTrackSampleRateHistory).contains("grid hunt"))
        #expect(!(SettingsManager.help(for: .clearTrackSampleRateHistory).contains("Destroy the tap")))
        #expect(SettingsManager.help(for: .clearTrackSampleRateHistory).contains("Source capture"))
        #expect(SettingsManager.title(for: .clearCurrentTrackSampleRate) == "Forget this track's sample rate")
        #expect(SettingsManager.help(for: .clearCurrentTrackSampleRate).contains("track Music is identifying"))
        #expect(SettingsManager.help(for: .clearCurrentTrackSampleRate).contains("Source capture"))
        #expect(!(SettingsManager.help(for: .clearCurrentTrackSampleRate).contains("Destroy the tap")))
        #expect(!(SettingsManager.help(for: .clearCurrentTrackSampleRate).contains("TAP")), "end-user chrome: Source not TAP")
    }

    @Test func neverClearKeysAreDisjointFromListeningAndDeviceMaps() {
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
        #expect(SettingsManager.neverClearKeys.isDisjoint(with: clearable), "never-clear keys must not appear in clearable sets")
        #expect(SettingsManager.neverClearKeys.contains("quantap.processTap.uuid"))
        #expect(SettingsManager.neverClearKeys.contains("quantap.processTap.aggregateUID"))
    }

    @Test func resetListeningDefaultsClearsPrefsAndKeepsNeverClear() throws {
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
        #expect(result.action == .resetListeningDefaults)
        #expect(result.didMutate)
        #expect(result.removedKeys.contains("outputVolume"))
        #expect(result.removedKeys.contains("always24BitPipe"))
        #expect(result.removedKeys.contains("always32BitPipe"))
        #expect(result.removedKeys.contains("useTrackSampleRateHistory"))
        #expect(result.removedKeys.contains("gaplessSameRateLenientGrid"))
        #expect(result.removedKeys.contains("dashboardPanelOrder"))
        #expect(result.removedKeys.contains(DashboardPanelID.dsp.storageKey))
        #expect(defaults.object(forKey: "outputVolume") == nil)
        #expect(defaults.object(forKey: "always24BitPipe") == nil)
        #expect(defaults.object(forKey: "always32BitPipe") == nil)
        #expect(defaults.object(forKey: "useTrackSampleRateHistory") == nil)
        #expect(defaults.object(forKey: "gaplessSameRateLenientGrid") == nil)
        #expect(defaults.object(forKey: "dspPhase") == nil)
        #expect(defaults.object(forKey: "dashboardPanelOrder") == nil)
        #expect(defaults.object(forKey: DashboardPanelID.dsp.storageKey) == nil)
        // Endpoint maps are forget scopes, not listening reset.
        #expect(defaults.data(forKey: "localDACEndpointByUID") != nil)
        #expect(defaults.dictionary(forKey: "outputVolumeModeByUID") != nil)
        for key in SettingsManager.neverClearKeys {
            #expect(defaults.string(forKey: key) == "keep-\(key)", "\(key)")
        }

        let again = SettingsManager.apply(.resetListeningDefaults, defaults: defaults)
        #expect(!(again.didMutate))
        #expect(again.removedKeys == [])
    }

    @Test func useTrackSampleRateHistoryListeningKeyDefaultOn() {
        #expect(SettingsManager.listeningKeys.contains("useTrackSampleRateHistory"))
        #expect(SetupClearChrome.useHistoryTitle == "Use track sample-rate history")
        #expect(!(SetupClearChrome.useHistoryDefault))
        #expect(SetupClearChrome.useHistoryDefault == TrackRateRace.historyEnabledDefault)
        #expect(SetupClearChrome.useHistoryHelp.contains("confirmed sample rate"))
        #expect(SetupClearChrome.useHistoryHelp.contains("Off by default"))
        #expect(SetupClearChrome.useHistoryHelp.contains("always starts at 44.1"))
        #expect(SetupClearChrome.useHistoryLiveLabel == "Track-rate history")
        #expect(!(SetupClearChrome.useHistoryHelp.contains("TAP")))
        #expect(!(SetupClearChrome.useHistoryTitle.contains("TAP")))
        #expect(SettingsManager.listeningKeys.contains("useAlbumBadgeHuntHint"))
        #expect(SetupClearChrome.useAlbumBadgeTitle == "Hint hunt from album-page badges")
        #expect(SetupClearChrome.useAlbumBadgeDefault)
        #expect(SetupClearChrome.useAlbumBadgeDefault == AlbumBadgeLookup.enabledDefault)
        #expect(SetupClearChrome.useAlbumBadgeHelp.contains("hint only"))
        #expect(SetupClearChrome.useAlbumBadgeHelp.contains("Default on"))
        #expect(SetupClearChrome.useAlbumBadgeHelp.contains("full hunt"))
        #expect(!(SetupClearChrome.useAlbumBadgeHelp.contains("TAP")))
        #expect(!(SetupClearChrome.useAlbumBadgeTitle.contains("TAP")))
    }

    @Test func retiredGaplessLenientGridKeyIsPurgedNotWritten() throws {
        #expect(!(SettingsManager.listeningKeys.contains("gaplessSameRateLenientGrid")))
        #expect(SettingsManager.retiredListeningKeys == [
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
        ])
        #expect(!(SettingsManager.listeningKeys.contains("gridHuntPostCadenceSettleSamples")))
        #expect(Set(SettingsManager.retiredListeningKeys).isDisjoint(with: Set(SettingsManager.listeningKeys)))
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        for key in SettingsManager.retiredListeningKeys {
            defaults.set("stale", forKey: key)
        }
        defaults.set("keep", forKey: "useTrackSampleRateHistory")
        StreamSession.purgeRetiredListeningKeys(in: defaults)
        for key in SettingsManager.retiredListeningKeys {
            #expect(defaults.object(forKey: key) == nil, "\(key)")
        }
        #expect(defaults.string(forKey: "useTrackSampleRateHistory") == "keep")
        StreamSession.purgeRetiredListeningKeys(in: defaults)
        #expect(defaults.string(forKey: "useTrackSampleRateHistory") == "keep")
        let reset = SettingsManager.apply(.resetListeningDefaults, defaults: defaults)
        #expect(!(reset.removedKeys.contains("gaplessSameRateLenientGrid")))
        for key in SettingsManager.retiredListeningKeys {
            #expect(defaults.object(forKey: key) == nil, "reset must not write \(key)")
        }
    }

    @Test func forgetLocalDACEmptyUIDIsNoop() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let rows = LocalDACEndpointRecord.setting([:], uid: "ka3", patch: LocalDACEndpointRecord(wireBits: 24))
        defaults.set(LocalDACEndpointRecord.data(from: rows), forKey: SettingsManager.localDACEndpointKey)
        let result = SettingsManager.apply(.forgetLocalDAC, uid: "", defaults: defaults)
        #expect(result == .noop(.forgetLocalDAC))
        #expect(LocalDACEndpointRecord.records(from: defaults.data(forKey: SettingsManager.localDACEndpointKey))["ka3"]?.wireBits == 24)
    }

    @Test func forgetLocalDACRemovesUIDAcrossStores() throws {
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
        #expect(result.didMutate)
        #expect(result.removedKeys.contains(SettingsManager.localDACEndpointKey))
        #expect(result.removedKeys.contains(SettingsManager.volumeModeByUIDKey))
        #expect(result.removedKeys.contains(SettingsManager.selectedMonitorUIDKey))
        let next = LocalDACEndpointRecord.records(from: defaults.data(forKey: SettingsManager.localDACEndpointKey))
        #expect(next["ka3"] == nil)
        #expect(next["ua2"]?.wireBits == 32)
        #expect(DACVolumeModeStore.strings(from: defaults.dictionary(forKey: SettingsManager.volumeModeByUIDKey)) == ["ua2": "software"])
        #expect(defaults.string(forKey: SettingsManager.selectedMonitorUIDKey) == nil)
        #expect(defaults.stringArray(forKey: SettingsManager.ignoredUnknownDACKey) == ["ua2"])
        #expect(defaults.stringArray(forKey: SettingsManager.quietStartUnknownDACKey) == nil)
        #expect(defaults.stringArray(forKey: SettingsManager.ackedUnknownDACKey) == ["other"])
        for key in SettingsManager.neverClearKeys {
            #expect(defaults.object(forKey: key) as? Bool == true, "\(key)")
        }
    }

    @Test func forgetAllLocalDACsClearsMaps() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        defaults.set(Data([9]), forKey: SettingsManager.localDACEndpointKey)
        defaults.set(["a": "software"], forKey: SettingsManager.volumeModeByUIDKey)
        defaults.set("a", forKey: SettingsManager.selectedMonitorUIDKey)
        defaults.set(["a"], forKey: SettingsManager.ignoredUnknownDACKey)
        defaults.set(true, forKey: "quantap.processTap.uuid")

        let result = SettingsManager.apply(.forgetAllLocalDACs, defaults: defaults)
        #expect(result.didMutate)
        #expect(defaults.object(forKey: SettingsManager.localDACEndpointKey) == nil)
        #expect(defaults.object(forKey: SettingsManager.volumeModeByUIDKey) == nil)
        #expect(defaults.object(forKey: SettingsManager.selectedMonitorUIDKey) == nil)
        #expect(defaults.object(forKey: SettingsManager.ignoredUnknownDACKey) == nil)
        #expect(defaults.object(forKey: "quantap.processTap.uuid") as? Bool == true)
    }

    @Test func forgetRemoteRendererBranches() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        #expect(SettingsManager.apply(.forgetRemoteRenderer, profileKey: "", defaults: defaults) == .noop(.forgetRemoteRenderer))

        let profiles: [String: RendererProfile] = [
            "rendu": RendererProfile(key: "rendu", name: "Rendu"),
            "other": RendererProfile(key: "other", name: "Other"),
        ]
        try defaults.set(JSONEncoder().encode(profiles), forKey: SettingsManager.rendererProfilesKey)
        defaults.set("rendu", forKey: SettingsManager.lastRemoteRendererProfileKey)

        let one = SettingsManager.apply(.forgetRemoteRenderer, profileKey: "rendu", defaults: defaults)
        #expect(one.didMutate)
        let decoded = try JSONDecoder().decode(
            [String: RendererProfile].self,
            from: #require(defaults.data(forKey: SettingsManager.rendererProfilesKey))
        )
        #expect(decoded["rendu"] == nil)
        #expect(decoded["other"]?.name == "Other")
        #expect(defaults.string(forKey: SettingsManager.lastRemoteRendererProfileKey) == nil)

        let all = SettingsManager.apply(.forgetAllRemoteRenderers, defaults: defaults)
        #expect(all.didMutate)
        #expect(defaults.object(forKey: SettingsManager.rendererProfilesKey) == nil)
    }

    @Test func forgetLocalDACRemovesOnlyThatDACsDoPEntry() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let initial = ["ka3": true, "ua2": true]
        defaults.set(DoPStore.data(from: initial), forKey: DoPStore.defaultsKey)

        let result = SettingsManager.apply(.forgetLocalDAC, uid: "ka3", defaults: defaults)
        #expect(result.didMutate)
        #expect(result.removedKeys.contains(DoPStore.defaultsKey))
        #expect(DoPStore.load(from: defaults.data(forKey: DoPStore.defaultsKey)) == ["ua2": true])

        let last = SettingsManager.apply(.forgetLocalDAC, uid: "ua2", defaults: defaults)
        #expect(last.didMutate)
        #expect(last.removedKeys.contains(DoPStore.defaultsKey))
        #expect(defaults.object(forKey: DoPStore.defaultsKey) == nil)
    }

    @Test func forgetLocalDACClearsSavedBinauralCode() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        defaults.set(2, forKey: "quantap.binauralCode.ka3")
        defaults.set(1, forKey: "quantap.binauralCode.ua2")

        let result = SettingsManager.apply(.forgetLocalDAC, uid: "ka3", defaults: defaults)
        #expect(result.didMutate)
        #expect(result.removedKeys.contains("quantap.binauralCode.ka3"))
        #expect(defaults.object(forKey: "quantap.binauralCode.ka3") == nil)
        #expect(defaults.integer(forKey: "quantap.binauralCode.ua2") == 1)

        let all = SettingsManager.apply(.forgetAllLocalDACs, defaults: defaults)
        #expect(all.didMutate)
        #expect(defaults.object(forKey: "quantap.binauralCode.ua2") == nil)
    }

    @Test func forgetAllLocalDACsClearsDoPMap() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        defaults.set(DoPStore.data(from: ["ka3": true, "ua2": false]), forKey: DoPStore.defaultsKey)

        let result = SettingsManager.apply(.forgetAllLocalDACs, defaults: defaults)
        #expect(result.didMutate)
        #expect(result.removedKeys.contains(DoPStore.defaultsKey))
        #expect(defaults.object(forKey: DoPStore.defaultsKey) == nil)
        #expect(DoPStore.load(from: defaults.data(forKey: DoPStore.defaultsKey)).isEmpty)
    }

    @MainActor
    @Test func applySettingsManagerForgetLocalDACAndAllReloadInMemoryDoPMap() {
        let defaults = AppSettingsStore.defaults
        let savedDoP = defaults.object(forKey: DoPStore.defaultsKey)
        let savedLocalDAC = defaults.object(forKey: SettingsManager.localDACEndpointKey)
        let savedVolumeMode = defaults.object(forKey: SettingsManager.volumeModeByUIDKey)
        let savedSelectedUID = defaults.object(forKey: SettingsManager.selectedMonitorUIDKey)
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
            if let savedDoP { defaults.set(savedDoP, forKey: DoPStore.defaultsKey) } else { defaults.removeObject(forKey: DoPStore.defaultsKey) }
            if let savedLocalDAC { defaults.set(savedLocalDAC, forKey: SettingsManager.localDACEndpointKey) } else { defaults.removeObject(forKey: SettingsManager.localDACEndpointKey) }
            if let savedVolumeMode { defaults.set(savedVolumeMode, forKey: SettingsManager.volumeModeByUIDKey) } else { defaults.removeObject(forKey: SettingsManager.volumeModeByUIDKey) }
            if let savedSelectedUID { defaults.set(savedSelectedUID, forKey: SettingsManager.selectedMonitorUIDKey) } else { defaults.removeObject(forKey: SettingsManager.selectedMonitorUIDKey) }
        }

        let uidA = "usb:forget-dop-a-\(UUID().uuidString)"
        let uidB = "usb:forget-dop-b-\(UUID().uuidString)"
        let seeded = [uidA: true, uidB: true]
        defaults.set(DoPStore.data(from: seeded), forKey: DoPStore.defaultsKey)
        session.devices.setDoPEnabledByDACUID(seeded)

        _ = session.applySettingsManager(.forgetLocalDAC, uid: uidA)
        #expect(session.devices.dopEnabledByDACUID[uidA] == nil)
        #expect(session.devices.dopEnabledByDACUID[uidB] == true)
        #expect(DoPStore.load(from: defaults.data(forKey: DoPStore.defaultsKey))[uidA] == nil)

        _ = session.applySettingsManager(.forgetAllLocalDACs)
        #expect(session.devices.dopEnabledByDACUID.isEmpty)
        #expect(DoPStore.load(from: defaults.data(forKey: DoPStore.defaultsKey)).isEmpty)
    }
}
