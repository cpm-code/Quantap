@testable import Quantap
import XCTest

extension SignalPathFeatureTests {
    func testField2bHuntHopCadenceDarkPausesPack() {
        XCTAssertTrue(GridSession.cadenceGatesProve(phase: .hunting))
        XCTAssertTrue(
            GridSession.cadencePausesPack(
                phase: .hunting, cadenceAliveAtCandidate: false
            ),
            "Mix/TAP hop lag: dark Cadence pauses pack"
        )
        XCTAssertFalse(GridSession.cadencePausesPack(phase: .hunting, cadenceAliveAtCandidate: true))
        let path = quantap_tap_hunt_grid_path(192_000, 192_000, 0, 1)
        XCTAssertEqual(path, Int32(quantapTapHuntPathSkip))
        XCTAssertEqual(quantap_tap_hunt_should_pack(path), 0)
    }

    func testField2cLeaveLockOnlyOnGridDirty() {
        XCTAssertFalse(GridSession.cadenceMayLeaveLock(phase: .playing))
        let r = GridSession.step(.playing, .rehuntArmed)
        XCTAssertEqual(r.phase, .hunting)
        XCTAssertTrue(r.effects.contains(.rehunt))
    }

    func testField3bDSPOffRestampBudgetMixNotLive() {
        XCTAssertEqual(Int(quantap_dsp_off_restamp_usb_sets_per_off_toggle(0)), 1)
        let h = SignalPathFeatureHarness(layout: .streaming)
        XCTAssertEqual(h.usbSetsForDSPOffToggle(mixLive: false), 1)
        XCTAssertEqual(h.usbSetsForOffAcrossGenerations(3, mixLive: false), 3, "3 Off gens → 3 Sets when the triple misses")
        XCTAssertEqual(
            h.usbSetsForOffAcrossGenerations(3, mixLive: true),
            h.usbSetsForOffAcrossGenerations(3, mixLive: false),
            "Off budget stays one program whether or not the triple already matched"
        )
        XCTAssertEqual(Int(quantap_dsp_off_restamp_rebuild_usb_sets(0, 1)), 0)
    }

    func testHarnessAPIExposesSessionPathForNextScenario() {
        let h = SignalPathFeatureHarness(layout: .idle)
            .givenMixRate(StreamFormat.cdRate)
            .givenPlayingLock()
            .givenDSPOff()
            .givenPEQBypass()
            .givenVolumeDAC()
            .givenSink(name: "KA3")
        h.whenSyncChrome(sinkName: "KA3")
        // Idle/off path omits DSP hop (6); on path keeps 7.
        XCTAssertEqual(h.path.hopsList.count, 6)
        XCTAssertFalse(h.path.hopsList.contains(where: { $0.hopID == .dsp }))
        XCTAssertTrue(h.session.isPreview, "TEST_HOST session skips Mixer/DAC HAL")
    }

    func testB3SlidingGridMirrorUnlocksPathGreen() {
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

        XCTAssertFalse(h.session.captureChrome.showsBitPerfect)
        let cold = h.path
        XCTAssertEqual(cold.hopsList[0].hopID, .music)
        XCTAssertEqual(cold.hopsList[0].tone, Int32(quantapSignalPathToneGreen), "Music hygiene OK while Source climbs")
        for hop in cold.hopsList.dropFirst() {
            XCTAssertNotEqual(hop.tone, Int32(quantapSignalPathToneGreen), hop.label)
        }

        // Locked hold keeps bit-perfect through silence; the climb ends when
        // Source is on-grid and the session is playing-locked.
        h.session.telemetry.tapSlidingGridOn = true
        h.session.telemetry.tapSlidingGridOff = false
        h.session.telemetry.tapSilent = false
        _ = h.givenPlayingLock()
        _ = h.givenSlidingOnlySourceChrome()
        h.whenSyncChrome(sinkName: sinkKA3)

        XCTAssertTrue(h.session.captureChrome.showsBitPerfect)
        let hot = h.path
        for hop in hot.hopsList where hop.hopID != .egress {
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneGreen), hop.label)
            XCTAssertTrue(hop.showsTick, hop.label)
        }
        assertUnreadEgress(hot)
        XCTAssertTrue(
            hot.hopsList[2].detailText == "bit-perfect"
                || hot.hopsList[2].detailText == "24-bit lock"
                || hot.hopsList[2].detailText == "bit-direct",
            "Source proven hop: \(hot.hopsList[2].detailText)"
        )
    }

    func testStoppedParkedKnownPathIsGreenNotUnknown() async throws {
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
        XCTAssertTrue(h.session.captureChrome.showsBitPerfect)
        for hop in live.hopsList where hop.hopID != .egress {
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneGreen), "pre-stop \(hop.label)")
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
        XCTAssertFalse(h.session.isStreaming)
        XCTAssertFalse(
            parked.hopsList.contains(where: { $0.detailText == "Cadence" }),
            "Stop must not paint Mix · Cadence"
        )
        XCTAssertFalse(
            parked.hopsList.contains(where: { $0.detailText == "muted · hunting" }),
            "Stop must not paint Source · muted · hunting"
        )
        for hop in parked.hopsList where hop.hopID != .egress {
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneGreen), "parked \(hop.label)")
            XCTAssertFalse(hop.isUnknown, hop.label)
        }
        assertUnreadEgress(parked)
        let volume = try XCTUnwrap(parked.hopsList.first { $0.hopID == .volume })
        XCTAssertEqual(volume.detailText, "DAC")
        XCTAssertEqual(volume.tone, Int32(quantapSignalPathToneGreen))
    }

    func testStoppedTrulyUnknownStaysGrey() {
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
        XCTAssertFalse(h.session.isStreaming)
        // Music hygiene placeholder may still green; chain hops unknown
        for hop in path.hopsList where hop.hopID != .music {
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneNeutral), hop.label)
            XCTAssertTrue(hop.isUnknown, hop.label)
            XCTAssertFalse(hop.isDegraded, hop.label)
        }
    }

    func testCaptureChromeReadsHuntCadenceMirrorNotCppLoad() {
        let session = StreamSession(preview: .streaming)
        session.gridHuntState = .hunting
        session.captureModel.huntCadenceChrome = MixHuntCadenceSnapshot(
            huntActive: true,
            cadenceReady: true,
            gridOffMusicLive: true
        )
        let chrome = session.captureChrome
        XCTAssertTrue(chrome.huntCadence.huntActive)
        XCTAssertTrue(chrome.huntCadence.cadenceReady)
        XCTAssertTrue(chrome.huntCadence.gridOffMusicLive)
    }

    func testSignalPathDSPOnUsesLivePipelineMirror() {
        let session = StreamSession(preview: .streaming)
        session.dsp.isUpsamplingEnabled = true
        session.captureModel.signalPathDSPLiveAttached = false
        XCTAssertFalse(session.signalPathDSPOn)
        session.captureModel.signalPathDSPLiveAttached = true
        XCTAssertTrue(session.signalPathDSPOn)
    }

    func testRefreshSignalPathChromeUpdatesHeaderSnapshot() {
        let session = StreamSession(preview: .streaming)
        session.gridHuntState = .playing
        session.telemetry.tapSlidingGridOn = true
        session.telemetry.tapSilent = false
        session.refreshSignalPathChrome()
        XCTAssertNotEqual(session.captureModel.signalPathChrome.generation, 0)
        XCTAssertTrue(
            session.captureModel.signalPathChrome.hopsList.contains { $0.hopID == .source && $0.tone == Int32(quantapSignalPathToneGreen) }
        )
    }

    func testSecondSignalPathRefreshKeepsTheSameSnapshot() {
        let session = StreamSession(preview: .streaming)
        session.gridHuntState = .playing
        session.telemetry.tapSlidingGridOn = true
        session.telemetry.tapSilent = false
        session.refreshSignalPathChrome()
        let generation = session.captureModel.signalPathChrome.generation
        let labels = session.captureModel.signalPathChrome.hopsList.map(\.label)
        session.refreshSignalPathChrome()
        XCTAssertEqual(session.captureModel.signalPathChrome.generation, generation)
        XCTAssertEqual(session.captureModel.signalPathChrome.hopsList.map(\.label), labels)
        session.devices.monitorOutputName = session.devices.monitorOutputName == "Desk" ? "Speakers" : "Desk"
        session.refreshSignalPathChrome()
        XCTAssertNotEqual(session.captureModel.signalPathChrome.generation, generation)
    }

    func testColdLaunchArmedSinkStaysGreyExceptMusic() {
        let h = SignalPathFeatureHarness(layout: .idle)
            .givenVolumeDAC()
            .givenSink(name: sinkKA3)
        h.session.devices.loopbackSampleRate = mix96
        h.whenSyncChrome(sinkName: sinkKA3)

        XCTAssertFalse(h.session.isStreaming)
        XCTAssertFalse(h.session.gridHunt.signalPathHadProvenLock)
        let path = h.path
        for hop in path.hopsList where hop.hopID != .music {
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneNeutral), hop.label)
            XCTAssertFalse(hop.showsTick, hop.label)
        }
    }
}
