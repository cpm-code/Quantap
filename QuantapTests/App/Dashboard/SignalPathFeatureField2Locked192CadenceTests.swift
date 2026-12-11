@testable import Quantap
import Testing

extension SignalPathFeatureTests {
    @Test func field2bHuntHopCadenceDarkPausesPack() {
        #expect(GridSession.cadenceGatesProve(phase: .hunting))
        #expect(GridSession.cadencePausesPack(
            phase: .hunting, cadenceAliveAtCandidate: false
        ), "Mix/TAP hop lag: dark Cadence pauses pack")
        #expect(!(GridSession.cadencePausesPack(phase: .hunting, cadenceAliveAtCandidate: true)))
        let path = quantap_tap_hunt_grid_path(192_000, 192_000, 0, 1)
        #expect(path == Int32(quantapTapHuntPathSkip))
        #expect(quantap_tap_hunt_should_pack(path) == 0)
    }

    @Test func field2cLeaveLockOnlyOnGridDirty() {
        #expect(!(GridSession.cadenceMayLeaveLock(phase: .playing)))
        let r = GridSession.step(.playing, .rehuntArmed)
        #expect(r.phase == .hunting)
        #expect(r.effects.contains(.rehunt))
    }

    @Test func field3bDSPOffRestampBudgetMixNotLive() {
        #expect(Int(quantap_dsp_off_restamp_usb_sets_per_off_toggle(0)) == 1)
        let h = SignalPathFeatureHarness(layout: .streaming)
        #expect(h.usbSetsForDSPOffToggle(mixLive: false) == 1)
        #expect(h.usbSetsForOffAcrossGenerations(3, mixLive: false) == 3, "3 Off gens → 3 Sets when the triple misses")
        #expect(h.usbSetsForOffAcrossGenerations(3, mixLive: true) == h.usbSetsForOffAcrossGenerations(3, mixLive: false), "Off budget stays one program whether or not the triple already matched")
        #expect(Int(quantap_dsp_off_restamp_rebuild_usb_sets(0, 1)) == 0)
    }

    @Test func harnessAPIExposesSessionPathForNextScenario() {
        let h = SignalPathFeatureHarness(layout: .idle)
            .givenMixRate(StreamFormat.cdRate)
            .givenPlayingLock()
            .givenDSPOff()
            .givenPEQBypass()
            .givenVolumeDAC()
            .givenSink(name: "KA3")
        h.whenSyncChrome(sinkName: "KA3")
        // Idle/off path omits DSP hop (6); on path keeps 7.
        #expect(h.path.hopsList.count == 6)
        #expect(!(h.path.hopsList.contains(where: { $0.hopID == .dsp })))
        #expect(h.session.isPreview, "TEST_HOST session skips Mixer/DAC HAL")
    }

    @Test func b3SlidingGridMirrorUnlocksPathGreen() {
        let h = SignalPathFeatureHarness(layout: .streaming)
            .givenMixRate(mix96)
            .givenHunting()
            .givenMusicLossless100()
            .givenDSPOff()
            .givenVolumeDAC()
            .givenSink(name: sinkKA3)
        h.session.telemetry.tapSlidingGridOn = false
        h.session.telemetry.tapSlidingGridOff = false
        h.session.telemetry.tapSlidingGridBuilding = false
        h.givenSlidingOnlySourceChrome()
        h.whenSyncChrome(sinkName: sinkKA3)

        #expect(!(h.session.captureChrome.showsBitPerfect))
        let cold = h.path
        #expect(cold.hopsList[0].hopID == .music)
        #expect(cold.hopsList[0].tone == Int32(quantapSignalPathToneGreen), "Music hygiene OK while Source climbs")
        for hop in cold.hopsList.dropFirst() {
            #expect(hop.tone != Int32(quantapSignalPathToneGreen), "\(hop.label)")
        }

        // Locked hold keeps bit-perfect through silence; the climb ends when
        // Source is on-grid and the session is playing-locked.
        h.session.telemetry.tapSlidingGridOn = true
        h.session.telemetry.tapSlidingGridOff = false
        h.session.telemetry.tapSilent = false
        _ = h.givenPlayingLock()
        _ = h.givenSlidingOnlySourceChrome()
        h.whenSyncChrome(sinkName: sinkKA3)

        #expect(h.session.captureChrome.showsBitPerfect)
        let hot = h.path
        for hop in hot.hopsList where hop.hopID != .egress {
            #expect(hop.tone == Int32(quantapSignalPathToneGreen), "\(hop.label)")
            #expect(hop.showsTick, "\(hop.label)")
        }
        assertUnreadEgress(hot)
        #expect(hot.hopsList[2].detailText == "bit-perfect"
            || hot.hopsList[2].detailText == "24-bit lock"
            || hot.hopsList[2].detailText == "bit-direct", "Source proven hop: \(hot.hopsList[2].detailText)")
    }

    @Test func stoppedParkedKnownPathIsGreenNotUnknown() async throws {
        let h = SignalPathFeatureHarness(layout: .streaming)
            .givenMixRate(mix96)
            .givenPlayingLock()
            .givenMusicLossless100()
            .givenDSPOff()
            .givenVolumeDAC()
            .givenSink(name: sinkKA3)
            .givenSlidingOnlySourceChrome()
        h.whenSyncChrome(sinkName: sinkKA3)
        h.session.telemetry.tapSlidingGridOn = true
        h.session.telemetry.tapSlidingGridOff = false
        h.session.telemetry.tapSilent = false

        let live = h.path
        #expect(h.session.captureChrome.showsBitPerfect)
        for hop in live.hopsList where hop.hopID != .egress {
            #expect(hop.tone == Int32(quantapSignalPathToneGreen), "pre-stop \(hop.label)")
        }
        assertUnreadEgress(live)

        // When: Stop (downstream off) — parked, not hunting
        await h.session.output.stopStreaming()
        h.session.telemetry.tapSlidingGridOn = true
        h.session.telemetry.tapSlidingGridOff = false
        h.session.telemetry.tapSilent = false
        h.session.devices.loopbackSampleRate = mix96
        h.whenRestampSink(sinkKA3)

        // Then: not Cadence / muted · hunting; greens for known park
        let parked = h.path
        #expect(!(h.session.isStreaming))
        #expect(!(parked.hopsList.contains(where: { $0.detailText == "Cadence" })), "Stop must not paint Mix · Cadence")
        #expect(!(parked.hopsList.contains(where: { $0.detailText == "muted · hunting" })), "Stop must not paint Source · muted · hunting")
        for hop in parked.hopsList where hop.hopID != .egress {
            #expect(hop.tone == Int32(quantapSignalPathToneGreen), "parked \(hop.label)")
            #expect(!(hop.isUnknown), "\(hop.label)")
        }
        assertUnreadEgress(parked)
        let volume = try #require(parked.hopsList.first { $0.hopID == .volume })
        #expect(volume.detailText == "DAC")
        #expect(volume.tone == Int32(quantapSignalPathToneGreen))
    }

    @Test func stoppedTrulyUnknownStaysGrey() {
        let h = SignalPathFeatureHarness(layout: .idle)
            .givenVolumeDAC()
        h.session.devices.selectedMonitorID = 0
        h.session.devices.monitorOutputName = "—"
        h.session.devices.loopbackSampleRate = 0
        h.session.devices.loopbackSampleRate = 0
        h.session.devices.deviceSampleRate = 0
        h.session.devices.tapSampleRate = 0
        h.whenSyncChrome(sinkName: "—")

        let path = h.path
        #expect(!(h.session.isStreaming))
        // Music hygiene placeholder may still green; chain hops unknown
        for hop in path.hopsList where hop.hopID != .music {
            #expect(hop.tone == Int32(quantapSignalPathToneNeutral), "\(hop.label)")
            #expect(hop.isUnknown, "\(hop.label)")
            #expect(!(hop.isDegraded), "\(hop.label)")
        }
    }

    @Test func captureChromeReadsHuntCadenceMirrorNotCppLoad() {
        let session = StreamSession(preview: .streaming)
        session.gridHuntState = .hunting
        session.captureModel.huntCadenceChrome = MixHuntCadenceSnapshot(
            huntActive: true,
            cadenceReady: true,
            gridOffMusicLive: true
        )
        let chrome = session.captureChrome
        #expect(chrome.huntCadence.huntActive)
        #expect(chrome.huntCadence.cadenceReady)
        #expect(chrome.huntCadence.gridOffMusicLive)
    }

    @Test func signalPathDSPOnUsesLivePipelineMirror() {
        let session = StreamSession(preview: .streaming)
        session.dsp.isUpsamplingEnabled = true
        session.captureModel.signalPathDSPLiveAttached = false
        #expect(!(session.signalPathDSPOn))
        session.captureModel.signalPathDSPLiveAttached = true
        #expect(session.signalPathDSPOn)
    }

    @Test func refreshSignalPathChromeUpdatesHeaderSnapshot() {
        let session = StreamSession(preview: .streaming)
        session.gridHuntState = .playing
        session.telemetry.tapSlidingGridOn = true
        session.telemetry.tapSilent = false
        session.refreshSignalPathChrome()
        #expect(session.captureModel.signalPathChrome.generation != 0)
        #expect(session.captureModel.signalPathChrome.hopsList.contains { $0.hopID == .source && $0.tone == Int32(quantapSignalPathToneGreen) })
    }

    @Test func secondSignalPathRefreshKeepsTheSameSnapshot() {
        let session = StreamSession(preview: .streaming)
        session.gridHuntState = .playing
        session.telemetry.tapSlidingGridOn = true
        session.telemetry.tapSilent = false
        session.refreshSignalPathChrome()
        let generation = session.captureModel.signalPathChrome.generation
        let labels = session.captureModel.signalPathChrome.hopsList.map(\.label)
        session.refreshSignalPathChrome()
        #expect(session.captureModel.signalPathChrome.generation == generation)
        #expect(session.captureModel.signalPathChrome.hopsList.map(\.label) == labels)
        session.devices.monitorOutputName = session.devices.monitorOutputName == "Desk" ? "Speakers" : "Desk"
        session.refreshSignalPathChrome()
        #expect(session.captureModel.signalPathChrome.generation != generation)
    }

    @Test func coldLaunchArmedSinkStaysGreyExceptMusic() {
        let h = SignalPathFeatureHarness(layout: .idle)
            .givenVolumeDAC()
            .givenSink(name: sinkKA3)
        h.session.devices.loopbackSampleRate = mix96
        h.whenSyncChrome(sinkName: sinkKA3)

        #expect(!(h.session.isStreaming))
        #expect(!(h.session.gridHunt.signalPathHadProvenLock))
        let path = h.path
        for hop in path.hopsList where hop.hopID != .music {
            #expect(hop.tone == Int32(quantapSignalPathToneNeutral), "\(hop.label)")
            #expect(!(hop.showsTick), "\(hop.label)")
        }
    }
}
