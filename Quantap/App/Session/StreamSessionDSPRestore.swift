import Foundation

extension StreamSession {
    func restoreDSP(applyBoundProfile: Bool = true) {
        let defaults = AppSettingsStore.defaults
        var sampleIn = makeDSPRestoreSamplePolicyIn(defaults: defaults)
        let plan = decideDSPRestore(&sampleIn)
        guard plan.noop == 0 else { return }
        let wasUsingDSPSoftVol = volume.usesDSPSoftwareVolume
        let wasLocalLibraryDSPOff = localLibrary.isPlaying && localLibrary.activeConfig?.dspOn == false
        let ceiling: Double? = plan.hasStoredCeiling != 0 ? plan.storedCeilingDb : nil
        adoptClampedDSPSettings(
            .fromRestore(
                parameters: plan.restoredParameters,
                upsampleMultiplier: dsp.upsampleMultiplier,
                ceilingDb: ceiling
            ),
            push: false
        )
        let appliedCeilingDb = dsp.dspLimitCeiling.db
        dsp.dspUserChoseOff = plan.userChoseOff != 0
        pipeMode = plan.pipeDSPOn != 0 ? .mixTimesLReady : .mixReady
        if plan.healPersist != 0 {
            persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspEnabled: false))
        }
        _ = DSPPipeGeneration.bump(&dsp.dspPipeGeneration)
        if plan.allowOversampled != 0 {
            allowOversampledClockForDSPOn()
        } else {
            _ = armDSPOffOversampleGate(mixHz: 0)
        }
        writeDSPRestorePrefs(plan: plan, appliedCeilingDb: appliedCeilingDb, defaults: defaults)
        let decoded = DSPUserConfig.decodeList(from: defaults.data(forKey: StreamSession.dspUserConfigsKey))
        dsp.dspUserConfigs = DSPUserConfig.droppingFactoryNames(decoded)
        dsp.dspTone = DSPToneUserConfig.decodeCurve(from: defaults.data(forKey: StreamSession.dspToneCurveKey))
            .clamped(sampleRate: resolvedTapHz)
        dsp.dspToneUserConfigs = DSPToneUserConfig.decodeList(
            from: defaults.data(forKey: StreamSession.dspToneUserConfigsKey)
        )
        loadOutputProfiles(defaults: defaults)
        devices.setDoPEnabledByDACUID(DoPStore.load(from: defaults.data(forKey: StreamSession.dacDoPEnabledByUIDKey)))
        if dsp.dspUserConfigs.count != decoded.count, plan.isPreview == 0 {
            persistDSPUserConfigs()
        }
        dsp.dspLoudnessEnabled = defaults.object(forKey: StreamSession.dspLoudnessEnabledKey) as? Bool ?? false
        let storedRefDb = defaults.object(forKey: StreamSession.dspLoudnessRefDbKey) as? Double ?? -20.0
        dsp.dspLoudnessRefDb = min(0.0, max(-50.0, storedRefDb))
        let storedStrength = defaults.object(forKey: StreamSession.dspLoudnessStrengthKey) as? Double ?? 0.50
        dsp.dspLoudnessStrength = min(1.0, max(0.0, storedStrength))
        if let rawRG = defaults.string(forKey: StreamSession.replayGainModeKey),
           let mode = ReplayGainMode(rawValue: rawRG) {
            dsp.setReplayGainMode(mode)
        } else {
            dsp.setReplayGainMode(.off)
        }
        if let prevent = defaults.object(forKey: StreamSession.replayGainPreventClippingKey) as? Bool {
            dsp.setReplayGainPreventClipping(prevent)
        } else {
            dsp.setReplayGainPreventClipping(true)
        }
        if let rawLP = defaults.object(forKey: StreamSession.dsdPCMLowPassKey) as? Int {
            dsp.setDSDPCMLowPass(DSDPCMLowPass.clamped(rawLP))
        } else {
            dsp.setDSDPCMLowPass(.auto)
        }
        if let rawGain = defaults.object(forKey: StreamSession.dsdPCMGainKey) as? Int {
            dsp.setDSDPCMGain(DSDPCMGain.clamped(rawGain))
        } else {
            dsp.setDSDPCMGain(.db0)
        }
        if let rawPhase = defaults.object(forKey: StreamSession.dsdPCMFilterPhaseKey) as? Int {
            dsp.setDSDPCMFilterPhase(DSDPCMFilterPhase.clamped(rawPhase))
        } else {
            dsp.setDSDPCMFilterPhase(.linear)
        }
        volume.unitVolumeCurveToken &+= 1
        analyser.publishDSPDelayVisual()
        let enteringDSPSoftVol = !wasUsingDSPSoftVol && volume.usesDSPSoftwareVolume
        let deferLocalLibraryGainRaise = localLibrary.isPlaying
            && volume.usesDSPSoftwareVolume
            && (wasLocalLibraryDSPOff || enteringDSPSoftVol)
        if wasUsingDSPSoftVol, !volume.usesDSPSoftwareVolume {
            volume.applyOutputVolume(allowClientRestart: false)
        } else if deferLocalLibraryGainRaise {
            localLibrary.pendingDeferredVolumeSync = true
            volume.applyPanAndPublishDecibels()
        }
        stageSourceToSinkHearingTone()
        stageSourceToSinkTrackPreGain()
        postSourceToSinkControlSettingsIfOwned()
        if !deferLocalLibraryGainRaise {
            if enteringDSPSoftVol {
                volume.applyOutputVolume(allowClientRestart: false, alignHoldDelay: true)
            } else {
                volume.syncUnitVolumeDACBump()
            }
        }
        pushLoudnessToLiveDSP()
        if applyBoundProfile {
            applySavedOutputProfileIfBound()
        } else {
            setDSPCrossfeed(0)
            output.setSyncOffsetMs(0)
        }
    }

    private func decideDSPRestore(
        _ sampleIn: inout QuantapDSPRestoreSamplePolicyIn
    ) -> QuantapDSPRestorePlanOut {
        var plan = QuantapDSPRestorePlanOut()
        quantap_dsp_restore_decide(&sampleIn, &plan)
        return plan
    }

    private func writeDSPRestorePrefs(
        plan: QuantapDSPRestorePlanOut,
        appliedCeilingDb: Double,
        defaults: UserDefaults
    ) {
        if plan.rewriteDither != 0 {
            let dither = quantapBridgedFixedCString(plan.ditherPersistBuf)
            if !dither.isEmpty { defaults.set(dither, forKey: StreamSession.dspDitherKey) }
        }
        if plan.rewriteTaps != 0 {
            defaults.set(Int(plan.restoredParameters.upsampleFilterLengthValue), forKey: StreamSession.upsampleFilterLengthKey)
        }
        if plan.rewriteMode != 0 {
            defaults.set(Int(plan.restoredParameters.upsampleMultiplierModeValue), forKey: StreamSession.upsampleMultiplierModeKey)
        }
        if plan.rewriteConvolve != 0 {
            let convolve = quantapBridgedFixedCString(plan.convolvePersistBuf)
            if !convolve.isEmpty { defaults.set(convolve, forKey: StreamSession.dspConvolveKey) }
        }
        if plan.rewriteSolo != 0 {
            defaults.set(Int(plan.restoredParameters.dspSoloDeltaFlag), forKey: StreamSession.dspSoloDeltaKey)
        }
        if plan.rewriteCeiling != 0 {
            defaults.set(appliedCeilingDb, forKey: StreamSession.dspLimitCeilingDbKey)
        }
    }

    private func makeDSPRestoreSamplePolicyIn(
        defaults: UserDefaults
    ) -> QuantapDSPRestoreSamplePolicyIn {
        var sampleIn = QuantapDSPRestoreSamplePolicyIn()
        if let on = defaults.object(forKey: StreamSession.isUpsamplingEnabledKey) as? Bool {
            sampleIn.hasEnabled = 1
            sampleIn.enabled = on ? 1 : 0
        }
        if let mode = defaults.object(forKey: StreamSession.upsampleMultiplierModeKey) as? Int {
            sampleIn.hasMode = 1
            sampleIn.mode = Int32(mode)
        }
        if let taps = defaults.object(forKey: StreamSession.upsampleFilterLengthKey) as? Int {
            sampleIn.hasTaps = 1
            sampleIn.taps = Int32(taps)
        }
        restoreSampleCopyStored(defaults.string(forKey: StreamSession.dspPhaseKey), into: &sampleIn.phaseRaw, flag: &sampleIn.hasPhaseRaw)
        restoreSampleCopyStored(
            defaults.string(forKey: StreamSession.dspPassbandKey),
            into: &sampleIn.passbandRaw,
            flag: &sampleIn.hasPassbandRaw
        )
        if let imaging = defaults.object(forKey: StreamSession.dspAllowImagingKey) as? Bool {
            sampleIn.hasImaging = 1
            sampleIn.imaging = imaging ? 1 : 0
        }
        if let solo = defaults.object(forKey: StreamSession.dspSoloDeltaKey) as? Bool {
            sampleIn.hasSolo = 1
            sampleIn.solo = solo ? 1 : 0
        }
        restoreSampleCopyStored(
            defaults.string(forKey: StreamSession.dspPrototypeKey),
            into: &sampleIn.prototypeRaw,
            flag: &sampleIn.hasPrototypeRaw
        )
        restoreSampleCopyStored(
            defaults.string(forKey: StreamSession.dspPhaseMathKey),
            into: &sampleIn.phaseMathRaw,
            flag: &sampleIn.hasPhaseMathRaw
        )
        restoreSampleCopyStored(
            defaults.string(forKey: StreamSession.dspHybridSplitKey),
            into: &sampleIn.hybridSplitRaw,
            flag: &sampleIn.hasHybridSplitRaw
        )
        restoreSampleCopyStored(
            defaults.string(forKey: StreamSession.dspConvolveKey),
            into: &sampleIn.convolveRaw,
            flag: &sampleIn.hasConvolveRaw
        )
        if let ceiling = defaults.object(forKey: StreamSession.dspLimitCeilingDbKey) as? Double {
            sampleIn.hasStoredCeiling = 1
            sampleIn.storedCeiling = ceiling
        }
        restoreSampleCopyStored(
            defaults.string(forKey: StreamSession.dspDitherKey),
            into: &sampleIn.storedDither,
            flag: &sampleIn.hasStoredDither
        )
        restoreSampleCopyStored(
            defaults.string(forKey: StreamSession.dspConvolveKey),
            into: &sampleIn.storedConvolve,
            flag: &sampleIn.hasStoredConvolve
        )
        if let storedSolo = defaults.object(forKey: StreamSession.dspSoloDeltaKey) as? Bool {
            sampleIn.hasStoredSolo = 1
            sampleIn.storedSolo = storedSolo ? 1 : 0
        }
        sampleIn.usesLocalDAC = usesLocalDACEndpointPrefs ? 1 : 0
        sampleIn.isPreview = isPreview ? 1 : 0
        if usesLocalDACEndpointPrefs, !isPreview {
            let uid = devices.monitorUID(for: devices.selectedMonitorID)
            let records = LocalDACEndpointRecord.records(from: defaults.data(forKey: StreamSession.localDACEndpointByUIDKey))
            if let enabled = LocalDACEndpointRecord.record(in: records, uid: uid)?.dspEnabled {
                sampleIn.hasUIDEnabled = 1
                sampleIn.uidEnabled = enabled ? 1 : 0
            }
        }
        return sampleIn
    }

    func computeAndApplyDSPMultiplier(for music: StreamFormat, reconfigure: Bool = true) {
        registerHostPipeCommitCallbacksIfNeeded()
        hostPipeCommitScratch.flow.multiplierMusic = music
        hostPipeCommitScratch.flow.multiplierReconfigure = reconfigure ? 1 : 0
        applyPendingHostPipePerforms()
        quantap_dsp_multiplier_flow(hostPipeCommitCtx())
        applyPendingHostPipePerforms()
    }

    func publishDSPMultiplierOffMainFacts() {
        let scratch = hostPipeCommitScratch.flow
        let music = scratch.multiplierMusic
        var enableIn = QuantapDSPMultiplierSampleEnableIn(
            sessionOn: dsp.isUpsamplingEnabled ? 1 : 0,
            blocked: dspEnableGateSample().blocked
        )
        let caps = analyser.endpointCaps()
        let mode = dsp.upsampleMultiplierMode
        let allowed = DSPLive.allowedMultipliers.map { Int32(clamping: $0) }
        var sampleIn = QuantapDSPMultiplierApplySampleIn()
        sampleIn.musicHz = music.sampleRate
        sampleIn.modeTyped = 1
        sampleIn.modeFactorOrZero = Int32(mode.factor ?? 0)
        sampleIn.modeRaw = 0
        sampleIn.currentMultiplier = Int32(clamping: dsp.upsampleMultiplier)
        sampleIn.isPreview = isPreview ? 1 : 0
        sampleIn.dspLoopIsLive = captureModel.signalPathDSPLiveAttached ? 1 : 0
        sampleIn.isAuto = dsp.upsampleMultiplierMode.isAuto ? 1 : 0
        sampleIn.maxRendererRate = Int32(caps.rates.max() ?? 0)
        sampleIn.capsUnknown = caps.isUnknown ? 1 : 0
        sampleIn.ratesEmpty = caps.rates.isEmpty ? 1 : 0
        sampleIn.pcmRateOpen = caps.pcmRateOpen ? 1 : 0
        sampleIn.noSharedModes = caps.noSharedModes ? 1 : 0
        caps.formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
            allowed.withUnsafeBufferPointer { allowedBuf in
                sampleIn.rates = ratesPtr
                sampleIn.rateCount = rateCount
                sampleIn.modeRates = modeRates
                sampleIn.modeDepths = modeDepths
                sampleIn.modeCount = modeCount
                sampleIn.bitDepths = depths
                sampleIn.depthCount = depthCount
                sampleIn.allowed = allowedBuf.baseAddress
                sampleIn.allowedCount = Int32(allowedBuf.count)
                quantap_host_pipe_publish_multiplier(
                    scratch.multiplierReconfigure,
                    music.sampleRate,
                    Int32(music.bitDepth),
                    Int32(music.channels),
                    &enableIn,
                    &sampleIn
                )
            }
        }
    }

    func sampleDSPMultiplier(_ session: UnsafeMutablePointer<QuantapDSPMultiplierSession>) {
        let scratch = hostPipeCommitScratch.flow
        var requestHz = 0.0
        var requestBits: Int32 = 0
        var requestChannels: Int32 = 0
        var requestReconfigure: Int32 = 0
        if quantap_dsp_multiplier_take(&requestHz, &requestBits, &requestChannels, &requestReconfigure) != 0 {
            scratch.multiplierMusic = StreamFormat(
                sampleRate: requestHz,
                bitDepth: Int(requestBits),
                channels: Int(requestChannels)
            )
            scratch.multiplierReconfigure = requestReconfigure
            publishDSPMultiplierOffMainFacts()
        }
        bindDSPMultiplierSamplePreamble(scratch.multiplierReconfigure, session)
        if session.pointee.op == 0 { return }
        if Int(session.pointee.op) == quantapDSPMultiplierHostSampleApply {
            fillDSPMultiplierApplySampleIn(session, music: scratch.multiplierMusic)
            return
        }
        var enableIn = QuantapDSPMultiplierSampleEnableIn(
            sessionOn: dsp.isUpsamplingEnabled ? 1 : 0, blocked: dspEnableGateSample().blocked
        )
        fillDSPMultiplierSamplePolicy(session.pointee.op, &enableIn, nil, session)
    }

    nonisolated func adoptPublishedDSPMultiplierMusic() {
        var hz = 0.0
        var bits: Int32 = 0
        var channels: Int32 = 0
        var reconfigure: Int32 = 0
        guard quantap_host_pipe_copy_multiplier_music(&hz, &bits, &channels, &reconfigure) != 0, hz >= StreamFormat.minRate, bits > 0, channels > 0 else { return }
        hostPipeCommitScratch.adoptMultiplierMusic(
            StreamFormat(
                sampleRate: hz,
                bitDepth: Int(bits),
                channels: Int(channels)
            ),
            reconfigure: reconfigure
        )
    }

    private func bindDSPMultiplierSamplePreamble(
        _ reconfigure: Int32, _ session: UnsafeMutablePointer<QuantapDSPMultiplierSession>
    ) {
        quantap_dsp_multiplier_sample_preamble(reconfigure, session)
    }

    private func fillDSPMultiplierSamplePolicy(
        _ op: Int32, _ enableIn: inout QuantapDSPMultiplierSampleEnableIn,
        _ applyIn: UnsafePointer<QuantapDSPMultiplierApplySampleIn>?,
        _ session: UnsafeMutablePointer<QuantapDSPMultiplierSession>
    ) {
        quantap_dsp_multiplier_sample_policy_fill(op, &enableIn, applyIn, session)
    }

    func applyDSPMultiplierHostEffect(_ effect: QuantapHostEffect? = nil) {
        guard let active = effect ?? Self.currentHostEffect() else { return }
        let duties = Int(active.duties)
        if (duties & quantapDSPMultiplierDutyClamp) != 0 {
            noteHostEffectClamped(dsp.applyDSPClamp())
        }
        if (duties & quantapDSPMultiplierDutyApply) != 0 {
            let live = Int(active.liveMultiplier)
            dsp.setUpsampleMultiplier(live)
            adoptDSPLastStage(multiplier: live)
            postSourceToSinkControlSettingsIfOwned()
            analyser.publishDSPDelayVisual()
        }
        if (duties & quantapDSPMultiplierDutySyncAB) != 0 {
            syncDSPABCompareAfterLiveChange()
        }
    }

    private func fillDSPMultiplierApplySampleIn(
        _ session: UnsafeMutablePointer<QuantapDSPMultiplierSession>,
        music: StreamFormat
    ) {
        let caps = analyser.endpointCaps()
        let mode = dsp.upsampleMultiplierMode
        let allowed = DSPLive.allowedMultipliers.map { Int32(clamping: $0) }
        var sampleIn = QuantapDSPMultiplierApplySampleIn()
        sampleIn.musicHz = music.sampleRate
        sampleIn.modeTyped = 1
        sampleIn.modeFactorOrZero = Int32(mode.factor ?? 0)
        sampleIn.modeRaw = 0
        sampleIn.currentMultiplier = Int32(clamping: dsp.upsampleMultiplier)
        sampleIn.isPreview = isPreview ? 1 : 0
        sampleIn.dspLoopIsLive = captureModel.signalPathDSPLiveAttached ? 1 : 0
        sampleIn.isAuto = dsp.upsampleMultiplierMode.isAuto ? 1 : 0
        sampleIn.maxRendererRate = Int32(caps.rates.max() ?? 0)
        sampleIn.capsUnknown = caps.isUnknown ? 1 : 0
        sampleIn.ratesEmpty = caps.rates.isEmpty ? 1 : 0
        sampleIn.pcmRateOpen = caps.pcmRateOpen ? 1 : 0
        sampleIn.noSharedModes = caps.noSharedModes ? 1 : 0
        caps.formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
            allowed.withUnsafeBufferPointer { allowedBuf in
                sampleIn.rates = ratesPtr
                sampleIn.rateCount = rateCount
                sampleIn.modeRates = modeRates
                sampleIn.modeDepths = modeDepths
                sampleIn.modeCount = modeCount
                sampleIn.bitDepths = depths
                sampleIn.depthCount = depthCount
                sampleIn.allowed = allowedBuf.baseAddress
                sampleIn.allowedCount = Int32(allowedBuf.count)
                var enableIn = QuantapDSPMultiplierSampleEnableIn()
                fillDSPMultiplierSamplePolicy(Int32(quantapDSPMultiplierHostSampleApply), &enableIn, &sampleIn, session)
            }
        }
    }

    func setUpsampleMultiplierMode(_ mode: DSPMultiplierMode) {
        setUpsampleMultiplierMode(Int(mode.rawValue))
    }

    func setUpsampleMultiplierMode(_ mode: Int) {
        let clamped = DSPMultiplierMode.clamped(mode)
        var policyIn = QuantapDSPMultiplierModeSamplePolicyIn(
            requestedMode: Int32(clamped.rawValue),
            currentMode: Int32(dsp.upsampleMultiplierMode.rawValue),
            isPreview: isPreview ? 1 : 0
        )
        let plan = decideDSPMultiplierMode(&policyIn)
        if plan.noop == 0 {
            let next = DSPMultiplierMode.clamped(Int(plan.clamped))
            dsp.upsampleMultiplierMode = next
            if plan.writePrefs != 0 {
                AppSettingsStore.defaults.set(Int(next.rawValue), forKey: StreamSession.upsampleMultiplierModeKey)
            }
            persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspMultiplierMode: Int(next.rawValue)))
            lan.updateSelectedRemoteRendererProfile { $0.dspMultiplierMode = next }
        }
        playbackEngine.activeSource.applyMultiplierModeChange(changed: plan.noop == 0, mode: clamped, in: playbackEngine)
    }

    private func decideDSPMultiplierMode(
        _ policyIn: inout QuantapDSPMultiplierModeSamplePolicyIn
    ) -> QuantapDSPMultiplierModePlanOut {
        var plan = QuantapDSPMultiplierModePlanOut()
        quantap_dsp_multiplier_mode_decide(&policyIn, &plan)
        return plan
    }
}

private func restoreSampleCopyStored<T>(
    _ text: String?,
    into buffer: inout T,
    flag: inout Int32
) {
    flag = 0
    guard let text, !text.isEmpty else { return }
    flag = 1
    quantapBridgedCopyFixedCString(&buffer, text, maxLen: Int(quantapDSPRestoreRawCap))
}
