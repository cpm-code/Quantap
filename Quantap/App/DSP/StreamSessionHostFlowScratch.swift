import Foundation
import Synchronization

struct HostFlowValues: Sendable {
    var tapClockTap = StreamFormat.fallback
    var multiplierMusic = StreamFormat.fallback
    var multiplierReconfigure: Int32 = 0
    var pipeCommitStampedHz: Double = 0
    var mediaStaged: StreamFormat?
    var egressInit = QuantapEgressSession()
    var egressPlayHz: Double = 0
    var egressPlayBits: Int32 = 0
    var egressPlayChannels: Int32 = 0
    var hopTarget = PipeModeTarget.mix
    var hopReason = ""
    var hopPersist = true
    var hopActive = false
}

@dynamicMemberLookup
final class HostFlowScratch: @unchecked Sendable {
    private let stored = Mutex(HostFlowValues())

    var values: HostFlowValues {
        get { stored.withLock { $0 } }
        set { stored.withLock { $0 = newValue } }
    }

    subscript<T: Sendable>(dynamicMember keyPath: WritableKeyPath<HostFlowValues, T>) -> T {
        get { stored.withLock { $0[keyPath: keyPath] } }
        set { stored.withLock { $0[keyPath: keyPath] = newValue } }
    }

    func makingChild() -> HostFlowScratch {
        let child = HostFlowScratch()
        child.values = values
        return child
    }

    func absorb(_ child: HostFlowScratch) {
        values = child.values
    }

    func beginHop(target: PipeModeTarget, reason: String, persist: Bool) -> HostFlowValues? {
        stored.withLock { state in
            let caller = state.hopActive ? state : nil
            state.hopTarget = target
            state.hopReason = reason
            state.hopPersist = persist
            state.hopActive = true
            return caller
        }
    }

    func endHop(callerValues: HostFlowValues?) {
        stored.withLock { state in
            if let callerValues {
                state = callerValues
            } else {
                state.hopActive = false
            }
        }
    }
}

enum HTTPStreamPace {
    static var loopbackLeadSeconds: TimeInterval {
        quantap_http_pace_loopback_lead_seconds()
    }

    static var lanLeadSeconds: TimeInterval {
        quantap_http_pace_lan_lead_seconds()
    }

    static func allowedBytes(
        elapsed: TimeInterval,
        bytesPerSecond: Double,
        alreadySent: Int,
        leadSeconds: TimeInterval
    ) -> Int {
        Int(quantap_http_pace_allowed_bytes(
            elapsed,
            bytesPerSecond,
            Int64(alreadySent),
            leadSeconds
        ))
    }
}

extension StreamSession {
    func syncLocalDACEndpointPrefs() {
        let uid = devices.monitorUID(for: devices.selectedMonitorID)
        let records = LocalDACEndpointRecord.records(from: AppSettingsStore.defaults.data(forKey: StreamSession.localDACEndpointByUIDKey))
        let row = LocalDACEndpointRecord.record(in: records, uid: uid)
        let advertised = (dacAdvertisedBitDepths + Array(repeating: 0, count: max(0, 8 - dacAdvertisedBitDepths.count)))
            .map { Int32($0) }
        let globalStored = AppSettingsStore.defaults.object(forKey: StreamSession.isUpsamplingEnabledKey) as? Bool
        var policyIn = QuantapLocalDACEndpointPrefsSamplePolicyIn(
            usesLocalDAC: usesLocalDAC ? 1 : 0,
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
        let defaults = AppSettingsStore.defaults
        if plan.writeWire != 0 {
            devices.dacPhysicalBits = DACWirePick.clamped(Int(plan.nextWire))
            devices.dacPhysicalWidth = DACPhysicalDepth.deviceWidth(Int(plan.wireWidthBits))
            defaults.set(Int(plan.nextWire), forKey: StreamSession.dacPhysicalBitsKey)
        }
        if plan.writeMode != 0 {
            dsp.upsampleMultiplierMode = DSPMultiplierMode.clamped(Int(plan.nextMode))
            defaults.set(Int(plan.nextMode), forKey: StreamSession.upsampleMultiplierModeKey)
        }
        if plan.writeBits != 0 {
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
