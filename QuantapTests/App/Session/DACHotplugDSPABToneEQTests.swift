import CoreAudio
import Foundation
@testable import Quantap
import Testing

@Suite("DAC Hotplug DSP A/B & Tone EQ Reload", .serialized)
@MainActor
struct DACHotplugDSPABToneEQTests {
    @Test func dacUnplugPreservesDSPABCompareAndToneEQState() async {
        let priorCurve = AppSettingsStore.defaults.data(forKey: StreamSession.dspToneCurveKey)
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
            if let priorCurve {
                AppSettingsStore.defaults.set(priorCurve, forKey: StreamSession.dspToneCurveKey)
            } else {
                AppSettingsStore.defaults.removeObject(forKey: StreamSession.dspToneCurveKey)
            }
        }

        let presetA = DSPToneUserConfig(id: UUID(), name: "Warm Tilt", curve: .shippedTilt())
        let presetB = DSPToneUserConfig(id: UUID(), name: "Small Room", curve: .shippedSmallRoom())
        session.dsp.dspTone = presetA.curve
        session.dsp.dspToneUserConfigs = [presetA, presetB]
        session.dsp.setIsUpsamplingEnabled(true)

        session.dspAB.abArmed = true
        session.dspAB.dspABInterpSlot = .live
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = presetB.id
        session.dspAB.applyReconciledCompareTone(
            intent: CompareToneIntent(
                armed: true,
                slot: .preset,
                presetID: presetB.id,
                curve: presetB.curve,
                sampleRate: StreamFormat.dvdRate,
                replayGainDb: nil
            ),
            bumpGen: true
        )
        let initialGen = session.dspAB.abCompareToneGen
        #expect(initialGen >= 1)
        #expect(session.dspAB.canDSPAB)

        await session.devices.handleMonitorUnplugged(replacement: 0)
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.dspTone == presetA.curve)
        #expect(session.dspAB.dspABPEQPresetID == presetB.id)

        var live = QuantapSourceToSinkLiveRun()
        session.dspAB.stageSourceToSinkControlAB(&live)
        #expect(live.compareToneGen == initialGen)

        // Reloading the live Tone EQ curve from the active A/B preset disarms compare slot cleanly.
        session.applyDSPToneUserConfig(presetB)
        #expect(session.dsp.dspTone == presetB.curve.clamped(sampleRate: session.dsp.toneSampleRate))
        #expect(session.dspAB.dspABPEQSlot == .live)
        #expect(session.dspAB.dspABPEQPresetID == nil)
        session.dspAB.stageSourceToSinkControlAB(&live)
        #expect(live.compareToneGen == 0)
    }

    @Test func detachedControllersRemainSafeWithoutSession() {
        let output = SessionOutputController()
        let devices = SessionDeviceController()
        let dsp = SessionDSPModel()
        let dspAB = SessionDSPABModel()
        let volume = SessionVolumeController()
        let lan = SessionLANController()
        let analyser = SessionAnalyserModel()
        let engine = PlaybackEngine()

        #expect(!output.canStartTap)
        #expect(output.httpSinkIdle)
        #expect(devices.dacCardUACRow == devices.dacCardModeText)
        #expect(!dspAB.canDSPAB)
        #expect(dspAB.dspABPresetName(.peq) == nil)
        #expect(volume.louderOutputNudgeBlocked)
        #expect(volume.selectedVolumeProfile == .unknown)
        #expect(!analyser.confirmAdoptOpensEgress())
        #expect(dsp.dspSectionBody == dsp.sectionBody(block: nil, diagnosticHold: false))
        #expect(engine.sourceCardTitle == "")
        #expect(!engine.primaryTransportControl.isEnabled)
        lan.handleSystemDidWake()
        engine.resetDownstreamState()
    }
}
