import AudioToolbox
import CoreAudio
import Foundation

extension HALDeviceVolume {
    struct VolumeTarget {
        var object: AudioObjectID
        var scope: AudioObjectPropertyScope
        var element: AudioObjectPropertyElement
        var scalarSelector: AudioObjectPropertySelector
        var decibelSelector: AudioObjectPropertySelector
        var rangeSelector: AudioObjectPropertySelector
    }

    struct MuteTarget {
        var object: AudioObjectID
        var selector: AudioObjectPropertySelector
        var scope: AudioObjectPropertyScope
        var element: AudioObjectPropertyElement
    }

    static func isSafeToReleasePCM(
        _ device: AudioObjectID,
        scalar: Double,
        range: ClosedRange<Float>,
        tolerance: Float = Self.releasePCMToleranceDb
    ) -> Bool {
        guard device != 0 else { return false }
        let targets = volumeTargets(device)
        return isSafeToReleasePCM(
            loudestDecibels: loudestDecibels(targets),
            targetDecibels: decibels(scalar: scalar, range: range),
            tolerance: tolerance
        )
    }

    static func integerPCMBitDepth(_ format: AudioStreamBasicDescription) -> Int? {
        var pod = QuantapPhysicalASBD(format)
        let bits = quantap_usb_integer_pcm_bit_depth(&pod)
        return bits == 0 ? nil : Int(bits)
    }

    static func choosePhysicalFormat(
        _ available: [AudioStreamRangedDescription],
        rate: Double,
        wantBits: Int
    ) -> AudioStreamBasicDescription? {
        let pool = available.map(Self.rangedPhysical)
        var out = QuantapPhysicalASBD()
        let ok = pool.withUnsafeBufferPointer { buf in
            quantap_usb_choose_physical_format(buf.baseAddress, Int32(buf.count), rate, pipeInt(wantBits), &out) != 0
        }
        guard ok else { return nil }
        return out.asbd
    }

    static func covers(_ desc: AudioStreamRangedDescription, rate: Double) -> Bool {
        var pod = Self.rangedPhysical(desc)
        return quantap_usb_covers_rate(&pod, rate) != 0
    }

    static func rank(_ desc: AudioStreamRangedDescription, rate: Double, want: Int) -> Int {
        var pod = Self.rangedPhysical(desc)
        return Int(quantap_usb_rank_format(&pod, rate, pipeInt(want)))
    }

    static func rateOnlyPhysicalFormat(current: AudioStreamBasicDescription, rate: Double) -> AudioStreamBasicDescription {
        var cur = QuantapPhysicalASBD(current)
        var out = QuantapPhysicalASBD()
        quantap_usb_rate_only_physical_format(&cur, rate, &out)
        return out.asbd
    }

    static func nominalClockMatches(_ current: Double?, _ target: Double) -> Bool {
        quantap_usb_nominal_clock_matches(current == nil ? 0 : 1, current ?? 0, target) != 0
    }

    static func physicalClockMatches(_ current: AudioStreamBasicDescription, _ want: AudioStreamBasicDescription) -> Bool {
        var a = QuantapPhysicalASBD(current)
        var b = QuantapPhysicalASBD(want)
        return quantap_usb_physical_clock_matches(&a, &b) != 0
    }

    private static func rangedPhysical(_ desc: AudioStreamRangedDescription) -> QuantapRangedPhysicalFormat {
        QuantapRangedPhysicalFormat(
            format: QuantapPhysicalASBD(desc.mFormat),
            rateMin: desc.mSampleRateRange.mMinimum,
            rateMax: desc.mSampleRateRange.mMaximum
        )
    }

    static func probe(_ device: AudioObjectID, name: String = "", uid _: String = "") -> HALVolumeCaps {
        guard device != 0 else { return .none }
        let volumeTargets = volumeTargets(device)
        let muteTargets = muteTargets(device)
        var caps = HALVolumeCaps(
            canSetVolume: !volumeTargets.isEmpty,
            canMute: !muteTargets.isEmpty,
            isUSB: isUSB(device),
            isBuiltIn: isBuiltIn(device, name: name),
            isWireless: isWireless(device, name: name),
            decibelMin: nil,
            decibelMax: nil,
            currentScalar: nil,
            currentDecibels: nil,
            serialAttenuatorStages: 1
        )
        if let range = firstDecibelRange(volumeTargets) {
            caps.decibelMin = range.lowerBound
            caps.decibelMax = range.upperBound
        }
        if let db = quietestDecibels(volumeTargets) {
            caps.currentDecibels = db
        }
        if let scalar = firstScalar(volumeTargets) {
            caps.currentScalar = scalar
        }
        caps.serialAttenuatorStages = serialAttenuatorStages(elements: volumeTargets.map(\.element))
        return caps
    }

    static func isSettable(_ device: AudioObjectID, name: String = "") -> Bool {
        probe(device, name: name).isHardwareVolumeCapable
    }

    static func looksLikeFiiOKAFamily(name: String, uid: String = "") -> Bool {
        let n = name.lowercased()
        let u = uid.lowercased()
        let blob = n + " " + u
        return blob.contains("fiio") || blob.contains("jade")
            || blob.contains("ka3") || blob.contains("ka5") || blob.contains("ka11")
            || blob.contains("ka13") || blob.contains("ka15") || blob.contains("ka17")
    }

    static func probeExtras(
        _ device: AudioObjectID,
        caps precomputed: HALVolumeCaps? = nil,
        name: String = "",
        uid: String = ""
    ) -> HALDeviceExtras {
        guard device != 0 else { return .none }
        let caps = precomputed ?? probe(device, name: name, uid: uid)
        let family = looksLikeFiiOKAFamily(name: name, uid: uid)
        return HALDeviceExtras(
            hasVolume: caps.canSetVolume,
            hasMute: caps.canMute,
            hasStereoPan: hasStereoPan(device),
            clockSourceCount: clockSourceCount(device),
            fiioKAFamily: family,
            fiioHID: family ? FiiOHID.probe(matchingProduct: name) : nil
        )
    }

    static func volumeTargets(_ device: AudioObjectID) -> [VolumeTarget] {
        var targets: [VolumeTarget] = []
        for control in controls(device) where classID(control) == kAudioVolumeControlClassID {
            let scope = controlScope(control)
            if scope == kAudioDevicePropertyScopeInput { continue }
            targets.append(
                VolumeTarget(
                    object: control,
                    scope: kAudioObjectPropertyScopeGlobal,
                    element: controlElement(control),
                    scalarSelector: kAudioLevelControlPropertyScalarValue,
                    decibelSelector: kAudioLevelControlPropertyDecibelValue,
                    rangeSelector: kAudioLevelControlPropertyDecibelRange
                )
            )
        }
        if !targets.isEmpty { return targets }
        let elements: [AudioObjectPropertyElement] = [kAudioObjectPropertyElementMain, 1, 2]
        for element in elements {
            if isSettable(device, kAudioDevicePropertyVolumeScalar, scope: kAudioDevicePropertyScopeOutput, element: element) {
                targets.append(
                    VolumeTarget(
                        object: device,
                        scope: kAudioDevicePropertyScopeOutput,
                        element: element,
                        scalarSelector: kAudioDevicePropertyVolumeScalar,
                        decibelSelector: kAudioDevicePropertyVolumeDecibels,
                        rangeSelector: kAudioDevicePropertyVolumeRangeDecibels
                    )
                )
            }
        }
        return targets
    }

    static func muteTargets(_ device: AudioObjectID) -> [MuteTarget] {
        var targets: [MuteTarget] = []
        for control in controls(device) where classID(control) == kAudioMuteControlClassID {
            let scope = controlScope(control)
            if scope == kAudioDevicePropertyScopeInput { continue }
            targets.append(
                MuteTarget(
                    object: control,
                    selector: kAudioBooleanControlPropertyValue,
                    scope: kAudioObjectPropertyScopeGlobal,
                    element: controlElement(control)
                )
            )
        }
        if !targets.isEmpty { return targets }
        let elements: [AudioObjectPropertyElement] = [kAudioObjectPropertyElementMain, 1, 2]
        for element in elements {
            if isSettable(device, kAudioDevicePropertyMute, scope: kAudioDevicePropertyScopeOutput, element: element) {
                targets.append(
                    MuteTarget(
                        object: device,
                        selector: kAudioDevicePropertyMute,
                        scope: kAudioDevicePropertyScopeOutput,
                        element: element
                    )
                )
            }
        }
        return targets
    }

    static func firstDecibelRange(_ targets: [VolumeTarget]) -> ClosedRange<Float>? {
        for target in targets {
            var range = AudioValueRange()
            if HALProperty.get(target.object, target.rangeSelector, scope: target.scope, element: target.element, into: &range) == noErr,
               range.mMaximum >= range.mMinimum {
                return Float(range.mMinimum)...Float(range.mMaximum)
            }
        }
        return nil
    }

    static func stackedDecibels(master: Float?, channel: Float?) -> Float? {
        if master == nil, channel == nil { return nil }
        return (master ?? 0) + (channel ?? 0)
    }

    static func loudestDecibels(_ targets: [VolumeTarget]) -> Float? {
        var master: Float?
        var channel: Float?
        for target in targets {
            guard let value = getFloat(target.object, target.decibelSelector, scope: target.scope, element: target.element) else { continue }
            if target.element == kAudioObjectPropertyElementMain {
                master = value
            } else {
                channel = channel.map { max($0, value) } ?? value
            }
        }
        return stackedDecibels(master: master, channel: channel)
    }

    static func quietestDecibels(_ targets: [VolumeTarget]) -> Float? {
        var quietest: Float?
        for target in targets {
            guard let value = getFloat(target.object, target.decibelSelector, scope: target.scope, element: target.element) else { continue }
            quietest = quietest.map { min($0, value) } ?? value
        }
        return quietest
    }

    static func firstScalar(_ targets: [VolumeTarget]) -> Float? {
        for target in targets {
            if let value = getFloat(target.object, target.scalarSelector, scope: target.scope, element: target.element) {
                return value
            }
        }
        return nil
    }

    static func hasStereoPan(_ device: AudioObjectID) -> Bool {
        if stereoPanControl(device) != nil { return true }
        return isSettable(
            device,
            kAudioDevicePropertyStereoPan,
            scope: kAudioDevicePropertyScopeOutput,
            element: kAudioObjectPropertyElementMain
        )
    }

    static func stereoPanControl(_ device: AudioObjectID) -> AudioObjectID? {
        for control in controls(device) where classID(control) == kAudioStereoPanControlClassID {
            let scope = controlScope(control)
            if scope == kAudioDevicePropertyScopeInput { continue }
            return control
        }
        return nil
    }

    static func clockSourceCount(_ device: AudioObjectID) -> Int {
        Int(HALProperty.dataSize(device, kAudioDevicePropertyClockSources)) / MemoryLayout<UInt32>.size
    }

    static func isUSB(_ device: AudioObjectID) -> Bool {
        HALAudioDevice.transportType(device) == kAudioDeviceTransportTypeUSB
    }

    static func isBuiltIn(_ device: AudioObjectID, name: String = "") -> Bool {
        HALAudioDevice.deviceIsBuiltin(name: name, transport: HALAudioDevice.transportType(device))
    }

    static func isWireless(_ device: AudioObjectID, name: String = "") -> Bool {
        HALAudioDevice(id: device, name: name, uid: "", inputChannels: 0, outputChannels: 0, availableRates: []).isWireless
    }

    static func controls(_ device: AudioObjectID) -> [AudioObjectID] {
        HALProperty.objectIDs(device, kAudioObjectPropertyControlList)
    }

    static func classID(_ object: AudioObjectID) -> AudioClassID {
        HALProperty.get(object, kAudioObjectPropertyClass, fallback: AudioClassID(0))
    }

    static func controlScope(_ object: AudioObjectID) -> AudioObjectPropertyScope {
        HALProperty.get(object, kAudioControlPropertyScope, fallback: kAudioObjectPropertyScopeGlobal)
    }

    static func controlElement(_ object: AudioObjectID) -> AudioObjectPropertyElement {
        HALProperty.get(object, kAudioControlPropertyElement, fallback: kAudioObjectPropertyElementMain)
    }

    static func isSettable(
        _ object: AudioObjectID,
        _ selector: AudioObjectPropertySelector,
        scope: AudioObjectPropertyScope,
        element: AudioObjectPropertyElement
    ) -> Bool {
        HALProperty.isSettable(object, selector, scope: scope, element: element)
    }

    static func getFloat(
        _ object: AudioObjectID,
        _ selector: AudioObjectPropertySelector,
        scope: AudioObjectPropertyScope,
        element: AudioObjectPropertyElement
    ) -> Float? {
        var value: Float32 = 0
        guard HALProperty.get(object, selector, scope: scope, element: element, into: &value) == noErr else {
            return nil
        }
        return value
    }
}
