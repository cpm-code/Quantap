import Foundation

extension StreamSession {
    var dspSettings: DSPSettings {
        DSPSettings(
            isUpsamplingEnabled: dsp.isUpsamplingEnabled,
            upsampleMultiplierMode: dsp.upsampleMultiplierMode,
            upsampleMultiplier: dsp.upsampleMultiplier,
            upsampleFilterLength: dsp.upsampleFilterLength,
            dspPhase: dsp.dspPhase,
            dspPassband: dsp.dspPassband,
            dspAllowImaging: dsp.dspAllowImaging,
            dspSoloDelta: dsp.dspSoloDelta,
            dspDither: dsp.dspDither,
            advanced: DSPAdvancedParameters(
                prototype: dsp.dspPrototype,
                phaseMath: dsp.dspPhaseMath,
                hybridSplit: dsp.dspHybridSplit,
                convolve: dsp.dspConvolve
            ),
            limitCeiling: dsp.dspLimitCeiling
        )
    }

    func configMatches(_ config: DSPUserConfig) -> Bool {
        dspSettings.matchesPreset(config)
    }

    func mixHzForDSPOff() -> Double {
        GridSession.followMusicClockHz(
            state: gridHuntState,
            lockedHz: gridLockedHz,
            candidateHz: gridHuntCandidateHz,
            mixHz: {
                if devices.loopbackSampleRate >= StreamFormat.minRate {
                    return devices.loopbackSampleRate
                }
                return 0
            }()
        )
    }

    func adoptMixPipeAfterDSPOffPrepare(mixHz: Double) {
        let mix = mixHz >= StreamFormat.minRate
            ? StreamFormat.sanitizedRate(mixHz)
            : mixHzForDSPOff()
        guard mix >= StreamFormat.minRate else { return }
        if !LocalDACClock.rateMatches(devices.loopbackSampleRate, mix) {
            devices.loopbackSampleRate = mix
        }
        let seed = analyser.lockedMusicSeed()
        let hint: Int32 = switch seed {
        case .ready(let format):
            Int32(format.bitDepth)
        case .awaitingBits:
            0
        case .none:
            Int32(analyser.fileSeedFormatForDSPHop()?.bitDepth ?? 0)
        }
        let bits = Int(quantap_dsp_off_pick_bits(Int32(format.bitDepth), hint))
        let musicDepth = if case .ready(let format) = seed {
            format.bitDepth
        } else {
            bits
        }
        let channels = if case .ready(let format) = seed {
            format.channels
        } else {
            analyser.fileSeedFormatForDSPHop()?.channels ?? 2
        }
        let music = StreamFormat(sampleRate: mix, bitDepth: musicDepth == 0 ? bits : musicDepth, channels: channels)
        let pipe = Self.dspOffAdoptedPipe(analyser.pipeFormat(for: music), mixHz: mix, bits: bits)
        format = pipe
        lan.setDLNAFormat(pipe)
        inputFormat = musicSourceDisplayFormat(music)
    }

    static func dspOffAdoptedPipe(_ pipe: StreamFormat, mixHz: Double, bits: Int) -> StreamFormat {
        var fallback = QuantapDSPOffPipe()
        guard quantap_dsp_off_adopt_keeps_pipe(pipe.sampleRate, Int32(pipe.channels), mixHz, Int32(bits), &fallback) == 0 else {
            return pipe
        }
        return StreamFormat(sampleRate: fallback.sampleRate, bitDepth: Int(fallback.bitDepth), channels: Int(fallback.channels))
    }

    func mixPipeFormatForDSPOff(mixHz: Double) -> StreamFormat {
        let mix = mixHz >= StreamFormat.minRate
            ? StreamFormat.sanitizedRate(mixHz)
            : mixHzForDSPOff()
        let pipe = quantap_dsp_off_mix_pipe(
            mix,
            Int32(format.bitDepth),
            Int32(format.channels),
            StreamFormat.minRate,
            format.sampleRate
        )
        return StreamFormat(sampleRate: pipe.sampleRate, bitDepth: Int(pipe.bitDepth), channels: Int(pipe.channels))
    }

    func resolvedDSPLiveL() -> Int {
        let caps = analyser.endpointCaps()
        let baseRate = LocalDACClock.liveRate(resolvedTapHz, or: StreamFormat.cdRate)
        return caps.resolvedMultiplier(mode: dsp.upsampleMultiplierMode, nativeRate: baseRate, allowed: DSPLive.allowedMultipliers)
    }

    func dspCapsUnresolved(_ caps: RendererCapabilities) -> Bool {
        quantap_dsp_caps_unresolved(caps.isUnknown ? 1 : 0, caps.rates.isEmpty ? 1 : 0, caps.noSharedModes ? 1 : 0) != 0
    }

    func dspEnableGateSample(capsUnresolved: Bool? = nil) -> QuantapDSPEnableGateSampleOut {
        let caps = analyser.endpointCaps()
        let unresolved = capsUnresolved ?? dspCapsUnresolved(caps)
        var out = QuantapDSPEnableGateSampleOut()
        HostPipePerformSwiftPolicy.fillDSPEnableGateSample(
            pointless: caps.dspPointless(
                nativeRate: resolvedTapHz,
                allowed: DSPLive.allowedMultipliers
            ),
            capsUnresolved: unresolved,
            out: &out
        )
        return out
    }

    func dspEnableBlock() -> DSPEnableBlock? {
        let sample = dspEnableGateSample()
        guard sample.blocked != 0 else { return nil }
        return policyFromCode(sample.blockCode, unknown: .pointless)
    }

    func adoptDSPLastStage(multiplier: Int) {
        dsp.dspDither = DSPLastStage.dither(multiplier: multiplier)
    }

    func applyDSPSettings(_ settings: DSPSettings) {
        adoptClampedDSPSettings(settings, push: true)
    }

    func adoptClampedDSPSettings(_ raw: DSPSettings, push: Bool) {
        let settings = raw.clamped()
        dsp.setIsUpsamplingEnabled(settings.isUpsamplingEnabled)
        dsp.upsampleMultiplierMode = settings.upsampleMultiplierMode
        dsp.setUpsampleMultiplier(settings.upsampleMultiplier)
        dsp.upsampleFilterLength = settings.upsampleFilterLength
        dsp.dspPhase = settings.dspPhase
        dsp.dspPassband = settings.dspPassband
        dsp.dspAllowImaging = settings.dspAllowImaging
        dsp.dspSoloDelta = settings.dspSoloDelta
        dsp.dspDither = settings.dspDither
        dsp.dspPrototype = settings.advanced.prototype
        dsp.dspPhaseMath = settings.advanced.phaseMath
        dsp.dspHybridSplit = settings.advanced.hybridSplit
        dsp.dspConvolve = settings.advanced.convolve
        dsp.dspLimitCeiling = settings.limitCeiling
        if push {
            postSourceToSinkControlSettingsIfOwned()
            volume.syncUnitVolumeDACBump()
        }
    }

    func setDSPLimitCeiling(_ ceiling: DSPLimitCeiling) {
        let plan = decideDSPLimitCeiling(ceiling.db)
        if plan.unchanged == 0 {
            let next = ceilingFromBindCode(plan.nextCeilingCode)
            dsp.dspLimitCeiling = next
            if plan.writePrefs != 0 {
                AppSettingsStore.defaults.set(plan.nextCeilingDb, forKey: StreamSession.dspLimitCeilingDbKey)
            }
            lan.updateSelectedRemoteRendererProfile { $0.dspLimitCeilingDb = next.db }
            applyLimitCeilingLive(next.db)
            let line = quantapBridgedFixedCString(plan.logLine)
            if !line.isEmpty { log(.format, line) }
        } else {
            applyLimitCeilingLive(dsp.dspLimitCeiling.db)
        }
    }

    private func applyLimitCeilingLive(_ db: Double) {
        quantap_source_to_sink_set_limit_ceiling(db)
    }

    private func decideDSPLimitCeiling(_ pendingDb: Double) -> QuantapDSPLimitCeilingPlanOut {
        var plan = QuantapDSPLimitCeilingPlanOut()
        quantap_dsp_limit_ceiling_decide(pendingDb, dsp.dspLimitCeiling.db, isPreview ? 1 : 0, &plan)
        return plan
    }

    /// The only crossfeed writer: live on the running graph (no rebuild), saved for this output.
    func setDSPCrossfeed(_ code: Int32) {
        dsp.dspCrossfeed = quantap_crossfeed_code_clamp(code)
        persistLocalDACEndpointPrefs(LocalDACEndpointRecord(crossfeedCode: Int(dsp.dspCrossfeed)))
        applyCrossfeedCodeLive(dsp.dspCrossfeed)
        if dsp.dspCrossfeed != 0, dsp.dspBinaural != 0 {
            setDSPBinaural(0)
        }
    }

    private func applyCrossfeedCodeLive(_ code: Int32) {
        quantap_source_to_sink_set_crossfeed(code)
    }

    func setDSPCrossfeed(preset: Int32, bassCentre: Bool) {
        setDSPCrossfeed(DSPCrossfeedCode.make(preset: preset, bassCentre: bassCentre))
    }

    /// Live binaural / HRTF speaker virtualization writer (no graph rebuild), saved per output.
    func setDSPBinaural(_ code: Int32) {
        dsp.dspBinaural = quantap_binaural_code_clamp(code)
        if !isPreview, usesLocalDACEndpointPrefs {
            let uid = devices.monitorUID(for: devices.selectedMonitorID)
            if !uid.isEmpty {
                AppSettingsStore.defaults.set(Int(dsp.dspBinaural), forKey: "quantap.binauralCode.\(uid)")
            }
        }
        applyBinauralCodeLive(dsp.dspBinaural)
        if dsp.dspBinaural != 0, dsp.dspCrossfeed != 0 {
            setDSPCrossfeed(0)
        }
    }

    private func applyBinauralCodeLive(_ code: Int32) {
        quantap_source_to_sink_set_binaural(code)
    }

    func setDSPBinaural(preset: Int32, earlyReflections: Bool) {
        setDSPBinaural(DSPBinauralCode.make(preset: preset, earlyReflections: earlyReflections))
    }

    func currentLoudnessCode(dspEnabledOverride: Bool? = nil, dopActiveOverride: Bool? = nil) -> UInt64 {
        let dspOn = dspEnabledOverride ?? dsp.isUpsamplingEnabled
        let dopActive = dopActiveOverride ?? localLibrary.isDoPActive
        let ispBit: UInt64 = (dspOn && !dopActive && dsp.dspISPHeadroom) ? quantapLoudnessCodeISPHeadroomBit : 0
        guard showsDAC else {
            return quantap_loudness_code_make(0, 0.0, 0) | ispBit
        }
        let currentDb = Double(volume.analogVolumeDecibels())
        let attenDb = max(0.0, dsp.dspLoudnessRefDb - currentDb)
        let strengthPct = Int32((dsp.dspLoudnessStrength * 100.0).rounded())
        var code = quantap_loudness_code_make(dsp.dspLoudnessEnabled ? 1 : 0, attenDb, strengthPct) | ispBit
        if dspOn, !dopActive, !usesHTTPOut {
            if !volume.hardwareExtras.hasStereoPan, volume.outputBalance != 0 {
                let balEncoded = UInt64(min(max(volume.outputBalance, -50), 50) + 128) & quantapLoudnessCodeBalanceMask
                code |= (balEncoded << quantapLoudnessCodeBalanceShift)
            }
            if !volume.usesHardwareVolume {
                let gain = Double(volume.localDACHoldGain)
                if volume.outputMuted || !(gain > 0.0) {
                    code |= (UInt64(1) << quantapLoudnessCodeSoftGainShift)
                } else {
                    let gainAttenDb = max(0.0, -20.0 * log10(min(gain, 1.0)))
                    let gainEncoded = UInt64(max(2, min(65_535, 65_535 - Int((gainAttenDb * 500.0).rounded()))))
                    code |= (gainEncoded << quantapLoudnessCodeSoftGainShift)
                }
            }
        }
        return code
    }

    func setDSPISPHeadroom(_ enabled: Bool) {
        guard dsp.dspISPHeadroom != enabled else {
            applyLoudnessCodeLive(force: true)
            return
        }
        dsp.dspISPHeadroom = enabled
        if !isPreview {
            AppSettingsStore.defaults.set(enabled, forKey: StreamSession.dspISPHeadroomKey)
        }
        applyLoudnessCodeLive(force: true)
        volume.applyOutputVolume(allowClientRestart: false, alignHoldDelay: true)
        if dspAB.abArmed {
            postSourceToSinkControlSettingsIfOwned()
        }
        log(.format, enabled ? "DSP ISP headroom: −3 dB pre-upsample" : "DSP ISP headroom: off")
    }

    func setDSPLoudness(enabled: Bool? = nil, refDb: Double? = nil, strength: Double? = nil) {
        if let enabled {
            dsp.dspLoudnessEnabled = enabled
            if !isPreview {
                AppSettingsStore.defaults.set(enabled, forKey: StreamSession.dspLoudnessEnabledKey)
            }
        }
        if let refDb {
            let clamped = min(0.0, max(-50.0, refDb))
            dsp.dspLoudnessRefDb = clamped
            if !isPreview {
                AppSettingsStore.defaults.set(clamped, forKey: StreamSession.dspLoudnessRefDbKey)
            }
        }
        if let strength {
            let clamped = min(1.0, max(0.0, strength))
            dsp.dspLoudnessStrength = clamped
            if !isPreview {
                AppSettingsStore.defaults.set(clamped, forKey: StreamSession.dspLoudnessStrengthKey)
            }
        }
        applyLoudnessCodeLive(force: true)
    }

    func pushLoudnessToLiveDSP() {
        guard dsp.dspLoudnessEnabled || dsp.isUpsamplingEnabled || dsp.lastPushedLoudnessCode != 0 else { return }
        applyLoudnessCodeLive(force: false)
    }

    private func applyLoudnessCodeLive(force: Bool) {
        let code = currentLoudnessCode()
        guard force || code != dsp.lastPushedLoudnessCode else { return }
        dsp.lastPushedLoudnessCode = code
        quantap_source_to_sink_set_loudness(code)
    }

    func setRemoteRendererDSPMenu(_ selection: DSPRemoteRendererMenuSelection) {
        let plan = decideDSPRemoteMenu(selection)
        guard plan.noop == 0 else { return }
        if plan.menuOff != 0 {
            lan.updateSelectedRemoteRendererProfile { $0.dspEnabled = false }
            playbackEngine.applyPipeModeChange(
                dspOn: false,
                reason: HostPipePerformSwiftPolicy.pipeModeApplyReason(
                    Int32(quantapPipeModeApplyReasonRemoteMenuOff)
                ),
                persist: RemoteProfileDSPIntent.menuPersist
            )
            return
        }
        let clamped = DSPMultiplierMode.clamped(Int(plan.clampedMode))
        lan.updateSelectedRemoteRendererProfile {
            $0.dspEnabled = true
            $0.dspMultiplierMode = clamped
        }
        setUpsampleMultiplierMode(Int(clamped.rawValue))
        if plan.applyPipeOn != 0 {
            playbackEngine.applyPipeModeChange(
                dspOn: true,
                reason: HostPipePerformSwiftPolicy.pipeModeApplyReason(
                    Int32(quantapPipeModeApplyReasonRemoteMenuOn)
                ),
                persist: RemoteProfileDSPIntent.menuPersist
            )
        }
    }

    private func decideDSPRemoteMenu(
        _ selection: DSPRemoteRendererMenuSelection
    ) -> QuantapDSPRemoteMenuPlanOut {
        var plan = QuantapDSPRemoteMenuPlanOut()
        quantap_dsp_remote_menu_decide(
            lan.selectedRenderer?.isRemoteRenderer == true ? 1 : 0,
            selection.isOff,
            selection.modeCode,
            isDSPAllowed ? 1 : 0,
            &plan
        )
        return plan
    }

    /// Re-arms the remembered music chain: input, multiplier, then pipe format, in that order.
    func applyRememberedMusicChain() {
        guard playbackEngine.usesHostPackedPipe else { return }
        let showsWaiting = dspRememberedChainShowsWaiting()
        let music = analyser.tapClockFormat()
        inputFormat = musicSourceDisplayFormat(music)
        computeAndApplyDSPMultiplier(for: music, reconfigure: false)
        let core = analyser.pipeFormat(for: music)
        format = core
        lan.setDLNAFormat(core)
        if showsWaiting {
            noteWaitingMusicTapLine()
        }
        let line = dspRememberedChainLogLine(music: music.shortLabel, core: core.shortLabel)
        if !line.isEmpty { log(.format, line) }
    }

    func applyPipeModeChainResult(_ result: QuantapPipeModePlanResult) {
        guard result.chainValid != 0 else { return }
        let music = StreamFormat(
            sampleRate: result.chainMusicHz,
            bitDepth: Int(result.chainMusicBits),
            channels: Int(result.chainMusicChannels)
        )
        inputFormat = musicSourceDisplayFormat(music)
        let core = analyser.pipeFormat(for: music)
        format = core
        lan.setDLNAFormat(core)
        if result.chainWaiting != 0 {
            noteWaitingMusicTapLine()
        }
        let line = dspRememberedChainLogLine(music: music.shortLabel, core: core.shortLabel)
        if !line.isEmpty { log(.format, line) }
    }

    private func noteWaitingMusicTapLine() {
        captureModel.tapDescription = QuantapCString.decode(quantap_dsp_engine_control_waiting_music_tap_line())
    }

    private func dspRememberedChainShowsWaiting() -> Bool {
        quantap_dsp_remembered_chain_shows_waiting(enginePlaying ? 1 : 0, captureModel.tapIOStartArmed ? 1 : 0) != 0
    }

    private func dspRememberedChainLogLine(music: String, core: String) -> String {
        music.withCString { musicC in
            core.withCString { coreC in
                output.rendererCaps.summary.withCString { dacC in
                    QuantapCString.fill(192) { buf, cap in
                        _ = quantap_dsp_remembered_chain_log_format(musicC, coreC, dacC, buf, cap)
                    }
                }
            }
        }
    }

    private func ceilingFromBindCode(_ code: Int32) -> DSPLimitCeiling {
        switch Int(code) {
        case quantapDSPLimitCeilingTight:
            .tight
        case quantapDSPLimitCeilingDACMargin:
            .dacMargin
        default:
            .standard
        }
    }

    func applyProfileDSPIntent() {
        guard activeOutputProfile == nil, let profile = lan.selectedRemoteRendererProfile() else {
            playbackEngine.syncSourceControlSettings()
            return
        }
        lan.applyingRendererProfile = true
        defer {
            lan.applyingRendererProfile = false
            playbackEngine.syncSourceControlSettings()
        }
        let clampedMode = DSPMultiplierMode.clamped(Int(profile.dspMultiplierMode.rawValue))
        let intent = RemoteProfileDSPIntent.resolve(
            profileEnabled: profile.dspEnabled,
            allowed: isDSPAllowed,
            sessionOn: dsp.isUpsamplingEnabled
        )
        if clampedMode != dsp.upsampleMultiplierMode {
            setUpsampleMultiplierMode(Int(clampedMode.rawValue))
        }
        switch intent {
        case .keep:
            break
        case .on:
            playbackEngine.applyPipeModeChange(
                dspOn: true,
                reason: HostPipePerformSwiftPolicy.pipeModeApplyReason(
                    Int32(quantapPipeModeApplyReasonRemoteProfileOn)
                ),
                persist: RemoteProfileDSPIntent.adoptPersist
            )
        case .off(let showProfileNotice):
            playbackEngine.applyPipeModeChange(
                dspOn: false,
                reason: HostPipePerformSwiftPolicy.pipeModeApplyReason(
                    Int32(quantapPipeModeApplyReasonRemoteProfileOff)
                ),
                persist: RemoteProfileDSPIntent.adoptPersist
            )
            if showProfileNotice {
                dsp.dspAutoOffNotice = DSPAutoOffNotice.profile(
                    renderer: lan.selectedRenderer?.name ?? ""
                ).text
            }
        }
    }
}
