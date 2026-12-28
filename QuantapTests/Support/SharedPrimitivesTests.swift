import AudioToolbox
import CoreAudio
@testable import Quantap
import Testing

/// Shared primitives extracted from duplicated HAL / HTTP / case / dither / chrome code.
/// No mix-clock write. No Music-rate heuristic change.
struct SharedPrimitivesTests {
    @Test func hALPropertyAddressDefaultsAndOverrides() {
        let def = HALProperty.address(kAudioDevicePropertyTransportType)
        #expect(def.mSelector == kAudioDevicePropertyTransportType)
        #expect(def.mScope == kAudioObjectPropertyScopeGlobal)
        #expect(def.mElement == kAudioObjectPropertyElementMain)

        let custom = HALProperty.address(
            kAudioDevicePropertyStreams,
            scope: kAudioDevicePropertyScopeOutput,
            element: kAudioObjectPropertyElementWildcard
        )
        #expect(custom.mSelector == kAudioDevicePropertyStreams)
        #expect(custom.mScope == kAudioDevicePropertyScopeOutput)
        #expect(custom.mElement == kAudioObjectPropertyElementWildcard)

        #expect(def.mScope != custom.mScope)
        #expect(def.mElement != custom.mElement)
    }

    @Test func hALPropertyUnknownObjectGetSetHasAndArrayFailClosed() {
        let dead: [AudioObjectID] = [0, AudioObjectID(kAudioObjectUnknown)]
        for object in dead {
            #expect(!(HALProperty.has(object, kAudioDevicePropertyTransportType)), "\(object)")
            #expect(!(HALProperty.isSettable(object, kAudioDevicePropertyNominalSampleRate)), "\(object)")
            var value: UInt32 = 99
            let status = HALProperty.get(object, kAudioDevicePropertyTransportType, into: &value)
            #expect(status != noErr, "\(object)")
            #expect(HALProperty.get(object, kAudioDevicePropertyTransportType, fallback: UInt32(7)) == 7, "\(object)")
            #expect(HALProperty.getArray(object, kAudioDevicePropertyStreams, repeating: AudioObjectID(0)).isEmpty, "\(object)")
            #expect(HALProperty.objectIDs(object, kAudioDevicePropertyStreams).isEmpty, "\(object)")
            let cf = HALProperty.cfString(object, kAudioObjectPropertyName)
            #expect(cf.status != noErr, "\(object)")
            #expect(cf.value == nil, "\(object)")
            #expect(HALProperty.set(object, kAudioDevicePropertyNominalSampleRate, StreamFormat.cdRate) != noErr, "SET on a dead object must not look like success")
            #expect(HALProperty.dataSize(object, kAudioHardwarePropertyDevices) == 0, "\(object)")
            let clockBytes = HALProperty.dataSize(object, kAudioDevicePropertyClockSources)
            #expect(clockBytes == 0, "\(object)")
            #expect(Int(clockBytes) / MemoryLayout<UInt32>.size == 0, "clockSourceCount recipe \(object)")
            let streamBytes = HALProperty.dataSize(object, kAudioDevicePropertyStreams, scope: kAudioDevicePropertyScopeOutput)
            #expect(streamBytes == 0, "\(object)")
            #expect(Int(streamBytes) / MemoryLayout<AudioObjectID>.size == 0, "streamCount recipe \(object)")
        }
    }

    @Test func hALPropertyDataSizeCountConvertsUInt32BeforeDivide() {
        #expect(Int(UInt32(0)) / MemoryLayout<UInt32>.size == 0)
        #expect(Int(UInt32(1)) / MemoryLayout<UInt32>.size == 0)
        #expect(Int(UInt32(3)) / MemoryLayout<UInt32>.size == 0)
        #expect(Int(UInt32(4)) / MemoryLayout<UInt32>.size == 1)
        #expect(Int(UInt32(5)) / MemoryLayout<UInt32>.size == 1)
        #expect(Int(UInt32(8)) / MemoryLayout<UInt32>.size == 2)
        #expect(Int(UInt32(12)) / MemoryLayout<UInt32>.size == 3)
        #expect(Int(UInt32(0)) / MemoryLayout<AudioObjectID>.size == 0)
        #expect(Int(UInt32(3)) / MemoryLayout<AudioObjectID>.size == 0)
        #expect(Int(UInt32(4)) / MemoryLayout<AudioObjectID>.size == 1)
        #expect(Int(UInt32(7)) / MemoryLayout<AudioObjectID>.size == 1)
        #expect(Int(UInt32(8)) / MemoryLayout<AudioObjectID>.size == 2)
        #expect(Int(UInt32(16)) / MemoryLayout<AudioObjectID>.size == 4)
    }

    @Test func hALPropertySystemObjectDeviceListIsGetOnly() {
        let system = AudioObjectID(kAudioObjectSystemObject)
        #expect(HALProperty.has(system, kAudioHardwarePropertyDevices))
        #expect(!(HALProperty.isSettable(system, kAudioHardwarePropertyDevices)), "the device list is not a mix-clock write")
        let bytes = HALProperty.dataSize(system, kAudioHardwarePropertyDevices)
        let ids = HALProperty.objectIDs(system, kAudioHardwarePropertyDevices)
        if bytes == 0 {
            #expect(ids.isEmpty)
        } else {
            #expect(Int(bytes) % MemoryLayout<AudioObjectID>.size == 0)
            #expect(Int(bytes) / MemoryLayout<AudioObjectID>.size >= ids.count)
        }
        for id in ids {
            #expect(id != 0)
            #expect(HALObjectID(id).isPresent)
            let streamBytes = HALProperty.dataSize(id, kAudioDevicePropertyStreams, scope: kAudioDevicePropertyScopeOutput)
            let streamCount = Int(streamBytes) / MemoryLayout<AudioObjectID>.size
            if streamBytes == 0 {
                #expect(streamCount == 0, "\(id)")
            } else {
                #expect(Int(streamBytes) % MemoryLayout<AudioObjectID>.size == 0, "\(id)")
                #expect(streamCount == HALProperty.getArray(
                    id,
                    kAudioDevicePropertyStreams,
                    scope: kAudioDevicePropertyScopeOutput,
                    repeating: AudioObjectID(0)
                ).count, "\(id)")
            }
            let clockBytes = HALProperty.dataSize(id, kAudioDevicePropertyClockSources)
            let clockCount = Int(clockBytes) / MemoryLayout<UInt32>.size
            if clockBytes == 0 {
                #expect(clockCount == 0, "\(id)")
            } else {
                #expect(Int(clockBytes) % MemoryLayout<UInt32>.size == 0, "\(id)")
                #expect(clockCount == HALProperty.getArray(
                    id,
                    kAudioDevicePropertyClockSources,
                    repeating: UInt32(0)
                ).count, "\(id)")
            }
        }
        var listed = AudioObjectID(kAudioObjectUnknown)
        let status = HALProperty.get(system, kAudioHardwarePropertyDefaultOutputDevice, into: &listed)
        if status == noErr, HALObjectID(listed).isPresent {
            let name = HALProperty.cfString(listed, kAudioObjectPropertyName)
            #expect(name.status == noErr)
            #expect(name.value != nil)
            #expect(!(name.value?.isEmpty ?? true))
        }
    }

    @Test func hALPropertyScopedGetUsesThePassedScope() {
        let custom = HALProperty.address(
            kAudioDevicePropertyStreamFormat,
            scope: kAudioDevicePropertyScopeInput,
            element: kAudioObjectPropertyElementMain
        )
        #expect(custom.mScope == kAudioDevicePropertyScopeInput)
        var asbd = AudioStreamBasicDescription()
        let status = HALProperty.get(0, kAudioDevicePropertyStreamFormat, scope: kAudioDevicePropertyScopeInput, into: &asbd)
        #expect(status != noErr)
    }

    @Test func hTTPHeaderDuplicatePolicyAllCases() {
        #expect((0...1).compactMap { HTTPHeaderFields.Duplicate(rawValue: $0) } == [.keepFirst, .keepLast])
        let lines = ["NT: first", "NT: second", "HOST: box"]
        let first = HTTPHeaderFields.parse(lines: lines, duplicates: .keepFirst)
        #expect(first["nt"] == "first")
        #expect(first["host"] == "box")
        let last = HTTPHeaderFields.parse(lines: lines, duplicates: .keepLast)
        #expect(last["nt"] == "second")
        #expect(last["host"] == "box")
    }

    @Test func hTTPHeaderParseSkipsNoColonTrimsAndSplitsOnFirstColon() {
        let text = "NOTIFY * HTTP/1.1\nHOST:  239.255.255.250:1900  \nno-colon\nNT:  upnp:rootdevice \n: empty-key\n"
        let map = HTTPHeaderFields.parse(text, duplicates: .keepFirst)
        #expect(map["host"] == "239.255.255.250:1900")
        #expect(map["nt"] == "upnp:rootdevice")
        #expect(map[""] == "empty-key", "a leading colon still records an empty key")
        #expect(map["no-colon"] == nil)
        #expect(HTTPHeaderFields.parse("", duplicates: .keepFirst).isEmpty)
        #expect(HTTPHeaderFields.parse("no-colon-only", duplicates: .keepLast).isEmpty)
        let emptyValue = HTTPHeaderFields.parse(lines: ["X-Empty:"], duplicates: .keepLast)
        #expect(emptyValue["x-empty"] == "")
    }

    @Test func ditherLCGUniformMatchesHPTPDFStateBag() {
        #expect(quantap_dither_lcg_mul() == 1_664_525)
        #expect(quantap_dither_lcg_inc() == 1_013_904_223)

        var state: UInt32 = 7
        var dither = HPTPDFDither(seed: 7)
        for i in 0..<8 {
            let stepped = quantap_dither_lcg_uniform(&state)
            let fromBag = dither.withLiveDitherState { s, _, _ in
                quantap_dither_lcg_uniform(s)
            }
            #expect(abs(stepped - fromBag) <= 0, "dither \(i)")
            #expect(stepped >= 0)
            #expect(stepped <= 1)
        }
        var other: UInt32 = 8
        #expect(quantap_dither_lcg_uniform(&other) != {
            var s: UInt32 = 7
            return quantap_dither_lcg_uniform(&s)
        }())
    }

    @MainActor
    @Test func quantapJSONISO8601RendererProfilePersistenceAndCStringFill() {
        #expect(QuantapJSON.decode([String: Int].self, from: nil) == nil)
        #expect(QuantapJSON.decode([String: Int].self, from: Data()) == nil)
        #expect(QuantapJSON.decode([String: Int].self, from: Data("not-json".utf8)) == nil)
        let encoded = QuantapJSON.encode(["k": 42])
        #expect(QuantapJSON.decode([String: Int].self, from: encoded) == ["k": 42])

        let epoch = Date(timeIntervalSince1970: 1_700_000_000)
        let stamp = QuantapJSON.iso8601String(from: epoch)
        #expect(QuantapJSON.iso8601Date(from: stamp) == epoch)
        #expect(QuantapJSON.iso8601Date(from: "") == nil)
        #expect(QuantapJSON.iso8601Date(from: "not-a-date") == nil)

        #expect(QuantapCString.decode(nil) == "")
        let slice: ArraySlice<CChar> = [65, 66, 0, 67][0...3]
        #expect(QuantapCString.decode(slice) == "AB")
        let stackText = QuantapCString.fill(32) { ptr, cap in
            _ = "hi".withCString { strncpy(ptr, $0, Int(cap) - 1) }
        }
        #expect(stackText == "hi")
        let heapText = QuantapCString.fill(5_000) { ptr, cap in
            _ = "wide".withCString { strncpy(ptr, $0, Int(cap) - 1) }
        }
        #expect(heapText == "wide")
        #expect(QuantapCString.fillIf(32) { _, _ in false } == nil)
        #expect(QuantapCString.fillIf(5_000) { _, _ in false } == nil)
        #expect(QuantapCString.fillIf(5_000) { ptr, cap in
            _ = "ok".withCString { strncpy(ptr, $0, Int(cap) - 1) }
            return true
        } == "ok")
        let pair = QuantapCString.fillPair(16, 24) { a, capA, b, capB in
            _ = "left".withCString { strncpy(a, $0, Int(capA) - 1) }
            _ = "right".withCString { strncpy(b, $0, Int(capB) - 1) }
        }
        #expect(pair.0 == "left")
        #expect(pair.1 == "right")
        let wideTriple = QuantapCString.fillTriple(2_048, 2_048, 512) { a, capA, b, capB, c, capC in
            _ = "one".withCString { strncpy(a, $0, Int(capA) - 1) }
            _ = "two".withCString { strncpy(b, $0, Int(capB) - 1) }
            _ = "three".withCString { strncpy(c, $0, Int(capC) - 1) }
        }
        #expect(wideTriple.0 == "one")
        #expect(wideTriple.1 == "two")
        #expect(wideTriple.2 == "three")

        let rowBytes: (CChar, CChar, CChar, CChar, CChar, CChar, CChar, CChar) = (65, 0, 0, 0, 66, 67, 0, 0)
        #expect(QuantapCString.decodeRows(rowBytes, count: 2, stride: 4) == ["A", "BC"])
        #expect(QuantapCString.decodeRows(rowBytes, count: 0, stride: 4) == [])
        #expect(QuantapCString.decodeRows(rowBytes, count: 2, stride: 0) == [])

        let absent: String? = nil
        #expect(absent.withOptionalCString { $0 == nil })
        let present: String? = "token"
        #expect(present.withOptionalCString { $0.map { String(cString: $0) } } == "token")

        let rawProfile = RendererProfile(key: "", name: "")
        let roundTrip = RendererProfile.decodeMap(from: RendererProfile.encodeMap([
            "uuid:rendu": rawProfile,
        ]))
        #expect(RendererProfile.decodeMap(from: nil)["uuid:rendu"] == nil)
        #expect(roundTrip["uuid:rendu"]?.key == "uuid:rendu")
        #expect(roundTrip["uuid:rendu"]?.name == "uuid:rendu")

        let priorSpan = LevelMeterZoom.span
        let priorPreset = LevelMeterPresetChoice.preset
        defer {
            LevelMeterPresetChoice.select(priorPreset)
            LevelMeterZoom.span = priorSpan
            LevelMeterZoom.invalidateCache()
        }
        for preset in MeterScalePreset.allCases {
            LevelMeterPresetChoice.select(preset)
            for span in [LevelMeterZoomSpan.full] + LevelMeterZoomSpan.choices {
                LevelMeterZoom.span = span
                LevelMeterZoom.invalidateCache()
                let resolved = LevelMeterZoom.resolved
                #expect(resolved.preset == preset)
                #expect(resolved.span == span)
                #expect(resolved.window == LevelMeterScale.display(preset, span: span))
                #expect(!(resolved.drawOrder.isEmpty))
            }
        }
    }
}

/// Test-only header parse view; production parses headers in the HTTP bridges.
enum HTTPHeaderFields {
    typealias Duplicate = QuantapHTTPHeaderDuplicate

    static func parse(
        lines: some Sequence<some StringProtocol>,
        duplicates: Duplicate
    ) -> [String: String] {
        var map: [String: String] = [:]
        for line in lines {
            guard let colon = line.firstIndex(of: ":") else { continue }
            let key = line[..<colon].trimmingCharacters(in: .whitespaces).lowercased()
            let already = map[key] != nil
            guard quantap_http_header_fields_should_write(Int32(duplicates.rawValue), already ? 1 : 0) != 0 else {
                continue
            }
            map[key] = String(line[line.index(after: colon)...].trimmingCharacters(in: .whitespaces))
        }
        return map
    }

    static func parse(_ text: String, duplicates: Duplicate) -> [String: String] {
        parse(lines: text.split(whereSeparator: \.isNewline), duplicates: duplicates)
    }
}
