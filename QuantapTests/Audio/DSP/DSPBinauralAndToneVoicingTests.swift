import Foundation
@testable import Quantap
import Testing

struct DSPBinauralAndToneVoicingTests {
    @Test func binauralCodeRoundTripsAndClamps() {
        for preset in Int32(1)...Int32(3) {
            for refl in [false, true] {
                let code = DSPBinauralCode.make(preset: preset, earlyReflections: refl)
                #expect(DSPBinauralCode.preset(code) == preset)
                #expect(DSPBinauralCode.earlyReflections(code) == refl)
            }
        }
        let offWithRefl = DSPBinauralCode.make(preset: 0, earlyReflections: true)
        #expect(offWithRefl == 0)
        #expect(DSPBinauralCode.preset(offWithRefl) == 0)
        #expect(!DSPBinauralCode.earlyReflections(offWithRefl))
    }

    @Test func toneVoicingCodableBackwardsCompatibleAndNonDestructive() throws {
        // Legacy JSON without tiltDb/bassDb/trebleDb decodes cleanly to 0.
        let legacyJSON = #"{"on":true,"trimDb":-2.5,"bands":[],"linearPhase":true}"#
        let decoded = try JSONDecoder().decode(DSPToneCurve.self, from: Data(legacyJSON.utf8))
        #expect(decoded.on)
        #expect(decoded.trimDb == -2.5)
        #expect(decoded.tiltDb == 0)
        #expect(decoded.bassDb == 0)
        #expect(decoded.trebleDb == 0)
        #expect(!decoded.hasVoicing)

        // Layering voicing on an OPRA-style curve preserves base shape and round-trips through Codable.
        var base = DSPToneCurve.default
        base.on = true
        base.trimDb = -4.0
        base.bands[0].gainDb = -2.0
        var voiced = base
        voiced.tiltDb = 2.0
        voiced.bassDb = 3.5
        voiced.trebleDb = -1.5

        #expect(voiced.hasVoicing)
        #expect(voiced.isShaping)
        #expect(voiced.matchesBaseShape(of: base))
        #expect(!voiced.matchesShape(of: base))

        let encoded = try JSONEncoder().encode(voiced)
        let roundTripped = try JSONDecoder().decode(DSPToneCurve.self, from: encoded)
        #expect(roundTripped == voiced)

        // Magnitude response reflects voicing on top of base curve.
        let baseLow = DSPToneResponse.magnitudeDb(base, sampleRate: 48_000, atHz: 40)
        let voicedLow = DSPToneResponse.magnitudeDb(voiced, sampleRate: 48_000, atHz: 40)
        #expect(voicedLow > baseLow + 1.5)

        // Flattening clears voicing too.
        let flat = voiced.flattened()
        #expect(!flat.hasVoicing)
        #expect(flat.tiltDb == 0)
        #expect(flat.bassDb == 0)
        #expect(flat.trebleDb == 0)
    }

    @Test func voicingOnlyCurveIsShaping() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.tiltDb = -3.0
        #expect(curve.hasVoicing)
        #expect(curve.isShaping)
        let low = DSPToneResponse.magnitudeDb(curve, sampleRate: 48_000, atHz: 50)
        let mid = DSPToneResponse.magnitudeDb(curve, sampleRate: 48_000, atHz: 1_000)
        let high = DSPToneResponse.magnitudeDb(curve, sampleRate: 48_000, atHz: 12_000)
        #expect(low > 1.0)
        #expect(abs(mid) < 0.1)
        #expect(high < -1.0)
    }

    @MainActor
    @Test func sessionBinauralAndCrossfeedAreMutuallyExclusive() {
        let session = StreamSession(preview: .idle)
        session.setDSPCrossfeed(preset: 2, bassCentre: false)
        #expect(session.dsp.dspCrossfeed == 2)
        #expect(session.dsp.dspBinaural == 0)

        session.setDSPBinaural(preset: 1, earlyReflections: true)
        #expect(session.dsp.dspBinaural == 5)
        #expect(session.dsp.dspCrossfeed == 0)

        session.setDSPCrossfeed(preset: 1, bassCentre: true)
        #expect(session.dsp.dspCrossfeed == 5)
        #expect(session.dsp.dspBinaural == 0)
    }

    @MainActor
    @Test func sessionVoicingPreservesMatchedOPRAPresetAndResetsCleanly() throws {
        let session = StreamSession(preview: .idle)
        let profile = OPRACatalog.EQProfile(
            id: "voicing-test-eq",
            productID: "hd650",
            author: "oratory1990",
            details: nil,
            gainDb: -4.5,
            bands: [
                .init(type: "peak_dip", frequency: 3_000, gainDb: -3.0, q: 2.0, slope: nil),
            ]
        )
        let curve = try OPRAApply.curve(from: profile).get()
        let config = DSPToneUserConfig(
            id: UUID(),
            name: "HD 650 (oratory1990)",
            curve: curve,
            author: "oratory1990",
            sourceKind: "opra"
        )
        session.applyOPRAToneConfig(config)
        #expect(session.dsp.matchedDSPToneUserConfig?.id == config.id)

        session.setToneTilt(1.5)
        session.setToneBass(3.0)
        session.setToneTreble(-2.0)
        #expect(session.dsp.dspTone.hasVoicing)
        // Base OPRA preset remains matched while voicing is layered on top.
        #expect(session.dsp.matchedDSPToneUserConfig?.id == config.id)
        #expect(session.dsp.dspTone.bands == curve.bands)

        session.resetToneVoicing()
        #expect(!session.dsp.dspTone.hasVoicing)
        #expect(session.dsp.dspTone.bands == curve.bands)
    }

    @MainActor
    @Test func outputProfilePersistsVoicingOverOPRAAndBinauralMode() throws {
        let session = StreamSession(preview: .idle)
        session.dsp.setIsUpsamplingEnabled(true)
        let profile = OPRACatalog.EQProfile(
            id: "profile-voicing-eq",
            productID: "hd650",
            author: "oratory1990",
            details: nil,
            gainDb: -4.0,
            bands: [
                .init(type: "peak_dip", frequency: 3_000, gainDb: -3.0, q: 2.0, slope: nil),
            ]
        )
        let curve = try OPRAApply.curve(from: profile).get()
        let config = DSPToneUserConfig(
            id: UUID(),
            name: "HD 650 (oratory1990)",
            curve: curve,
            author: "oratory1990",
            sourceKind: "opra"
        )
        session.applyOPRAToneConfig(config)
        session.setToneTilt(1.5)
        session.setToneBass(3.0)
        session.setToneTreble(-2.0)
        session.setDSPBinaural(preset: 1, earlyReflections: true)

        let saved = try #require(session.saveCurrentAsOutputProfile(name: "HD 650 HRTF", bindToCurrentOutput: false))
        #expect(OutputProfileDisplay.summaryLabel(for: saved).contains("HRTF"))
        #expect(ProfileSettingsRegistry.extendedMatchesLive(saved.extendedSettings, session: session))

        // Mutating voicing or binaural diverges from the saved profile.
        session.setToneTilt(-1.0)
        #expect(!ProfileSettingsRegistry.extendedMatchesLive(saved.extendedSettings, session: session))

        // Applying a legacy speaker profile (no dsp.binaural.code) clears binaural instead of leaving it stuck on.
        let legacySpeaker = OutputProfile(
            id: UUID(),
            name: "Speakers",
            endpointKey: nil,
            dspEnabled: true,
            dspMultiplierMode: .auto,
            dspConfigID: nil,
            toneConfigID: nil,
            toneEnabled: false,
            crossfeedCode: 0,
            loudnessEnabled: false,
            extendedSettings: nil
        )
        session.applyOutputProfile(legacySpeaker)
        #expect(session.dsp.dspBinaural == 0)

        // Re-applying the saved profile restores both the OPRA base preset with its voicing and HRTF binaural.
        session.applyOutputProfile(saved)
        #expect(session.dsp.matchedDSPToneUserConfig?.id == config.id)
        #expect(session.dsp.dspTone.tiltDb == 1.5)
        #expect(session.dsp.dspTone.bassDb == 3.0)
        #expect(session.dsp.dspTone.trebleDb == -2.0)
        #expect(session.dsp.dspBinaural == 5)
        #expect(session.dsp.dspCrossfeed == 0)

        // Explainer story includes the HRTF chip when binaural is active.
        var snap = session.dsp.dspComboSnapshot
        snap.enabled = true
        let story = session.dsp.dspExplainerStory(snap)
        #expect(story.chips.contains("HRTF"))
    }
}
