import AppKit
import CoreAudio
import Foundation
import Network
import Observation

extension SessionVolumeController {
    var outputVolumePathCaption: String {
        guard let session else { return "" }
        if selectedVolumeProfile.isUnknown {
            return usesHardwareVolume
                ? "Unmeasured DAC · USB map unknown — keep the slider low"
                : "Unmeasured DAC · Quantap PCM gain (USB map unknown)"
        }
        return OutputVolumePathCaption.line(
            usesHardwareVolume: usesHardwareVolume,
            kind: hardwareVolumeKind,
            client: session.devices.dacHALClientKind,
            integerDeclined: session.devices.dacIntegerClientDeclined
        )
    }

    /// Labels what the DAC receives (egress), not a stale 24-in-int32 default while DSP handoff is int32.
    var dacClientBadge: String? {
        guard let session else { return nil }
        return session.devices.dacClientBadge(packedPipeBits: session.packedPipeBits)
    }

    var dacClientBadgeHelp: String? {
        guard let session else { return nil }
        return session.devices.dacClientBadgeHelp(packedPipeBits: session.packedPipeBits)
    }

    var outputVolumeModeHelp: String {
        guard let session else { return "" }
        if usesHardwareVolume {
            switch hardwareVolumeKind {
            case .usbDAC:
                if session.devices.dacIntegerClientDeclined {
                    return "USB chip volume on \(session.devices.monitorOutputName). Integer format was declined; PCM stays full-scale."
                }
                return "USB chip volume on \(session.devices.monitorOutputName). PCM stays full-scale."
            case .builtin:
                return "Built-in volume on \(session.devices.monitorOutputName)."
            case .device:
                return "Device volume on \(session.devices.monitorOutputName)."
            case .none:
                return outputVolumePathCaption
            }
        }
        return "Digital gain in Quantap. The DAC stays at 0 dB."
    }

    var selectedVolumeProfile: DACVolumeProfile {
        session?.devices.selectedVolumeProfile ?? .unknown
    }

    var cappedOutputVolume: Double {
        HALDeviceVolume.clampScalar(
            outputVolume,
            allowAboveSafety: false,
            safetyPercent: session?.diagnostics.bitExactDiagnosticActive == true ? 100 : outputVolumeSafetyPercent
        )
    }

    /// Software PCM shares the chip's dB map (including PEQ makeup) without hardware-notch snapping.
    var localDACHoldGain: Float {
        HALDeviceVolume.linearGain(
            scalar: hardwareUnitScalar(),
            muted: outputMuted,
            range: volumeDecibelRange,
            stages: volumeAttenuatorStages
        )
    }

    var localDACGain: Float {
        if usesDSPSoftwareVolume {
            return HALDeviceVolume.chipMuted(scalar: hardwareUnitScalar(), muted: outputMuted) ? 0.0 : 1.0
        }
        return HALDeviceVolume.restorePCMGain(
            hardware: usesHardwareVolume,
            silent: HALDeviceVolume.chipMuted(scalar: hardwareUnitScalar(), muted: outputMuted),
            hold: localDACHoldGain
        )
    }

    var isRendererLive: Bool {
        guard let session else { return false }
        if session.usesLocalDAC {
            return session.output.sourceToSinkLive
        }
        return session.lan.dlnaStatus == .playing
    }
}

enum HALHardwareVolumeKind: String, Sendable {
    case none
    case usbDAC
    case builtin
    case device

    var pickerLabel: String {
        switch self {
        case .none: "Hardware"
        case .usbDAC: "USB"
        case .builtin: "Built-in"
        case .device: "HAL"
        }
    }

    var shortLabel: String {
        pickerLabel
    }

    var logName: String {
        switch self {
        case .none: "software PCM gain"
        case .usbDAC: "hardware USB Feature Unit (DAC chip)"
        case .builtin: "hardware built-in codec/amp"
        case .device: "hardware HAL device volume"
        }
    }
}

struct HALVolumeCaps: Equatable, Sendable {
    var canSetVolume: Bool
    var canMute: Bool
    var isUSB: Bool
    var isBuiltIn: Bool
    var isWireless: Bool
    var decibelMin: Float?
    var decibelMax: Float?
    var serialAttenuatorStages: Int = 1

    var decibelRange: ClosedRange<Float>? {
        guard let lo = decibelMin, let hi = decibelMax, hi >= lo else { return nil }
        return lo...hi
    }

    static let none = HALVolumeCaps(
        canSetVolume: false,
        canMute: false,
        isUSB: false,
        isBuiltIn: false,
        isWireless: false,
        decibelMin: nil,
        decibelMax: nil,
        serialAttenuatorStages: 1
    )

    var kind: HALHardwareVolumeKind {
        switch Int(quantap_dac_hardware_volume_kind(
            canSetVolume ? 1 : 0,
            isWireless ? 1 : 0,
            isUSB ? 1 : 0,
            isBuiltIn ? 1 : 0
        )) {
        case quantapDACHardwareVolumeKindUSBDAC: .usbDAC
        case quantapDACHardwareVolumeKindBuiltin: .builtin
        case quantapDACHardwareVolumeKindDevice: .device
        default: .none
        }
    }

    var isHardwareVolumeCapable: Bool {
        kind != .none
    }
}

struct HALDeviceExtras: Equatable, Sendable {
    var hasVolume = false
    var hasMute = false
    var hasStereoPan = false
    var clockSourceCount = 0
    var fiioKAFamily = false
    var fiioHID: FiiOHID.Snapshot?

    var halSummary: String {
        var parts: [String] = []
        if hasVolume { parts.append("vol") }
        if hasMute { parts.append("mute") }
        if hasStereoPan { parts.append("pan") }
        if clockSourceCount > 1 { parts.append("clock") }
        return parts.isEmpty ? "—" : parts.joined(separator: " · ")
    }

    static let none = HALDeviceExtras()
}

enum DACVolumeProfile: Equatable, Sendable {
    case measured(analogStages: Int)
    case builtin
    case unknown

    var analogStages: Int {
        let measured: Int32
        let code: Int32
        switch self {
        case .measured(let stages):
            code = Int32(quantapDACVolumeProfileMeasured)
            measured = Int32(stages)
        case .builtin:
            code = Int32(quantapDACVolumeProfileBuiltin)
            measured = 0
        case .unknown:
            code = Int32(quantapDACVolumeProfileUnknown)
            measured = 0
        }
        return Int(quantap_dac_volume_profile_analog_stages(code, measured))
    }

    var isUnknown: Bool {
        if case .unknown = self { return true }
        return false
    }

    static func resolve(looksLikeBuiltin: Bool = false, hasHardwareVolumeMap: Bool = false) -> DACVolumeProfile {
        var stages: Int32 = 1
        switch Int(quantap_dac_volume_profile_resolve(
            looksLikeBuiltin ? 1 : 0,
            hasHardwareVolumeMap ? 1 : 0,
            &stages
        )) {
        case quantapDACVolumeProfileMeasured:
            return .measured(analogStages: Int(stages))
        case quantapDACVolumeProfileBuiltin:
            return .builtin
        default:
            return .unknown
        }
    }
}

struct UnknownDACSwitchPrompt: Equatable, Identifiable, Sendable {
    var id: AudioObjectID
    var name: String
    var willQuietStart: Bool
    var canDontWarnAgain: Bool
}

enum UnknownDACUSBWarning {
    static func shouldWarn(isUnknown: Bool, uid: String, ignoredUIDs: [String]) -> Bool {
        quantap_unknown_dac_should_warn(isUnknown ? 1 : 0, uid.isEmpty ? 0 : 1, ignoredUIDs.contains(uid) ? 1 : 0) != 0
    }

    static func shouldQuietStart(uid: String, quietStartUIDs: [String]) -> Bool {
        quantap_unknown_dac_should_quiet_start(uid.isEmpty ? 0 : 1, quietStartUIDs.contains(uid) ? 1 : 0) != 0
    }

    static func canDontWarnAgain(uid: String, ackedUIDs: [String]) -> Bool {
        quantap_unknown_dac_can_dont_warn_again(uid.isEmpty ? 0 : 1, ackedUIDs.contains(uid) ? 1 : 0) != 0
    }

    static func shouldRemember(uid: String, dontWarnAgain: Bool, allowed: Bool) -> Bool {
        quantap_unknown_dac_should_remember(uid.isEmpty ? 0 : 1, dontWarnAgain ? 1 : 0, allowed ? 1 : 0) != 0
    }

    static let dontWarnAgainDefault = false

    static func dontWarnAgainLabel(deviceName: String) -> String {
        guard let name = OutputSinkChrome.named(deviceName) else {
            return "Don't warn again for this DAC"
        }
        return "Don't warn again for \(name)"
    }
}
