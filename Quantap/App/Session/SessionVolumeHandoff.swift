import CoreAudio
import Foundation

extension SessionVolumeController {
    func setDACPhysicalBits(_ bits: Int) {
        guard DACPhysicalDepth.isEnabled(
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
        scalar: Float = 0,
        muted: Int32 = 0,
        messageFormat: String
    ) {
        var req = QuantapDACVolumeRequest()
        req.mode = mode
        req.scalar = scalar
        req.muted = muted
        req.pcmGain = clampedLocalDACHoldGain()
        postVolumeModeSwitch(&req)
        applyPanAndPublishDecibels()
        session.log(
            .stream,
            String(
                format: messageFormat,
                outputVolumePercent,
                session.volume.hardwareVolumeDecibels ?? 0
            )
        )
    }

    func handoffHardwareToSoftware() {
        completeVolumeHandoff(
            mode: Int32(quantapDACVolumeSoftware),
            messageFormat: "Volume USB → software @ %d%% %+.1f dB (PCM = chip dB, DAC → 0 dB)"
        )
    }

    func handoffSoftwareToHardware() {
        completeVolumeHandoff(
            mode: Int32(quantapDACVolumeHardware),
            scalar: clampedHardwareUnitScalar(),
            muted: session.volume.outputMuted ? 1 : 0,
            messageFormat: "Volume software → USB @ %d%% %+.1f dB (mute→restampR→latch→resume)"
        )
    }

    private static let hardwareVolumeProbeQueue = DispatchQueue(
        label: "com.quantap.hardwareVolumeProbe",
        qos: .userInitiated
    )

    func refreshHardwareVolumeSupport() {
        let id = session.devices.selectedMonitorID
        guard id != 0, !session.isPreview else {
            session.volume.clearHardwareVolumeSupport()
            return
        }
        let device = session.devices.monitorDevices.first(where: { $0.id == id })
        let name = device?.name ?? session.devices.monitorOutputName
        let uid = device?.uid ?? ""
        if DACVolumeModeStore.shouldDropSessionPick(
            previousID: session.volume.lastVolumeDeviceID,
            previousUID: session.volume.lastVolumeDeviceUID,
            id: id,
            uid: uid
        ) {
            session.volume.resetDevicePickState()
            session.volume.lastWrittenPan = nil
            session.volume.hardwareVolumeAvailable = false
            session.volume.hardwareVolumeKind = .none
            session.volume.hardwareVolumeRange = nil
            session.volume.hardwareExtras = .none
            session.volume.volumeAttenuatorStages = 1
            if session.volume.outputVolumeMode != .software {
                session.volume.outputVolumeMode = .software
            }
        }
        Self.hardwareVolumeProbeQueue.async { [weak self] in
            let caps = HALDeviceVolume.probe(id, name: name, uid: uid)
            let extras = HALDeviceVolume.probeExtras(id, caps: caps, name: name, uid: uid)
            DispatchQueue.main.async {
                guard let self, let session = self.session, !session.isPreview, session.devices.selectedMonitorID == id else { return }
                self.applyProbedHardwareVolumeSupport(id: id, uid: uid, caps: caps, extras: extras)
            }
        }
    }

    private func applyProbedHardwareVolumeSupport(
        id: AudioObjectID,
        uid: String,
        caps: HALVolumeCaps,
        extras: HALDeviceExtras
    ) {
        session.volume.hardwareExtras = extras
        let available = caps.isHardwareVolumeCapable
        let wasUsingHardware = usesHardwareVolume
        session.volume.hardwareVolumeAvailable = available
        session.volume.hardwareVolumeKind = caps.kind
        session.volume.hardwareVolumeRange = available ? caps.decibelRange : nil
        session.volume.hardwareVolumeStep = HALDeviceVolume.usbNudgeDecibels(range: session.volume.hardwareVolumeRange)
        session.volume.volumeAttenuatorStages = available ? max(1, caps.serialAttenuatorStages) : 1
        remapOutputVolumeIfNeeded()
        session.volume.hardwareVolumeDecibels = Double(HALDeviceVolume.decibels(scalar: session.volume.outputVolume, range: volumeDecibelRange))
        if wasUsingHardware, !available {
            session.log(.stream, "\(session.devices.monitorOutputName) has no HAL volume control — using software gain")
        }
        session.volume.lastVolumeDeviceID = id
        session.volume.lastVolumeDeviceUID = uid
        applyResolvedVolumeMode(wasLive: wasUsingHardware)
    }

    /// The slider keeps its scalar on a new device. The dB that scalar means
    /// follows that device's range. Analog remapping would move the slider.
    func remapOutputVolumeIfNeeded() {
        if session.volume.skipNextAnalogRemap { session.volume.skipNextAnalogRemap = false }
    }

    func applyResolvedVolumeMode(wasLive: Bool) {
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
        let alreadyUsedUSB = session.volume.unknownDACHardwareEnabled
            || !UnknownDACUSBWarning.shouldQuietStart(uid: uid, quietStartUIDs: session.devices.uidList(StreamSession.unknownDACUSBQuietStartUIDsKey))
        let restored = DACVolumeMode.resolved(
            storedRaw: stored,
            hardwareAvailable: session.volume.hardwareVolumeAvailable,
            unknown: selectedVolumeProfile.isUnknown,
            alreadyUsedUSB: alreadyUsedUSB
        )
        let sessionWantsHardware = session.volume.hardwareVolumeAvailable && (
            selectedVolumeProfile.isUnknown ? session.volume.unknownDACHardwareEnabled : session.volume.userChoseHardware
        )
        let resolved = DACVolumeModeStore.picker(restored: restored, sessionWantsHardware: sessionWantsHardware)
        if session.volume.outputVolumeMode != resolved { session.volume.outputVolumeMode = resolved }
        session.volume.userChoseHardware = resolved == .hardware && !selectedVolumeProfile.isUnknown
        session.volume.unknownDACHardwareEnabled = resolved == .hardware && selectedVolumeProfile.isUnknown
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
        guard DACSilentSwitchTransaction.includesPipeRestamp(dacIOLive: session.output.sourceToSinkLive) else { return }
        let id = session.devices.selectedMonitorID
        guard id != 0, session.output.sourceToSinkExclusive else { return }
        session.restampPipeEgressIfReady(outputDeviceID: id)
    }
}

extension SessionVolumeController {
    func postVolumeModeSwitch(_ req: inout QuantapDACVolumeRequest) {
        req.balance = Int32(session.volume.outputBalance)
        req.hasPan = session.volume.hardwareExtras.hasStereoPan ? 1 : 0
        req.rangeLoDb = volumeDecibelRange.lowerBound
        req.rangeHiDb = volumeDecibelRange.upperBound
        req.stages = Int32(session.volume.volumeAttenuatorStages)
        req.matchPipeBitDepth = session.matchDACPipeBitDepth ? 1 : 0
        req.deviceBitDepth = Int32(session.liveDACPhysicalBits)
        req.clientIsInteger = session.output.sourceToSinkClientIsInteger ? 1 : 0
        guard let loop = session.output.sourceToSinkControlLoop() else { return }
        _ = SourceToSinkControlDoor.bind(loop)
        _ = quantap_control_dac_volume_mode_switch(loop, &req, session.hostPipeCommitCtx())
    }

    func postSourceToSinkVolumeRequest(_ req: inout QuantapDACVolumeRequest) {
        let loop = session.output.sourceToSinkControlLoop()
        _ = SourceToSinkControlDoor.bind(loop)
        _ = SourceToSinkControlDoor.setVolume(loop, &req)
    }

    func sourceToSinkHoldSilentForSwitch() {
        let loop = session.output.sourceToSinkControlLoop()
        _ = SourceToSinkControlDoor.bind(loop)
        _ = SourceToSinkControlDoor.enterSilent(loop, seconds: 0)
        session.output.setSourceToSinkEgressAccepting(false)
    }

    func sourceToSinkFadeOutThenHold(frames: Int) {
        let loop = session.output.sourceToSinkControlLoop()
        _ = SourceToSinkControlDoor.bind(loop)
        _ = SourceToSinkControlDoor.enterSilentFrames(loop, frames)
    }

    func syncUnitVolumeDACBump() {
        guard session.volume.unitVolumeDACBumpEnabled else { return }
        let snap = DACControlSnapshotDoor.read(session.output.sourceToSinkControlLoop())
        guard quantap_volume_scalar_moved(hardwareUnitScalar(), Double(snap.analogQueuedScalar)) != 0 else { return }
        applyOutputVolume(allowClientRestart: false, alignHoldDelay: true)
    }

    func unitVolumeCeilingDb() -> Float {
        session.diagnostics.bitExactDiagnosticActive
            ? volumeDecibelRange.upperBound
            : HALDeviceVolume.decibels(scalar: HALDeviceVolume.safetyScalar(percent: session.volume.outputVolumeSafetyPercent), range: volumeDecibelRange)
    }

    func unitVolumeDACBumpDecision() -> UnitVolumeDACBump.Decision {
        let hearing = session.dspAB.abArmed
            ? (session.dsp.dspTone.isShaping && !session.dspAB.dspToneABBypass)
            : session.dspAB.isHearingToneShaping
        return UnitVolumeDACBump.decision(
            enabled: session.volume.unitVolumeDACBumpEnabled,
            dspOn: session.dsp.isUpsamplingEnabled,
            hearing: hearing,
            levelDb: session.volume.unitVolumeDACBumpEnabled ? session.dsp.cachedUnitVolumeLevelDb() : 0,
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
        guard session.volume.unitVolumeDACBumpEnabled else { return 0 }
        let hearing = session.dsp.isUpsamplingEnabled && (
            session.dspAB.abArmed
                ? (session.dsp.dspTone.isShaping && !session.dspAB.dspToneABBypass)
                : session.dspAB.isHearingToneShaping
        )
        return UnitVolumeDACBump.peqLowersDb(levelDb: hearing ? session.dsp.cachedUnitVolumeLevelDb() : 0)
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
                safetyPercent: session.volume.outputVolumeSafetyPercent
            )
        )
    }

    func analogVolumeDecibels() -> Float {
        HALDeviceVolume.analogDecibels(scalar: cappedOutputVolume, range: volumeDecibelRange, stages: session.volume.volumeAttenuatorStages)
    }

    func persistOutputVolume() {
        guard !session.isPreview else { return }
        AppSettingsStore.defaults.set(session.volume.outputVolume, forKey: StreamSession.outputVolumeKey)
        AppSettingsStore.defaults.set(Double(analogVolumeDecibels()), forKey: StreamSession.outputVolumeAnalogDbKey)
        session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(volumeScalar: session.volume.outputVolume))
    }
}
