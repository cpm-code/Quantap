import os
@testable import Quantap
import Testing

@MainActor
final class SessionDomainControllersTests {
    @Test func sessionComposesOwnedDomainControllers() throws {
        let session = StreamSession(preview: .idle)

        session.volume.outputBalance = 12
        #expect(session.volume.outputBalance == 12)
        session.volume.outputBalance = -8
        #expect(session.volume.outputBalance == -8)

        session.volume.resetDevicePickState()
        session.volume.userChoseHardware = true
        session.volume.unknownDACHardwareEnabled = true
        session.volume.resetDevicePickState()
        #expect(!(session.volume.userChoseHardware))
        #expect(!(session.volume.unknownDACHardwareEnabled))

        session.volume.clearHardwareVolumeSupport()
        #expect(!(session.volume.hardwareVolumeAvailable))
        #expect(session.volume.hardwareVolumeKind == .none)
        #expect(session.volume.hardwareVolumeRange == nil)
        #expect(session.volume.volumeAttenuatorStages == 1)

        let remote = try DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room-1"
        )
        session.lan.setSelectedRenderer(remote)
        let profile = session.lan.ensureRemoteRendererProfile(remote)
        #expect(profile.name == "Living Room")
        #expect(session.lan.selectedRemoteRendererProfile()?.key == remote.profileKey)
        session.lan.updateSelectedRemoteRendererProfile {
            $0.maxRate = 192_000
            $0.maxDepth = 24
        }
        #expect(session.lan.ceilingForSelectedRemoteRenderer()?.maxRate == 192_000)
        #expect(session.lan.ceilingForSelectedRemoteRenderer()?.maxDepth == 24)
        session.lan.loadRemoteRendererCeilingChoices()
        #expect(session.lan.remoteRendererMaxRateChoice == 192_000)
        #expect(session.lan.remoteRendererMaxDepthChoice == 24)

        let g1 = session.devices.supersedeDACRetargetJobs(.deviceList)
        let g2 = session.devices.supersedeDACRetargetJobs(.deviceList)
        #expect(g2 > g1)
        #expect(session.devices.deviceListJobShouldAbort(g1))
        #expect(!(session.devices.deviceListJobShouldAbort(g2)))

        session.devices.dacIntegerClientDeclined = true
        session.devices.dacHALClientKind = .float32Declined
        session.devices.dacPhysicalSampleRate = 96_000
        session.devices.clearStaleDACCardClock()
        #expect(!(session.devices.dacIntegerClientDeclined))
        #expect(session.devices.dacHALClientKind == .idle)
        #expect(session.devices.dacPhysicalSampleRate == 0)

        session.devices.dacCardModeText = "UAC2 Async"
        session.devices.dacCardDriftText = "+4 ppm"
        session.devices.dacCardBufferText = "52 ms"
        session.devices.dacCardSyncWarn = true
        session.devices.refreshDACCardStatus(isPreview: true)
        #expect(session.devices.dacCardModeText == "")
        #expect(session.devices.dacCardDriftText == "")
        #expect(session.devices.dacCardBufferText == "")
        #expect(!(session.devices.dacCardSyncWarn))

        session.music.applyPlayerInfoTitle("Miles Davis — So What", http: session.http)
        #expect(session.http.didlArtist == "Miles Davis")
        #expect(session.http.didlTitle == "So What")
        #expect(session.music.musicTrackTitle == "Miles Davis — So What")

        session.music.musicAlbumName = "Old Album"
        session.music.pendingTrackChrome = PendingTrackChrome(
            title: "Bill Evans — Waltz for Debby",
            album: "Waltz for Debby",
            clearAlbum: true,
            invalidateMusicLog: true
        )
        var invalidated = false
        session.music.flushPendingTrackChrome(http: session.http) {
            invalidated = true
        }
        #expect(session.music.pendingTrackChrome == nil)
        #expect(session.music.musicAlbumName == "Waltz for Debby")
        #expect(session.http.didlArtist == "Bill Evans")
        #expect(session.http.didlTitle == "Waltz for Debby")
        #expect(invalidated)

        session.dsp.dspPhase = .minimum
        #expect(session.dsp.dspPhase == .minimum)
        session.dsp.always24BitPipe = true
        #expect(session.dsp.always24BitPipe)
    }

    @Test func volumeControllerStartupAndBalanceSchedule() async throws {
        let suiteName = "com.quantap.tests.volume-controller.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suiteName))
        defer { defaults.removePersistentDomain(forName: suiteName) }

        defaults.set(0.95, forKey: StreamSession.outputVolumeKey)
        defaults.set(-15, forKey: StreamSession.outputBalanceKey)
        defaults.set(false, forKey: StreamSession.unitVolumeDACBumpKey)

        let controller = SessionVolumeController()
        for capPercent in [40, 60, 80, 100] {
            defaults.set(capPercent, forKey: StreamSession.outputVolumeSafetyPercentKey)
            controller.restoreStartupSettings(defaults: defaults)
            #expect(controller.outputVolumeSafetyPercent == capPercent)
            #expect(abs((controller.outputVolume) - min(0.95, Double(capPercent) / 100.0)) <= 0.0001)
        }
        #expect(controller.outputBalance == -15)
        #expect(!(controller.unitVolumeDACBumpEnabled))

        #expect(!(controller.scheduleBalanceCommit(-15, after: 10_000_000) {}))
        let committed = testingExpectation(description: "balance commit")
        #expect(controller.scheduleBalanceCommit(20, after: 10_000_000) {
            committed.fulfill()
        })
        #expect(controller.outputBalance == 20)
        await testingWait(for: [committed], timeout: 1.0)
    }

    @Test func chosenVolumeSafetyCapEnforcesEveryUpperLimit() {
        let session = StreamSession(preview: .streaming)

        for capPercent in [40, 60, 80, 100] {
            let capScalar = Double(capPercent) / 100.0
            session.volume.setOutputVolumeSafetyPercent(capPercent, persist: false)
            #expect(session.volume.outputVolumeSafetyPercent == capPercent)

            session.volume.setOutputVolume(1.0, persist: false)
            #expect(abs((session.volume.outputVolume) - capScalar) <= 0.0001)
            #expect(abs((session.volume.cappedOutputVolume) - capScalar) <= 0.0001)
            #expect(abs((session.volume.unitVolumeCeilingDb()) - (HALDeviceVolume.decibels(scalar: capScalar, range: session.volume.volumeDecibelRange))) <= 0.01)

            // Even direct out-of-range assignment stays capped at the chosen upper limit.
            session.volume.outputVolume = 1.0
            #expect(abs((session.volume.cappedOutputVolume) - capScalar) <= 0.0001)
            session.volume.setOutputVolumeSafetyPercent(capPercent, persist: false)
            #expect(abs((session.volume.outputVolume) - capScalar) <= 0.0001)
        }

        // Stepping the chosen cap down clamps current volume to each new upper limit.
        session.volume.setOutputVolumeSafetyPercent(100, persist: false)
        session.volume.setOutputVolume(0.95, persist: false)
        #expect(abs((session.volume.outputVolume) - 0.95) <= 0.0001)

        for nextCap in [80, 60, 40] {
            session.volume.setOutputVolumeSafetyPercent(nextCap, persist: false)
            #expect(abs((session.volume.outputVolume) - (Double(nextCap) / 100.0)) <= 0.0001)
        }
    }

    @Test func switchingDACImmediatelyDropsHardwareVolumeToSoftwareBeforeProbe() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.volume.hardwareVolumeAvailable = true
        session.volume.hardwareVolumeKind = .usbDAC
        session.volume.outputVolumeMode = .hardware
        session.volume.lastVolumeDeviceID = 100
        session.volume.lastVolumeDeviceUID = "dac-a"
        session.devices.setSelectedMonitorID(200)
        session.volume.refreshHardwareVolumeSupport()

        #expect(!session.volume.hardwareVolumeAvailable)
        #expect(session.volume.hardwareVolumeKind == .none)
        #expect(session.volume.outputVolumeMode == .software)
    }

    @Test func outputControllerBranchesAndResetReadiness() {
        let output = SessionOutputController()
        #expect(!(output.canStartTap(
            selectedMonitorID: 0,
            usesLocalRenderer: false,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: false
        )))

        output.rendererReady = true
        #expect(!(output.canStartTap(
            selectedMonitorID: 0,
            usesLocalRenderer: false,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: true
        )))
        #expect(output.canStartTap(
            selectedMonitorID: 42,
            usesLocalRenderer: false,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: true
        ))
        #expect(!(output.canStartTap(
            selectedMonitorID: 42,
            usesLocalRenderer: false,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: true,
            outputIsUnsafe: true
        )))

        // Local renderer: requires serverReady && rendererConnected && dacReady
        #expect(!(output.canStartTap(
            selectedMonitorID: 42,
            usesLocalRenderer: true,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: true
        )))
        output.serverReady = true
        output.rendererConnected = true
        #expect(output.canStartTap(
            selectedMonitorID: 42,
            usesLocalRenderer: true,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: true
        ))

        // Remote HTTP without Local DAC vs with Local DAC
        #expect(!(output.canStartTap(
            selectedMonitorID: 0,
            usesLocalRenderer: false,
            usesRemoteHTTP: true,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: false
        )))
        #expect(output.canStartTap(
            selectedMonitorID: 0,
            usesLocalRenderer: false,
            usesRemoteHTTP: true,
            selectedIsRemoteRenderer: true,
            isLocalDACMode: false
        ))
        #expect(!(output.canStartTap(
            selectedMonitorID: 0,
            usesLocalRenderer: false,
            usesRemoteHTTP: true,
            selectedIsRemoteRenderer: true,
            isLocalDACMode: true
        )))
        #expect(output.canStartTap(
            selectedMonitorID: 42,
            usesLocalRenderer: false,
            usesRemoteHTTP: true,
            selectedIsRemoteRenderer: true,
            isLocalDACMode: true
        ))

        output.rendererCapsLabel = "44.1–192 kHz"
        output.setMonitorLive(true)
        output.resetReadiness()
        #expect(output.rendererCaps == .unknown)
        #expect(output.rendererCapsLabel == "—")
        #expect(output.pipeCeiling == .unknown)
        #expect(!(output.rendererReady))
        #expect(!(output.serverReady))
        #expect(!(output.rendererConnected))
        #expect(!(output.monitorLive))
    }
}

@MainActor
extension SessionDomainControllersTests {
    @Test func fineGrainedObservableIsolationBetweenCaptureAndOutputModels() {
        let session = StreamSession(preview: .idle)

        let outputInvalidated = OSAllocatedUnfairLock(initialState: false)
        withObservationTracking {
            _ = session.output.rendererReady
            _ = session.output.rendererCapsLabel
            _ = session.volume.outputVolume
        } onChange: {
            outputInvalidated.withLock { $0 = true }
        }

        // Frequent capture/hunt/status updates must not invalidate output or volume observers.
        session.captureModel.status = "Playing 96 kHz · 24-bit"
        session.captureModel.tapPayloadKind = .float24
        session.captureModel.tapDescription = "Process Tap · 96 kHz"
        session.captureModel.formatRaceSummary = "grid locked 96k"
        #expect(!(outputInvalidated.withLock { $0 }))
        #expect(session.captureModel.status == "Playing 96 kHz · 24-bit")
        #expect(session.captureModel.tapPayloadBadge == TapPayloadKind.float24.badge)

        let captureInvalidated = OSAllocatedUnfairLock(initialState: false)
        withObservationTracking {
            _ = session.captureModel.status
            _ = session.captureModel.tapPayloadKind
        } onChange: {
            captureInvalidated.withLock { $0 = true }
        }

        // Output readiness updates invalidate output observers without invalidating capture observers.
        session.output.rendererReady.toggle()
        #expect(outputInvalidated.withLock { $0 })
        #expect(!(captureInvalidated.withLock { $0 }))

        session.captureModel.resetIdleChrome()
        #expect(captureInvalidated.withLock { $0 })
        #expect(session.captureModel.status == "Idle — start Music and pick a renderer")
        #expect(session.captureModel.tapPayloadKind == .unknown)
    }

    @Test func gridHuntControllerBranchesAndPreviewDeinitRestoresOuterSnapshots() throws {
        let suiteName = "com.quantap.tests.grid-hunt-controller.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suiteName))
        defer {
            defaults.removePersistentDomain(forName: suiteName)
            IOProcAllowance.reset()
            _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        }

        let hunt = SessionGridHuntController()
        let custom = Array(GridHuntOrder.productionRates.reversed())
        #expect(!(hunt.applyPreset(.production, persist: false, defaults: defaults)))
        #expect(hunt.applyCustomOrder(custom, persist: true, defaults: defaults))
        #expect(hunt.orderPreset == .custom)
        #expect(hunt.orderCustom == custom)
        #expect(!(hunt.applyCustomOrder([], persist: false, defaults: defaults)))

        let restored = SessionGridHuntController()
        defaults.set(false, forKey: StreamSession.useTrackSampleRateHistoryKey)
        restored.restoreStartupSettings(defaults: defaults)
        #expect(!(restored.useTrackSampleRateHistory))
        #expect(restored.useAlbumBadgeHuntHint)
        #expect(restored.orderPreset == .custom)
        #expect(restored.orderCustom == custom)

        #expect(restored.resetOrderToProduction(persist: true, defaults: defaults))
        #expect(!(restored.resetOrderToProduction(persist: false, defaults: defaults)))
        #expect(!(restored.setIOProcAllowance(hz: 12_345, dial: .scrub, count: 2, persist: false, defaults: defaults)))
        #expect(restored.setIOProcAllowance(hz: 96_000, dial: .scrub, count: 3, persist: true, defaults: defaults))

        restored.pendingLockHz = 96_000
        restored.pendingLockAt = Date()
        restored.parkSeedHz = 88_200
        restored.seedIdentity = TrackRateIdentity.make(persistentID: "7", trackKey: "A — B")
        restored.clearHistorySeedAndPendingLock()
        #expect(restored.pendingLockHz == nil)
        #expect(restored.pendingLockAt == nil)
        #expect(restored.parkSeedHz == nil)
        #expect(restored.seedIdentity == nil)

        let t1 = Task<Void, Never> { try? await Task.sleep(nanoseconds: 5_000_000_000) }
        let t2 = Task<Void, Never> { try? await Task.sleep(nanoseconds: 5_000_000_000) }
        restored.gridHuntTask = t1
        restored.cadenceWaitTask = t2
        restored.pendingSpawn = {}
        restored.cancelRunningTasks()
        #expect(t1.isCancelled)
        #expect(t2.isCancelled)
        #expect(restored.gridHuntTask == nil)
        #expect(restored.cadenceWaitTask == nil)
        #expect(restored.pendingSpawn == nil)
        restored.resetListeningDefaults()
        #expect(restored.orderPreset == .production)

        let defaultsSession = StreamSession(preview: .idle)
        defaultsSession.lan.selectedLANAdapterName = "en0"
        defaultsSession.lan.httpStreamBody = .lpcm
        defaultsSession.http.streamBody = .lpcm
        defaultsSession.reloadListeningDefaultsFromStore()
        #expect(defaultsSession.lan.selectedLANAdapterName.isEmpty)
        #expect(defaultsSession.http.streamBody == .default)
        #expect(defaultsSession.lan.httpStreamBody == .default)

        let alreadyAll = StreamSession(preview: .idle)
        alreadyAll.lan.selectedLANAdapterName = ""
        alreadyAll.lan.cachedLANIPv4 = "203.0.113.1"
        alreadyAll.lan.lanAdapters = []
        alreadyAll.reloadListeningDefaultsFromStore()
        #expect(alreadyAll.lan.cachedLANIPv4 == LANAddress.ipv4())
        #expect(alreadyAll.lan.lanAdapters == LANAddress.multicastIPv4Interfaces())

        // Ephemeral preview sessions must not clobber outer PipeSource / MixClockFollow C++ bindings on deinit.
        let outer = StreamSession(preview: .idle)
        outer.gridHuntState = .playing
        outer.gridLockedHz = 96_000
        outer.mixClockFollowsMusic = false
        do {
            let transient = StreamSession(preview: .idle)
            transient.gridHuntState = .hunting
            transient.mixClockFollowsMusic = true
            #expect(quantap_pipe_source_bound_phase() == Int32(quantapTrackRatePhaseHunting))
            #expect(quantap_mix_clock_follow_bound_reads() == 1)
        }
        #expect(quantap_pipe_source_bound_phase() == Int32(quantapTrackRatePhasePlaying))
        #expect(quantap_mix_clock_follow_bound_reads() == 0)

        let bindProbe = Task<Void, Never> { try? await Task.sleep(nanoseconds: 5_000_000_000) }
        let genBefore = outer.bindGeneration
        outer.bindInProgress = true
        outer.bindTask = bindProbe
        outer.output.cancelBindTask()
        #expect(bindProbe.isCancelled)
        #expect(outer.bindTask == nil)
        #expect(!(outer.bindInProgress))
        #expect(outer.bindGeneration == genBefore &+ 1)

        var deinitPipeProbe: Task<Void, Never>?
        do {
            let scoped = StreamSession(preview: .idle)
            let p = Task<Void, Never> { try? await Task.sleep(nanoseconds: 5_000_000_000) }
            scoped.pipeModeTask = p
            deinitPipeProbe = p
            let browser = SSDPBrowser()
            browser.stop()
        }
        #expect(deinitPipeProbe?.isCancelled == true)
        _ = outer
    }

    @Test func hostPipeRunOnMainAndAsync() async {
        // On main thread, both run inline on @MainActor.
        let syncResult = hostPipeRunOnMain { 42 }
        #expect(syncResult == 42)

        var asyncRanInline = false
        hostPipeRunOnMainAsync {
            asyncRanInline = Thread.isMainThread
        }
        #expect(asyncRanInline)

        // From a background queue, hostPipeRunOnMain returns synchronously and hostPipeRunOnMainAsync runs without blocking.
        let exp = testingExpectation(description: "off-main async")
        DispatchQueue.global().async {
            let bgSync = hostPipeRunOnMain { Thread.isMainThread }
            #expect(bgSync)
            hostPipeRunOnMainAsync {
                #expect(Thread.isMainThread)
                exp.fulfill()
            }
        }
        await testingWait(for: [exp], timeout: 2.0)
    }

    @Test func playbackSnapshotObservationFiresOnControlsVerifiedChange() {
        let controller = SessionMusicController()
        let unverified = MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .hiResLossless,
            downloadQuality: .lossless,
            atmos: .off,
            soundCheck: false,
            eqEnabled: nil,
            soundVolume: nil
        )
        let verified = MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .hiResLossless,
            downloadQuality: .lossless,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100
        )

        controller.applyPlaybackSnapshot(unverified) { _, _ in }
        #expect(controller.musicPlaybackConflicts.isEmpty)
        #expect(controller.lastMusicPlaybackSnapshot?.controlsVerified == false)

        let observationCount = OSAllocatedUnfairLock(initialState: 0)
        withObservationTracking {
            _ = controller.lastMusicPlaybackSnapshot?.controlsVerified
        } onChange: {
            observationCount.withLock { $0 += 1 }
        }

        controller.applyPlaybackSnapshot(verified) { _, _ in }
        #expect(observationCount.withLock { $0 } == 1)
        #expect(controller.musicPlaybackConflicts.isEmpty)
        #expect(controller.lastMusicPlaybackSnapshot?.controlsVerified == true)

        let repeatObservationCount = OSAllocatedUnfairLock(initialState: 0)
        withObservationTracking {
            _ = controller.lastMusicPlaybackSnapshot?.controlsVerified
        } onChange: {
            repeatObservationCount.withLock { $0 += 1 }
        }
        controller.applyPlaybackSnapshot(verified) { _, _ in }
        #expect(repeatObservationCount.withLock { $0 } == 0)
    }

    @Test func openingChromeTransitionsToWaitingThenLive() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.devices.monitorOutputName = "Mojo 2"
        session.captureModel.status = "Opening Mojo 2…"

        var armedChrome = QuantapSourceToSinkDACChrome()
        armedChrome.playing = 1
        armedChrome.live = 0
        session.analyser.applySourceToSinkOpeningChrome(dacChrome: armedChrome, syncMenuBar: false)
        #expect(session.isStreaming)
        #expect(session.phase == .playing)
        #expect(session.captureModel.status == session.output.sourceToSinkWaitingStatus)
        #expect(session.captureModel.status == "Waiting for Music — Mojo 2 armed")

        var liveChrome = QuantapSourceToSinkDACChrome()
        liveChrome.playing = 1
        liveChrome.live = 1
        session.analyser.applySourceToSinkOpeningChrome(dacChrome: liveChrome, syncMenuBar: false)
        #expect(session.captureModel.status == session.output.sourceToSinkLiveStatus)
    }

    @Test func remoteLiveStatusWaitsForHTTPGETThenLeavesWhenGETDrops() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.devices.monitorOutputName = "Mojo 2"
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        session.lan.setDLNAStatus(.playing)
        session.captureModel.status = "Opening Living Room…"

        var playingChrome = QuantapSourceToSinkDACChrome()
        playingChrome.playing = 1
        session.telemetry.httpClientCount = 0
        session.analyser.applySourceToSinkOpeningChrome(dacChrome: playingChrome, syncMenuBar: false)
        #expect(session.captureModel.status == "Waiting for Music — Living Room armed")
        #expect(!session.output.remoteSinkReady)
        session.output.setMonitorLive(true)
        session.output.noteRemoteHTTPClients(0)
        #expect(!session.output.monitorLive)

        session.telemetry.httpClientCount = 1
        session.output.noteRemoteHTTPClients(1)
        session.analyser.applySourceToSinkOpeningChrome(dacChrome: playingChrome, syncMenuBar: false)
        #expect(session.output.remoteSinkReady)
        #expect(session.output.monitorLive)
        #expect(session.captureModel.status == session.output.sourceToSinkLiveStatus)

        session.captureModel.status = session.output.sourceToSinkLiveStatus
        session.telemetry.httpClientCount = 0
        session.output.noteRemoteHTTPClients(0)
        #expect(!session.output.monitorLive)
        #expect(session.output.playBindNeeded)
        session.analyser.applySourceToSinkOpeningChrome(dacChrome: playingChrome, syncMenuBar: false)
        #expect(session.captureModel.status == session.output.sourceToSinkWaitingStatus)
    }

    @Test func combinedDACArmDoesNotClaimRemotePlaying() async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer { session.http.stop() }
        try session.http.start(format: StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2))
        session.devices.setSelectedMonitorID(42)
        session.devices.monitorOutputName = "Mojo 2"
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://127.0.0.1:1/desc.xml")),
            controlURL: URL(string: "http://127.0.0.1:1/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(true)
        session.lan.setDLNAStatus(.selected)
        session.gridHuntState = .playing

        try await session.output.armRendererURINow(play: true)

        #expect(session.usesRemoteHTTP)
        #expect(session.usesLocalDAC)
        #expect(session.lan.dlnaStatus != .playing)
    }

    @Test func stopStreamingClearsMonitorLiveSoTheNextStartCanBind() async {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.output.setMonitorLive(true)
        session.output.rendererConnected = true
        session.output.setRemoteHTTPSawGet(true)
        session.setIsStreaming(true)
        session.phase = .playing

        await session.output.stopStreaming()

        #expect(!session.isStreaming)
        #expect(!session.output.monitorLive)
        #expect(!session.output.rendererConnected)
        #expect(!session.output.remoteHTTPSawGet)
        session.setIsStreaming(true)
        #expect(session.output.playBindNeeded)
    }

    @Test(arguments: [
        (dacChange: false, monitor: false),
        (dacChange: false, monitor: true),
        (dacChange: true, monitor: false),
        (dacChange: true, monitor: true),
    ])
    func remoteStopClearsPlayingAndKeepsTheFailedLine(_ c: (dacChange: Bool, monitor: Bool)) async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://127.0.0.1:1/desc.xml")),
            controlURL: URL(string: "http://127.0.0.1:1/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(c.monitor)
        session.lan.setDLNAStatus(.playing)
        session.setIsStreaming(true)
        session.phase = .playing

        if c.dacChange {
            await session.devices.stopStreamingForDACChange()
        } else {
            await session.output.stopStreaming()
        }

        #expect(!session.isStreaming)
        #expect(session.lan.dlnaStatus != .playing)
        #expect(session.captureModel.status.hasPrefix("Remote renderer failed"))
    }

    @Test func localDACPlayDoesNotClaimMonitorLiveWithoutHAL() async {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        session.output.setMonitorLive(false)
        session.output.rendererConnected = false

        await session.output.commandRendererPlay()

        #expect(!session.output.sourceToSinkLive)
        #expect(!session.output.monitorLive)
    }

    @Test func remoteIdleSinkDoesNotClaimStreamingStatus() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        session.lan.setDLNAStatus(.playing)
        session.telemetry.httpClientCount = 1
        session.captureModel.status = "Opening Living Room…"
        session.lan.remoteCaps = RendererCapabilities(rates: [44_100], bitDepths: [16], channels: 2)
        session.music.lastMusicFormat = StreamFormat(sampleRate: 176_400, bitDepth: 24, channels: 2)

        var playingChrome = QuantapSourceToSinkDACChrome()
        playingChrome.playing = 1
        session.analyser.applySourceToSinkOpeningChrome(dacChrome: playingChrome, syncMenuBar: false)
        #expect(session.output.httpSinkIdle)
        #expect(!session.output.remoteSinkReady)
        #expect(session.captureModel.status != session.output.sourceToSinkLiveStatus)
    }

    @Test func slidingTelemetryQuantizesCadenceDeduplicatesSeqAndResets() {
        let session = StreamSession(preview: .idle)
        var chrome = QuantapSourceToSinkSourceChrome()
        chrome.cadenceMeasuredHz = 44_100.26
        chrome.cadenceExpectedHz = 44_100
        chrome.cadenceLost = 1
        chrome.noData = 1
        chrome.zeroData = 1
        chrome.huntSweeps = 3
        chrome.musicControlsSeq = 1
        session.telemetry.applySourceSlidingTelemetry(chrome)
        #expect(abs(session.telemetry.tapCadenceMeasuredHz - 44_100.3) < 1e-6)
        #expect(session.telemetry.tapCadenceLost)
        #expect(session.telemetry.tapNoData)
        #expect(session.telemetry.tapZeroData)
        #expect(session.telemetry.tapHuntSweeps == 3)
        #expect(session.telemetry.lastMusicControlsSeq == 1)

        chrome.cadenceMeasuredHz = 0
        chrome.musicControlsSeq = 1
        session.telemetry.applySourceSlidingTelemetry(chrome)
        #expect(session.telemetry.tapCadenceMeasuredHz == 0)
        #expect(session.telemetry.lastMusicControlsSeq == 1)

        session.telemetry.resetSourceSlidingTelemetry()
        #expect(session.telemetry.tapCadenceMeasuredHz == 0)
        #expect(!session.telemetry.tapCadenceLost)
        #expect(session.telemetry.tapNoData)
        #expect(!session.telemetry.tapZeroData)
        #expect(session.telemetry.tapHuntSweeps == 0)
    }

    @Test func waitingStatusUsesSelectedRendererOrMonitorName() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.devices.monitorOutputName = "Mojo 2"
        #expect(session.output.sourceToSinkWaitingStatus == "Waiting for Music — Mojo 2 armed")

        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        #expect(session.output.sourceToSinkWaitingStatus == "Waiting for Music — Mojo 2 armed")

        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        #expect(session.output.outputSinkName == "Living Room")
        #expect(session.output.sourceToSinkWaitingStatus == "Waiting for Music — Living Room armed")
        #expect(session.output.openingSinkStatus == "Opening Living Room…")
        if session.output.canStartTap {
            #expect(session.output.monitoringStartStatus == "Monitoring Music — Start streams to Living Room")
        } else {
            #expect(session.output.monitoringStartStatus == "Waiting for an output sink")
        }

        session.lan.setLANMonitorEnabledState(true)
        #expect(session.output.outputSinkName == "Living Room and Mojo 2")
        #expect(session.output.sourceToSinkWaitingStatus == "Waiting for Music — Living Room and Mojo 2 armed")
        #expect(session.output.sourceToSinkLiveStatus.contains("Living Room and Mojo 2"))
    }

    @Test func armLocalTestRendererHoldsSetURIUnderHuntHold() async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer { session.http.stop() }
        try session.http.start(format: StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2))
        #expect(session.http.port != 0)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Local",
            location: #require(URL(string: "http://127.0.0.1:9999/desc.xml")),
            controlURL: URL(string: "http://127.0.0.1:9999/ctl"),
            connectionManagerURL: nil,
            kind: .localRenderer,
            udn: "uuid:local"
        ))
        session.gridHuntState = .hunting
        session.output.rendererConnected = true

        try await session.output.armLocalTestRenderer(play: false)

        #expect(session.output.rendererConnected == session.output.sourceToSinkExclusive)
        #expect(session.output.monitorLive == session.output.sourceToSinkExclusive)
        #expect(session.lan.dlnaStatus == .selected)
        #expect(session.lan.streamURL == session.http.loopbackStreamURL)
    }

    @Test func armLocalTestRendererPlayStopsWhenHALMisses() async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.http.stop()
            session.localRenderer.cancelPull()
        }
        try session.localRenderer.start()
        let device = try #require(await session.localRenderer.waitUntilListening())
        try session.http.start(format: StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2))
        #expect(session.http.port != 0)
        let pcmServer = session.http
        session.localRenderer.streamPort = { pcmServer.port }
        session.lan.setSelectedRenderer(device)
        session.lan.setOutputModeState(.localRenderer)
        session.gridHuntState = .playing

        try await session.output.armLocalTestRenderer(play: true)

        #expect(!(session.output.sourceToSinkLive))
        #expect(session.lan.dlnaStatus == .stopped)
        #expect(session.localRenderer.hopState == .stopped)
        #expect(!(session.output.monitorLive))
        #expect(session.captureModel.status.hasPrefix("Renderer failed"))
    }
}
