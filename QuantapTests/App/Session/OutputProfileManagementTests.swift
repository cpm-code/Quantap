import Foundation
@testable import Quantap
import Testing

@Suite(.serialized)
@MainActor
struct OutputProfileManagementTests {
    private func makeIsolatedDefaults() throws -> (UserDefaults, String) {
        let suite = "com.quantap.tests.output-profile-mgmt.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defaults.removePersistentDomain(forName: suite)
        return (defaults, suite)
    }

    @Test func rebindOutputProfileSwitchesScopeDeduplicatesAndClearsStaleActiveBinding() throws {
        let (defaults, suite) = try makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let keyA = OutputProfile.dacEndpointKey(uid: "dac-a")
        let keyB = OutputProfile.dacEndpointKey(uid: "dac-b")
        let sharedExisting = OutputProfile(
            id: UUID(), name: "Studio", endpointKey: nil, dspEnabled: true,
            dspMultiplierMode: .auto, dspConfigID: nil, toneConfigID: nil,
            crossfeedCode: 0, loudnessEnabled: false
        )
        let boundA = OutputProfile(
            id: UUID(), name: "Studio", endpointKey: keyA, dspEnabled: true,
            dspMultiplierMode: .auto, dspConfigID: nil, toneConfigID: nil,
            crossfeedCode: 0, loudnessEnabled: false
        )
        session.dsp.setOutputProfiles([sharedExisting, boundA])
        session.dsp.setActiveOutputProfileByEndpoint([keyA: boundA.id])

        session.rebindOutputProfile(id: boundA.id, toEndpointKey: keyB, defaults: defaults)
        #expect(session.dsp.outputProfiles.first(where: { $0.id == boundA.id })?.endpointKey == keyB)
        #expect(session.dsp.activeOutputProfileByEndpoint[keyA] == nil)

        session.rebindOutputProfile(id: boundA.id, toEndpointKey: nil, defaults: defaults)
        let rebound = try #require(session.dsp.outputProfiles.first(where: { $0.id == boundA.id }))
        #expect(rebound.endpointKey == nil)
        #expect(rebound.name != "Studio")
        #expect(rebound.name.hasPrefix("Studio"))
    }

    @Test func exportAndImportOutputProfilesJSONRoundTripsAndDeduplicates() throws {
        let (defaults, suite) = try makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let original = OutputProfile(
            id: UUID(), name: "Evening", endpointKey: nil, dspEnabled: true,
            dspMultiplierMode: .auto, dspConfigID: nil, toneConfigID: nil,
            crossfeedCode: 2, loudnessEnabled: true
        )
        session.dsp.setOutputProfiles([original])
        let exported = try #require(session.exportOutputProfilesJSON())

        #expect(throws: Error.self) {
            try session.importOutputProfilesJSON(Data("{bad-json".utf8), defaults: defaults)
        }
        #expect(session.dsp.outputProfiles == [original])

        let importedCount = try session.importOutputProfilesJSON(exported, defaults: defaults)
        #expect(importedCount == 1)
        #expect(session.dsp.outputProfiles.count == 2)
        let copy = session.dsp.outputProfiles[1]
        #expect(copy.id != original.id)
        #expect(copy.name != original.name)
        #expect(copy.name.hasPrefix("Evening"))
        #expect(copy.crossfeedCode == 2)
        #expect(copy.loudnessEnabled == true)
    }

    @Test func profileSettingsRegistryDescriptorsAreUniqueAndRoundTrip() throws {
        let descriptors = ProfileSettingsRegistry.extendedDescriptors
        let ids = descriptors.map(\.id)
        #expect(Set(ids).count == ids.count)
        for descriptor in descriptors {
            #expect(!descriptor.id.isEmpty)
            #expect(!descriptor.subArea.isEmpty)
            #expect(!descriptor.label.isEmpty)
        }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let captured = ProfileSettingsRegistry.captureExtended(from: session)
        let data = try JSONEncoder().encode(captured)
        let decoded = try JSONDecoder().decode([String: ProfileSettingValue].self, from: data)
        #expect(decoded == captured)
        #expect(ProfileSettingsRegistry.extendedMatchesLive(decoded, session: session))
        ProfileSettingsRegistry.applyExtended(decoded, to: session)
        #expect(ProfileSettingsRegistry.extendedMatchesLive(decoded, session: session))
    }

    @Test func outputProfileCapturesAppliesAndDetectsModificationAcrossExtendedSettings() throws {
        let (defaults, suite) = try makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let dev = HALAudioDevice(id: 77, name: "Registry DAC", uid: "usb:registry-\(UUID().uuidString)", inputChannels: 0, outputChannels: 2)
        session.lan.setOutputModeState(.localDAC)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(dev.id)
        session.devices.monitorOutputName = dev.name

        let priorGlass = AppSettingsStore.shared.prefersGlassChrome
        defer { AppSettingsStore.shared.prefersGlassChrome = priorGlass }

        session.setReplayGainMode(.album)
        session.setDSDPCMLowPass(.khz50)
        session.setOutputFadeInMs(25)
        AppSettingsStore.shared.prefersGlassChrome = !priorGlass

        let saved = try #require(session.saveCurrentAsOutputProfile(
            name: "Full Snapshot",
            bindToCurrentOutput: true,
            defaults: defaults
        ))
        #expect(saved.extendedSettings != nil)
        #expect(!session.isActiveOutputProfileModified)

        session.setReplayGainMode(.track)
        session.setDSDPCMLowPass(.khz30)
        session.setOutputFadeInMs(5)
        AppSettingsStore.shared.prefersGlassChrome = priorGlass
        #expect(session.isActiveOutputProfileModified)

        session.applyOutputProfile(saved)
        #expect(session.dsp.replayGainMode == .album)
        #expect(session.dsp.dsdPCMLowPass == .khz50)
        #expect(session.outputFadeInMs == 25)
        #expect(AppSettingsStore.shared.prefersGlassChrome == !priorGlass)
        #expect(!session.isActiveOutputProfileModified)
    }

    @Test func legacyOutputProfileWithoutExtendedSettingsDecodesAndMatchesCleanly() throws {
        let id = UUID()
        let legacyJSON = """
        {
          "id": "\(id.uuidString)",
          "name": "Legacy",
          "dspEnabled": false,
          "dspMultiplierMode": 0,
          "crossfeedCode": 0,
          "loudnessEnabled": false
        }
        """
        let decoded = try JSONDecoder().decode(OutputProfile.self, from: Data(legacyJSON.utf8))
        #expect(decoded.id == id)
        #expect(decoded.extendedSettings == nil)

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        #expect(ProfileSettingsRegistry.extendedMatchesLive(decoded.extendedSettings, session: session))
        let rows = ProfileSettingsRegistry.displayRows(for: decoded, session: session)
        #expect(!rows.isEmpty)
    }

    @Test func legacyMinPhaseProfileAndNonApplicableDoPDoNotStickModified() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        // Legacy custom curve encoded before linearPhase defaulted to true, with extended setting false.
        let legacyJSON = """
        {
          "id": "\(UUID().uuidString)",
          "name": "Legacy MinPhase",
          "dspEnabled": true,
          "dspMultiplierMode": 0,
          "toneEnabled": true,
          "customToneCurve": { "on": true, "trimDb": -1.0, "bands": [] },
          "crossfeedCode": 0,
          "loudnessEnabled": false,
          "extendedSettings": {
            "dsp.peq.linearPhase": { "bool": { "_0": false } },
            "outputs.dsd.dop": { "bool": { "_0": true } }
          }
        }
        """
        let profile = try JSONDecoder().decode(OutputProfile.self, from: Data(legacyJSON.utf8))
        #expect(profile.customToneCurve?.linearPhase == true)
        // On a remote renderer, outputs.dsd.dop is non-applicable and must not trigger Modified.
        session.lan.setOutputModeState(.remoteRenderer)
        #expect(ProfileSettingsRegistry.extendedMatchesLive(["outputs.dsd.dop": .bool(true)], session: session))

        var liveCurve = DSPToneCurve(
            on: true,
            trimDb: -1.0,
            bands: [],
            linearPhase: false
        ).clamped(sampleRate: 48_000)
        #expect(liveCurve.linearPhase == false)
        #expect(profile.matchesLive(
            dspEnabled: true,
            dspMultiplierMode: .auto,
            matchedDSPConfigID: nil,
            liveDSPOutputBits: nil,
            matchedToneConfigID: nil,
            toneOn: true,
            toneCurve: liveCurve,
            sampleRate: 48_000,
            customDSP: nil,
            crossfeedCode: 0,
            loudnessEnabled: false
        ))

        // Diverging custom curve values must show differsFromLive == true in Inspector displayRows.
        liveCurve.trimDb = -4.0
        session.dsp.dspTone = liveCurve
        let rows = ProfileSettingsRegistry.displayRows(for: profile, session: session)
        let peqRow = try #require(rows.first { $0.id == "dsp.peq.preset" })
        #expect(peqRow.differsFromLive == true)

        // In .localDAC mode with no monitor selected, outputs.dsd.dop must not apply or trigger Modified.
        session.lan.setOutputModeState(.localDAC)
        session.devices.monitorDevices = []
        session.devices.setSelectedMonitorID(0)
        #expect(session.selectedMonitorUIDString == nil)
        #expect(ProfileSettingsRegistry.extendedMatchesLive(["outputs.dsd.dop": .bool(true)], session: session))

        // coreDisplayRows must clamp custom curves using dsp.toneSampleRate even when inputFormat is nil.
        session.inputFormat = nil
        let clampedRate = session.dsp.toneSampleRate
        #expect(clampedRate > 0)
        var highBandCurve = DSPToneCurve(
            on: true,
            trimDb: 0.0,
            bands: [DSPToneBand(enabled: true, kind: .peak, frequency: clampedRate * 0.8, gainDb: 1.5, q: 1.0)],
            linearPhase: false
        )
        let savedClamped = OutputProfile(
            id: UUID(),
            name: "High Band",
            endpointKey: nil,
            dspEnabled: true,
            dspMultiplierMode: .auto,
            dspConfigID: nil,
            toneConfigID: nil,
            toneEnabled: true,
            customToneCurve: highBandCurve,
            crossfeedCode: 0,
            loudnessEnabled: false
        )
        highBandCurve = highBandCurve.clamped(sampleRate: clampedRate)
        session.dsp.dspTone = highBandCurve
        let toneRows = ProfileSettingsRegistry.displayRows(for: savedClamped, session: session)
        let toneRow = try #require(toneRows.first { $0.id == "dsp.peq.preset" })
        #expect(toneRow.differsFromLive == false)
    }

    @Test func applyMonitorDevicesAndSelectRendererDeferBoundProfileUntilAfterHandshake() async {
        let keys = [
            StreamSession.localDACEndpointByUIDKey,
            StreamSession.isUpsamplingEnabledKey,
            StreamSession.upsampleMultiplierModeKey,
            StreamSession.dspOutputBitsKey,
            StreamSession.outputProfilesKey,
            StreamSession.activeOutputProfileByEndpointKey,
        ]
        let defaults = AppSettingsStore.defaults
        var saved: [String: Any] = [:]
        for key in keys {
            if let value = defaults.object(forKey: key) { saved[key] = value }
        }
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.output.armRendererURITask.cancel()
            session.teardownBag.cancelTask(forKey: "handshakeCaps")
            session.localLibrary.stop()
            session.http.stop()
            for key in keys {
                if let value = saved[key] { defaults.set(value, forKey: key) } else { defaults.removeObject(forKey: key) }
            }
            quantap_source_to_sink_test_clear_slots()
        }

        session.lan.setOutputModeState(.localDAC)
        session.setUpsamplingEnabled(false, persist: false)
        session.setDSPOutputBits(DSPOutputPick.follow.storedInt)

        let hotplugUID = "usb-hotplug-\(UUID().uuidString)"
        let hotplugDAC = HALAudioDevice(id: 901, name: "Hotplug DAC", uid: hotplugUID, inputChannels: 0, outputChannels: 2)
        let dacEndpoint = OutputProfile.dacEndpointKey(uid: hotplugUID)
        let custom24 = OutputProfileCustomDSP(
            filterLength: DSPSincKernel.TapLength.k16,
            phase: .minimum,
            passband: .default,
            allowImaging: false,
            prototype: .default,
            phaseMath: .default,
            hybridSplit: .default,
            convolve: DSPCompatible.clampConvolve(.default, phase: .minimum),
            outputBits: .bits24
        )
        let customFollow = OutputProfileCustomDSP(
            filterLength: DSPSincKernel.TapLength.k16,
            phase: .minimum,
            passband: .default,
            allowImaging: false,
            prototype: .default,
            phaseMath: .default,
            hybridSplit: .default,
            convolve: DSPCompatible.clampConvolve(.default, phase: .minimum),
            outputBits: .follow
        )
        let dacProfile = OutputProfile(
            id: UUID(), name: "Hotplug · 24-bit", endpointKey: dacEndpoint,
            dspEnabled: true, dspMultiplierMode: .times4, dspConfigID: nil,
            dspOutputBits: .bits24, toneConfigID: nil, customDSPConfig: custom24,
            crossfeedCode: 0, loudnessEnabled: false
        )
        let localRendererEndpoint = OutputProfile.rendererEndpointKey(profileKey: DLNARenderer.localRenderer.profileKey)
        let localRendererProfile = OutputProfile(
            id: UUID(), name: "Local Renderer · 2x", endpointKey: localRendererEndpoint,
            dspEnabled: true, dspMultiplierMode: .times2, dspConfigID: nil,
            dspOutputBits: .follow, toneConfigID: nil, customDSPConfig: customFollow,
            crossfeedCode: 0, loudnessEnabled: false
        )
        session.dsp.setOutputProfiles([dacProfile, localRendererProfile])
        session.dsp.setActiveOutputProfileByEndpoint([
            dacEndpoint: dacProfile.id,
            localRendererEndpoint: localRendererProfile.id,
        ])

        session.devices.applyMonitorDevices([hotplugDAC])
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.dspOutputBits == .follow)
        await session.teardownBag.task(forKey: "handshakeCaps")?.value
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.upsampleMultiplierMode == .times4)
        #expect(session.dsp.dspOutputBits == .bits24)
        #expect(session.activeOutputProfile?.id == dacProfile.id)

        session.lan.setOutputModeState(.localRenderer)
        session.lan.selectRenderer(.localRenderer)
        #expect(session.dsp.upsampleMultiplierMode == .times4)
        #expect(session.dsp.dspOutputBits == .bits24)
        await session.output.armRendererURITask.join()
        #expect(session.dsp.upsampleMultiplierMode == .times2)
        #expect(session.dsp.dspOutputBits == .follow)
        #expect(session.activeOutputProfile?.id == localRendererProfile.id)
    }

    @Test func applyMonitorDevicesDuplicateHotplugNotificationPreservesBoundProfileAndModeSwitchAbortsIt() async {
        let keys = [
            StreamSession.localDACEndpointByUIDKey,
            StreamSession.isUpsamplingEnabledKey,
            StreamSession.upsampleMultiplierModeKey,
            StreamSession.dspOutputBitsKey,
            StreamSession.outputProfilesKey,
            StreamSession.activeOutputProfileByEndpointKey,
        ]
        let defaults = AppSettingsStore.defaults
        var saved: [String: Any] = [:]
        for key in keys {
            if let value = defaults.object(forKey: key) { saved[key] = value }
        }
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.output.armRendererURITask.cancel()
            session.teardownBag.cancelTask(forKey: "handshakeCaps")
            session.localLibrary.stop()
            session.http.stop()
            for key in keys {
                if let value = saved[key] { defaults.set(value, forKey: key) } else { defaults.removeObject(forKey: key) }
            }
            quantap_source_to_sink_test_clear_slots()
        }

        session.lan.setOutputModeState(.localDAC)
        session.setUpsamplingEnabled(false, persist: false)
        session.setDSPOutputBits(DSPOutputPick.follow.storedInt)

        let dupUID = "usb-hotplug-dup-\(UUID().uuidString)"
        let dupDAC = HALAudioDevice(id: 902, name: "Dup DAC", uid: dupUID, inputChannels: 0, outputChannels: 2)
        let dupEndpoint = OutputProfile.dacEndpointKey(uid: dupUID)
        let dupProfile = OutputProfile(
            id: UUID(), name: "Dup DAC · 4x", endpointKey: dupEndpoint,
            dspEnabled: true, dspMultiplierMode: .times4, dspConfigID: nil,
            dspOutputBits: .bits24, toneConfigID: nil, crossfeedCode: 0, loudnessEnabled: false
        )
        session.dsp.setOutputProfiles([dupProfile])
        session.dsp.setActiveOutputProfileByEndpoint([dupEndpoint: dupProfile.id])

        // Duplicate CoreAudio hotplug notifications with the same device ID must not drop the bound profile.
        session.devices.applyMonitorDevices([dupDAC])
        session.devices.applyMonitorDevices([dupDAC])
        await session.teardownBag.task(forKey: "handshakeCaps")?.value
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.upsampleMultiplierMode == .times4)
        #expect(session.activeOutputProfile?.id == dupProfile.id)

        // Switching to Remote Renderer while a hotplug handshake is in flight must not apply the DAC profile onto Remote mode.
        let abortUID = "usb-hotplug-abort-\(UUID().uuidString)"
        let abortDAC = HALAudioDevice(id: 903, name: "Abort DAC", uid: abortUID, inputChannels: 0, outputChannels: 2)
        let abortEndpoint = OutputProfile.dacEndpointKey(uid: abortUID)
        let abortProfile = OutputProfile(
            id: UUID(), name: "Abort DAC · 2x", endpointKey: abortEndpoint,
            dspEnabled: true, dspMultiplierMode: .times2, dspConfigID: nil,
            dspOutputBits: .follow, toneConfigID: nil, crossfeedCode: 0, loudnessEnabled: false
        )
        session.setUpsamplingEnabled(false, persist: false)
        session.dsp.setOutputProfiles([abortProfile])
        session.dsp.setActiveOutputProfileByEndpoint([abortEndpoint: abortProfile.id])

        session.devices.applyMonitorDevices([abortDAC])
        session.lan.setOutputModeState(.remoteRenderer)
        await session.teardownBag.task(forKey: "handshakeCaps")?.value
        #expect(!session.dsp.isUpsamplingEnabled)
    }

    @Test func ispHeadroomProfileSettingAndLoudnessBitRoundTrip() throws {
        let defaults = AppSettingsStore.defaults
        let saved = defaults.object(forKey: StreamSession.dspISPHeadroomKey)
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            if let saved { defaults.set(saved, forKey: StreamSession.dspISPHeadroomKey) }
            else { defaults.removeObject(forKey: StreamSession.dspISPHeadroomKey) }
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let ispDesc = try #require(ProfileSettingsRegistry.extendedDescriptors.first(where: { $0.id == "dsp.output.ispHeadroom" }))
        ispDesc.apply(session, .bool(true))
        #expect(session.dsp.dspISPHeadroom)
        #expect(defaults.object(forKey: StreamSession.dspISPHeadroomKey) as? Bool == true)
        #expect(ispDesc.capture(session) == .bool(true))
        #expect(ispDesc.format(session, .bool(true)) == "−3 dB")
        #expect((session.currentLoudnessCode(dspEnabledOverride: true, dopActiveOverride: false) & quantapLoudnessCodeISPHeadroomBit) != 0)
        #expect((session.currentLoudnessCode(dspEnabledOverride: false, dopActiveOverride: false) & quantapLoudnessCodeISPHeadroomBit) == 0)
        #expect((session.currentLoudnessCode(dspEnabledOverride: true, dopActiveOverride: true) & quantapLoudnessCodeISPHeadroomBit) == 0)

        ispDesc.apply(session, .bool(false))
        #expect(!session.dsp.dspISPHeadroom)
        #expect(defaults.object(forKey: StreamSession.dspISPHeadroomKey) as? Bool == false)
        #expect(ispDesc.format(session, .bool(false)) == "Off")

        defaults.set(true, forKey: StreamSession.dspISPHeadroomKey)
        session.restoreDSP(applyBoundProfile: false)
        #expect(session.dsp.dspISPHeadroom)
        defaults.set(false, forKey: StreamSession.dspISPHeadroomKey)
        session.restoreDSP(applyBoundProfile: false)
        #expect(!session.dsp.dspISPHeadroom)

        // Verify DAC volume reboost (+3 dB), slider cap mark, L=1/DoP bypass, and A/B Hold loudness match.
        session.dsp.dspTone.on = false
        session.dsp.dspISPHeadroom = true
        session.setUpsamplingEnabled(true, persist: false)
        session.dsp.setUpsampleMultiplier(16)
        session.localLibrary.isDoPActive = false
        session.volume.unitVolumeDACBumpEnabled = true
        session.volume.outputVolume = 0.5
        session.volume.outputVolumeSafetyPercent = 100
        if case .bumped(let db) = session.volume.unitVolumeDACBumpDecision() {
            #expect(abs(db - 3.0) < 1e-6)
        } else {
            Issue.record("Expected .bumped(3.0) when ISP headroom is active at L=16")
        }
        #expect(session.volume.volumePEQCapChrome.markPercent != nil)

        session.dsp.setUpsampleMultiplier(1)
        #expect(session.volume.unitVolumePEQLowersDb() == 0)
        session.dsp.setUpsampleMultiplier(16)
        session.localLibrary.isDoPActive = true
        #expect(session.volume.unitVolumePEQLowersDb() == 0)
        session.localLibrary.isDoPActive = false

        session.dspAB.abArmed = true
        session.dspAB.abCompareGainDb = 0.0
        session.dspAB.dspABInterpSlot = .bypass
        var liveHold = QuantapSourceToSinkLiveRun()
        session.dspAB.stageSourceToSinkControlAB(&liveHold)
        #expect(abs(liveHold.compareGainDb - -3.0) < 1e-6)

        session.dspAB.dspABInterpSlot = .live
        var liveFIR = QuantapSourceToSinkLiveRun()
        session.dspAB.stageSourceToSinkControlAB(&liveFIR)
        #expect(abs(liveFIR.compareGainDb) < 1e-6)
    }
}
