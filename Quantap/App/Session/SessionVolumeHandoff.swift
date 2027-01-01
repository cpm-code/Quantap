import CoreAudio
import Foundation

extension SessionVolumeController {
    func setDACPhysicalBits(_ bits: Int) {
        guard let session, DACPhysicalDepth.isEnabled(
            bits,
            advertised: session.dacAdvertisedBitDepths,
            packedBits: session.packedPipeBits
        ) else { return }
        if DACPhysicalDepth.isFollow(bits) {
            guard !session.dacWireFollowsInput else { return }
            session.devices.dacPhysicalBits = .follow
            if !session.isPreview {
                AppSettingsStore.defaults.set(DACWirePick.follow.storedInt, forKey: StreamSession.dacPhysicalBitsKey)
            }
            session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(wireBits: DACPhysicalDepth.followInput))
            session.log(.format, "DAC physical follows input — \(session.liveDACPhysicalBits)-bit")
            session.devices.dacPhysicalWidth = DACPhysicalDepth.deviceWidth(session.liveDACPhysicalBits)
            applyOutputVolume()
            return
        }
        let want = StreamFormat.pcmWidth(bits)
        let droppingDSP32 = DACPhysicalDepth.dropsDSP32To24(
            wireBits: want,
            dspBits: session.liveDSPOutputBits,
            dspAllows24: session.allowedDSPOutputBits.contains(24)
        )
        let next = DACPhysicalDepth.clamp(want, advertised: session.dacAdvertisedBitDepths, packedBits: droppingDSP32 ? 24 : session.packedPipeBits)
        let nextPick = DACWirePick.clamped(next, advertised: session.dacAdvertisedBitDepths, packedBits: droppingDSP32 ? 24 : session.packedPipeBits)
        let changed = session.devices.dacPhysicalBits != nextPick
        if changed {
            session.devices.dacPhysicalBits = nextPick
            if !session.isPreview {
                AppSettingsStore.defaults.set(nextPick.storedInt, forKey: StreamSession.dacPhysicalBitsKey)
            }
            session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(wireBits: nextPick.storedInt))
            session.log(.format, "DAC physical \(nextPick.storedInt)-bit — same HALOutput, mix stays put")
            session.devices.dacPhysicalWidth = DACPhysicalDepth.deviceWidth(nextPick.storedInt)
        }
        if droppingDSP32 {
            if session.dspOutFollowsSink {
                session.rebuildDSPHandoffAfterWireCeiling()
                return
            }
            session.setDSPOutputBits(24)
            return
        }
        guard changed else { return }
        if DACPhysicalDepth.tracksDSPOutput(next) {
            if session.dspOutFollowsSink {
                session.rebuildDSPHandoffAfterWireCeiling()
                return
            }
            session.followDSPOutputBits(next)
            return
        }
        applyOutputVolume()
    }

    func clampedLocalDACHoldGain() -> Float {
        quantap_volume_clamp_unit_gain(localDACHoldGain)
    }

    func clampedHardwareUnitScalar() -> Float {
        quantap_volume_clamp_unit_scalar_or_unity(Float(hardwareUnitScalar()))
    }

    private func completeVolumeHandoff(
        mode: Int32,
        scalar: Float,
        muted: Int32,
        messageFormat: String
    ) {
        guard let session else { return }
        let dspSoftVol = mode == Int32(quantapDACVolumeSoftware) && usesDSPSoftwareVolume
        let silent = muted != 0 || HALDeviceVolume.chipMuted(scalar: Double(scalar), muted: false)
        var req = QuantapDACVolumeRequest()
        req.mode = mode
        req.scalar = scalar
        req.muted = muted
        // Hold DAC at localDACHoldGain (or 0 when silent) across USB -> software handoff so buffered
        // 0 dBFS DSP egress frames cannot blast when the USB chip parks at unity; then raise to 1.0 aligned to DSP+ring latency.
        req.pcmGain = silent ? 0.0 : clampedLocalDACHoldGain()
        if dspSoftVol {
            applyPanAndPublishDecibels()
            postVolumeModeSwitch(&req)
            applyOutputVolume(allowClientRestart: false, alignHoldDelay: true)
        } else {
            postVolumeModeSwitch(&req)
            applyPanAndPublishDecibels()
        }
        session.log(
            .stream,
            String(
                format: messageFormat,
                outputVolumePercent,
                hardwareVolumeDecibels ?? 0
            )
        )
    }

    func handoffHardwareToSoftware() {
        completeVolumeHandoff(
            mode: Int32(quantapDACVolumeSoftware),
            scalar: clampedHardwareUnitScalar(),
            muted: outputMuted ? 1 : 0,
            messageFormat: "Volume USB → software @ %d%% %+.1f dB (PCM = chip dB, DAC → 0 dB)"
        )
    }

    func handoffSoftwareToHardware() {
        completeVolumeHandoff(
            mode: Int32(quantapDACVolumeHardware),
            scalar: clampedHardwareUnitScalar(),
            muted: outputMuted ? 1 : 0,
            messageFormat: "Volume software → USB @ %d%% %+.1f dB (mute→restampR→latch→resume)"
        )
    }

    private static let hardwareVolumeProbeQueue = DispatchQueue(
        label: "com.quantap.hardwareVolumeProbe",
        qos: .userInitiated
    )

    func refreshHardwareVolumeSupport() {
        guard let session else {
            clearHardwareVolumeSupport()
            return
        }
        let id = session.devices.selectedMonitorID
        guard id != 0, !session.isPreview else {
            clearHardwareVolumeSupport()
            return
        }
        let device = session.devices.monitorDevices.first(where: { $0.id == id })
        let name = device?.name ?? session.devices.monitorOutputName
        let uid = device?.uid ?? ""
        if DACVolumeModeStore.shouldDropSessionPick(
            previousID: lastVolumeDeviceID,
            previousUID: lastVolumeDeviceUID,
            id: id,
            uid: uid
        ) {
            resetDevicePickState()
            lastWrittenPan = nil
            resetHardwareVolumeCapabilities()
            if outputVolumeMode != .software {
                outputVolumeMode = .software
            }
        }
        hardwareProbeGeneration &+= 1
        let probeGen = hardwareProbeGeneration
        Self.hardwareVolumeProbeQueue.async { [weak self] in
            let caps = HALDeviceVolume.probe(id, name: name, uid: uid)
            let extras = HALDeviceVolume.probeExtras(id, caps: caps, name: name, uid: uid)
            Task { @MainActor [weak self] in
                guard let self,
                      hardwareProbeGeneration == probeGen,
                      let session = self.session,
                      !session.isPreview,
                      session.devices.selectedMonitorID == id else { return }
                applyProbedHardwareVolumeSupport(id: id, uid: uid, caps: caps, extras: extras)
            }
        }
    }

    private func applyProbedHardwareVolumeSupport(
        id: AudioObjectID,
        uid: String,
        caps: HALVolumeCaps,
        extras: HALDeviceExtras
    ) {
        guard let session else { return }
        hardwareExtras = extras
        let available = caps.isHardwareVolumeCapable
        let wasUsingHardware = usesHardwareVolume
        hardwareVolumeAvailable = available
        hardwareVolumeKind = caps.kind
        hardwareVolumeRange = available ? caps.decibelRange : nil
        hardwareVolumeStep = HALDeviceVolume.usbNudgeDecibels(range: hardwareVolumeRange)
        volumeAttenuatorStages = available ? max(1, caps.serialAttenuatorStages) : 1
        remapOutputVolumeIfNeeded()
        hardwareVolumeDecibels = Double(HALDeviceVolume.decibels(scalar: outputVolume, range: volumeDecibelRange))
        if wasUsingHardware, !available {
            session.log(.stream, "\(session.devices.monitorOutputName) has no HAL volume control — using software gain")
        }
        lastVolumeDeviceID = id
        lastVolumeDeviceUID = uid
        applyResolvedVolumeMode(wasLive: wasUsingHardware)
    }

    /// The slider keeps its scalar on a new device. The dB that scalar means
    /// follows that device's range. Analog remapping would move the slider.
    func remapOutputVolumeIfNeeded() {
        if skipNextAnalogRemap { skipNextAnalogRemap = false }
    }

    func applyResolvedVolumeMode(wasLive: Bool) {
        guard let session else { return }
        let uid = session.devices.monitorUID(for: session.devices.selectedMonitorID)
        let byUID: [String: String]
        let stored: String?
        if session.isPreview {
            byUID = [:]
            stored = nil
        } else {
            byUID = DACVolumeModeStore.strings(from: AppSettingsStore.defaults.dictionary(forKey: StreamSession.outputVolumeModeByUIDKey))
            stored = DACVolumeModeStore.raw(
                byUID: byUID,
                uid: uid,
                legacyGlobal: AppSettingsStore.defaults.string(forKey: StreamSession.outputVolumeModeKey)
            )
        }
        let alreadyUsedUSB = unknownDACHardwareEnabled
            || !UnknownDACUSBWarning.shouldQuietStart(uid: uid, quietStartUIDs: session.devices.uidList(StreamSession.unknownDACUSBQuietStartUIDsKey))
        let restored = DACVolumeMode.resolved(
            storedRaw: stored,
            hardwareAvailable: hardwareVolumeAvailable,
            unknown: selectedVolumeProfile.isUnknown,
            alreadyUsedUSB: alreadyUsedUSB
        )
        let sessionWantsHardware = hardwareVolumeAvailable && (
            selectedVolumeProfile.isUnknown ? unknownDACHardwareEnabled : userChoseHardware
        )
        let resolved = DACVolumeModeStore.picker(restored: restored, sessionWantsHardware: sessionWantsHardware)
        if outputVolumeMode != resolved { outputVolumeMode = resolved }
        userChoseHardware = resolved == .hardware && !selectedVolumeProfile.isUnknown
        unknownDACHardwareEnabled = resolved == .hardware && selectedVolumeProfile.isUnknown
        if !session.isPreview, DACVolumeModeStore.needsRow(byUID: byUID, uid: uid) {
            persistOutputVolumeMode(resolved, uid: uid)
        }
        applyVolumeHandoff(wasLive: wasLive)
    }

    func persistOutputVolumeMode(_ mode: DACVolumeMode, uid: String) {
        AppSettingsStore.defaults.set(mode.rawValue, forKey: StreamSession.outputVolumeModeKey)
        let next = DACVolumeModeStore.setting(
            DACVolumeModeStore.strings(from: AppSettingsStore.defaults.dictionary(forKey: StreamSession.outputVolumeModeByUIDKey)),
            uid: uid,
            mode: mode
        )
        AppSettingsStore.defaults.set(next, forKey: StreamSession.outputVolumeModeByUIDKey)
    }

    func applyVolumeHandoff(wasLive: Bool) {
        switch DACVolumeHandoff.from(wasLive: wasLive, nowLive: usesHardwareVolume) {
        case .softwareToHardware: handoffSoftwareToHardware()
        case .hardwareToSoftware: handoffHardwareToSoftware()
        case .none: applyOutputVolume()
        }
    }

    func applyPhysicalDepthForVolumeMode() {
        guard let session, DACSilentSwitchTransaction.includesPipeRestamp(dacIOLive: session.output.sourceToSinkLive) else { return }
        let id = session.devices.selectedMonitorID
        guard id != 0, session.output.sourceToSinkExclusive else { return }
        session.restampPipeEgressIfReady(outputDeviceID: id)
    }
}

extension SessionVolumeController {
    func postVolumeModeSwitch(_ req: inout QuantapDACVolumeRequest) {
        guard let session else { return }
        populateCommonVolumeFields(&req)
        guard let loop = session.output.sourceToSinkControlLoop() else { return }
        _ = SourceToSinkControlBridge.bind(loop)
        if quantap_control_dac_volume_mode_switch(loop, &req, session.hostPipeCommitCtx()) == 0 {
            session.log(.stream, "Volume mode switch was not posted")
        }
    }

    func postSourceToSinkVolumeRequest(_ req: inout QuantapDACVolumeRequest) {
        guard let session else { return }
        let loop = session.output.sourceToSinkControlLoop()
        _ = SourceToSinkControlBridge.bind(loop)
        if SourceToSinkControlBridge.setVolume(loop, &req) == 0 {
            session.log(.stream, "Volume request was not posted")
        }
    }

    func sourceToSinkHoldSilentForSwitch() {
        guard let session else { return }
        let loop = session.output.sourceToSinkControlLoop()
        _ = SourceToSinkControlBridge.bind(loop)
        _ = SourceToSinkControlBridge.enterSilent(loop, seconds: 0)
        session.output.setSourceToSinkEgressAccepting(false)
    }

    func sourceToSinkFadeOutThenHold(frames: Int) {
        guard let session else { return }
        let loop = session.output.sourceToSinkControlLoop()
        _ = SourceToSinkControlBridge.bind(loop)
        _ = SourceToSinkControlBridge.enterSilentFrames(loop, frames)
    }

    func syncUnitVolumeDACBump() {
        guard let session, unitVolumeDACBumpEnabled else { return }
        if session.localLibrary.pendingDeferredVolumeSync {
            applyPanAndPublishDecibels()
            return
        }
        let snap = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop())
        guard quantap_volume_scalar_moved(hardwareUnitScalar(), Double(snap.analogQueuedScalar)) != 0 else { return }
        applyOutputVolume(allowClientRestart: false, alignHoldDelay: true)
    }

    func unitVolumeCeilingDb() -> Float {
        (session?.diagnostics.bitExactDiagnosticActive ?? false)
            ? volumeDecibelRange.upperBound
            : HALDeviceVolume.decibels(scalar: HALDeviceVolume.safetyScalar(percent: outputVolumeSafetyPercent), range: volumeDecibelRange)
    }

    private func unitVolumeCompensationComponents(session: StreamSession) -> (hearingTone: Bool, ispActive: Bool, toneDb: Double, ispDb: Double) {
        let hearingTone = session.dspAB.abArmed
            ? (session.dsp.dspTone.isShaping && !session.dspAB.dspToneABBypass)
            : session.dspAB.isHearingToneShaping
        let ispActive = session.dsp.isUpsamplingEnabled
            && !session.localLibrary.isDoPActive
            && session.dsp.dspISPHeadroom
            && session.dsp.upsampleMultiplier > 1
        let toneDb = hearingTone ? session.dsp.cachedUnitVolumeLevelDb() : 0
        let ispDb = ispActive ? -3.0 : 0
        return (hearingTone: hearingTone, ispActive: ispActive, toneDb: toneDb, ispDb: ispDb)
    }

    private func unitVolumeHearingAndLevelDb(session: StreamSession) -> (hearing: Bool, levelDb: Double) {
        let comp = unitVolumeCompensationComponents(session: session)
        return (hearing: comp.hearingTone || comp.ispActive, levelDb: comp.toneDb + comp.ispDb)
    }

    var dacVolumeBoostBreakdown: DACVolumeBoostBreakdown {
        guard let session, unitVolumeDACBumpEnabled, session.dsp.isUpsamplingEnabled else {
            return DACVolumeBoostBreakdown(eqDb: 0, ispDb: 0)
        }
        let comp = unitVolumeCompensationComponents(session: session)
        return DACVolumeBoostBreakdown(
            eqDb: UnitVolumeDACBump.peqLowersDb(levelDb: comp.toneDb),
            ispDb: comp.ispActive ? 3.0 : 0
        )
    }

    func unitVolumeDACBumpDecision() -> UnitVolumeDACBump.Decision {
        guard let session else {
            return UnitVolumeDACBump.decision(
                enabled: false,
                dspOn: false,
                hearing: false,
                levelDb: 0,
                currentDb: 0,
                ceilingDb: Double(unitVolumeCeilingDb())
            )
        }
        let compensation = unitVolumeHearingAndLevelDb(session: session)
        return UnitVolumeDACBump.decision(
            enabled: unitVolumeDACBumpEnabled,
            dspOn: session.dsp.isUpsamplingEnabled,
            hearing: compensation.hearing,
            levelDb: unitVolumeDACBumpEnabled ? compensation.levelDb : 0,
            currentDb: Double(HALDeviceVolume.decibels(scalar: cappedOutputVolume, range: volumeDecibelRange)),
            ceilingDb: Double(unitVolumeCeilingDb())
        )
    }

    func hardwareUnitScalar() -> Double {
        let bump: Double = if case .bumped(let db) = unitVolumeDACBumpDecision() {
            db
        } else {
            0
        }
        return UnitVolumeDACBump.scalar(slider: cappedOutputVolume, bumpDb: bump, range: volumeDecibelRange, ceilingDb: unitVolumeCeilingDb())
    }

    var unitVolumeDACBumpCaption: String {
        UnitVolumeDACBump.caption(unitVolumeDACBumpDecision())
    }

    func unitVolumePEQLowersDb() -> Double {
        guard let session, unitVolumeDACBumpEnabled else { return 0 }
        let compensation = unitVolumeHearingAndLevelDb(session: session)
        return UnitVolumeDACBump.peqLowersDb(levelDb: compensation.hearing ? compensation.levelDb : 0)
    }

    var volumePEQCapChrome: VolumePEQCapChrome {
        let lowers = unitVolumePEQLowersDb()
        let ceiling = unitVolumeCeilingDb()
        let pins = UnitVolumeDACBump.capPinsDecibels(
            slider: cappedOutputVolume,
            lowersDb: lowers,
            range: volumeDecibelRange,
            ceilingDb: ceiling
        )
        return VolumePEQCapChrome(
            note: VolumeRowChrome.peqCapNote(pinsDecibels: pins),
            markPercent: UnitVolumeDACBump.capMarkPercent(
                lowersDb: lowers,
                range: volumeDecibelRange,
                ceilingDb: ceiling,
                safetyPercent: outputVolumeSafetyPercent
            )
        )
    }

    func analogVolumeDecibels() -> Float {
        HALDeviceVolume.analogDecibels(scalar: cappedOutputVolume, range: volumeDecibelRange, stages: volumeAttenuatorStages)
    }

    func persistOutputVolume() {
        guard let session, !session.isPreview else { return }
        AppSettingsStore.defaults.set(outputVolume, forKey: StreamSession.outputVolumeKey)
        session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(volumeScalar: outputVolume))
    }
}
