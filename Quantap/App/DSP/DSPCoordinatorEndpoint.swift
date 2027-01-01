import Foundation

extension StreamSession {
    var usesLocalDACEndpointPrefs: Bool {
        usesLocalDAC && lan.outputMode != .remoteRenderer
    }

    func persistLocalDACEndpointPrefs(_ patch: LocalDACEndpointRecord) {
        guard !isPreview, usesLocalDACEndpointPrefs else { return }
        let uid = devices.monitorUID(for: devices.selectedMonitorID)
        guard !uid.isEmpty, !patch.isEmpty else { return }
        let defaults = AppSettingsStore.defaults
        let key = StreamSession.localDACEndpointByUIDKey
        let next = LocalDACEndpointRecord.setting(
            LocalDACEndpointRecord.records(from: defaults.data(forKey: key)),
            uid: uid,
            patch: patch
        )
        defaults.set(LocalDACEndpointRecord.data(from: next), forKey: key)
    }

    /// A preset sets the multiplier mode too; store it per output so the next output restore keeps the preset.
    func persistPresetMultiplierMode(_ mode: DSPMultiplierMode) {
        persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspMultiplierMode: Int(mode.rawValue)))
        lan.updateSelectedRemoteRendererProfile { $0.dspMultiplierMode = mode }
    }
}

extension StreamSession {
    /// A local output starts on its saved crossfeed, else Off (never auto-on for headphones).
    func restoreDSPCrossfeedForOutput(
        pushLive: (Int32) -> Void = quantap_source_to_sink_set_crossfeed
    ) {
        guard !isPreview else { return }
        if activeOutputProfile != nil {
            pushLive(dsp.dspCrossfeed)
            restoreDSPBinauralForOutput()
            return
        }
        guard usesLocalDACEndpointPrefs else {
            dsp.dspCrossfeed = 0
            pushLive(0)
            restoreDSPBinauralForOutput()
            return
        }
        let records = LocalDACEndpointRecord.records(from: AppSettingsStore.defaults.data(forKey: StreamSession.localDACEndpointByUIDKey))
        let saved = LocalDACEndpointRecord.record(in: records, uid: devices.monitorUID(for: devices.selectedMonitorID))?.crossfeedCode
        dsp.dspCrossfeed = quantap_crossfeed_restore_code(saved == nil ? 0 : 1, Int32(saved ?? 0))
        pushLive(dsp.dspCrossfeed)
        restoreDSPBinauralForOutput()
    }

    func restoreDSPBinauralForOutput(
        pushLive: (Int32) -> Void = quantap_source_to_sink_set_binaural
    ) {
        guard !isPreview else { return }
        if activeOutputProfile != nil {
            pushLive(dsp.dspBinaural)
            return
        }
        guard usesLocalDACEndpointPrefs else {
            dsp.dspBinaural = 0
            pushLive(0)
            return
        }
        let uid = devices.monitorUID(for: devices.selectedMonitorID)
        let key = "quantap.binauralCode.\(uid)"
        let stored = AppSettingsStore.defaults.object(forKey: key) as? Int
        let restored = quantap_binaural_restore_code(stored == nil ? 0 : 1, Int32(stored ?? 0))
        dsp.dspBinaural = dsp.dspCrossfeed != 0 ? 0 : restored
        pushLive(dsp.dspBinaural)
    }
}

/// Crossfeed code word helpers for the UI; the bit layout lives in DSPCrossfeed.h.
enum DSPCrossfeedCode {
    struct Preset: Hashable {
        let code: Int32
        let label: String
    }

    static let presets = [
        Preset(code: 0, label: "Off"), Preset(code: 1, label: "Subtle"),
        Preset(code: 2, label: "Natural"), Preset(code: 3, label: "Speaker"),
    ]

    static func make(preset: Int32, bassCentre: Bool) -> Int32 {
        quantap_crossfeed_code_make(preset, bassCentre ? 1 : 0)
    }

    static func preset(_ code: Int32) -> Int32 {
        quantap_crossfeed_code_preset(code)
    }

    static func bassCentre(_ code: Int32) -> Bool {
        quantap_crossfeed_code_bass_centre(code) != 0
    }
}

/// Binaural / HRTF code word helpers for the UI; the bit layout lives in DSPBinaural.h.
enum DSPBinauralCode {
    struct Preset: Hashable {
        let code: Int32
        let label: String
    }

    static let presets = [
        Preset(code: 0, label: "Off"),
        Preset(code: 1, label: "30° Studio"),
        Preset(code: 2, label: "25° Intimate"),
        Preset(code: 3, label: "40° Wide"),
    ]

    static func make(preset: Int32, earlyReflections: Bool) -> Int32 {
        quantap_binaural_code_make(preset, earlyReflections ? 1 : 0)
    }

    static func preset(_ code: Int32) -> Int32 {
        quantap_binaural_code_preset(code)
    }

    static func earlyReflections(_ code: Int32) -> Bool {
        quantap_binaural_code_early_reflections(code) != 0
    }
}

extension StreamSession {
    func reconcileDSPWithEndpoint() {
        let row: LocalDACEndpointRecord? = if usesLocalDACEndpointPrefs {
            LocalDACEndpointRecord.record(
                in: LocalDACEndpointRecord.records(from: AppSettingsStore.defaults.data(forKey: StreamSession.localDACEndpointByUIDKey)),
                uid: devices.monitorUID(for: devices.selectedMonitorID)
            )
        } else {
            nil
        }
        let global = AppSettingsStore.defaults.object(forKey: StreamSession.isUpsamplingEnabledKey) as? Bool
        let gate = dspEnableGateSample()
        var sampleIn = QuantapDSPEndpointReconcileSamplePolicyIn(
            sessionOn: dsp.isUpsamplingEnabled ? 1 : 0,
            blocked: gate.blocked,
            userChoseOff: dsp.dspUserChoseOff ? 1 : 0,
            hasGlobal: global == nil ? 0 : 1,
            global: (global ?? false) ? 1 : 0,
            huntPhase: gridHuntState.trackRatePhaseCode,
            usesLocalDAC: usesLocalDACEndpointPrefs ? 1 : 0,
            isPreview: isPreview ? 1 : 0,
            hasRowDSPEnabled: row?.dspEnabled == nil ? 0 : 1,
            rowDSPEnabled: (row?.dspEnabled ?? false) ? 1 : 0,
            rowHasMode: row?.dspMultiplierMode == nil ? 0 : 1,
            rowMode: Int32(DSPMultiplierMode.clamped(row?.dspMultiplierMode ?? 0).rawValue),
            rowHasBits: row?.dspOutputBits == nil ? 0 : 1,
            rowBits: Int32(row?.dspOutputBits ?? 0),
            currentMode: Int32(dsp.upsampleMultiplierMode.rawValue),
            currentBits: Int32(dsp.dspOutputBits.storedInt),
            rendererMaxBits: Int32(max(rendererMaxBitDepth, 32))
        )
        let plan = decideDSPEndpointReconcile(&sampleIn)
        guard plan.noop == 0 else { return }
        if plan.clampOff != 0 {
            dsp.applyDSPClamp()
            return
        }
        if plan.restore != 0 {
            guard activeOutputProfile?.dspEnabled != false else { return }
            if plan.applyStoredBits != 0 {
                let ceiling = max(Int(plan.rendererMaxBits), 32)
                if plan.writeBitsPrefs != 0 {
                    AppSettingsStore.defaults.set(Int(plan.storedBits), forKey: StreamSession.dspOutputBitsKey)
                }
                dsp.dspOutputBits = DSPOutputPick.clamped(Int(plan.storedBits), rendererMax: ceiling)
            }
            dsp.dspAutoOffNotice = nil
            dsp.dspUserChoseOff = false
            playbackEngine.applyPipeModeChange(
                dspOn: true,
                reason: HostPipePerformSwiftPolicy.pipeModeApplyReason(
                    Int32(quantapPipeModeApplyReasonRestoreOnFromStore)
                ),
                persist: false
            )
            logDSPEndpointReconcile(plan)
            return
        }
        logDSPEndpointReconcile(plan)
        if plan.healPersist != 0 {
            persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspEnabled: false))
        }
    }

    private func decideDSPEndpointReconcile(
        _ sampleIn: inout QuantapDSPEndpointReconcileSamplePolicyIn
    ) -> QuantapDSPEndpointReconcilePlanOut {
        var plan = QuantapDSPEndpointReconcilePlanOut()
        quantap_dsp_endpoint_reconcile_decide(&sampleIn, &plan)
        return plan
    }

    private func logDSPEndpointReconcile(_ plan: QuantapDSPEndpointReconcilePlanOut) {
        let line = quantapBridgedFixedCString(plan.logLine)
        guard !line.isEmpty else { return }
        if Int(plan.logKind) == quantapDSPEndpointReconcileLogRestored {
            log(.format, line)
        } else {
            QuantapLog.mixClock(.general, line, component: .dsp)
        }
    }
}

enum DSPEnableBlock: Equatable, Hashable, Sendable, CaseIterable {
    /// Endpoint advertises no 24-bit rate at the source rate.
    case pointless
}

enum DSPEnableGate {
    static let minLiveMultiplier = 2

    static func block(pointless: Bool, capsUnresolved: Bool = false) -> DSPEnableBlock? {
        var sampleOut = QuantapDSPEnableGateSampleOut()
        HostPipePerformSwiftPolicy.fillDSPEnableGateSample(
            pointless: pointless, capsUnresolved: capsUnresolved, out: &sampleOut
        )
        return sampleOut.blocked != 0 ? policyFromCode(sampleOut.blockCode, unknown: .pointless) : nil
    }

    static func mayEnable(pointless: Bool) -> Bool {
        var sampleOut = QuantapDSPEnableGateSampleOut()
        HostPipePerformSwiftPolicy.fillDSPEnableGateSample(
            pointless: pointless, capsUnresolved: false, out: &sampleOut
        )
        return sampleOut.mayEnable != 0
    }

    static func disabledReason(pointless: Bool) -> String {
        HostPipePerformSwiftPolicy.dspEnableDisabledReason(pointless: pointless)
    }

    static func reason(_ block: DSPEnableBlock) -> String {
        HostPipePerformSwiftPolicy.dspEnableBlockReason(block)
    }

    static func oneXBanner() -> String {
        HostPipePerformSwiftPolicy.dspEnableBlockReasonLine(1)
    }
}

enum DSPLastStage {
    static let noiseShapeAtMultiplier = 4

    static func dither(multiplier: Int) -> DSPDither {
        let mode = quantap_dsp_last_stage_dither(Int32(clamping: multiplier))
        return DSPDither.allCases.first { $0.cMode == mode } ?? .hpTPDF
    }

    static func chromeLabel(multiplier: Int) -> String {
        dither(multiplier: multiplier).shortLabel
    }

    static func cardRow(multiplier: Int) -> String {
        chromeLabel(multiplier: multiplier)
    }

    static func pathSentence(multiplier: Int, bits: Int, ceiling: String) -> String {
        let stage = dither(multiplier: multiplier)
        if stage == .hpTPDFShaped {
            return "A look-ahead true-peak limiter at \(ceiling) sits on the interpolator output, then \(bits)-bit high-pass TPDF plus 1st-order noise shaping."
        }
        return "A look-ahead true-peak limiter at \(ceiling) sits on the interpolator output, then \(bits)-bit high-pass TPDF (no noise shaping — 2× Nyquist is too low)."
    }
}

extension StreamSession {
    func setDSPOutputBits(_ bits: Int) {
        runDSPOutputBitsFlow(Int32(quantapDSPOutputBitsKindSet), bits)
    }

    func followDSPOutputBits(_ bits: Int) {
        runDSPOutputBitsFlow(Int32(quantapDSPOutputBitsKindFollow), bits)
    }

    func rebuildDSPHandoffAfterWireCeiling() {
        runDSPOutputBitsFlow(Int32(quantapDSPOutputBitsKindHandoff), 0)
    }

    private func runDSPOutputBitsFlow(_ kind: Int32, _ bits: Int) {
        var policyIn = QuantapDSPOutputBitsSamplePolicyIn(
            kind: kind,
            isPreview: isPreview ? 1 : 0,
            followsSink: dspOutFollowsSink ? 1 : 0,
            liveBits: Int32(clamping: liveDSPOutputBits),
            advertisedHas32: dacAdvertisedBitDepths.contains(32) ? 1 : 0,
            wireFollowsInput: dacWireFollowsInput ? 1 : 0,
            physicalIs32: devices.dacPhysicalBits == .bits32 ? 1 : 0,
            dspOn: dsp.isUpsamplingEnabled ? 1 : 0,
            rendererMax: Int32(clamping: rendererMaxBitDepth),
            pickBits: Int32(clamping: bits),
            currentBits: Int32(clamping: dsp.dspOutputBits.storedInt)
        )
        let plan = decideDSPOutputBits(&policyIn)
        guard plan.noop == 0 else {
            playbackEngine.syncSourceControlSettings()
            return
        }
        let rebuilds = plan.rebuilds != 0
        let rebuildReason = quantapBridgedFixedCString(plan.rebuildReason)
        if plan.handoffOnly != 0 {
            volume.applyOutputVolume(allowClientRestart: !defersClientRestartForPipeRebuild(rebuilds))
            playbackEngine.syncFormatChain(
                reason: rebuildReason,
                rebuildPackedPipe: rebuilds,
                rebuildKernel: false,
                postControlSettings: true
            )
            return
        }
        let next = DSPOutputPick.clamped(Int(plan.nextBits))
        dsp.dspOutputBits = next
        if plan.writePrefs != 0 {
            AppSettingsStore.defaults.set(Int(plan.nextBits), forKey: StreamSession.dspOutputBitsKey)
        }
        persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspOutputBits: next.storedInt))
        lan.updateSelectedRemoteRendererProfile { $0.dspOutputBits = next.storedInt }
        if plan.widenWire != 0 {
            devices.dacPhysicalBits = .bits32
            if plan.writePrefs != 0 {
                AppSettingsStore.defaults.set(32, forKey: StreamSession.dacPhysicalBitsKey)
            }
        }
        let logLine = quantapBridgedFixedCString(plan.logLine)
        if !logLine.isEmpty {
            log(.format, logLine)
        }
        volume.applyOutputVolume(allowClientRestart: !defersClientRestartForPipeRebuild(rebuilds))
        playbackEngine.syncFormatChain(
            reason: rebuildReason,
            rebuildPackedPipe: rebuilds,
            rebuildKernel: false,
            postControlSettings: true
        )
    }

    private func decideDSPOutputBits(
        _ policyIn: inout QuantapDSPOutputBitsSamplePolicyIn
    ) -> QuantapDSPOutputBitsPlanOut {
        var plan = QuantapDSPOutputBitsPlanOut()
        quantap_dsp_output_bits_decide(&policyIn, &plan)
        return plan
    }

    private func defersClientRestartForPipeRebuild(_ rebuilds: Bool) -> Bool {
        quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(rebuilds ? 1 : 0) != 0
    }
}

extension StreamSession {
    func setAlways24BitPipe(_ on: Bool) {
        runDSPAlwaysBitPipeHost(kind: Int32(quantapDSPAlwaysBitPipeKind24), on: on)
    }

    func setAlways32BitPipe(_ on: Bool) {
        runDSPAlwaysBitPipeHost(kind: Int32(quantapDSPAlwaysBitPipeKind32), on: on)
    }

    private func runDSPAlwaysBitPipeHost(kind: Int32, on: Bool) {
        var policyIn = QuantapDSPAlwaysBitPipeSamplePolicyIn(
            kind: kind,
            wantOn: on ? 1 : 0,
            always24: dsp.always24BitPipe ? 1 : 0,
            always32: dsp.always32BitPipe ? 1 : 0,
            dspOn: dsp.isUpsamplingEnabled ? 1 : 0,
            bitExactDiagnostic: diagnostics.bitExactDiagnosticActive ? 1 : 0,
            isPreview: isPreview ? 1 : 0
        )
        let plan = decideDSPAlwaysBitPipe(&policyIn)
        guard plan.blocked == 0 else { return }
        if plan.clearAlways24 != 0 {
            if plan.writeClearPrefs != 0 {
                AppSettingsStore.defaults.set(false, forKey: StreamSession.always24BitPipeKey)
            }
            dsp.always24BitPipe = false
            lan.updateSelectedRemoteRendererProfile { $0.always24BitPipe = false }
            let clearLog = quantapBridgedFixedCString(plan.clearLog)
            if !clearLog.isEmpty { log(.format, clearLog) }
        } else if plan.clearAlways32 != 0 {
            if plan.writeClearPrefs != 0 {
                AppSettingsStore.defaults.set(false, forKey: StreamSession.always32BitPipeKey)
            }
            dsp.always32BitPipe = false
            lan.updateSelectedRemoteRendererProfile { $0.always32BitPipe = false }
            let clearLog = quantapBridgedFixedCString(plan.clearLog)
            if !clearLog.isEmpty { log(.format, clearLog) }
        }
        guard plan.applyMain != 0 else { return }
        let is24 = plan.is24 != 0
        let wantOn = plan.wantOn != 0
        if is24 { dsp.always24BitPipe = wantOn } else { dsp.always32BitPipe = wantOn }
        if plan.writeMainPrefs != 0 {
            AppSettingsStore.defaults.set(wantOn, forKey: is24 ? StreamSession.always24BitPipeKey : StreamSession.always32BitPipeKey)
        }
        lan.updateSelectedRemoteRendererProfile {
            if is24 { $0.always24BitPipe = wantOn } else { $0.always32BitPipe = wantOn }
        }
        let mainLog = quantapBridgedFixedCString(plan.mainLog)
        if !mainLog.isEmpty { log(.format, mainLog) }
        let reason = quantapBridgedFixedCString(plan.rebuildReason)
        playbackEngine.syncFormatChain(
            reason: reason.isEmpty ? (is24 ? "always 24-bit pipe" : "always 32-bit pipe") : reason,
            rebuildPackedPipe: plan.rebuilds != 0,
            rebuildKernel: false,
            postControlSettings: true
        )
    }

    private func decideDSPAlwaysBitPipe(
        _ policyIn: inout QuantapDSPAlwaysBitPipeSamplePolicyIn
    ) -> QuantapDSPAlwaysBitPipePlanOut {
        var plan = QuantapDSPAlwaysBitPipePlanOut()
        quantap_dsp_always_bit_pipe_decide(&policyIn, &plan)
        return plan
    }
}

extension StreamSession {
    func syncLocalDACEndpointPrefs() {
        let uid = devices.monitorUID(for: devices.selectedMonitorID)
        let defaults = AppSettingsStore.defaults
        let row: LocalDACEndpointRecord? = if usesLocalDACEndpointPrefs {
            LocalDACEndpointRecord.record(
                in: LocalDACEndpointRecord.records(from: defaults.data(forKey: StreamSession.localDACEndpointByUIDKey)),
                uid: uid
            )
        } else {
            nil
        }
        if !isPreview,
           usesLocalDACEndpointPrefs,
           !uid.isEmpty,
           activeOutputProfile == nil,
           let rowEnabled = row?.dspEnabled {
            dsp.dspUserChoseOff = !rowEnabled
            defaults.set(rowEnabled, forKey: StreamSession.isUpsamplingEnabledKey)
            // Only force off here; reconcileDSPWithEndpoint handles capability- and GridHunt-gated restore on.
            if !rowEnabled, dsp.isUpsamplingEnabled {
                playbackEngine.applyPipeModeChange(
                    dspOn: false,
                    reason: "local DAC endpoint restore",
                    persist: false
                )
            }
        }
        let advertised = (dacAdvertisedBitDepths + Array(repeating: 0, count: max(0, 8 - dacAdvertisedBitDepths.count)))
            .map { Int32($0) }
        let globalStored = defaults.object(forKey: StreamSession.isUpsamplingEnabledKey) as? Bool
        var policyIn = QuantapLocalDACEndpointPrefsSamplePolicyIn(
            usesLocalDAC: usesLocalDACEndpointPrefs ? 1 : 0,
            isPreview: isPreview ? 1 : 0,
            uidEmpty: uid.isEmpty ? 1 : 0,
            hasRow: row == nil ? 0 : 1,
            rowHasWire: row?.wireBits == nil ? 0 : 1,
            rowWireBits: Int32(row?.wireBits ?? 0),
            rowHasMode: row?.dspMultiplierMode == nil ? 0 : 1,
            rowMode: Int32(row?.dspMultiplierMode ?? 0),
            rowHasBits: row?.dspOutputBits == nil ? 0 : 1,
            rowBits: Int32(row?.dspOutputBits ?? 0),
            rowHasVolume: row?.volumeScalar == nil ? 0 : 1,
            rowVolume: row?.volumeScalar ?? 0,
            hasGlobalDSP: globalStored == nil ? 0 : 1,
            globalDSP: globalStored == true ? 1 : 0,
            sessionDSP: dsp.isUpsamplingEnabled ? 1 : 0,
            currentWire: Int32(devices.dacPhysicalBits.storedInt),
            packedPipeBits: Int32(packedPipeBits),
            advertisedBits: (
                advertised[0], advertised[1], advertised[2], advertised[3],
                advertised[4], advertised[5], advertised[6], advertised[7]
            ),
            advertisedCount: Int32(min(dacAdvertisedBitDepths.count, 8)),
            currentMode: Int32(dsp.upsampleMultiplierMode.rawValue),
            currentBits: Int32(dsp.dspOutputBits.storedInt),
            currentVolume: volume.outputVolume,
            allowVolumeAboveSafety: 0,
            safetyPercent: Int32(diagnostics.bitExactDiagnosticActive ? 100 : volume.outputVolumeSafetyPercent)
        )
        let plan = decideLocalDACEndpointPrefs(&policyIn)
        guard plan.noop == 0 else { return }
        if plan.writeWire != 0 {
            devices.dacPhysicalBits = DACWirePick.clamped(Int(plan.nextWire))
            devices.dacPhysicalWidth = DACPhysicalDepth.deviceWidth(Int(plan.wireWidthBits))
            defaults.set(Int(plan.nextWire), forKey: StreamSession.dacPhysicalBitsKey)
        }
        if plan.writeMode != 0, activeOutputProfile == nil {
            dsp.upsampleMultiplierMode = DSPMultiplierMode.clamped(Int(plan.nextMode))
            defaults.set(Int(plan.nextMode), forKey: StreamSession.upsampleMultiplierModeKey)
        }
        if plan.writeBits != 0, activeOutputProfile == nil {
            dsp.dspOutputBits = DSPOutputPick.clamped(Int(plan.nextBits), rendererMax: 32)
            defaults.set(Int(plan.nextBits), forKey: StreamSession.dspOutputBitsKey)
        }
        if plan.writeVolume != 0 {
            volume.outputVolume = plan.clampedVolume
            defaults.set(plan.clampedVolume, forKey: StreamSession.outputVolumeKey)
            volume.applyOutputVolume(allowClientRestart: false)
        }
        if plan.seedRow != 0 {
            persistLocalDACEndpointPrefs(
                LocalDACEndpointRecord(
                    wireBits: devices.dacPhysicalBits.storedInt,
                    dspEnabled: plan.seedDSPEnabled != 0,
                    dspMultiplierMode: Int(dsp.upsampleMultiplierMode.rawValue),
                    dspOutputBits: dsp.dspOutputBits.storedInt,
                    volumeScalar: volume.outputVolume
                )
            )
        }
    }

    private func decideLocalDACEndpointPrefs(
        _ policyIn: inout QuantapLocalDACEndpointPrefsSamplePolicyIn
    ) -> QuantapLocalDACEndpointPrefsPlanOut {
        var plan = QuantapLocalDACEndpointPrefsPlanOut()
        quantap_local_dac_endpoint_prefs_decide(&policyIn, &plan)
        return plan
    }
}
