import Foundation

let quantapMixHALListenerTrampoline: @convention(c) (UnsafeMutableRawPointer?, Double) -> Void = { ctx, hz in
    guard let ctx else { return }
    let token = UInt(bitPattern: ctx)
    Task { @MainActor in
        guard let session = CBridgeTokenRegistry.lookup(token, as: StreamSession.self) else { return }
        if hz >= StreamFormat.minRate {
            session.setIfChanged(\.devices.loopbackSampleRate, hz)
        }
    }
}

extension StreamSession {
    var gridHuntParkJobInFlight: Bool {
        get { quantap_hunt_pack_park_live_in_flight() != 0 }
        set { quantap_hunt_pack_park_live_set_in_flight(newValue ? 1 : 0) }
    }
}

enum MixClockHuntEpochDoor {
    static func read(_ loop: OpaquePointer?) -> UInt64 {
        guard let loop else { return 0 }
        return quantap_control_mix_clock_hunt_epoch(loop)
    }
}

extension StreamSession {
    func mixHALEngineIds() -> QuantapMixHALEngineIds {
        var ids = QuantapMixHALEngineIds()
        ids.loopback = devices.selectedLoopbackID
        ids.outputDevice = devices.selectedMonitorID
        ids.localDAC = devices.selectedMonitorID
        ids.localDACClock = devices.selectedMonitorID
        ids.tapASBDHz = devices.tapSampleRate
        ids.processTapCapture = devices.captureKind == .processTap ? 1 : 0
        ids.tapIOStartArmed = captureModel.tapIOStartArmed ? 1 : 0
        ids.tapBoundOrMinted = captureModel.tapTCCClientMinted ? 1 : 0
        return ids
    }

    func applyMixHALHijackResult2(_ result: inout QuantapMixHALHijackResult, installListener: Bool) {
        if result.kind == quantapMixHALHijackMissing {
            setIfChanged(\.devices.systemOutputIsLoopback, false)
            return
        }
        if devices.selectedLoopbackID != result.loopback {
            mixHALListenerStop()
            setIfChanged(\.devices.selectedLoopbackID, result.loopback)
        }
        let name = quantapBridgedFixedCString(result.name)
        setIfChanged(\.devices.loopbackDeviceName, name)
        setIfChanged(\.devices.musicMixDeviceName, name)
        setIfChanged(\.devices.outputDeviceName, name)
        if result.loopbackHz >= StreamFormat.minRate {
            setIfChanged(\.devices.loopbackSampleRate, result.loopbackHz)
        }
        setIfChanged(\.devices.systemOutputIsLoopback, result.systemOutputIsLoopback != 0)
        if installListener {
            mixHALListenerStart(result.loopback)
        }
    }

    func mixHALListenerStart(_ loopback: AudioObjectID) {
        guard let loop = SessionExecutionControl.activeLoop.controlLoopRef else { return }
        _ = quantap_mix_hal_listener_install(
            loopback,
            loop,
            quantapMixHALListenerTrampoline,
            hostPipeCommitCtx()
        )
    }

    nonisolated func mixHALListenerStop() {
        quantap_mix_hal_listener_remove()
    }

    func hijackLoopbackAtLaunch(preferred: AudioObjectID = 0) async -> LoopbackHijackResult {
        let ids = mixHALEngineIds()
        var result = await runOnHALWorker {
            StreamSession.hijackMixHALLoopback(preferred: preferred, ids: ids)
        }
        return applyLoopbackHijack(&result)
    }

    func adoptCppLaunchLoopbackChrome(preferred: AudioObjectID = 0) async {
        let ids = mixHALEngineIds()
        var result = await runOnHALWorker {
            StreamSession.adoptLaunchMixHALLoopback(preferred: preferred, ids: ids)
        }
        applyMixHALHijackResult2(&result, installListener: result.kind != quantapMixHALHijackMissing)
    }

    func hijackLoopback(to deviceID: AudioObjectID) async {
        guard deviceID != 0 else { return }
        let ids = mixHALEngineIds()
        var result = await runOnHALWorker {
            StreamSession.selectMixHALLoopback(device: deviceID, ids: ids)
        }
        if result.skippedAfterAllow != 0 {
            QuantapLog.mixClock(.debug, "mix-clock skip loopback identity after Allow", component: .mixClock)
            return
        }
        applyMixHALHijackResult2(&result, installListener: result.kind != quantapMixHALHijackMissing)
    }

    nonisolated static func hijackMixHALLoopback(
        preferred: AudioObjectID,
        ids: QuantapMixHALEngineIds
    ) -> QuantapMixHALHijackResult {
        guard let loop = SessionExecutionControl.activeLoop.controlLoopRef else {
            return QuantapMixHALHijackResult()
        }
        var ids = ids
        var result = QuantapMixHALHijackResult()
        _ = quantap_control_mix_hal_hijack_loopback(loop, preferred, &ids, &result)
        return result
    }

    private nonisolated static func adoptLaunchMixHALLoopback(
        preferred: AudioObjectID,
        ids: QuantapMixHALEngineIds
    ) -> QuantapMixHALHijackResult {
        guard let loop = SessionExecutionControl.activeLoop.controlLoopRef else {
            return QuantapMixHALHijackResult()
        }
        var ids = ids
        var result = QuantapMixHALHijackResult()
        _ = quantap_control_mix_hal_adopt_launch_loopback(loop, preferred, &ids, &result)
        return result
    }

    private nonisolated static func selectMixHALLoopback(
        device: AudioObjectID,
        ids: QuantapMixHALEngineIds
    ) -> QuantapMixHALHijackResult {
        guard let loop = SessionExecutionControl.activeLoop.controlLoopRef else {
            return QuantapMixHALHijackResult()
        }
        var ids = ids
        var result = QuantapMixHALHijackResult()
        _ = quantap_control_mix_hal_select_loopback(loop, device, &ids, &result)
        return result
    }

    func applyLoopbackHijack(_ result: inout QuantapMixHALHijackResult) -> LoopbackHijackResult {
        applyMixHALHijackResult2(&result, installListener: true)
        if result.kind == quantapMixHALHijackMissing {
            return .missing
        }
        return .hijacked(
            name: quantapBridgedFixedCString(result.name),
            isLoopbackDriver: result.isLoopbackDriver != 0
        )
    }
}

extension StreamSession {
    func restoreOutputAfterAbortedReclockNow() {
        quantap_packed_pipe_abort_restore(hostPipeCommitCtx())
        volume.applyPanAndPublishDecibels()
        syncLiveSessionPhase()
    }
}

extension StreamSession {
    func runOnHALWorker<T: Sendable>(_ work: @escaping @Sendable () -> T) async -> T {
        if CaptureHALWorker.isCurrent {
            return work()
        }
        return await withCheckedContinuation { continuation in
            let hop: @Sendable () -> Void = {
                continuation.resume(returning: work())
            }
            CaptureHALWorker.async(execute: hop)
        }
    }
}
