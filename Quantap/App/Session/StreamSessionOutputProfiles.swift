import Foundation

extension StreamSession {
    var activeOutputEndpointKey: String? {
        if lan.outputMode == .remoteRenderer {
            guard let renderer = lan.selectedRenderer, renderer.isRemoteRenderer else { return nil }
            return OutputProfile.rendererEndpointKey(profileKey: renderer.profileKey)
        }
        if lan.outputMode == .localRenderer {
            guard let renderer = lan.selectedRenderer, renderer.isLocalRenderer else { return nil }
            return OutputProfile.rendererEndpointKey(profileKey: renderer.profileKey)
        }
        if let uid = selectedMonitorUIDString, !uid.isEmpty {
            return OutputProfile.dacEndpointKey(uid: uid)
        }
        return nil
    }

    var activeOutputDisplayName: String {
        if lan.outputMode == .remoteRenderer {
            guard let renderer = lan.selectedRenderer, renderer.isRemoteRenderer else { return "No Renderer" }
            return OutputSinkChrome.remoteRendererRowName(renderer.name)
        }
        return OutputSinkChrome.displayName(devices.monitorOutputName)
    }

    var activeOutputProfile: OutputProfile? {
        guard let key = activeOutputEndpointKey,
              let id = dsp.activeOutputProfileByEndpoint[key] else { return nil }
        return dsp.outputProfiles.first { $0.id == id }
    }

    private func currentCustomDSPSnapshot() -> OutputProfileCustomDSP {
        OutputProfileCustomDSP(
            filterLength: DSPSincKernel.TapLength.clamped(dsp.upsampleFilterLength),
            phase: dsp.dspPhase,
            passband: dsp.dspPassband,
            allowImaging: dsp.dspAllowImaging,
            prototype: dsp.dspPrototype,
            phaseMath: dsp.dspPhaseMath,
            hybridSplit: dsp.dspHybridSplit,
            convolve: DSPCompatible.clampConvolve(dsp.dspConvolve, phase: dsp.dspPhase),
            outputBits: dsp.dspOutputBits
        )
    }

    var isActiveOutputProfileModified: Bool {
        guard let profile = activeOutputProfile else { return false }
        return !profile.matchesLive(
            dspEnabled: dsp.isUpsamplingEnabled,
            dspMultiplierMode: dsp.upsampleMultiplierMode,
            matchedDSPConfigID: dsp.matchedDSPUserConfig?.id,
            liveDSPOutputBits: dsp.dspOutputBits,
            matchedToneConfigID: dsp.matchedDSPToneUserConfig?.id,
            toneOn: dsp.dspTone.on,
            toneCurve: dsp.dspTone,
            sampleRate: dsp.toneSampleRate,
            customDSP: currentCustomDSPSnapshot(),
            crossfeedCode: dsp.dspCrossfeed,
            loudnessEnabled: dsp.dspLoudnessEnabled
        ) || !ProfileSettingsRegistry.extendedMatchesLive(profile.extendedSettings, session: self)
    }

    var suggestedOutputProfileName: String {
        let toneName: String? = if dsp.dspTone.on {
            dsp.matchedDSPToneUserConfig?.displayLabelWithKind ?? dsp.dspTone.shortBadge
        } else {
            nil
        }
        return OutputProfile.suggestedName(
            outputName: activeOutputDisplayName,
            dspEnabled: dsp.isUpsamplingEnabled,
            tonePresetName: toneName,
            dspPresetName: dsp.matchedDSPUserConfig?.name
        )
    }

    func profilesForActiveOutput() -> (bound: [OutputProfile], portable: [OutputProfile]) {
        let key = activeOutputEndpointKey
        let bound = dsp.outputProfiles
            .filter { key != nil && $0.endpointKey == key }
            .sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
        let portable = dsp.outputProfiles
            .filter { $0.endpointKey == nil }
            .sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
        return (bound, portable)
    }

    func loadOutputProfiles(defaults: UserDefaults = AppSettingsStore.defaults) {
        let profiles = OutputProfile.decodeList(from: defaults.data(forKey: StreamSession.outputProfilesKey))
        let validIDs = Set(profiles.map(\.id))
        let rawMap = OutputProfile.decodeActiveMap(from: defaults.data(forKey: StreamSession.activeOutputProfileByEndpointKey))
        let filteredMap = rawMap.filter { validIDs.contains($0.value) }
        dsp.setOutputProfiles(profiles)
        dsp.setActiveOutputProfileByEndpoint(filteredMap)
    }

    func persistOutputProfiles(defaults: UserDefaults = AppSettingsStore.defaults) {
        guard !isPreview else { return }
        if let listData = OutputProfile.encodeList(dsp.outputProfiles) {
            defaults.set(listData, forKey: StreamSession.outputProfilesKey)
        }
        if let mapData = OutputProfile.encodeActiveMap(dsp.activeOutputProfileByEndpoint) {
            defaults.set(mapData, forKey: StreamSession.activeOutputProfileByEndpointKey)
        }
    }

    private func deduplicatedOutputProfileName(
        _ rawName: String,
        in profiles: [OutputProfile],
        endpointKey: String?,
        excludingID: UUID? = nil
    ) -> String {
        let base = OutputProfile.normalizedName(rawName)
        guard !base.isEmpty else { return "" }
        let existing = profiles.filter {
            $0.endpointKey == endpointKey && $0.id != excludingID
        }
        func collides(_ candidate: String) -> Bool {
            existing.contains { $0.name.compare(candidate, options: .caseInsensitive) == .orderedSame }
        }
        if !collides(base) {
            return base
        }
        var suffixNumber = 2
        while suffixNumber < 1_000 {
            let suffix = " (\(suffixNumber))"
            let maxBase = max(0, OutputProfile.maxNameLength - suffix.count)
            let clipped = String(base.prefix(maxBase)).trimmingCharacters(in: .whitespaces)
            let candidate = "\(clipped)\(suffix)"
            if !collides(candidate) {
                return candidate
            }
            suffixNumber += 1
        }
        return base
    }

    @discardableResult
    func saveCurrentAsOutputProfile(
        name rawName: String,
        bindToCurrentOutput: Bool = true,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) -> OutputProfile? {
        let endpointKey = bindToCurrentOutput ? activeOutputEndpointKey : nil
        let name = deduplicatedOutputProfileName(rawName, in: dsp.outputProfiles, endpointKey: endpointKey)
        guard !name.isEmpty else { return nil }
        let matchedDSPID = dsp.matchedDSPUserConfig?.id
        let matchedToneID = dsp.matchedDSPToneUserConfig?.id
        let profile = OutputProfile(
            id: UUID(),
            name: name,
            endpointKey: endpointKey,
            dspEnabled: dsp.isUpsamplingEnabled,
            dspMultiplierMode: dsp.upsampleMultiplierMode,
            dspConfigID: matchedDSPID,
            dspOutputBits: dsp.isUpsamplingEnabled ? dsp.dspOutputBits : nil,
            toneConfigID: matchedToneID,
            toneEnabled: dsp.dspTone.on,
            customToneCurve: (matchedToneID == nil && dsp.dspTone.on) ? dsp.dspTone : nil,
            customDSPConfig: (matchedDSPID == nil && dsp.isUpsamplingEnabled) ? currentCustomDSPSnapshot() : nil,
            crossfeedCode: dsp.dspCrossfeed,
            loudnessEnabled: dsp.dspLoudnessEnabled,
            extendedSettings: ProfileSettingsRegistry.captureExtended(from: self)
        )
        var list = dsp.outputProfiles
        list.append(profile)
        dsp.setOutputProfiles(list)
        if let currentKey = activeOutputEndpointKey {
            var map = dsp.activeOutputProfileByEndpoint
            map[currentKey] = profile.id
            dsp.setActiveOutputProfileByEndpoint(map)
        }
        persistOutputProfiles(defaults: defaults)
        return profile
    }

    @discardableResult
    func duplicateOutputProfile(
        id: UUID,
        as rawName: String,
        bindToCurrentOutput: Bool = true,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) -> OutputProfile? {
        guard let source = dsp.outputProfiles.first(where: { $0.id == id }) else { return nil }
        let endpointKey = bindToCurrentOutput ? activeOutputEndpointKey : nil
        let name = deduplicatedOutputProfileName(rawName, in: dsp.outputProfiles, endpointKey: endpointKey)
        guard !name.isEmpty else { return nil }
        let clone = OutputProfile(
            id: UUID(),
            name: name,
            endpointKey: endpointKey,
            dspEnabled: source.dspEnabled,
            dspMultiplierMode: source.dspMultiplierMode,
            dspConfigID: source.dspConfigID,
            dspOutputBits: source.dspOutputBits,
            toneConfigID: source.toneConfigID,
            toneEnabled: source.effectiveToneEnabled,
            customToneCurve: source.customToneCurve,
            customDSPConfig: source.customDSPConfig,
            crossfeedCode: source.crossfeedCode,
            loudnessEnabled: source.loudnessEnabled,
            extendedSettings: source.extendedSettings
        )
        var list = dsp.outputProfiles
        list.append(clone)
        dsp.setOutputProfiles(list)
        persistOutputProfiles(defaults: defaults)
        return clone
    }

    func selectOutputProfile(
        _ profile: OutputProfile?,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) {
        guard !BitExactChrome.locksInteractiveSettings(diagnostics.bitExactDiagnosticActive), let key = activeOutputEndpointKey else { return }
        if let profile, !dsp.outputProfiles.contains(where: { $0.id == profile.id }) {
            return
        }
        var map = dsp.activeOutputProfileByEndpoint
        map[key] = profile?.id
        dsp.setActiveOutputProfileByEndpoint(map)
        persistOutputProfiles(defaults: defaults)
        if let profile {
            applyOutputProfile(profile)
        }
    }

    func updateActiveOutputProfileFromLive(defaults: UserDefaults = AppSettingsStore.defaults) {
        guard let active = activeOutputProfile,
              let idx = dsp.outputProfiles.firstIndex(where: { $0.id == active.id }) else { return }
        var list = dsp.outputProfiles
        let matchedDSPID = dsp.matchedDSPUserConfig?.id
        let matchedToneID = dsp.matchedDSPToneUserConfig?.id
        let previousConvID = list[idx].customToneCurve?.convolution?.id
        let nextCustomTone = (matchedToneID == nil && dsp.dspTone.on) ? dsp.dspTone : nil
        list[idx].dspEnabled = dsp.isUpsamplingEnabled
        list[idx].dspMultiplierMode = dsp.upsampleMultiplierMode
        list[idx].dspConfigID = matchedDSPID
        list[idx].dspOutputBits = dsp.isUpsamplingEnabled ? dsp.dspOutputBits : nil
        list[idx].toneConfigID = matchedToneID
        list[idx].toneEnabled = dsp.dspTone.on
        list[idx].customToneCurve = nextCustomTone
        list[idx].customDSPConfig = (matchedDSPID == nil && dsp.isUpsamplingEnabled) ? currentCustomDSPSnapshot() : nil
        list[idx].crossfeedCode = dsp.dspCrossfeed
        list[idx].loudnessEnabled = dsp.dspLoudnessEnabled
        list[idx].extendedSettings = ProfileSettingsRegistry.captureExtended(from: self)
        dsp.setOutputProfiles(list)
        persistOutputProfiles(defaults: defaults)
        if let previousConvID, previousConvID != nextCustomTone?.convolution?.id {
            releaseConvolutionIfOrphaned(id: previousConvID)
        }
    }

    func renameOutputProfile(
        id: UUID,
        to rawName: String,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) {
        guard let idx = dsp.outputProfiles.firstIndex(where: { $0.id == id }) else { return }
        let name = deduplicatedOutputProfileName(
            rawName,
            in: dsp.outputProfiles,
            endpointKey: dsp.outputProfiles[idx].endpointKey,
            excludingID: id
        )
        guard !name.isEmpty else { return }
        var list = dsp.outputProfiles
        list[idx].name = name
        dsp.setOutputProfiles(list)
        persistOutputProfiles(defaults: defaults)
    }

    func deleteOutputProfile(
        id: UUID,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) {
        var list = dsp.outputProfiles
        let removedConvID = list.first(where: { $0.id == id })?.customToneCurve?.convolution?.id
        let oldCount = list.count
        list.removeAll { $0.id == id }
        guard list.count != oldCount else { return }
        dsp.setOutputProfiles(list)
        var map = dsp.activeOutputProfileByEndpoint
        map = map.filter { $0.value != id }
        dsp.setActiveOutputProfileByEndpoint(map)
        persistOutputProfiles(defaults: defaults)
        if let removedConvID {
            releaseConvolutionIfOrphaned(id: removedConvID)
        }
    }

    func rebindOutputProfile(
        id: UUID,
        toEndpointKey endpointKey: String?,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) {
        guard let idx = dsp.outputProfiles.firstIndex(where: { $0.id == id }) else { return }
        let previousKey = dsp.outputProfiles[idx].endpointKey
        guard previousKey != endpointKey else { return }
        var list = dsp.outputProfiles
        list[idx].endpointKey = endpointKey
        list[idx].name = deduplicatedOutputProfileName(
            list[idx].name,
            in: list,
            endpointKey: endpointKey,
            excludingID: id
        )
        var map = dsp.activeOutputProfileByEndpoint
        if let oldKey = previousKey, map[oldKey] == id {
            map.removeValue(forKey: oldKey)
        } else if endpointKey != nil {
            map = map.filter { $0.key == endpointKey || $0.value != id }
        }
        dsp.setOutputProfiles(list)
        dsp.setActiveOutputProfileByEndpoint(map)
        persistOutputProfiles(defaults: defaults)
    }

    func exportOutputProfilesJSON() -> Data? {
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        return try? encoder.encode(dsp.outputProfiles)
    }

    func importOutputProfilesJSON(
        _ data: Data,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) throws -> Int {
        let decoded = try JSONDecoder().decode([OutputProfile].self, from: data)
        var list = dsp.outputProfiles
        var existingIDs = Set(list.map(\.id))
        var importedCount = 0
        for var item in decoded {
            if existingIDs.contains(item.id) {
                item.id = UUID()
            }
            let deduped = deduplicatedOutputProfileName(
                item.name,
                in: list,
                endpointKey: item.endpointKey
            )
            guard !deduped.isEmpty else { continue }
            item.name = deduped
            list.append(item)
            existingIDs.insert(item.id)
            importedCount += 1
        }
        if importedCount > 0 {
            dsp.setOutputProfiles(list)
            persistOutputProfiles(defaults: defaults)
        }
        return importedCount
    }

    func retargetOutputProfiles(
        fromEndpointKey oldKey: String,
        toEndpointKey newKey: String,
        defaults: UserDefaults = AppSettingsStore.defaults
    ) {
        guard oldKey != newKey else { return }
        var changed = false
        var list = dsp.outputProfiles
        for idx in list.indices where list[idx].endpointKey == oldKey {
            list[idx].endpointKey = newKey
            list[idx].name = deduplicatedOutputProfileName(
                list[idx].name,
                in: list,
                endpointKey: newKey,
                excludingID: list[idx].id
            )
            changed = true
        }
        var map = dsp.activeOutputProfileByEndpoint
        if let activeID = map.removeValue(forKey: oldKey) {
            if map[newKey] == nil {
                map[newKey] = activeID
            }
            changed = true
        }
        guard changed else { return }
        dsp.setOutputProfiles(list)
        dsp.setActiveOutputProfileByEndpoint(map)
        persistOutputProfiles(defaults: defaults)
    }

    func applySavedOutputProfileIfBound() {
        guard let profile = activeOutputProfile else { return }
        applyOutputProfile(profile)
    }

    func applyOutputProfile(_ profile: OutputProfile) {
        guard !dsp.applyingOutputProfile,
              !BitExactChrome.locksInteractiveSettings(diagnostics.bitExactDiagnosticActive) else { return }
        dsp.applyingOutputProfile = true
        defer { dsp.applyingOutputProfile = false }

        if let dspID = profile.dspConfigID, let config = dspConfig(id: dspID) {
            dsp.applyDSPUserConfig(config)
        } else if let customDSP = profile.customDSPConfig {
            let synthetic = DSPUserConfig(
                id: profile.id,
                name: profile.name,
                isUpsamplingEnabled: profile.dspEnabled,
                upsampleMultiplierMode: profile.dspMultiplierMode,
                taps: customDSP.filterLength,
                phase: customDSP.phase,
                passband: customDSP.passband,
                allowImaging: customDSP.allowImaging,
                prototype: customDSP.prototype,
                phaseMath: customDSP.phaseMath,
                hybridSplit: customDSP.hybridSplit,
                convolve: customDSP.convolve
            )
            dsp.applyDSPUserConfig(synthetic)
        }
        let targetOutputBits = profile.dspOutputBits ?? profile.customDSPConfig?.outputBits
        if let bits = targetOutputBits, dsp.dspOutputBits != bits {
            setDSPOutputBits(bits.storedInt)
        }
        if let toneID = profile.toneConfigID, let tone = peqConfig(id: toneID) {
            applyDSPToneUserConfig(tone)
        } else if let customCurve = profile.customToneCurve {
            let previousConvID = dsp.dspTone.convolution?.id
            let next = customCurve.clamped(sampleRate: dsp.toneSampleRate)
            let changed = dsp.dspTone != next
            if changed {
                dsp.dspTone = next
                dsp.toneSoloBandIndex = nil
                if let previousConvID, previousConvID != next.convolution?.id {
                    releaseConvolutionIfOrphaned(id: previousConvID, live: next)
                }
                pushToneLive()
            }
            if let abPresetID = dspAB.dspABPEQPresetID,
               let abPreset = peqConfig(id: abPresetID),
               abPreset.curve.clamped(sampleRate: dsp.toneSampleRate) == next {
                if dspAB.dspABPEQSlot == .preset {
                    dspAB.dspABPEQSlot = .live
                }
                dspAB.dspABPEQPresetID = nil
                syncDSPABCompareAfterLiveChange()
            } else if changed, dspAB.abArmed {
                syncDSPABCompareAfterLiveChange()
            }
        }
        setToneOn(profile.effectiveToneEnabled)

        // Persist endpoint intent even when live values already match so handshake/restore cannot revert the bound profile.
        if lan.outputMode != .remoteRenderer {
            persistLocalDACEndpointPrefs(LocalDACEndpointRecord(
                dspEnabled: profile.dspEnabled,
                dspMultiplierMode: Int(profile.dspMultiplierMode.rawValue),
                dspOutputBits: targetOutputBits?.storedInt,
                crossfeedCode: Int(profile.crossfeedCode)
            ))
        }
        lan.updateSelectedRemoteRendererProfile {
            $0.dspEnabled = profile.dspEnabled
            $0.dspMultiplierMode = profile.dspMultiplierMode
            if let bits = targetOutputBits {
                $0.dspOutputBits = bits.storedInt
            }
        }

        if dsp.upsampleMultiplierMode != profile.dspMultiplierMode {
            setUpsampleMultiplierMode(profile.dspMultiplierMode)
        }
        dsp.dspUserChoseOff = !profile.dspEnabled
        if !isPreview {
            AppSettingsStore.defaults.set(profile.dspEnabled, forKey: StreamSession.isUpsamplingEnabledKey)
        }
        if dsp.isUpsamplingEnabled != profile.dspEnabled {
            setUpsamplingEnabled(profile.dspEnabled)
        }
        setDSPCrossfeed(profile.crossfeedCode)
        if profile.extendedSettings?["dsp.binaural.code"] == nil {
            setDSPBinaural(0)
        }
        setDSPLoudness(enabled: profile.loudnessEnabled)
        ProfileSettingsRegistry.applyExtended(profile.extendedSettings, to: self)
    }
}
