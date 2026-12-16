import Foundation
import os

/// Thread-safe C control-loop handle; posts and wait cancellations may run from any thread.
final class SessionExecutionControlLoop: @unchecked Sendable {
    enum ThreadPolicy {
        case softRT
        case userInteractive
    }

    private let control: OpaquePointer?
    private let bindsSessionExecution: Bool

    init(
        manual: Bool,
        virtualClock: Bool = false,
        threadPolicy: ThreadPolicy = .softRT,
        bindSessionExecution: Bool = false
    ) {
        bindsSessionExecution = bindSessionExecution
        control = Self.makeControl(manual: manual, virtualClock: virtualClock, threadPolicy: threadPolicy)
        if control != nil, bindsSessionExecution {
            bindSessionExecutionMixClockHAL()
        }
    }

    deinit {
        if control != nil, bindsSessionExecution {
            if self !== SessionExecutionControl.sharedLoop {
                SessionExecutionControl.sharedLoop.bindSessionExecutionMixClockHAL()
            } else {
                bindSessionExecutionMixClockHAL(unbind: true)
            }
        }
        quantap_control_destroy(control)
    }

    func bindSessionExecutionMixClockHAL(unbind: Bool = false) {
        quantap_control_bind_session_execution(unbind ? nil : control)
    }

    private static func makeControl(
        manual: Bool,
        virtualClock: Bool,
        threadPolicy: ThreadPolicy = .softRT
    ) -> OpaquePointer? {
        let mode = manual ? Int32(quantapControlModeManual) : Int32(quantapControlModeThreaded)
        let clock = virtualClock ? Int32(quantapControlClockVirtual) : Int32(quantapControlClockSteady)
        let thread = threadPolicy == .userInteractive
            ? Int32(quantapControlThreadUserInteractive)
            : Int32(quantapControlThreadSoftRT)
        return quantap_control_create_with_thread(mode, clock, thread)
    }

    func setMainNotify(_ notify: QuantapControlNotify, owner: UnsafeMutableRawPointer) {
        quantap_control_set_main_notify(control, notify, owner)
    }

    func setLoopNotify(_ notify: QuantapControlNotify, owner: UnsafeMutableRawPointer) {
        quantap_control_set_loop_notify(control, notify, owner)
    }

    func postStep(_ run: SessionExecutionRun, token: UInt64) -> Bool {
        quantap_control_post_session_execution_step(control, run.handle, token) == 1
    }

    func postSession(_ payload: QuantapControlSessionPayload) -> Bool {
        var copy = payload
        return quantap_control_post_session(control, &copy) == 1
    }

    var controlLoopRef: OpaquePointer? {
        control
    }

    func postMixClockRequest(
        rate: Double,
        authority: Int32,
        huntEpoch: UInt64,
        path: Int32,
        token: UInt64
    ) -> Bool {
        var payload = QuantapControlMixClockRequestPayload(rate: rate, huntEpoch: huntEpoch, authority: authority, path: path)
        return quantap_control_post_mix_clock_request(control, &payload, token) == 1
    }

    func postMixClockBindTap(tapPath: UInt64, token: UInt64) -> Bool {
        quantap_control_post_mix_clock_bind_tap(control, tapPath, token) == 1
    }

    func postMixClockTapNativeHz(hz: Double, guardHz: Double, token: UInt64) -> Bool {
        quantap_control_post_mix_clock_tap_native_hz(control, hz, guardHz, token) == 1
    }

    func postMixClockResetLedger(token: UInt64) -> Bool {
        quantap_control_post_mix_clock_reset_ledger(control, token) == 1
    }

    func postPipeModeSourceWait(token: UInt64) -> Bool {
        quantap_control_post_pipe_mode_source_wait(control, token) == 1
    }

    func postWait(_ box: SessionExecutionControlWaitBox, period: UInt64, timeout: UInt64, token: UInt64) -> Bool {
        let boxToken = CBridgeTokenRegistry.retainRegister(box)
        let ctx = CBridgeTokenRegistry.rawContext(boxToken)
        let poll = box.poll != nil ? SessionExecutionControlWaitBox.pollTrampoline : nil
        guard quantap_control_post_wait(
            control, poll, CBridgeTokenRegistry.releaseCallback, ctx, period, timeout, token
        ) == 1 else {
            CBridgeTokenRegistry.unregister(boxToken)
            return false
        }
        return true
    }

    func postRunDetached(_ box: SessionExecutionControlRunBox) -> Bool {
        let boxToken = CBridgeTokenRegistry.retainRegister(box)
        let ctx = CBridgeTokenRegistry.rawContext(boxToken)
        guard quantap_control_post_run_detached_owned(
            control, SessionExecutionControlRunBox.trampoline, CBridgeTokenRegistry.releaseCallback, ctx
        ) == 1 else {
            CBridgeTokenRegistry.unregister(boxToken)
            return false
        }
        return true
    }

    func isLoopThread() -> Bool {
        quantap_control_is_loop_thread(control) == 1
    }

    func cancelWait(token: UInt64) -> Bool {
        quantap_control_cancel_wait(control, token) == 1
    }

    func signalWait(token: UInt64) -> Bool {
        quantap_control_signal_wait(control, token) == 1
    }

    /// Virtual clock only; returns false on the steady clock.
    func advance(nanoseconds: UInt64) -> Bool {
        quantap_control_advance(control, nanoseconds) == 1
    }

    func pump() -> UInt32 {
        quantap_control_pump(control, UInt32.max)
    }

    func takeCompletion() -> QuantapControlCompletion? {
        var out = QuantapControlCompletion()
        return quantap_control_take_completion(control, &out) == 1 ? out : nil
    }

    func snapshot() -> QuantapControlSnapshot {
        var out = QuantapControlSnapshot()
        quantap_control_read_snapshot(control, &out)
        return out
    }
}

extension StreamSession {
    func commitSessionExecutionRunSnapshot(_ snap: QuantapSessionExecutionSnapshot) {
        orchestrationChrome.syncExecutionSnapshot(snap)
    }
}

extension StreamSession {
    /// Widens Always-24 / Always-32 at HTTP egress while keeping the ring container unchanged.
    func httpAdoptPackedPipe(_ pipe: StreamFormat) {
        let content = packedPipeSinkContentDepth(for: pipe)
        http.adoptFormat(pipe, sinkContentBits: content)
    }

    func packedPipeSinkContentDepth(for pipe: StreamFormat) -> Int {
        if pipe.bitDepth < 32 {
            return pipe.bitDepth
        }
        let musicBits = PackedPipe.packedNativeBits(musicBits: min(24, music.lastMusicFormat.bitDepth), tapBits: tapNativeBits)
        return PackedPipe.sinkContentDepth(
            musicBits: musicBits,
            dspOn: dsp.isUpsamplingEnabled,
            always24: dsp.always24BitPipe,
            rendererMax: rendererMaxBitDepth,
            dspOutputBits: liveDSPOutputBits,
            always32: dsp.always32BitPipe
        )
    }
}

extension StreamSession {
    /// Opens `device` silently at its current nominal rate without setting sample rate.
    /// `onlyWhileHeld` leaves the DAC alone while pipe-ready USB may be programmed.
    @discardableResult
    func openLocalDACAtNominalWhileHuntHolds(
        device: AudioDeviceID,
        bits: Int,
        channels: Int,
        onlyWhileHeld: Bool = false
    ) -> Bool {
        var nominalHz = 0.0
        let handled = quantap_local_dac_open_nominal_while_hunt_holds(
            device,
            Int32(bits),
            Int32(channels),
            onlyWhileHeld ? 1 : 0,
            &nominalHz
        ) != 0
        guard handled, nominalHz >= StreamFormat.minRate else { return handled }
        let openFmt = StreamFormat(sampleRate: nominalHz, bitDepth: bits == 0 ? 24 : bits, channels: channels == 0 ? 2 : channels)
        localRenderer.formatHint = openFmt
        localRenderer.outputDeviceID = device
        localRenderer.playRing.resetForSetup(format: openFmt)
        return true
    }

    /// Re-checks that the Source rate is still proven after an `await` that could span a hunt repark.
    @discardableResult
    func reenterPipeReadyUSBGate(label: String) -> Bool {
        let may = quantap_grid_session_may_program_pipe_ready_usb_now() != 0
        if !may {
            QuantapLog.mixClock(.general, "\(label) held after await — rate unproven", component: .hunt)
        }
        return may
    }

    /// Re-checks that egress is still proven (even when not streaming) after an `await`.
    @discardableResult
    func reenterEgressProvenGate(label: String) -> Bool {
        let may = quantap_grid_session_may_egress_proven_gate(policyCode(gridHuntState)) != 0
        if !may {
            QuantapLog.mixClock(.general, "\(label) held after await — rate unproven phase=\(gridHuntState)", component: .hunt)
        }
        return may
    }
}

extension StreamSession {
    func refreshSessionExecutionHuntPackRunContext(_ ctx: inout QuantapSessionExecutionRunContext) {
        let music = StreamFormat(
            sampleRate: LocalDACClock.liveRate(ctx.mixWriteRate, or: gridHuntCandidateHz),
            bitDepth: 24,
            channels: 2
        )
        let mixNative = analyser.nativeFormat(for: music)
        let pipe = analyser.pipeFormat(for: music)
        let target = dsp.isUpsamplingEnabled ? output.egressResolved(pipe) : pipe
        let buffer = buffer.format
        var inputs = QuantapSessionExecutionHuntPackSensorInputs()
        inputs.huntPackHz = quantap_hunt_pack_sensor_hz(
            dsp.isUpsamplingEnabled ? 1 : 0,
            0,
            devices.tapSampleRate,
            buffer.sampleRate,
            (inputFormat ?? format).sampleRate
        )
        inputs.mixNativeHz = mixNative.sampleRate
        inputs.targetRate = target.sampleRate
        inputs.targetDepth = Int32(target.bitDepth)
        inputs.targetChannels = Int32(target.channels)
        inputs.targetFloat = target.isFloat ? 1 : 0
        inputs.bufferRate = buffer.sampleRate
        inputs.bufferDepth = Int32(buffer.bitDepth)
        inputs.bufferChannels = Int32(buffer.channels)
        inputs.bufferFloat = buffer.isFloat ? 1 : 0
        inputs.dspLoopLive = captureModel.signalPathDSPLiveAttached ? 1 : 0
        inputs.lockOwnsEgress = GridSession.ownsLockRate(gridHuntState) ? 1 : 0
        inputs.dspUpsampling = dsp.isUpsamplingEnabled ? 1 : 0
        sessionExecutionRefreshHuntPackRunContext(&ctx, &inputs)
    }

    private func sessionExecutionRefreshHuntPackRunContext(
        _ ctx: UnsafeMutablePointer<QuantapSessionExecutionRunContext>,
        _ inputs: UnsafePointer<QuantapSessionExecutionHuntPackSensorInputs>
    ) {
        quantap_session_execution_refresh_hunt_pack_run_context(ctx, inputs)
    }
}

extension SessionExecutionControl {
    func mixClockRequest(
        rate: Double,
        authority: Int32,
        huntEpoch: UInt64,
        path: Int32
    ) async -> (mix: Double, didSet: Bool, status: Int32) {
        let done = await perform(
            post: { token in
                loop.postMixClockRequest(rate: rate, authority: authority, huntEpoch: huntEpoch, path: path, token: token)
            },
            fallback: { Self.completion(status: Int32(quantapMixClockStatusAborted)) }
        )
        return (done.rate, done.didSet != 0, done.status)
    }

    func postMixClockBindTap(_ tapPath: UInt64) async {
        _ = await perform(
            post: { token in loop.postMixClockBindTap(tapPath: tapPath, token: token) },
            fallback: { Self.completion(status: 0) }
        )
    }

    func postMixClockTapNativeHz(hz: Double, guardHz: Double) async {
        _ = await perform(
            post: { token in
                loop.postMixClockTapNativeHz(hz: hz, guardHz: guardHz, token: token)
            },
            fallback: { Self.completion(status: 0) }
        )
    }

    func postMixClockResetLedger() async {
        _ = await perform(
            post: { token in loop.postMixClockResetLedger(token: token) },
            fallback: { Self.completion(status: 0) }
        )
    }
}
