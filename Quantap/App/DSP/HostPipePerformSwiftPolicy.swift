import AudioToolbox
import CoreAudio
import Foundation

enum HostPipePerformSwiftPolicy {
    static func fadeThenWipeFlag(digitallySilent: Bool) -> Int32 {
        quantap_host_pipe_fade_then_wipe_flag(digitallySilent ? 1 : 0)
    }

    static func pipeModeApplyReason(_ kind: Int32) -> String {
        QuantapCString.decode(quantap_pipe_mode_apply_reason_line(kind))
    }
}

enum HALProperty {
    static func address(_ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, element: AudioObjectPropertyElement = kAudioObjectPropertyElementMain) -> AudioObjectPropertyAddress {
        AudioObjectPropertyAddress(mSelector: selector, mScope: scope, mElement: element)
    }

    @discardableResult
    private static func halGetPropertyData(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope, element: AudioObjectPropertyElement, _ out: UnsafeMutableRawPointer, byteSize: inout UInt32) -> OSStatus {
        quantap_hal_get_property_data(object, selector, scope, element, out, &byteSize)
    }

    static func has(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, element: AudioObjectPropertyElement = kAudioObjectPropertyElementMain) -> Bool {
        quantap_hal_has_property(object, selector, scope, element) != 0
    }

    static func isSettable(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, element: AudioObjectPropertyElement = kAudioObjectPropertyElementMain) -> Bool {
        var settable: Int32 = 0
        guard quantap_hal_is_property_settable(object, selector, scope, element, &settable) == noErr else {
            return false
        }
        return settable != 0
    }

    @discardableResult
    static func get<T>(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, element: AudioObjectPropertyElement = kAudioObjectPropertyElementMain, into value: inout T) -> OSStatus {
        var size = UInt32(MemoryLayout<T>.size)
        return withUnsafeMutablePointer(to: &value) { ptr in
            halGetPropertyData(object, selector, scope: scope, element: element, ptr, byteSize: &size)
        }
    }

    static func get<T>(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, element: AudioObjectPropertyElement = kAudioObjectPropertyElementMain, fallback: T) -> T {
        var value = fallback
        guard get(object, selector, scope: scope, element: element, into: &value) == noErr else {
            return fallback
        }
        return value
    }

    @discardableResult
    static func set<T>(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, element: AudioObjectPropertyElement = kAudioObjectPropertyElementMain, _ value: T) -> OSStatus {
        var stored = value
        return withUnsafePointer(to: &stored) { ptr in
            quantap_hal_set_property_data(object, selector, scope, element, ptr, UInt32(MemoryLayout<T>.size))
        }
    }

    static func dataSize(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, element: AudioObjectPropertyElement = kAudioObjectPropertyElementMain) -> UInt32 {
        var size: UInt32 = 0
        guard quantap_hal_get_property_data_size(object, selector, scope, element, &size) == noErr else {
            return 0
        }
        return size
    }

    static func getArray<T>(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, element: AudioObjectPropertyElement = kAudioObjectPropertyElementMain, repeating initial: T) -> [T] {
        let size = dataSize(object, selector, scope: scope, element: element)
        guard size > 0 else { return [] }
        let count = Int(size) / MemoryLayout<T>.size
        guard count > 0 else { return [] }
        var items = [T](repeating: initial, count: count)
        let status = items.withUnsafeMutableBufferPointer { buf -> OSStatus in
            guard let ptr = buf.baseAddress else {
                return OSStatus(kAudioHardwareUnspecifiedError)
            }
            var payloadSize = size
            return halGetPropertyData(object, selector, scope: scope, element: element, ptr, byteSize: &payloadSize)
        }
        guard status == noErr else { return [] }
        return items
    }

    static func objectIDs(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, element: AudioObjectPropertyElement = kAudioObjectPropertyElementMain) -> [AudioObjectID] {
        getArray(object, selector, scope: scope, element: element, repeating: AudioObjectID(0))
            .filter { $0 != 0 }
    }

    static func cfString(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, element: AudioObjectPropertyElement = kAudioObjectPropertyElementMain) -> (status: OSStatus, value: String?) {
        var cfName: Unmanaged<CFString>?
        var size = UInt32(MemoryLayout<Unmanaged<CFString>?>.size)
        let status = withUnsafeMutablePointer(to: &cfName) { ptr in
            halGetPropertyData(object, selector, scope: scope, element: element, ptr, byteSize: &size)
        }
        guard status == noErr else { return (status, nil) }
        return (status, cfName?.takeRetainedValue() as String?)
    }
}

extension QuantapPhysicalASBD {
    init(_ format: AudioStreamBasicDescription) {
        self.init(sampleRate: format.mSampleRate, formatID: format.mFormatID, formatFlags: format.mFormatFlags, bytesPerPacket: format.mBytesPerPacket, framesPerPacket: format.mFramesPerPacket, bytesPerFrame: format.mBytesPerFrame, channelsPerFrame: format.mChannelsPerFrame, bitsPerChannel: format.mBitsPerChannel, reserved: format.mReserved)
    }

    var asbd: AudioStreamBasicDescription {
        var format = AudioStreamBasicDescription()
        format.mSampleRate = sampleRate
        format.mFormatID = formatID
        format.mFormatFlags = formatFlags
        format.mBytesPerPacket = bytesPerPacket
        format.mFramesPerPacket = framesPerPacket
        format.mBytesPerFrame = bytesPerFrame
        format.mChannelsPerFrame = channelsPerFrame
        format.mBitsPerChannel = bitsPerChannel
        format.mReserved = reserved
        return format
    }
}

extension HostPipePerformSwiftPolicy {
    static func fillDSPEnableGateSample(
        pointless: Bool,
        capsUnresolved: Bool,
        out: inout QuantapDSPEnableGateSampleOut
    ) {
        var sampleIn = QuantapDSPEnableGateSampleIn(
            pointless: pointless ? 1 : 0,
            capsUnresolved: capsUnresolved ? 1 : 0
        )
        quantap_dsp_enable_gate_sample_fill(&sampleIn, &out)
    }

    static func dspEnableBlockReasonLine(_ code: Int32) -> String {
        QuantapCString.decode(quantap_dsp_enable_block_reason_line(code))
    }

    static func dspEnableBlockReason(_ block: DSPEnableBlock) -> String {
        switch block {
        case .pointless: dspEnableBlockReasonLine(0)
        }
    }

    static func dspEnableDisabledReason(pointless: Bool) -> String {
        QuantapCString.fillIf(96) { buf, n in
            quantap_dsp_enable_block_reason_format(pointless ? 1 : 0, 0, buf, n) != 0
        } ?? ""
    }

    static func dspUserConfigSavedLogFormat(name: String) -> String? {
        QuantapCString.fillIf(160) { buf, n in
            name.withCString { quantap_dsp_user_config_saved_log_format($0, buf, n) != 0 }
        }
    }

    static func dspUserConfigDeletedLogFormat(name: String) -> String? {
        QuantapCString.fillIf(160) { buf, n in
            name.withCString { quantap_dsp_user_config_deleted_log_format($0, buf, n) != 0 }
        }
    }

    static func always24LogFormat(on: Bool, dspOn: Bool) -> String? {
        QuantapCString.fillIf(280) { quantap_always24_log_format(on ? 1 : 0, dspOn ? 1 : 0, $0, $1) != 0 }
    }

    static func dspPrepareOffAbortLog(
        jobGeneration: UInt64,
        currentGeneration: UInt64,
        sessionDSPOn: Bool
    ) -> String? {
        QuantapCString.fillIf(96) {
            quantap_dsp_prepare_commit_off_abort_log_format(jobGeneration, currentGeneration, sessionDSPOn ? 1 : 0, $0, $1) != 0
        }
    }

    static func dspPrepareRestoreAfterAbortLog(jobGeneration: UInt64) -> String? {
        QuantapCString.fillIf(96) {
            quantap_dsp_prepare_commit_restore_after_abort_log_format(jobGeneration, $0, $1) != 0
        }
    }
}
