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
}
