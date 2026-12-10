import AppKit
@testable import Quantap
import Synchronization
import XCTest

/// End-to-end live-topology tests driving `StreamSession(liveRuntimeWithoutHAL: true)` (`isPreview == false`)
/// against a real background-threaded `SessionExecutionControl(manual: false)`, active `FormatCoordinator`
/// notifications, 120 Hz `VUMeterPump` timers, loopback `PCMHTTPServer` + `LocalMediaRenderer`, and
/// concurrent mid-flight `StreamSession` teardown.
@MainActor
final class LiveRuntimeTopologyE2ETests: XCTestCase {
    static let threadedControl = SessionExecutionControl(manual: false, virtualClock: true)

    override func tearDown() async throws {
        SessionExecutionControl.activeOverride = nil
        SessionExecutionControl.activeLoopOverride.withLock { $0 = nil }
        SourceToSinkDeadlineDoor.endSyntheticTap()
        SourceToSinkDeadlineDoor.releaseRendererRing()
        try await super.tearDown()
    }

    func installThreadedSessionControl() -> SessionExecutionControl {
        let control = Self.threadedControl
        let loop = control.loop
        control.onMainNudge = nil
        SessionExecutionControl.activeOverride = control
        SessionExecutionControl.activeLoopOverride.withLock { $0 = loop }
        return control
    }

    func makePacked24BitStereoData(frames: Int = 4_096) -> Data {
        var bytes = Data(count: frames * 6)
        bytes.withUnsafeMutableBytes { raw in
            guard let ptr = raw.baseAddress?.assumingMemoryBound(to: UInt8.self) else { return }
            for idx in 0..<frames {
                let sampleL = Int32(((idx * 97) % 65_536) - 32_768) * 64 + 1
                let sampleR = Int32(((idx * 53) % 65_536) - 32_768) * 64 - 1
                let uL = UInt32(bitPattern: sampleL)
                let uR = UInt32(bitPattern: sampleR)
                let base = idx * 6
                ptr[base] = UInt8(truncatingIfNeeded: uL)
                ptr[base + 1] = UInt8(truncatingIfNeeded: uL >> 8)
                ptr[base + 2] = UInt8(truncatingIfNeeded: uL >> 16)
                ptr[base + 3] = UInt8(truncatingIfNeeded: uR)
                ptr[base + 4] = UInt8(truncatingIfNeeded: uR >> 8)
                ptr[base + 5] = UInt8(truncatingIfNeeded: uR >> 16)
            }
        }
        return bytes
    }

    func testHostPipeRegistryTokenContractRejectsRawHeapPointers() {
        var session: StreamSession? = StreamSession(liveRuntimeWithoutHAL: true)
        var token: UInt = 0
        do {
            guard let live = session else {
                XCTFail("Expected live StreamSession")
                return
            }
            token = live.hostPipeToken
            XCTAssertNotEqual(token, 0)
            XCTAssertFalse(CBridgeTokenRegistry.looksLikeRawPointer(token))
            XCTAssertFalse(CBridgeTokenRegistry.looksLikeRawPointer(0))
            XCTAssertTrue(CBridgeTokenRegistry.lookup(token, as: StreamSession.self) === live)

            let rawSessionBits = UInt(bitPattern: Unmanaged.passUnretained(live).toOpaque())
            XCTAssertTrue(CBridgeTokenRegistry.looksLikeRawPointer(rawSessionBits))
            let rawReclockBits = UInt(bitPattern: Unmanaged.passUnretained(live.reclock).toOpaque())
            XCTAssertTrue(CBridgeTokenRegistry.looksLikeRawPointer(rawReclockBits))

            let bindings = live.makeSessionExecutionPlayBindings()
            let hostBits = UInt(bitPattern: bindings.hostSession)
            let engineBits = UInt(bitPattern: bindings.engineCtx)
            XCTAssertEqual(hostBits, token)
            XCTAssertEqual(engineBits, token)
            XCTAssertFalse(CBridgeTokenRegistry.looksLikeRawPointer(hostBits))
            XCTAssertFalse(CBridgeTokenRegistry.looksLikeRawPointer(engineBits))
        }

        session = nil
        XCTAssertNil(CBridgeTokenRegistry.lookup(token, as: StreamSession.self))
    }

    func testThreadedLiveTopologySessionDrivesHostedSubsystemsHuntCommitDSPToggleAndShutdown() async throws {
        let control = installThreadedSessionControl()
        XCTAssertFalse(SessionExecutionControl.active.isManual)
        let baselineSteps = control.loop.snapshot().sessionExecutionSteps

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        XCTAssertFalse(session.isPreview)
        session.registerHostPipeCommitCallbacksIfNeeded()
        session.devices.selectedLoopbackID = 0
        session.devices.selectedMonitorID = 0
        session.lan.outputMode = .remoteRenderer
        session.lan.lanMonitorEnabled = false
        XCTAssertFalse(session.usesLocalDAC)

        let music96 = StreamFormat(sampleRate: StreamFormat.dvdTimes2, bitDepth: 24, channels: 2)
        let caps = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.cdTimes2, StreamFormat.dvdTimes2, StreamFormat.cdTimes4, StreamFormat.dvdTimes4], bits: [16, 24, 32])
        session.music.lastMusicFormat = music96
        session.inputFormat = music96
        session.format = music96
        session.tapIOFormat = music96
        session.lan.dlnaFormat = music96
        session.output.rendererCaps = caps

        session.lan.wireDiscovery(session: session)
        session.lan.mergeRenderers([])
        let playbackChanges = Mutex([Bool]())
        session.coordinator.setOnPlayerInfo { [weak session] info in
            Task { @MainActor in
                guard let session else { return }
                session.music.handlePlayerInfo(info)
            }
        }
        session.coordinator.setOnPlaybackChange { [weak session] playing in
            playbackChanges.withLock { $0.append(playing) }
            Task { @MainActor in
                guard let session, session.isMusicSource else { return }
                session.analyser.applyMusicPlaybackChange(playing: playing)
            }
        }
        session.coordinator.start()

        try session.http.start(format: music96, sourceCaps: caps)
        let pcmServer = session.http
        session.localRenderer.streamPort = { pcmServer.port }
        try session.localRenderer.start()
        let localDevice = await session.localRenderer.waitUntilListening()
        XCTAssertNotNil(localDevice)
        if let localDevice {
            session.lan.mergeRenderers([localDevice])
            session.lan.selectedRenderer = localDevice
        }

        let pcmData = makePacked24BitStereoData()
        session.buffer.reset(to: music96)
        session.buffer.setMode(.live)
        session.buffer.write(pcmData)
        session.localRenderer.playRing.reset(to: music96)
        session.localRenderer.playRing.setMode(.live)
        session.localRenderer.playRing.write(pcmData)

        session.meterPump.start()
        session.isStreaming = true
        session.gridHuntState = .playing
        session.gridLockedHz = StreamFormat.dvdTimes2
        session.captureModel.huntCadenceChrome.cadenceReady = true

        let bindings = session.makeSessionExecutionPlayBindings()
        XCTAssertEqual(bindings.control, UnsafeMutableRawPointer(control.loop.controlLoopRef))
        XCTAssertEqual(UInt(bitPattern: bindings.hostSession), session.hostPipeToken)
        XCTAssertEqual(UInt(bitPattern: bindings.engineCtx), session.hostPipeToken)

        await session.withSessionExecutionRun(playBindings: true, jobEpoch: 1) { run in
            var spawn = QuantapGridHuntJobSpawnExecutionPlan()
            quantap_grid_hunt_job_spawn_execution_plan(
                Int32(quantapGridHuntJobKindPlay),
                0,
                0,
                1,
                0,
                24,
                StreamFormat.dvdTimes2,
                1,
                &spawn
            )
            XCTAssertTrue(run.begin(kind: Int32(quantapSessionExecutionPlanJobSpawn), plan: spawn, jobEpoch: 1))
            run.shared.pointee.context = session.makeSessionExecutionRunContext(jobEpoch: 1, taskCancelled: false)
            run.shared.pointee.context.parkEpoch = 1
            run.shared.pointee.jobKind = Int32(quantapGridHuntJobKindPlay)
            run.shared.pointee.jobHz = StreamFormat.dvdTimes2
            run.shared.pointee.playBits = 24
            let status = await session.runSessionExecution(run)
            XCTAssertEqual(status, Int32(quantapSessionExecRunFinished))
        }
        XCTAssertGreaterThan(control.loop.snapshot().sessionExecutionSteps, baselineSteps)

        await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
            nonisolated(unsafe) let initialBindings = bindings
            DispatchQueue.global(qos: .userInitiated).async {
                var offMainBindings = initialBindings
                var playExec = QuantapSessionExecutionPlayExecState()
                quantap_session_play_exec_state_init(&playExec)
                playExec.rememberMusicHz = StreamFormat.dvdTimes2
                playExec.rememberMusicBits = 24
                quantap_session_execution_apply_play_exec_control(&playExec, &offMainBindings)
                cont.resume()
            }
        }
        XCTAssertEqual(session.hostPipeCommitScratch.flow.multiplierMusic, music96)

        await session.withSessionExecutionRun(playBindings: true, jobEpoch: 2) { run in
            var provePlan = QuantapGridProveApplyExecutionPlan()
            provePlan.releaseFromKeep = 1
            quantap_session_execution_run_shared_bind_grid_prove_facts(run.shared, 1, 0)
            XCTAssertTrue(run.begin(kind: Int32(quantapSessionExecutionPlanGridProveApply), plan: provePlan, jobEpoch: 2))
            run.shared.pointee.context = session.makeSessionExecutionRunContext(jobEpoch: 2, taskCancelled: false)
            let status = await session.runSessionExecution(run)
            XCTAssertEqual(status, Int32(quantapSessionExecRunFinished))
        }

        let sessionToken = session.hostPipeToken
        await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
            DispatchQueue.global(qos: .userInitiated).async {
                let sessionCtx = CBridgeTokenRegistry.rawContext(sessionToken)
                var stampArgs = QuantapHuntPackStampArgs(hz: StreamFormat.dvdTimes2)
                quantap_hunt_pack_flow_run(Int32(quantapHuntPackFlowStamp), sessionCtx, &stampArgs)

                "e2e-hunt-pack".withCString { reasonPtr in
                    var rebuildArgs = QuantapHuntPackRebuildArgs(
                        candidateHz: StreamFormat.dvdTimes2,
                        hasBitDepth: 1,
                        bitDepth: 24,
                        reason: reasonPtr
                    )
                    quantap_hunt_pack_flow_run(Int32(quantapHuntPackFlowRebuild), sessionCtx, &rebuildArgs)
                }
                cont.resume()
            }
        }

        let stepsBeforePipeOn = control.loop.snapshot().sessionExecutionSteps
        session.applyPipeMode(.mixTimesL, reason: "e2e-live-dsp-on", persist: false)
        XCTAssertTrue(session.dsp.isUpsamplingEnabled)
        session.gridLockedHz = StreamFormat.dvdTimes2
        await session.pipeModeTask?.value
        XCTAssertGreaterThan(control.loop.snapshot().sessionExecutionSteps, stepsBeforePipeOn)

        let stepsBeforePipeOff = control.loop.snapshot().sessionExecutionSteps
        session.applyPipeMode(.mix, reason: "e2e-live-dsp-off", persist: false)
        XCTAssertFalse(session.dsp.isUpsamplingEnabled)
        await session.pipeModeTask?.value
        XCTAssertGreaterThan(control.loop.snapshot().sessionExecutionSteps, stepsBeforePipeOff)
        XCTAssertEqual(session.pipeMode, .mixReady)

        session.coordinator.applyPlayback(true)
        session.coordinator.applyPlayback(false)
        try await Task.sleep(nanoseconds: 30_000_000)
        XCTAssertFalse(playbackChanges.withLock { $0.isEmpty })

        await session.rebuildPackedPipeNow(reason: "e2e-live-rebuild")
        session.analyser.refreshSessionChrome()
        XCTAssertFalse(session.signalPathSnapshot.hopsList.isEmpty)

        session.isStreaming = false
        session.meterPump.stop()
        quantap_format_coordinator_stop(session.coordinator.handle)
        await session.localRenderer.stop(reason: .serverShutdown)
        session.http.stop()
    }
}

@MainActor
extension LiveRuntimeTopologyE2ETests {
    func testMidFlightSessionTeardownChurnUnderConcurrentWorkerAndTimerCallbacks() async {
        let control = installThreadedSessionControl()
        let pcmData = makePacked24BitStereoData(frames: 2_048)

        var retiredTokens = [UInt]()
        let music88 = StreamFormat(sampleRate: StreamFormat.cdTimes2, bitDepth: 24, channels: 2)
        let caps = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.cdTimes2, StreamFormat.cdTimes4])

        for iteration in 0..<16 {
            var deadCtxBits: UInt = 0
            do {
                let session = StreamSession(liveRuntimeWithoutHAL: true)
                let token = session.hostPipeToken
                retiredTokens.append(token)
                let ctx = session.hostPipeCommitCtx()
                deadCtxBits = UInt(bitPattern: ctx)

                session.registerHostPipeCommitCallbacksIfNeeded()
                session.devices.selectedLoopbackID = 0
                session.devices.selectedMonitorID = 0
                session.lan.outputMode = .remoteRenderer
                session.lan.lanMonitorEnabled = false
                session.output.rendererCaps = caps
                session.music.lastMusicFormat = music88
                session.inputFormat = music88
                session.format = music88
                session.tapIOFormat = music88
                session.lan.dlnaFormat = music88
                session.buffer.reset(to: music88)
                session.buffer.setMode(.live)
                session.buffer.write(pcmData)
                session.isStreaming = true
                session.gridHuntState = .playing
                session.gridLockedHz = StreamFormat.cdTimes2
                session.captureModel.huntCadenceChrome.cadenceReady = true

                session.coordinator.setOnPlayerInfo { [weak session] info in
                    Task { @MainActor in
                        guard let session else { return }
                        session.music.handlePlayerInfo(info)
                    }
                }
                session.coordinator.setOnPlaybackChange { [weak session] playing in
                    Task { @MainActor in
                        guard let session else { return }
                        session.analyser.applyMusicPlaybackChange(playing: playing)
                    }
                }
                session.coordinator.start()
                session.meterPump.start()
                _ = session.makeSessionExecutionPlayBindings()

                // Drop `session` without awaiting so deinit races in-flight worker and C->Swift dispatches.
                session.applyPipeMode(iteration.isMultiple(of: 2) ? .mixTimesL : .mix, reason: "churn-\(iteration)", persist: false)
                let coordinator = session.coordinator
                coordinator.applyPlayback(iteration.isMultiple(of: 2))

                let capturedBits = deadCtxBits
                DispatchQueue.global(qos: .userInitiated).async {
                    let rawCtx = UnsafeMutableRawPointer(bitPattern: capturedBits)
                    quantap_dsp_multiplier_apply(rawCtx, StreamFormat.cdTimes2, 24, 2, 0)
                }
            }

            if let lastToken = retiredTokens.last {
                XCTAssertNil(CBridgeTokenRegistry.lookup(lastToken, as: StreamSession.self))
            }
            let capturedBits = deadCtxBits
            await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
                DispatchQueue.global(qos: .utility).async {
                    let rawCtx = UnsafeMutableRawPointer(bitPattern: capturedBits)
                    quantap_dsp_multiplier_apply(rawCtx, StreamFormat.cdRate, 16, 2, 0)
                    var stampArgs = QuantapHuntPackStampArgs(hz: StreamFormat.cdRate)
                    quantap_hunt_pack_flow_run(Int32(quantapHuntPackFlowStamp), rawCtx, &stampArgs)
                    cont.resume()
                }
            }
        }

        for token in retiredTokens {
            XCTAssertNil(CBridgeTokenRegistry.lookup(token, as: StreamSession.self))
        }

        let wakeRun = SessionExecutionRun()
        var wakePlan = QuantapGridHuntApplyWakePlan()
        wakePlan.count = 1
        wakePlan.ops.0 = Int32(quantapGridHuntApplyWakeOpTickProveRelease)
        XCTAssertTrue(wakeRun.begin(kind: Int32(quantapSessionExecutionPlanGridHuntApplyWake), plan: wakePlan))
        let wakeStatus = await control.step(wakeRun)
        XCTAssertEqual(wakeStatus, Int32(quantapSessionExecRunFinished))
    }
}
