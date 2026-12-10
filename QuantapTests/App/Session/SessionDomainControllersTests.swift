import os
@testable import Quantap
import XCTest

@MainActor
final class SessionDomainControllersTests: XCTestCase {
    func testSessionComposesOwnedDomainControllers() throws {
        let session = StreamSession(preview: .idle)

        session.volume.outputBalance = 12
        XCTAssertEqual(session.volume.outputBalance, 12)
        session.volume.outputBalance = -8
        XCTAssertEqual(session.volume.outputBalance, -8)

        session.volume.resetDevicePickState()
        session.volume.userChoseHardware = true
        session.volume.unknownDACHardwareEnabled = true
        session.volume.resetDevicePickState()
        XCTAssertFalse(session.volume.userChoseHardware)
        XCTAssertFalse(session.volume.unknownDACHardwareEnabled)

        session.volume.clearHardwareVolumeSupport()
        XCTAssertFalse(session.volume.hardwareVolumeAvailable)
        XCTAssertEqual(session.volume.hardwareVolumeKind, .none)
        XCTAssertNil(session.volume.hardwareVolumeRange)
        XCTAssertEqual(session.volume.volumeAttenuatorStages, 1)

        let remote = try DLNARenderer(
            name: "Living Room",
            location: XCTUnwrap(URL(string: "http://192.168.1.50:8200/desc.xml")),
            controlURL: XCTUnwrap(URL(string: "http://192.168.1.50:8200/ctl")),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room-1"
        )
        session.lan.selectedRenderer = remote
        let profile = session.lan.ensureRemoteRendererProfile(remote)
        XCTAssertEqual(profile.name, "Living Room")
        XCTAssertEqual(session.lan.selectedRemoteRendererProfile()?.key, remote.profileKey)
        session.lan.updateSelectedRemoteRendererProfile {
            $0.maxRate = 192_000
            $0.maxDepth = 24
        }
        XCTAssertEqual(session.lan.ceilingForSelectedRemoteRenderer()?.maxRate, 192_000)
        XCTAssertEqual(session.lan.ceilingForSelectedRemoteRenderer()?.maxDepth, 24)
        session.lan.loadRemoteRendererCeilingChoices()
        XCTAssertEqual(session.lan.remoteRendererMaxRateChoice, 192_000)
        XCTAssertEqual(session.lan.remoteRendererMaxDepthChoice, 24)

        let g1 = session.devices.supersedeDACRetargetJobs(.deviceList)
        let g2 = session.devices.supersedeDACRetargetJobs(.deviceList)
        XCTAssertGreaterThan(g2, g1)
        XCTAssertTrue(session.devices.deviceListJobShouldAbort(g1))
        XCTAssertFalse(session.devices.deviceListJobShouldAbort(g2))

        session.devices.dacIntegerClientDeclined = true
        session.devices.dacHALClientKind = .float32Declined
        session.devices.dacPhysicalSampleRate = 96_000
        session.devices.clearStaleDACCardClock()
        XCTAssertFalse(session.devices.dacIntegerClientDeclined)
        XCTAssertEqual(session.devices.dacHALClientKind, .idle)
        XCTAssertEqual(session.devices.dacPhysicalSampleRate, 0)

        session.devices.dacCardModeText = "UAC2 Async"
        session.devices.dacCardDriftText = "+4 ppm"
        session.devices.dacCardBufferText = "52 ms"
        session.devices.dacCardSyncWarn = true
        session.devices.refreshDACCardStatus(isPreview: true)
        XCTAssertEqual(session.devices.dacCardModeText, "")
        XCTAssertEqual(session.devices.dacCardDriftText, "")
        XCTAssertEqual(session.devices.dacCardBufferText, "")
        XCTAssertFalse(session.devices.dacCardSyncWarn)

        session.music.applyPlayerInfoTitle("Miles Davis — So What", http: session.http)
        XCTAssertEqual(session.http.didlArtist, "Miles Davis")
        XCTAssertEqual(session.http.didlTitle, "So What")
        XCTAssertEqual(session.music.musicTrackTitle, "Miles Davis — So What")

        session.music.musicAlbumName = "Old Album"
        session.music.pendingTrackChrome = PendingTrackChrome(
            trackKey: "Bill Evans — Waltz for Debby",
            title: "Bill Evans — Waltz for Debby",
            album: "Waltz for Debby",
            clearAlbum: true,
            invalidateMusicLog: true
        )
        var invalidated = false
        session.music.flushPendingTrackChrome(http: session.http) {
            invalidated = true
        }
        XCTAssertNil(session.music.pendingTrackChrome)
        XCTAssertEqual(session.music.musicAlbumName, "Waltz for Debby")
        XCTAssertEqual(session.http.didlArtist, "Bill Evans")
        XCTAssertEqual(session.http.didlTitle, "Waltz for Debby")
        XCTAssertTrue(invalidated)

        session.dsp.dspPhase = .minimum
        XCTAssertEqual(session.dsp.dspPhase, .minimum)
        session.dsp.always24BitPipe = true
        XCTAssertTrue(session.dsp.always24BitPipe)
    }

    func testVolumeControllerStartupAndBalanceSchedule() throws {
        let suiteName = "com.quantap.tests.volume-controller.\(UUID().uuidString)"
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suiteName))
        defer { defaults.removePersistentDomain(forName: suiteName) }

        defaults.set(0.95, forKey: StreamSession.outputVolumeKey)
        defaults.set(-15, forKey: StreamSession.outputBalanceKey)
        defaults.set(false, forKey: StreamSession.unitVolumeDACBumpKey)

        let controller = SessionVolumeController()
        for capPercent in [40, 60, 80, 100] {
            defaults.set(capPercent, forKey: StreamSession.outputVolumeSafetyPercentKey)
            controller.restoreStartupSettings(defaults: defaults)
            XCTAssertEqual(controller.outputVolumeSafetyPercent, capPercent)
            XCTAssertEqual(controller.outputVolume, min(0.95, Double(capPercent) / 100.0), accuracy: 0.0001)
        }
        XCTAssertEqual(controller.outputBalance, -15)
        XCTAssertFalse(controller.unitVolumeDACBumpEnabled)

        XCTAssertFalse(controller.scheduleBalanceCommit(-15, after: 10_000_000) {})
        let committed = expectation(description: "balance commit")
        XCTAssertTrue(controller.scheduleBalanceCommit(20, after: 10_000_000) {
            committed.fulfill()
        })
        XCTAssertEqual(controller.outputBalance, 20)
        wait(for: [committed], timeout: 1.0)
    }

    func testChosenVolumeSafetyCapEnforcesEveryUpperLimit() {
        let session = StreamSession(preview: .streaming)

        for capPercent in [40, 60, 80, 100] {
            let capScalar = Double(capPercent) / 100.0
            session.volume.setOutputVolumeSafetyPercent(capPercent, persist: false)
            XCTAssertEqual(session.volume.outputVolumeSafetyPercent, capPercent)

            session.volume.setOutputVolume(1.0, persist: false)
            XCTAssertEqual(session.volume.outputVolume, capScalar, accuracy: 0.0001)
            XCTAssertEqual(session.volume.cappedOutputVolume, capScalar, accuracy: 0.0001)
            XCTAssertEqual(
                session.volume.unitVolumeCeilingDb(),
                HALDeviceVolume.decibels(scalar: capScalar, range: session.volume.volumeDecibelRange),
                accuracy: 0.01
            )

            // Even direct out-of-range assignment stays capped at the chosen upper limit.
            session.volume.outputVolume = 1.0
            XCTAssertEqual(session.volume.cappedOutputVolume, capScalar, accuracy: 0.0001)
            session.volume.setOutputVolumeSafetyPercent(capPercent, persist: false)
            XCTAssertEqual(session.volume.outputVolume, capScalar, accuracy: 0.0001)
        }

        // Stepping the chosen cap down clamps current volume to each new upper limit.
        session.volume.setOutputVolumeSafetyPercent(100, persist: false)
        session.volume.setOutputVolume(0.95, persist: false)
        XCTAssertEqual(session.volume.outputVolume, 0.95, accuracy: 0.0001)

        for nextCap in [80, 60, 40] {
            session.volume.setOutputVolumeSafetyPercent(nextCap, persist: false)
            XCTAssertEqual(session.volume.outputVolume, Double(nextCap) / 100.0, accuracy: 0.0001)
        }
    }

    func testOutputControllerBranchesAndResetReadiness() {
        let output = SessionOutputController()
        XCTAssertFalse(output.canStartTap(
            selectedMonitorID: 0,
            usesLocalRenderer: false,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: false
        ))

        output.rendererReady = true
        XCTAssertFalse(output.canStartTap(
            selectedMonitorID: 0,
            usesLocalRenderer: false,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: true
        ))
        XCTAssertTrue(output.canStartTap(
            selectedMonitorID: 42,
            usesLocalRenderer: false,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: true
        ))
        XCTAssertFalse(output.canStartTap(
            selectedMonitorID: 42,
            usesLocalRenderer: false,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: true,
            outputIsUnsafe: true
        ))

        // Local renderer: requires serverReady && rendererConnected && dacReady
        XCTAssertFalse(output.canStartTap(
            selectedMonitorID: 42,
            usesLocalRenderer: true,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: true
        ))
        output.serverReady = true
        output.rendererConnected = true
        XCTAssertTrue(output.canStartTap(
            selectedMonitorID: 42,
            usesLocalRenderer: true,
            usesRemoteHTTP: false,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: true
        ))

        // Remote HTTP without Local DAC vs with Local DAC
        XCTAssertFalse(output.canStartTap(
            selectedMonitorID: 0,
            usesLocalRenderer: false,
            usesRemoteHTTP: true,
            selectedIsRemoteRenderer: false,
            isLocalDACMode: false
        ))
        XCTAssertTrue(output.canStartTap(
            selectedMonitorID: 0,
            usesLocalRenderer: false,
            usesRemoteHTTP: true,
            selectedIsRemoteRenderer: true,
            isLocalDACMode: false
        ))
        XCTAssertFalse(output.canStartTap(
            selectedMonitorID: 0,
            usesLocalRenderer: false,
            usesRemoteHTTP: true,
            selectedIsRemoteRenderer: true,
            isLocalDACMode: true
        ))
        XCTAssertTrue(output.canStartTap(
            selectedMonitorID: 42,
            usesLocalRenderer: false,
            usesRemoteHTTP: true,
            selectedIsRemoteRenderer: true,
            isLocalDACMode: true
        ))

        output.rendererCapsLabel = "44.1–192 kHz"
        output.monitorLive = true
        output.resetReadiness()
        XCTAssertEqual(output.rendererCaps, .unknown)
        XCTAssertEqual(output.rendererCapsLabel, "—")
        XCTAssertEqual(output.pipeCeiling, .unknown)
        XCTAssertFalse(output.rendererReady)
        XCTAssertFalse(output.serverReady)
        XCTAssertFalse(output.rendererConnected)
        XCTAssertFalse(output.monitorLive)
    }
}

@MainActor
extension SessionDomainControllersTests {
    func testFineGrainedObservableIsolationBetweenCaptureAndOutputModels() {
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
        XCTAssertFalse(outputInvalidated.withLock { $0 })
        XCTAssertEqual(session.captureModel.status, "Playing 96 kHz · 24-bit")
        XCTAssertEqual(session.captureModel.tapPayloadBadge, TapPayloadKind.float24.badge)

        let captureInvalidated = OSAllocatedUnfairLock(initialState: false)
        withObservationTracking {
            _ = session.captureModel.status
            _ = session.captureModel.tapPayloadKind
        } onChange: {
            captureInvalidated.withLock { $0 = true }
        }

        // Output readiness updates invalidate output observers without invalidating capture observers.
        session.output.rendererReady.toggle()
        XCTAssertTrue(outputInvalidated.withLock { $0 })
        XCTAssertFalse(captureInvalidated.withLock { $0 })

        session.captureModel.resetIdleChrome()
        XCTAssertTrue(captureInvalidated.withLock { $0 })
        XCTAssertEqual(session.captureModel.status, "Idle — start Music and pick a renderer")
        XCTAssertEqual(session.captureModel.tapPayloadKind, .unknown)
    }

    func testGridHuntControllerBranchesAndPreviewDeinitRestoresOuterSnapshots() throws {
        let suiteName = "com.quantap.tests.grid-hunt-controller.\(UUID().uuidString)"
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suiteName))
        defer {
            defaults.removePersistentDomain(forName: suiteName)
            IOProcAllowance.reset()
            _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        }

        let hunt = SessionGridHuntController()
        let custom = Array(GridHuntOrder.productionRates.reversed())
        XCTAssertFalse(hunt.applyPreset(.production, persist: false, defaults: defaults))
        XCTAssertTrue(hunt.applyCustomOrder(custom, persist: true, defaults: defaults))
        XCTAssertEqual(hunt.orderPreset, .custom)
        XCTAssertEqual(hunt.orderCustom, custom)
        XCTAssertFalse(hunt.applyCustomOrder([], persist: false, defaults: defaults))

        let restored = SessionGridHuntController()
        defaults.set(false, forKey: StreamSession.useTrackSampleRateHistoryKey)
        restored.restoreStartupSettings(defaults: defaults)
        XCTAssertFalse(restored.useTrackSampleRateHistory)
        XCTAssertEqual(restored.orderPreset, .custom)
        XCTAssertEqual(restored.orderCustom, custom)

        XCTAssertTrue(restored.resetOrderToProduction(persist: true, defaults: defaults))
        XCTAssertFalse(restored.resetOrderToProduction(persist: false, defaults: defaults))
        XCTAssertFalse(restored.setIOProcAllowance(hz: 12_345, dial: .scrub, count: 2, persist: false, defaults: defaults))
        XCTAssertTrue(restored.setIOProcAllowance(hz: 96_000, dial: .scrub, count: 3, persist: true, defaults: defaults))

        restored.pendingLockHz = 96_000
        restored.pendingLockAt = Date()
        restored.parkSeedHz = 88_200
        restored.seedIdentity = TrackRateIdentity.make(persistentID: "7", trackKey: "A — B")
        restored.clearHistorySeedAndPendingLock()
        XCTAssertNil(restored.pendingLockHz)
        XCTAssertNil(restored.pendingLockAt)
        XCTAssertNil(restored.parkSeedHz)
        XCTAssertNil(restored.seedIdentity)

        let t1 = Task<Void, Never> { try? await Task.sleep(nanoseconds: 5_000_000_000) }
        let t2 = Task<Void, Never> { try? await Task.sleep(nanoseconds: 5_000_000_000) }
        restored.gridHuntTask = t1
        restored.cadenceWaitTask = t2
        restored.pendingSpawn = {}
        restored.cancelRunningTasks()
        XCTAssertTrue(t1.isCancelled)
        XCTAssertTrue(t2.isCancelled)
        XCTAssertNil(restored.gridHuntTask)
        XCTAssertNil(restored.cadenceWaitTask)
        XCTAssertNil(restored.pendingSpawn)
        restored.resetListeningDefaults()
        XCTAssertEqual(restored.orderPreset, .production)

        // Ephemeral preview sessions must not clobber outer PipeSource / MixClockFollow C++ bindings on deinit.
        let outer = StreamSession(preview: .idle)
        outer.gridHuntState = .playing
        outer.gridLockedHz = 96_000
        outer.mixClockFollowsMusic = false
        do {
            let transient = StreamSession(preview: .idle)
            transient.gridHuntState = .hunting
            transient.mixClockFollowsMusic = true
            XCTAssertEqual(quantap_pipe_source_bound_phase(), Int32(quantapTrackRatePhaseHunting))
            XCTAssertEqual(quantap_mix_clock_follow_bound_reads(), 1)
        }
        XCTAssertEqual(quantap_pipe_source_bound_phase(), Int32(quantapTrackRatePhasePlaying))
        XCTAssertEqual(quantap_mix_clock_follow_bound_reads(), 0)

        let bindProbe = Task<Void, Never> { try? await Task.sleep(nanoseconds: 5_000_000_000) }
        let genBefore = outer.bindGeneration
        outer.bindInProgress = true
        outer.bindTask = bindProbe
        outer.output.cancelBindTask()
        XCTAssertTrue(bindProbe.isCancelled)
        XCTAssertNil(outer.bindTask)
        XCTAssertFalse(outer.bindInProgress)
        XCTAssertEqual(outer.bindGeneration, genBefore &+ 1)

        var deinitPipeProbe: Task<Void, Never>?
        do {
            let scoped = StreamSession(preview: .idle)
            let p = Task<Void, Never> { try? await Task.sleep(nanoseconds: 5_000_000_000) }
            scoped.pipeModeTask = p
            deinitPipeProbe = p
            let browser = SSDPBrowser()
            browser.stop()
        }
        XCTAssertEqual(deinitPipeProbe?.isCancelled, true)
        _ = outer
    }

    func testHostPipeRunOnMainAndAsync() async {
        // On main thread, both run inline on @MainActor.
        let syncResult = hostPipeRunOnMain { 42 }
        XCTAssertEqual(syncResult, 42)

        var asyncRanInline = false
        hostPipeRunOnMainAsync {
            asyncRanInline = Thread.isMainThread
        }
        XCTAssertTrue(asyncRanInline)

        // From a background queue, hostPipeRunOnMain returns synchronously and hostPipeRunOnMainAsync runs without blocking.
        let exp = expectation(description: "off-main async")
        DispatchQueue.global().async {
            let bgSync = hostPipeRunOnMain { Thread.isMainThread }
            XCTAssertTrue(bgSync)
            hostPipeRunOnMainAsync {
                XCTAssertTrue(Thread.isMainThread)
                exp.fulfill()
            }
        }
        await fulfillment(of: [exp], timeout: 2.0)
    }
}
