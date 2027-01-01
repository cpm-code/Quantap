import CoreAudio
import Foundation
import Observation
import os

@MainActor
@Observable
final class SessionVolumeController {
    @ObservationIgnored weak var session: StreamSession?

    struct RemoteVolumeDesired: Sendable {
        var percent: Int?
        var muted: Bool?
    }

    var outputVolume: Double = HALDeviceVolume.defaultScalar
    var outputMuted = false
    var remoteRendererVolumePercent = 100
    var remoteRendererMuted = false
    var remoteRendererVolumeLoaded = false
    @ObservationIgnored var desiredRemoteVolume = RemoteVolumeDesired()
    var outputVolumeSafetyPercent = HALDeviceVolume.safetyPercent
    var unitVolumeDACBumpEnabled = UnitVolumeDACBump.defaultEnabled
    @ObservationIgnored var unitVolumeLevelDb: Double = 0
    @ObservationIgnored var unitVolumeLevelRate: Double = -1
    @ObservationIgnored var unitVolumeLevelToken: Int = -1
    @ObservationIgnored var unitVolumeCurveToken = 0

    var outputVolumeMode: DACVolumeMode = .software
    var hardwareVolumeAvailable = false
    var hardwareVolumeKind: HALHardwareVolumeKind = .none
    var hardwareVolumeDecibels: Double?
    var hardwareExtras = HALDeviceExtras.none
    var outputBalance: Int = 0
    @ObservationIgnored var lastWrittenPan: Int?
    var hardwareVolumeRange: ClosedRange<Float>?
    var hardwareVolumeStep: Float = HALDeviceVolume.defaultDecibelResolution
    var volumeAttenuatorStages = 1
    @ObservationIgnored var lastVolumeDeviceID: AudioObjectID = 0
    @ObservationIgnored var lastVolumeDeviceUID = ""
    var unknownDACPrompt: UnknownDACSwitchPrompt?
    @ObservationIgnored var unknownDACHardwareEnabled = false
    @ObservationIgnored var userChoseHardware = false
    @ObservationIgnored var skipNextAnalogRemap = false
    @ObservationIgnored let teardownBag = DeinitTeardownBag()
    @ObservationIgnored private(set) lazy var remoteVolumeReadTask = LatestTask(bag: teardownBag, key: "remoteRendererVolumeRead")
    @ObservationIgnored private(set) lazy var remoteVolumeWriteTask = LatestTask(bag: teardownBag, key: "remoteRendererVolumeWrite")
    @ObservationIgnored var lastAppliedExternalVolumeSeq: UInt64 = 0
    @ObservationIgnored var hardwareProbeGeneration: UInt64 = 0

    func restoreStartupSettings(defaults: UserDefaults = AppSettingsStore.defaults) {
        let stored = defaults.object(forKey: StreamSession.outputVolumeKey) as? Double
        let storedCap = defaults.object(forKey: StreamSession.outputVolumeSafetyPercentKey) as? Int
        outputVolumeSafetyPercent = HALDeviceVolume.clampSafetyPercent(storedCap ?? HALDeviceVolume.safetyPercent)
        unitVolumeDACBumpEnabled = defaults.object(forKey: StreamSession.unitVolumeDACBumpKey) as? Bool ?? UnitVolumeDACBump.defaultEnabled
        outputVolume = Self.clampedOutputVolume(
            stored ?? HALDeviceVolume.defaultScalar,
            safetyPercent: outputVolumeSafetyPercent
        )
        if let storedBalance = defaults.object(forKey: StreamSession.outputBalanceKey) as? Int {
            outputBalance = HALDeviceVolume.clampBalance(storedBalance)
        }
    }

    func resetDevicePickState() {
        unknownDACHardwareEnabled = false
        userChoseHardware = false
        unknownDACPrompt = nil
    }

    func resetHardwareVolumeCapabilities() {
        hardwareVolumeAvailable = false
        hardwareVolumeKind = .none
        hardwareVolumeRange = nil
        hardwareVolumeStep = HALDeviceVolume.defaultDecibelResolution
        hardwareVolumeDecibels = nil
        hardwareExtras = .none
        volumeAttenuatorStages = 1
    }

    func clearHardwareVolumeSupport() {
        resetHardwareVolumeCapabilities()
        userChoseHardware = false
        unknownDACHardwareEnabled = false
        unknownDACPrompt = nil
        lastVolumeDeviceID = 0
        lastVolumeDeviceUID = ""
        lastWrittenPan = nil
        skipNextAnalogRemap = false
        lastAppliedExternalVolumeSeq = 0
        hardwareProbeGeneration &+= 1
    }

    func scheduleBalanceCommit(_ percent: Int, after delayNs: UInt64, onCommit: @escaping @MainActor () -> Void) -> Bool {
        guard quantap_dac_balance_needs_commit(Int32(outputBalance), Int32(percent)) != 0 else { return false }
        outputBalance = HALDeviceVolume.clampBalance(percent)
        let task = Task { @MainActor [weak self] in
            let result = await SessionExecutionControl.active.wait(timeout: delayNs)
            guard result != .cancelled, let self else { return }
            teardownBag.storeTask(nil, forKey: "balanceCommit")
            onCommit()
        }
        teardownBag.replaceTask(task, forKey: "balanceCommit")
        return true
    }

    static func clampedOutputVolume(_ value: Double, safetyPercent: Int = HALDeviceVolume.safetyPercent) -> Double {
        quantap_volume_clamped_output_scalar(value, Int32(clamping: safetyPercent))
    }

    static func clampedOutputVolumeExact(_ value: Double, safetyPercent: Int = HALDeviceVolume.safetyPercent) -> Double {
        HALDeviceVolume.clampScalar(value, allowAboveSafety: false, safetyPercent: safetyPercent)
    }

    var outputVolumePercent: Int {
        HALDeviceVolume.percent(fromScalar: outputVolume)
    }

    private var effectiveOutputMuted: Bool {
        outputMuted || HALDeviceVolume.chipMuted(scalar: outputVolume, muted: false)
    }

    var dacVolumeDecibelText: String? {
        guard !effectiveOutputMuted else { return nil }
        return hardwareVolumeDecibels.map { String(format: "%+.1f dB", abs($0) < 0.05 ? 0.0 : $0) }
    }

    var dacVolumeBoostDecibels: Double? {
        guard !effectiveOutputMuted, case .bumped(let db) = unitVolumeDACBumpDecision() else { return nil }
        return db
    }

    var dacVolumeBoostText: String? {
        dacVolumeBoostDecibels.map { String(format: "(%+.1f dB)", $0) }
    }

    var dacVolumeRow: String {
        if effectiveOutputMuted { return "Mute" }
        let pct = outputVolumePercent
        let prefix = usesHardwareVolume ? hardwareVolumeKind.shortLabel : "PCM"
        let base = dacVolumeDecibelText.map { "\(prefix) \(pct)% · \($0)" } ?? "\(prefix) \(pct)%"
        if let boostText = dacVolumeBoostText {
            return "\(base) \(boostText)"
        }
        return base
    }

    var dacHardwareRow: String {
        hardwareExtras.halSummary
    }

    var hardwareVolumePickerLabel: String {
        hardwareVolumeKind.pickerLabel
    }

    var usesHardwareVolume: Bool {
        DACVolumeMode.isLive(mode: outputVolumeMode, hardwareAvailable: hardwareVolumeAvailable)
    }

    /// True when steady software volume runs in 64-bit float inside DSP (single quantization pass).
    var usesDSPSoftwareVolume: Bool {
        guard let session else { return false }
        return session.showsDAC
            && !session.usesHTTPOut
            && session.dsp.isUpsamplingEnabled
            && !usesHardwareVolume
            && !session.localLibrary.isDoPActive
    }

    var isDoPSoftwareVolumeLocked: Bool {
        session?.localLibrary.isDoPActive == true && !usesHardwareVolume
    }

    var volumeDecibelRange: ClosedRange<Float> {
        HALDeviceVolume.sliderDecibelRange(device: hardwareVolumeRange)
    }
}

extension SessionVolumeController {
    /// The ignore list is the sheet's "Don't warn again" box, not a side effect of pressing Use USB once.
    func confirmUnknownDACUSB(dontWarnAgain: Bool) {
        guard let session, let prompt = unknownDACPrompt else { return }
        let uid = session.devices.monitorUID(for: prompt.id)
        if UnknownDACUSBWarning.shouldRemember(uid: uid, dontWarnAgain: dontWarnAgain, allowed: prompt.canDontWarnAgain) {
            session.devices.insertUID(uid, key: StreamSession.ignoredUnknownDACUSBWarningUIDsKey)
        }
        unknownDACPrompt = nil
        guard session.devices.selectedMonitorID == prompt.id,
              hardwareVolumeAvailable else { return }
        if UnknownDACUSBWarning.shouldQuietStart(uid: uid, quietStartUIDs: session.devices.uidList(StreamSession.unknownDACUSBQuietStartUIDsKey)) {
            snapUnknownDACUSBVolume()
            session.devices.insertUID(uid, key: StreamSession.unknownDACUSBQuietStartUIDsKey)
        }
        commitOutputVolumeMode(.hardware)
    }

    func cancelUnknownDACUSB() {
        unknownDACPrompt = nil
    }

    func snapUnknownDACUSBVolume() {
        let target = Double(HALDeviceVolume.scalar(percent: HALDeviceVolume.unknownDACFirstSwitchPercent))
        outputVolume = SessionVolumeController.clampedOutputVolume(target, safetyPercent: outputVolumeSafetyPercent)
        skipNextAnalogRemap = true
        applyOutputVolume()
        if session?.isPreview != true { persistOutputVolume() }
        session?.log(.stream, "Unmeasured DAC — volume \(HALDeviceVolume.unknownDACFirstSwitchPercent)% before USB")
    }

    func setOutputVolume(_ value: Double, snapToPercent: Bool = true, persist: Bool = true) {
        if session?.diagnostics.bitExactDiagnosticActive == true, persist { return }
        if isDoPSoftwareVolumeLocked {
            // Binary mute only while DoP uses software volume so fractional scaling cannot corrupt 0x05/0xFA markers.
            if value <= 0.0 || value >= 1.0 {
                let nextMuted = value <= 0.0
                if outputMuted != nextMuted {
                    outputMuted = nextMuted
                    applyOutputVolume()
                }
            }
            return
        }
        let clamped = snapToPercent
            ? SessionVolumeController.clampedOutputVolume(value, safetyPercent: outputVolumeSafetyPercent)
            : SessionVolumeController.clampedOutputVolumeExact(value, safetyPercent: outputVolumeSafetyPercent)
        if outputVolume != clamped {
            outputVolume = clamped
        }
        applyVolumeSetMutePolicy(clamped)
        applyOutputVolume()
        if persist, session?.isPreview != true { persistOutputVolume() }
    }

    func setOutputVolumeSafetyPercent(_ percent: Int, persist: Bool = true) {
        let next = HALDeviceVolume.clampSafetyPercent(percent)
        let cap = HALDeviceVolume.safetyScalar(percent: next)
        let changed = outputVolumeSafetyPercent != next
        if changed {
            outputVolumeSafetyPercent = next
        }
        if changed, persist, session?.isPreview != true { AppSettingsStore.defaults.set(next, forKey: StreamSession.outputVolumeSafetyPercentKey) }
        if quantap_volume_above_safety_slop(outputVolume, Int32(clamping: next)) != 0 {
            setOutputVolume(cap, snapToPercent: true, persist: persist)
            if changed { session?.log(.stream, "Volume cap \(next)%") }
        } else if changed {
            applyOutputVolume()
        }
    }

    func setUnitVolumeDACBumpEnabled(_ on: Bool) {
        guard unitVolumeDACBumpEnabled != on else { return }
        unitVolumeDACBumpEnabled = on
        if session?.isPreview != true { AppSettingsStore.defaults.set(on, forKey: StreamSession.unitVolumeDACBumpKey) }
        applyOutputVolume(allowClientRestart: false)
    }

    static let coarseDecibelStep: Float = 1.0
    static let coarseRemotePercentStep = 5

    func nudgeOutputVolume(_ steps: Int, coarse: Bool = false) {
        guard let session, steps != 0 else { return }
        if session.showsDAC, !isDoPSoftwareVolumeLocked {
            let baseStep = usesHardwareVolume ? hardwareVolumeStep : HALDeviceVolume.defaultDecibelResolution
            let effectiveSteps: Int
            if coarse {
                let perDecibel = baseStep > 0 ? max(1, Int((Self.coarseDecibelStep / baseStep).rounded())) : 1
                effectiveSteps = steps * perDecibel
            } else {
                effectiveSteps = steps
            }
            let next = VolumeNudgeCap.clampedNext(
                current: outputVolume, steps: effectiveSteps, range: volumeDecibelRange,
                safetyPercent: outputVolumeSafetyPercent, resolution: baseStep
            )
            setOutputVolume(next, snapToPercent: false)
        }
        if session.showsRemoteRendererVolume {
            nudgeRemoteRendererVolume(coarse ? steps * Self.coarseRemotePercentStep : steps)
        }
    }

    var louderOutputNudgeBlocked: Bool {
        guard let session else { return true }
        let dacBlocked = !session.showsDAC || isDoPSoftwareVolumeLocked || VolumeNudgeCap.louderBlocked(
            scalar: outputVolume,
            safetyPercent: outputVolumeSafetyPercent
        )
        let remoteBlocked = !session.showsRemoteRendererVolume
            || !remoteRendererVolumeLoaded
            || remoteRendererVolumePercent >= 100
        return dacBlocked && remoteBlocked
    }

    func setOutputVolumeMode(_ mode: DACVolumeMode) {
        guard let session else { return }
        if mode == .hardware, !hardwareVolumeAvailable { return }
        // Prevent parking the DAC chip at 0 dB while DoP frames are in flight.
        if mode == .software, session.localLibrary.isDoPActive { return }
        guard outputVolumeMode != mode else { return }
        if mode == .hardware, shouldWarnUnknownDACUSB() {
            let uid = session.devices.monitorUID(for: session.devices.selectedMonitorID)
            let canDontWarnAgain = UnknownDACUSBWarning.canDontWarnAgain(uid: uid, ackedUIDs: session.devices.uidList(StreamSession.unknownDACUSBWarningAckedUIDsKey))
            session.devices.insertUID(uid, key: StreamSession.unknownDACUSBWarningAckedUIDsKey)
            unknownDACPrompt = UnknownDACSwitchPrompt(
                id: session.devices.selectedMonitorID,
                name: session.devices.monitorOutputName,
                willQuietStart: UnknownDACUSBWarning.shouldQuietStart(uid: uid, quietStartUIDs: session.devices.uidList(StreamSession.unknownDACUSBQuietStartUIDsKey)),
                canDontWarnAgain: canDontWarnAgain
            )
            return
        }
        commitOutputVolumeMode(mode)
    }

    func shouldWarnUnknownDACUSB() -> Bool {
        guard let session else { return false }
        return UnknownDACUSBWarning.shouldWarn(
            isUnknown: selectedVolumeProfile.isUnknown,
            uid: session.devices.monitorUID(for: session.devices.selectedMonitorID),
            ignoredUIDs: session.devices.uidList(StreamSession.ignoredUnknownDACUSBWarningUIDsKey)
        )
    }

    func commitOutputVolumeMode(_ mode: DACVolumeMode) {
        guard let session else { return }
        let wasLive = usesHardwareVolume
        outputVolumeMode = mode
        userChoseHardware = mode == .hardware
        if selectedVolumeProfile.isUnknown { unknownDACHardwareEnabled = mode == .hardware }
        if !session.isPreview { persistOutputVolumeMode(mode, uid: session.devices.monitorUID(for: session.devices.selectedMonitorID)) }
        switch DACVolumeHandoff.from(wasLive: wasLive, nowLive: usesHardwareVolume) {
        case .softwareToHardware:
            handoffSoftwareToHardware()
        case .hardwareToSoftware:
            handoffHardwareToSoftware()
            applyPhysicalDepthForVolumeMode()
        case .none:
            applyOutputVolume()
            applyPhysicalDepthForVolumeMode()
        }
        let db = hardwareVolumeDecibels.map { String(format: "%+.1f dB", $0) } ?? "full scale"
        let detail = usesHardwareVolume ? hardwareVolumeKind.logName : "software PCM gain"
        session.log(.stream, "DAC volume → \(detail) on \(session.devices.monitorOutputName) @ \(db) (level held)")
    }

    func setOutputBalance(_ percent: Int) {
        _ = scheduleBalanceCommit(percent, after: balanceCoalesceNanoseconds()) { [weak self] in
            self?.commitOutputBalance()
        }
    }

    func balanceCoalesceNanoseconds() -> UInt64 {
        quantap_dac_balance_coalesce_ns()
    }

    func commitOutputBalance() {
        if session?.isPreview != true { AppSettingsStore.defaults.set(outputBalance, forKey: StreamSession.outputBalanceKey) }
        applyOutputVolume()
    }

    func toggleOutputMute() {
        guard session?.diagnostics.bitExactDiagnosticActive != true else { return }
        outputMuted.toggle()
        applyOutputVolume()
    }

    func triggerPanicMute() {
        guard let session else { return }
        if session.diagnostics.bitExactDiagnosticActive || session.diagnostics.bitExactDiagnosticSnapshot != nil {
            session.abortBitExactDiagnosticForPanicMute(forceMuted: session.showsDAC)
        }
        if session.showsDAC {
            outputMuted = true
            applyOutputVolume()
        }
        panicMuteRemoteRenderer()
        session.log(.stream, "Panic mute engaged")
    }

    func applyVolumeSetMutePolicy(_ scalar: Double) {
        if quantap_volume_set_clears_mute(scalar) != 0, outputMuted {
            outputMuted = false
        }
    }

    func applyExternalHardwareVolumeIfPublished() {
        guard let session, !session.isPreview, usesHardwareVolume, !session.diagnostics.bitExactDiagnosticActive else { return }
        let snap = DACControlSnapshotBridge.read(session.output.sourceToSinkControlLoop())
        guard snap.externalVolumeValid != 0,
              snap.externalVolumeSeq != 0,
              snap.externalVolumeSeq != lastAppliedExternalVolumeSeq else { return }
        lastAppliedExternalVolumeSeq = snap.externalVolumeSeq
        let next = HALDeviceVolume.clampScalar(
            Double(snap.externalVolumeScalar),
            allowAboveSafety: false,
            safetyPercent: outputVolumeSafetyPercent
        )
        let exceededSafetyCap = Double(snap.externalVolumeScalar) > next + 0.001
        outputVolume = next
        applyVolumeSetMutePolicy(next)
        if snap.chipDbValid != 0 {
            hardwareVolumeDecibels = Double(snap.chipDb)
        } else {
            hardwareVolumeDecibels = Double(HALDeviceVolume.decibels(scalar: next, range: volumeDecibelRange))
        }
        persistOutputVolume()
        session.pushLoudnessToLiveDSP()
        if exceededSafetyCap {
            applyOutputVolume(allowClientRestart: false)
        }
    }

    func applyOutputVolume(allowClientRestart: Bool = true, alignHoldDelay: Bool = false) {
        var req = dacVolumeRequest(allowClientRestart: allowClientRestart)
        if alignHoldDelay { req.alignHoldDelay = 1 }
        if usesDSPSoftwareVolume {
            applyPanAndPublishDecibels()
            postSourceToSinkVolumeRequest(&req)
        } else {
            postSourceToSinkVolumeRequest(&req)
            applyPanAndPublishDecibels()
        }
    }

    func populateCommonVolumeFields(_ req: inout QuantapDACVolumeRequest) {
        guard let session else { return }
        let dspSoftVolLive = usesDSPSoftwareVolume && !session.localLibrary.pendingDeferredVolumeSync
        req.balance = (!hardwareExtras.hasStereoPan && (dspSoftVolLive || session.localLibrary.isDoPActive)) ? 0 : Int32(outputBalance)
        req.hasPan = hardwareExtras.hasStereoPan ? 1 : 0
        req.rangeLoDb = volumeDecibelRange.lowerBound
        req.rangeHiDb = volumeDecibelRange.upperBound
        req.stages = Int32(volumeAttenuatorStages)
        req.matchPipeBitDepth = session.matchDACPipeBitDepth ? 1 : 0
        req.deviceBitDepth = Int32(session.liveDACPhysicalBits)
        req.clientIsInteger = session.output.sourceToSinkClientIsInteger ? 1 : 0
    }

    func dacVolumeRequest(allowClientRestart: Bool) -> QuantapDACVolumeRequest {
        var req = QuantapDACVolumeRequest()
        let unitScalar = hardwareUnitScalar()
        let silent = HALDeviceVolume.chipMuted(scalar: unitScalar, muted: outputMuted)
        req.mode = usesHardwareVolume ? Int32(quantapDACVolumeHardware) : Int32(quantapDACVolumeSoftware)
        let holdUntilDSPLive = session?.localLibrary.pendingDeferredVolumeSync == true
        req.pcmGain = silent ? 0.0 : ((usesDSPSoftwareVolume && !holdUntilDSPLive) ? 1.0 : Float(localDACHoldGain))
        req.scalar = Float(unitScalar)
        req.muted = outputMuted ? 1 : 0
        populateCommonVolumeFields(&req)
        req.allowClientRestart = allowClientRestart ? 1 : 0
        req.mutesDigitalGain = (session?.reclockPhase.mutesDigitalGain == true && session?.output.sourceToSinkEgressAccepting != true) ? 1 : 0
        return req
    }

    func applyPanAndPublishDecibels() {
        if hardwareExtras.hasStereoPan { lastWrittenPan = outputBalance }
        let written = hardwareUnitScalar()
        let nextDb = Double(HALDeviceVolume.decibels(scalar: written, range: volumeDecibelRange))
        if hardwareVolumeDecibels != nextDb {
            hardwareVolumeDecibels = nextDb
        }
        session?.pushLoudnessToLiveDSP()
    }
}
