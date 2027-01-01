import Foundation

extension StreamSession {
    func logSourceToSinkSettings(site: String, _ fields: String) {
        QuantapLog.fieldTraceLine(token: "play settings", where: site, fields, component: .settings)
    }

    func postSourceToSinkControlSettingsIfOwned(forcedMultiplierMode: DSPMultiplierMode? = nil) {
        postControlSession(op: Int32(quantapControlSessionSettings), multiplierMode: forcedMultiplierMode)
    }

    func stageSourceToSinkControlDSPIfOwned(dspOn: Bool, dopActiveOverride: Bool? = nil) {
        var live = QuantapSourceToSinkLiveRun()
        live.limitCeilingDb = dsp.dspLimitCeiling.db
        live.soloDelta = dsp.dspSoloDelta ? 1 : 0
        live.crossfeedCode = dsp.dspCrossfeed
        live.binauralCode = dsp.dspBinaural
        live.loudnessCode = currentLoudnessCode(dspEnabledOverride: dspOn, dopActiveOverride: dopActiveOverride)
        guard dspOn else {
            quantap_source_to_sink_stage_dsp_kernel(nil, live)
            return
        }
        dspAB.stageSourceToSinkControlAB(&live)
        var snap = sourceToSinkControlDSPKernelSnap()
        quantap_source_to_sink_stage_dsp_kernel(&snap, live)
    }

    func makeControlSessionPayload(
        op: Int32,
        dspOn: Bool? = nil,
        multiplierMode: DSPMultiplierMode? = nil
    ) -> QuantapControlSessionPayload {
        let on = dspOn ?? dsp.isUpsamplingEnabled
        var payload = QuantapControlSessionPayload()
        payload.op = op
        payload.dspOn = on ? 1 : 0
        payload.followsMusic = mixClockFollowsMusic ? 1 : 0
        let modeOnWire = multiplierMode ?? dsp.upsampleMultiplierMode
        payload.multiplier = on ? Int32(modeOnWire.rawValue) : 1
        payload.pipeMode = on ? Int32(quantapPipeModeMixTimesLReady) : Int32(quantapPipeModeMixReady)
        let fmt: StreamFormat = switch analyser.lockedMusicSeed() {
        case .ready(let locked):
            locked
        case .awaitingBits(let hz, channels: let channels):
            StreamFormat(sampleRate: hz, bitDepth: 0, channels: channels)
        case .none:
            analyser.fileSeedFormatForDSPHop() ?? StreamFormat(sampleRate: 0, bitDepth: 0, channels: 2)
        }
        payload.endpointRate = fmt.sampleRate
        payload.endpointBits = Int32(fmt.bitDepth)
        payload.outputDevice = devices.selectedMonitorID
        let loopbackPick = devices.selectedLoopbackID != 0
            ? devices.selectedLoopbackID
            : HALAudioDevice.pickLoopback(from: devices.loopbackDevices)?.id ?? 0
        payload.loopbackDevice = loopbackPick
        var dacMaxHz = 0.0
        if usesLocalDAC, devices.selectedMonitorID != 0 {
            if !devices.dacCaps.isUnknown, let maxHz = devices.dacCaps.rates.max() {
                dacMaxHz = maxHz
            } else if let maxHz = devices.monitorDevices.first(where: { $0.id == devices.selectedMonitorID })?.availableRates.max() {
                dacMaxHz = maxHz
            }
        } else if !usesLocalDAC, !output.rendererCaps.isUnknown, let maxHz = output.rendererCaps.rates.max() {
            dacMaxHz = maxHz
        }
        payload.dacMaxRateHz = UInt32(max(0, dacMaxHz.rounded()))
        payload.dspOutputBits = Int32(dsp.dspOutputBits.rawValue)
        payload.dspOutputCeilingBits = Int32(dspOutputCeiling)
        return payload
    }

    func postControlSession(
        op: Int32,
        dspOn: Bool? = nil,
        multiplierMode: DSPMultiplierMode? = nil
    ) {
        let on = dspOn ?? dsp.isUpsamplingEnabled
        if op == Int32(quantapControlSessionSettings) {
            stageSourceToSinkControlDSPIfOwned(dspOn: on)
        }
        if playbackEngine.handleControlSession(op: op) {
            return
        }
        let modeOnWire = multiplierMode ?? dsp.upsampleMultiplierMode
        if op != Int32(quantapControlSessionSettings) {
            stageSourceToSinkControlDSPIfOwned(dspOn: on)
        }
        let payload = makeControlSessionPayload(op: op, dspOn: on, multiplierMode: modeOnWire)
        logSourceToSinkControlWire(op: op, dspOn: on, modeOnWire: modeOnWire, forcedMode: multiplierMode != nil)
        if SessionExecutionControl.active.loop.postSession(payload) {
            _ = noteEngineIntentPosted(coalesceIfUnchanged: false)
        }
    }

    private func logSourceToSinkControlWire(
        op: Int32,
        dspOn: Bool,
        modeOnWire: DSPMultiplierMode,
        forcedMode: Bool
    ) {
        let resolved = DSPComboSnapshot.effectiveMultiplier(
            enabled: dspOn,
            mode: modeOnWire,
            applied: dsp.upsampleMultiplier,
            allowed: allowedMultipliers
        )
        let opLabel = switch Int(op) {
        case Int(quantapControlSessionSettings): "settings"
        case Int(quantapControlSessionStart): "start"
        case Int(quantapControlSessionStop): "stop"
        default: "session"
        }
        logSourceToSinkSettings(
            site: "wire",
            "op=\(opLabel) owns=1 dspOn=\(dspOn ? 1 : 0) "
                + "modeWire=\(modeOnWire.rawValue) manual=\(modeOnWire.isAuto ? 0 : 1) "
                + "resolvedL=\(resolved) taps=\(dsp.upsampleFilterLength) "
                + "limit=\(dsp.dspLimitCeiling.db) out=\(dsp.dspOutputBits.rawValue) outMax=\(dspOutputCeiling) "
                + "forced=\(forcedMode ? 1 : 0)"
        )
    }

    func sourceToSinkControlDSPKernelSnap() -> QuantapLivePipelineKernelSnap {
        let taps = DSPSincKernel.TapLength.clamped(dsp.upsampleFilterLength)
        let L = dsp.upsampleMultiplierMode.factor ?? max(dsp.upsampleMultiplier, 1)
        return QuantapLivePipelineKernelSnap(
            phase: dsp.dspPhase.bridgeCode,
            filterLength: Int32(taps),
            multiplier: Int32(L),
            passband: dsp.dspPassband.designCode,
            allowImaging: dsp.dspAllowImaging ? 1 : 0,
            prototype: dsp.dspPrototype.designCode,
            phaseMath: dsp.dspPhaseMath.bridgeCode,
            hybridSplit: dsp.dspHybridSplit.bridgeCode,
            convolve: dsp.dspConvolve.bridgeCode,
            blockFrames: Int32(DSPLive.blockFrames)
        )
    }

    func setUpsamplingEnabled(_ on: Bool, persist: Bool = true) {
        playbackEngine.applyPipeModeChange(
            dspOn: on,
            reason: on ? "setUpsamplingEnabled on" : "setUpsamplingEnabled off",
            persist: persist,
            postControlSettings: true
        )
        syncReplayGainForActiveTrack()
        localLibrary.syncPreArmedNext()
        stageSourceToSinkTrackPreGain()
    }
}
