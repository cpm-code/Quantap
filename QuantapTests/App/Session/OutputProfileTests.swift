import Foundation
@testable import Quantap
import Testing

@Suite(.serialized)
@MainActor
struct OutputProfileTests {
    private func makeIsolatedDefaults() -> (UserDefaults, String) {
        let suite = "com.quantap.tests.output-profiles.\(UUID().uuidString)"
        let defaults = UserDefaults(suiteName: suite)!
        return (defaults, suite)
    }

    @Test func modelRoundTripAndHelpers() {
        #expect(OutputProfile.normalizedName("  FiiO KA3\nSony IER-Z1R  ") == "FiiO KA3 Sony IER-Z1R")
        #expect(OutputProfile.normalizedName(String(repeating: "a", count: 100)).count == OutputProfile.maxNameLength)

        #expect(OutputProfile.suggestedName(
            outputName: "FiiO KA3",
            dspEnabled: false,
            tonePresetName: "Sony IER-Z1R",
            dspPresetName: "MQT"
        ) == "FiiO KA3 · Bit-Perfect")

        #expect(OutputProfile.suggestedName(
            outputName: "FiiO KA3",
            dspEnabled: true,
            tonePresetName: "Sony IER-Z1R · GEQ",
            dspPresetName: "MQT"
        ) == "FiiO KA3 · Sony IER-Z1R · GEQ")

        #expect(OutputProfile.suggestedName(
            outputName: "Living Room",
            dspEnabled: true,
            tonePresetName: nil,
            dspPresetName: "MQT"
        ) == "Living Room · MQT")

        let original = OutputProfile(
            id: UUID(),
            name: "KA3 · IER-Z1R",
            endpointKey: OutputProfile.dacEndpointKey(uid: "USB:KA3"),
            dspEnabled: true,
            dspMultiplierMode: .times16,
            dspConfigID: UUID(),
            toneConfigID: UUID(),
            crossfeedCode: 1,
            loudnessEnabled: true
        )
        let encoded = OutputProfile.encodeList([original])
        #expect(OutputProfile.decodeList(from: encoded) == [original])
        #expect(original.matchesLive(
            dspEnabled: true,
            dspMultiplierMode: .times16,
            matchedDSPConfigID: original.dspConfigID,
            matchedToneConfigID: original.toneConfigID,
            toneOn: true,
            crossfeedCode: 1,
            loudnessEnabled: true
        ))
        #expect(!original.matchesLive(
            dspEnabled: true,
            dspMultiplierMode: .times16,
            matchedDSPConfigID: original.dspConfigID,
            matchedToneConfigID: original.toneConfigID,
            toneOn: false,
            crossfeedCode: 1,
            loudnessEnabled: true
        ))
        #expect(!original.matchesLive(
            dspEnabled: true,
            dspMultiplierMode: .times16,
            matchedDSPConfigID: original.dspConfigID,
            matchedToneConfigID: original.toneConfigID,
            toneOn: true,
            crossfeedCode: 2,
            loudnessEnabled: true
        ))
    }

    @Test func legacyJSONDecodesEffectiveToneEnabled() {
        let id = UUID()
        let toneID = UUID()
        let withTone = """
        [{"id":"\(id.uuidString)","name":"PEQ","dspEnabled":true,"dspMultiplierMode":0,"toneConfigID":"\(toneID.uuidString)","crossfeedCode":0,"loudnessEnabled":false}]
        """
        let decodedWithTone = OutputProfile.decodeList(from: Data(withTone.utf8))
        #expect(decodedWithTone.count == 1)
        #expect(decodedWithTone[0].toneEnabled == nil)
        #expect(decodedWithTone[0].effectiveToneEnabled)

        let withoutTone = """
        [{"id":"\(id.uuidString)","name":"Flat","dspEnabled":true,"dspMultiplierMode":0,"crossfeedCode":0,"loudnessEnabled":false}]
        """
        let decodedWithoutTone = OutputProfile.decodeList(from: Data(withoutTone.utf8))
        #expect(decodedWithoutTone.count == 1)
        #expect(decodedWithoutTone[0].toneEnabled == nil)
        #expect(!decodedWithoutTone[0].effectiveToneEnabled)
    }

    @Test func toneEnabledToggleMarksModifiedAndDisablesPEQOnSwitch() throws {
        let (defaults, suite) = makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let renderer = try DLNARenderer(
            name: "Desk",
            location: #require(URL(string: "http://192.168.1.70:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.70:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:desk-tone-test"
        )
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)

        session.dsp.setIsUpsamplingEnabled(true)
        session.setToneOn(true)
        let peqOnProfile = session.saveCurrentAsOutputProfile(
            name: "Desk · PEQ On",
            bindToCurrentOutput: true,
            defaults: defaults
        )
        #expect(peqOnProfile?.effectiveToneEnabled == true)
        #expect(!session.isActiveOutputProfileModified)

        session.setToneOn(false)
        #expect(session.isActiveOutputProfileModified)

        let peqOffProfile = session.saveCurrentAsOutputProfile(
            name: "Desk · PEQ Off",
            bindToCurrentOutput: true,
            defaults: defaults
        )
        #expect(peqOffProfile?.effectiveToneEnabled == false)
        #expect(!session.isActiveOutputProfileModified)

        session.selectOutputProfile(peqOnProfile, defaults: defaults)
        #expect(session.dsp.dspTone.on)

        session.selectOutputProfile(peqOffProfile, defaults: defaults)
        #expect(!session.dsp.dspTone.on)
    }

    @Test func factoryDSPPresetAndPEQPresetRestore() throws {
        let (defaults, suite) = makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let renderer = try DLNARenderer(
            name: "Studio",
            location: #require(URL(string: "http://192.168.1.71:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.71:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:studio-factory-test"
        )
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)

        let factoryDSP = try #require(DSPUserConfig.factory.first { $0.name == "Linear-phase" })
        let factoryPEQ = try #require(DSPToneUserConfig.factory.first { $0.name == "Headphones" })

        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspPhase = .minimum
        session.setToneOn(false)

        let profile = OutputProfile(
            id: UUID(),
            name: "Studio · Factory",
            endpointKey: session.activeOutputEndpointKey,
            dspEnabled: true,
            dspMultiplierMode: .auto,
            dspConfigID: factoryDSP.id,
            toneConfigID: factoryPEQ.id,
            toneEnabled: true,
            crossfeedCode: 0,
            loudnessEnabled: false
        )
        session.applyOutputProfile(profile)
        #expect(session.dsp.dspPhase == factoryDSP.phase)
        #expect(session.dsp.dspTone.on)
        #expect(session.dsp.dspTone.bands == factoryPEQ.curve.clamped(sampleRate: session.dsp.toneSampleRate).bands)
    }

    @Test func duplicateClonesSavedFieldsAndDeduplicatesNames() throws {
        let (defaults, suite) = makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let renderer = try DLNARenderer(
            name: "Lounge",
            location: #require(URL(string: "http://192.168.1.72:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.72:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:lounge-dup-test"
        )
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)

        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspCrossfeed = 1
        session.dsp.dspLoudnessEnabled = false
        session.setToneOn(true)
        let original = try #require(session.saveCurrentAsOutputProfile(
            name: "Lounge Ref",
            bindToCurrentOutput: true,
            defaults: defaults
        ))

        // Dirty live state before duplicating; clone must reflect the saved profile, not live tweaks.
        session.dsp.dspCrossfeed = 3
        session.dsp.dspLoudnessEnabled = true
        session.setToneOn(false)

        let cloned = try #require(session.duplicateOutputProfile(
            id: original.id,
            as: "lounge ref",
            bindToCurrentOutput: true,
            defaults: defaults
        ))
        #expect(cloned.id != original.id)
        #expect(cloned.name == "lounge ref (2)")
        #expect(cloned.crossfeedCode == 1)
        #expect(cloned.loudnessEnabled == false)
        #expect(cloned.effectiveToneEnabled == true)

        let third = try #require(session.saveCurrentAsOutputProfile(
            name: "Lounge Ref",
            bindToCurrentOutput: true,
            defaults: defaults
        ))
        #expect(third.name == "Lounge Ref (3)")
    }

    @Test func saveRenameUpdateDeleteAndEndpointCleanup() throws {
        let (defaults, suite) = makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let renderer = try DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.40:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.40:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room-profile-test"
        )
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)

        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspCrossfeed = 0
        session.dsp.dspLoudnessEnabled = false

        let saved = session.saveCurrentAsOutputProfile(
            name: "  Living Room · Clean  ",
            bindToCurrentOutput: true,
            defaults: defaults
        )
        #expect(saved != nil)
        #expect(saved?.name == "Living Room · Clean")
        #expect(session.activeOutputProfile?.id == saved?.id)
        #expect(!session.isActiveOutputProfileModified)

        // Modifying live DSP state marks the active profile as modified until updated.
        session.dsp.dspLoudnessEnabled = true
        #expect(session.isActiveOutputProfileModified)

        session.updateActiveOutputProfileFromLive(defaults: defaults)
        #expect(!session.isActiveOutputProfileModified)
        #expect(session.activeOutputProfile?.loudnessEnabled == true)

        if let id = saved?.id {
            session.renameOutputProfile(id: id, to: "Living Room · Evening", defaults: defaults)
            #expect(session.activeOutputProfile?.name == "Living Room · Evening")

            session.loadOutputProfiles(defaults: defaults)
            #expect(session.activeOutputProfile?.name == "Living Room · Evening")

            session.deleteOutputProfile(id: id, defaults: defaults)
            #expect(session.dsp.outputProfiles.isEmpty)
            #expect(session.activeOutputProfile == nil)
        }
    }

    @Test func switchingBetweenMultipleProfilesOnSameEndpoint() throws {
        let (defaults, suite) = makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let renderer = try DLNARenderer(
            name: "Desk AMP",
            location: #require(URL(string: "http://192.168.1.55:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.55:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:desk-amp-test"
        )
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)

        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspCrossfeed = 1
        session.dsp.dspLoudnessEnabled = true
        let iemProfile = session.saveCurrentAsOutputProfile(
            name: "Desk · Sony IER-Z1R",
            bindToCurrentOutput: true,
            defaults: defaults
        )

        session.dsp.setIsUpsamplingEnabled(false)
        session.dsp.dspCrossfeed = 0
        session.dsp.dspLoudnessEnabled = false
        let bitPerfectProfile = session.saveCurrentAsOutputProfile(
            name: "Desk · Bit-Perfect",
            bindToCurrentOutput: true,
            defaults: defaults
        )

        let grouped = session.profilesForActiveOutput()
        #expect(grouped.bound.count == 2)
        #expect(grouped.portable.isEmpty)

        // Switching back to the first profile restores crossfeed, loudness, and DSP on.
        session.selectOutputProfile(iemProfile, defaults: defaults)
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.dspCrossfeed == 1)
        #expect(session.dsp.dspLoudnessEnabled)

        // Switching to the second restores Bit-Perfect and clears crossfeed/loudness.
        session.selectOutputProfile(bitPerfectProfile, defaults: defaults)
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.dspCrossfeed == 0)
        #expect(!session.dsp.dspLoudnessEnabled)
    }

    @Test func portableProfileAppearsAcrossOutputsAndDeletedEndpointFallsBackCleanly() throws {
        let (defaults, suite) = makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let first = try DLNARenderer(
            name: "Room A",
            location: #require(URL(string: "http://192.168.1.61:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.61:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:room-a-test"
        )
        let second = try DLNARenderer(
            name: "Room B",
            location: #require(URL(string: "http://192.168.1.62:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.62:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:room-b-test"
        )

        session.lan.setSelectedRenderer(first)
        session.lan.setOutputModeState(.remoteRenderer)
        session.dsp.setIsUpsamplingEnabled(true)
        let shared = session.saveCurrentAsOutputProfile(
            name: "Shared Warm",
            bindToCurrentOutput: false,
            defaults: defaults
        )
        #expect(shared?.endpointKey == nil)

        session.lan.setSelectedRenderer(second)
        #expect(session.activeOutputProfile == nil)
        let grouped = session.profilesForActiveOutput()
        #expect(grouped.bound.isEmpty)
        #expect(grouped.portable.map(\.id) == [shared?.id].compactMap { $0 })
    }

    @Test func remoteRendererWithoutSelectionDoesNotFallThroughToLocalDAC() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let dev = HALAudioDevice(id: 42, name: "Desk DAC", uid: "usb:desk-dac", inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(42)
        session.devices.monitorOutputName = "Desk DAC"

        session.lan.setSelectedRenderer(nil)
        session.lan.setOutputModeState(.remoteRenderer)

        #expect(session.activeOutputEndpointKey == nil)
        #expect(session.activeOutputDisplayName == "No Renderer")
    }

    @Test func remoteRendererProfileDoesNotClobberLocalDACPrefsWithMonitorEnabled() throws {
        let defaults = AppSettingsStore.defaults
        let savedDACData = defaults.data(forKey: StreamSession.localDACEndpointByUIDKey)
        let savedGlobalDSP = defaults.object(forKey: StreamSession.isUpsamplingEnabledKey)
        defer {
            if let savedDACData {
                defaults.set(savedDACData, forKey: StreamSession.localDACEndpointByUIDKey)
            } else {
                defaults.removeObject(forKey: StreamSession.localDACEndpointByUIDKey)
            }
            if let savedGlobalDSP {
                defaults.set(savedGlobalDSP, forKey: StreamSession.isUpsamplingEnabledKey)
            } else {
                defaults.removeObject(forKey: StreamSession.isUpsamplingEnabledKey)
            }
        }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let dacUID = "usb:isolation-dac-\(UUID().uuidString)"
        let dev = HALAudioDevice(id: 91, name: "Iso DAC", uid: dacUID, inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(91)
        session.lan.setOutputModeState(.localDAC)
        session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspEnabled: false, dspMultiplierMode: 0, crossfeedCode: 0))

        let renderer = try DLNARenderer(
            name: "Remote Box",
            location: #require(URL(string: "http://192.168.1.90:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.90:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:remote-iso-\(UUID().uuidString)"
        )
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(true)
        #expect(!session.usesLocalDACEndpointPrefs)

        let remoteProfile = OutputProfile(
            id: UUID(),
            name: "Remote · DSP",
            endpointKey: OutputProfile.rendererEndpointKey(profileKey: renderer.profileKey),
            dspEnabled: true,
            dspMultiplierMode: .times8,
            dspConfigID: nil,
            toneConfigID: nil,
            toneEnabled: false,
            crossfeedCode: 2,
            loudnessEnabled: false
        )
        session.applyOutputProfile(remoteProfile)

        let records = LocalDACEndpointRecord.records(from: defaults.data(forKey: StreamSession.localDACEndpointByUIDKey))
        let storedDAC = LocalDACEndpointRecord.record(in: records, uid: dacUID)
        #expect(storedDAC?.dspEnabled == false)
        #expect(storedDAC?.dspMultiplierMode == 0)
        #expect(storedDAC?.crossfeedCode == 0)
    }

    @Test func unboundDACRestoresSavedDSPEnabled() {
        let defaults = AppSettingsStore.defaults
        let savedDACData = defaults.data(forKey: StreamSession.localDACEndpointByUIDKey)
        let savedGlobalDSP = defaults.object(forKey: StreamSession.isUpsamplingEnabledKey)
        defer {
            if let savedDACData {
                defaults.set(savedDACData, forKey: StreamSession.localDACEndpointByUIDKey)
            } else {
                defaults.removeObject(forKey: StreamSession.localDACEndpointByUIDKey)
            }
            if let savedGlobalDSP {
                defaults.set(savedGlobalDSP, forKey: StreamSession.isUpsamplingEnabledKey)
            } else {
                defaults.removeObject(forKey: StreamSession.isUpsamplingEnabledKey)
            }
        }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let dacUID = "usb:restore-dac-\(UUID().uuidString)"
        let dev = HALAudioDevice(id: 92, name: "Restore DAC", uid: dacUID, inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(92)
        session.lan.setOutputModeState(.localDAC)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspUserChoseOff = false

        let records = LocalDACEndpointRecord.setting(
            LocalDACEndpointRecord.records(from: defaults.data(forKey: StreamSession.localDACEndpointByUIDKey)),
            uid: dacUID,
            patch: LocalDACEndpointRecord(dspEnabled: false)
        )
        defaults.set(LocalDACEndpointRecord.data(from: records), forKey: StreamSession.localDACEndpointByUIDKey)

        session.syncLocalDACEndpointPrefs()
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.dspUserChoseOff)
        #expect(defaults.object(forKey: StreamSession.isUpsamplingEnabledKey) as? Bool == false)
    }

    @Test func retargetOutputProfilesMigratesEndpointKeys() throws {
        let (defaults, suite) = makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let oldRenderer = try DLNARenderer(
            name: "Bridge",
            location: #require(URL(string: "http://192.168.1.41:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.41:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:bridge-old"
        )
        let newRenderer = try DLNARenderer(
            name: "Bridge",
            location: #require(URL(string: "http://192.168.1.42:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.42:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:bridge-new"
        )
        let oldEndpointKey = OutputProfile.rendererEndpointKey(profileKey: oldRenderer.profileKey)
        let newEndpointKey = OutputProfile.rendererEndpointKey(profileKey: newRenderer.profileKey)

        session.lan.setSelectedRenderer(oldRenderer)
        session.lan.setOutputModeState(.remoteRenderer)
        let saved = try #require(session.saveCurrentAsOutputProfile(
            name: "Bridge Profile",
            bindToCurrentOutput: true,
            defaults: defaults
        ))
        #expect(saved.endpointKey == oldEndpointKey)

        session.retargetOutputProfiles(
            fromEndpointKey: oldEndpointKey,
            toEndpointKey: newEndpointKey,
            defaults: defaults
        )
        #expect(session.dsp.outputProfiles.first(where: { $0.id == saved.id })?.endpointKey == newEndpointKey)
        #expect(session.dsp.activeOutputProfileByEndpoint[oldEndpointKey] == nil)
        #expect(session.dsp.activeOutputProfileByEndpoint[newEndpointKey] == saved.id)
    }

    @Test func customToneCurveIsSavedModifiedDetectedAndRestored() throws {
        let (defaults, suite) = makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let renderer = try DLNARenderer(
            name: "Custom PEQ Room",
            location: #require(URL(string: "http://192.168.1.81:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.81:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:custom-peq-\(UUID().uuidString)"
        )
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)
        session.dsp.setIsUpsamplingEnabled(true)

        var custom = DSPToneCurve.default
        custom.on = true
        custom.trimDb = -3.2
        session.dsp.dspTone = custom

        let saved = try #require(session.saveCurrentAsOutputProfile(
            name: "Custom Curve",
            bindToCurrentOutput: true,
            defaults: defaults
        ))
        #expect(saved.toneConfigID == nil)
        #expect(saved.customToneCurve == custom)
        #expect(!session.isActiveOutputProfileModified)

        session.dsp.dspTone.trimDb = -1.0
        #expect(session.isActiveOutputProfileModified)

        session.applyOutputProfile(saved)
        #expect(abs(session.dsp.dspTone.trimDb - -3.2) < 1e-6)
        #expect(session.dsp.dspTone.on)
    }

    @Test func customConvolutionIRPreservedAcrossProfileSwitch() throws {
        let (defaults, suite) = makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let renderer = try DLNARenderer(
            name: "Conv Room",
            location: #require(URL(string: "http://192.168.1.82:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.82:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:conv-ir-\(UUID().uuidString)"
        )
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)
        session.dsp.setIsUpsamplingEnabled(true)

        let irID = UUID()
        var convCurve = DSPToneCurve.default
        convCurve.on = true
        convCurve.convolution = DSPToneConvolution(
            id: irID, name: "Room IR", fileName: "room.wav",
            fileSampleRate: 48_000, channelCount: 2, tapCountAtFileRate: 1_024
        )
        session.dsp.dspTone = convCurve
        let irProfile = try #require(session.saveCurrentAsOutputProfile(name: "With IR", bindToCurrentOutput: true, defaults: defaults))

        session.dsp.dspTone = .default
        let flatProfile = try #require(session.saveCurrentAsOutputProfile(name: "Flat", bindToCurrentOutput: true, defaults: defaults))

        session.selectOutputProfile(flatProfile, defaults: defaults)
        #expect(session.referencedConvolutionIDs(live: session.dsp.dspTone).contains(irID))

        session.deleteOutputProfile(id: irProfile.id, defaults: defaults)
        #expect(!session.referencedConvolutionIDs(live: session.dsp.dspTone).contains(irID))
    }

    @Test func customDSPConfigSavedModifiedDetectedAndRestored() throws {
        let (defaults, suite) = makeIsolatedDefaults()
        let appDefaults = AppSettingsStore.defaults
        let keys = [
            StreamSession.upsampleFilterLengthKey, StreamSession.dspPhaseKey, StreamSession.dspOutputBitsKey,
            StreamSession.isUpsamplingEnabledKey, StreamSession.upsampleMultiplierModeKey, StreamSession.dspPassbandKey,
            StreamSession.dspAllowImagingKey, StreamSession.dspPrototypeKey, StreamSession.dspPhaseMathKey,
            StreamSession.dspHybridSplitKey, StreamSession.dspConvolveKey, StreamSession.dspSoloDeltaKey,
        ]
        let savedValues = Dictionary(uniqueKeysWithValues: keys.map { ($0, appDefaults.object(forKey: $0)) })
        defer {
            defaults.removePersistentDomain(forName: suite)
            for (key, value) in savedValues {
                if let value { appDefaults.set(value, forKey: key) } else { appDefaults.removeObject(forKey: key) }
            }
        }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let renderer = try DLNARenderer(
            name: "Custom DSP Room",
            location: #require(URL(string: "http://192.168.1.83:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.83:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:custom-dsp-\(UUID().uuidString)"
        )
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.upsampleFilterLength = DSPSincKernel.TapLength.k16
        session.dsp.dspPhase = .minimum
        session.dsp.dspOutputBits = .bits24

        let saved = try #require(session.saveCurrentAsOutputProfile(
            name: "Custom Filter",
            bindToCurrentOutput: true,
            defaults: defaults
        ))
        #expect(saved.dspConfigID == nil)
        #expect(saved.customDSPConfig?.filterLength == DSPSincKernel.TapLength.k16)
        #expect(saved.customDSPConfig?.outputBits == .bits24)
        #expect(!session.isActiveOutputProfileModified)

        session.dsp.upsampleFilterLength = DSPSincKernel.TapLength.k64
        #expect(session.isActiveOutputProfileModified)

        session.dsp.dspPhase = .linear
        session.dsp.dspOutputBits = .follow
        session.applyOutputProfile(saved)
        #expect(session.dsp.upsampleFilterLength == DSPSincKernel.TapLength.k16)
        #expect(session.dsp.dspPhase == .minimum)
        #expect(session.dsp.dspOutputBits == .bits24)
        #expect(!session.isActiveOutputProfileModified)
    }

    @Test func nyquistClampedCustomToneCurveNotMarkedModified() {
        var raw = DSPToneCurve.default
        raw.on = true
        raw.bands[0].frequency = 24_000
        let clamped = raw.clamped(sampleRate: 44_100)
        #expect(clamped.bands[0].frequency < 24_000)

        let profile = OutputProfile(
            id: UUID(), name: "Nyquist Check", endpointKey: nil, dspEnabled: true,
            dspMultiplierMode: .auto, dspConfigID: nil, toneConfigID: nil, toneEnabled: true,
            customToneCurve: raw, crossfeedCode: 0, loudnessEnabled: false
        )
        #expect(profile.matchesLive(
            dspEnabled: true, dspMultiplierMode: .auto, matchedDSPConfigID: nil, matchedToneConfigID: nil,
            toneOn: true, toneCurve: clamped, sampleRate: 44_100, crossfeedCode: 0, loudnessEnabled: false
        ))
        #expect(!profile.matchesLive(
            dspEnabled: true, dspMultiplierMode: .auto, matchedDSPConfigID: nil, matchedToneConfigID: nil,
            toneOn: true, toneCurve: clamped, sampleRate: 0, crossfeedCode: 0, loudnessEnabled: false
        ))
    }

    @Test func profileSettingsRegistryRoundTripsDSDPhaseAndLinearPhasePEQ() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let dsdPhaseDesc = try #require(ProfileSettingsRegistry.extendedDescriptors.first(where: { $0.id == "outputs.dsd.filterPhase" }))
        let linPEQDesc = try #require(ProfileSettingsRegistry.extendedDescriptors.first(where: { $0.id == "dsp.peq.linearPhase" }))

        dsdPhaseDesc.apply(session, .int(DSDPCMFilterPhase.minimum.rawValue))
        #expect(session.dsp.dsdPCMFilterPhase == .minimum)
        #expect(dsdPhaseDesc.capture(session) == .int(DSDPCMFilterPhase.minimum.rawValue))
        #expect(dsdPhaseDesc.format(session, .int(DSDPCMFilterPhase.minimum.rawValue)) == "Minimum-phase")
        dsdPhaseDesc.apply(session, .int(DSDPCMFilterPhase.linear.rawValue))
        #expect(session.dsp.dsdPCMFilterPhase == .linear)
        #expect(dsdPhaseDesc.format(session, .int(DSDPCMFilterPhase.linear.rawValue)) == "Linear-phase")

        #expect(session.dsp.dspTone.linearPhase)
        linPEQDesc.apply(session, .bool(false))
        #expect(!session.dsp.dspTone.linearPhase)
        #expect(linPEQDesc.capture(session) == .bool(false))
        #expect(linPEQDesc.format(session, .bool(false)) == "Min")

        // Undo/redo tracks linear-phase PEQ toggle cleanly.
        session.undoTone()
        #expect(session.dsp.dspTone.linearPhase)
        session.redoTone()
        #expect(!session.dsp.dspTone.linearPhase)

        linPEQDesc.apply(session, .bool(true))
        #expect(session.dsp.dspTone.linearPhase)
        #expect(linPEQDesc.format(session, .bool(true)) == "Linear")
    }
}
