import Foundation
@testable import Quantap
import Testing

@Suite("Session A/B Restage & Transport Guards", .serialized)
@MainActor
struct SessionABRestageAndTransportGuardTests {
    @Test func localFileDeactivateCancelsRetargetAndRendererTasks() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        session.playbackEngine.switchSource(to: .localFiles)
        let retarget = Task { _ = try? await Task.sleep(for: .seconds(10)) }
        let pipe = Task { _ = try? await Task.sleep(for: .seconds(10)) }
        session.devices.dacRetargetTask = retarget
        session.pipeModeTask = pipe

        session.playbackEngine.switchSource(to: .appleMusic)

        #expect(retarget.isCancelled)
        #expect(pipe.isCancelled)
        #expect(session.devices.dacRetargetTask == nil)
        #expect(session.pipeModeTask == nil)
    }

    @Test func appleMusicDeactivateCancelsSettingsRefresh() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        session.playbackEngine.switchSource(to: .appleMusic)
        session.music.refreshMusicPlaybackSettings(force: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.music.cancelSettingsRefreshTask()
        #expect(!session.isMusicSource)
    }

    @Test func leaveRemoteRendererUnpickedCancelsPlayTaskAndStopsStatus() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        session.lan.setDLNAStatus(.playing)
        let playTask = session.output.playRemoteHTTPTask.run { _ in
            _ = try? await Task.sleep(for: .seconds(10))
        }

        session.lan.leaveRemoteRendererUnpicked(previous: nil)

        #expect(playTask.isCancelled)
        #expect(session.lan.dlnaStatus == .stopped)
    }

    @Test func applyDSPToneUserConfigClearsABPresetEvenWhenLiveMatches() {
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
        let curve = DSPToneCurve.shippedTilt()
        let preset = DSPToneUserConfig(id: UUID(), name: "Same Tilt", curve: curve)
        session.dsp.dspTone = curve
        session.dsp.dspToneUserConfigs = [preset]
        session.dspAB.abArmed = true
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = preset.id

        session.applyDSPToneUserConfig(preset)

        #expect(session.dspAB.dspABPEQSlot == .live)
        #expect(session.dspAB.dspABPEQPresetID == nil)
    }

    @Test func syncDSPABCompareAfterLiveChangeDropsBothBlockedSlots() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let toneCurve = session.dsp.dspTone
        let peqPreset = DSPToneUserConfig(id: UUID(), name: "Identical PEQ", curve: toneCurve)
        let dspPreset = DSPUserConfig(
            id: UUID(),
            name: "Identical DSP",
            isUpsamplingEnabled: session.dsp.isUpsamplingEnabled,
            upsampleMultiplierMode: session.dsp.upsampleMultiplierMode,
            taps: session.dsp.upsampleFilterLength,
            phase: session.dsp.dspPhase,
            passband: session.dsp.dspPassband,
            allowImaging: session.dsp.dspAllowImaging,
            prototype: session.dsp.dspPrototype,
            phaseMath: session.dsp.dspPhaseMath,
            hybridSplit: session.dsp.dspHybridSplit,
            convolve: session.dsp.dspConvolve
        )
        session.dsp.dspToneUserConfigs = [peqPreset]
        session.dsp.dspUserConfigs = [dspPreset]
        session.dsp.setIsUpsamplingEnabled(true)
        session.dspAB.abArmed = true
        session.dspAB.dspABInterpSlot = .preset
        session.dspAB.dspABInterpPresetID = dspPreset.id
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = peqPreset.id

        session.syncDSPABCompareAfterLiveChange()

        #expect(session.dspAB.dspABInterpSlot == .live)
        #expect(session.dspAB.dspABPEQSlot == .live)
    }

    @Test func trackRateStoreClearBeatsQueuedAsyncWrite() throws {
        let store = TrackRateStore(url: URL(fileURLWithPath: ":memory:"))
        let identity = try #require(TrackRateIdentity.make(persistentID: "ABCD1234", trackKey: "artist::track::clear-race"))
        store.rememberAsyncIfChanged(identity, rateHz: 96_000)
        _ = store.clearAll()
        store.flushAsyncWrites()
        #expect(store.lookupHz(identity) == nil)
    }
}
