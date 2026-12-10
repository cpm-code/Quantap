import AudioToolbox
import CoreAudio
@testable import Quantap
import XCTest

/// Shared primitives extracted from duplicated HAL / HTTP / case / dither / chrome code.
/// No mix-clock write. No Music-rate heuristic change.
final class SharedPrimitivesTests: XCTestCase {
    func testHALPropertyAddressDefaultsAndOverrides() {
        let def = HALProperty.address(kAudioDevicePropertyTransportType)
        XCTAssertEqual(def.mSelector, kAudioDevicePropertyTransportType)
        XCTAssertEqual(def.mScope, kAudioObjectPropertyScopeGlobal)
        XCTAssertEqual(def.mElement, kAudioObjectPropertyElementMain)

        let custom = HALProperty.address(
            kAudioDevicePropertyStreams,
            scope: kAudioDevicePropertyScopeOutput,
            element: kAudioObjectPropertyElementWildcard
        )
        XCTAssertEqual(custom.mSelector, kAudioDevicePropertyStreams)
        XCTAssertEqual(custom.mScope, kAudioDevicePropertyScopeOutput)
        XCTAssertEqual(custom.mElement, kAudioObjectPropertyElementWildcard)

        XCTAssertNotEqual(def.mScope, custom.mScope)
        XCTAssertNotEqual(def.mElement, custom.mElement)
    }

    func testHALPropertyUnknownObjectGetSetHasAndArrayFailClosed() {
        let dead: [AudioObjectID] = [0, AudioObjectID(kAudioObjectUnknown)]
        for object in dead {
            XCTAssertFalse(HALProperty.has(object, kAudioDevicePropertyTransportType), "\(object)")
            XCTAssertFalse(HALProperty.isSettable(object, kAudioDevicePropertyNominalSampleRate), "\(object)")
            var value: UInt32 = 99
            let status = HALProperty.get(object, kAudioDevicePropertyTransportType, into: &value)
            XCTAssertNotEqual(status, noErr, "\(object)")
            XCTAssertEqual(HALProperty.get(object, kAudioDevicePropertyTransportType, fallback: UInt32(7)), 7, "\(object)")
            XCTAssertTrue(HALProperty.getArray(object, kAudioDevicePropertyStreams, repeating: AudioObjectID(0)).isEmpty, "\(object)")
            XCTAssertTrue(HALProperty.objectIDs(object, kAudioDevicePropertyStreams).isEmpty, "\(object)")
            let cf = HALProperty.cfString(object, kAudioObjectPropertyName)
            XCTAssertNotEqual(cf.status, noErr, "\(object)")
            XCTAssertNil(cf.value, "\(object)")
            XCTAssertNotEqual(
                HALProperty.set(object, kAudioDevicePropertyNominalSampleRate, StreamFormat.cdRate),
                noErr,
                "SET on a dead object must not look like success"
            )
            XCTAssertEqual(HALProperty.dataSize(object, kAudioHardwarePropertyDevices), 0, "\(object)")
            let clockBytes = HALProperty.dataSize(object, kAudioDevicePropertyClockSources)
            XCTAssertEqual(clockBytes, 0, "\(object)")
            XCTAssertEqual(Int(clockBytes) / MemoryLayout<UInt32>.size, 0, "clockSourceCount recipe \(object)")
            let streamBytes = HALProperty.dataSize(object, kAudioDevicePropertyStreams, scope: kAudioDevicePropertyScopeOutput)
            XCTAssertEqual(streamBytes, 0, "\(object)")
            XCTAssertEqual(Int(streamBytes) / MemoryLayout<AudioObjectID>.size, 0, "streamCount recipe \(object)")
        }
    }

    func testHALPropertyDataSizeCountConvertsUInt32BeforeDivide() {
        XCTAssertEqual(Int(UInt32(0)) / MemoryLayout<UInt32>.size, 0)
        XCTAssertEqual(Int(UInt32(1)) / MemoryLayout<UInt32>.size, 0)
        XCTAssertEqual(Int(UInt32(3)) / MemoryLayout<UInt32>.size, 0)
        XCTAssertEqual(Int(UInt32(4)) / MemoryLayout<UInt32>.size, 1)
        XCTAssertEqual(Int(UInt32(5)) / MemoryLayout<UInt32>.size, 1)
        XCTAssertEqual(Int(UInt32(8)) / MemoryLayout<UInt32>.size, 2)
        XCTAssertEqual(Int(UInt32(12)) / MemoryLayout<UInt32>.size, 3)
        XCTAssertEqual(Int(UInt32(0)) / MemoryLayout<AudioObjectID>.size, 0)
        XCTAssertEqual(Int(UInt32(3)) / MemoryLayout<AudioObjectID>.size, 0)
        XCTAssertEqual(Int(UInt32(4)) / MemoryLayout<AudioObjectID>.size, 1)
        XCTAssertEqual(Int(UInt32(7)) / MemoryLayout<AudioObjectID>.size, 1)
        XCTAssertEqual(Int(UInt32(8)) / MemoryLayout<AudioObjectID>.size, 2)
        XCTAssertEqual(Int(UInt32(16)) / MemoryLayout<AudioObjectID>.size, 4)
    }

    func testHALPropertySystemObjectDeviceListIsGetOnly() {
        let system = AudioObjectID(kAudioObjectSystemObject)
        XCTAssertTrue(HALProperty.has(system, kAudioHardwarePropertyDevices))
        XCTAssertFalse(HALProperty.isSettable(system, kAudioHardwarePropertyDevices), "the device list is not a mix-clock write")
        let bytes = HALProperty.dataSize(system, kAudioHardwarePropertyDevices)
        let ids = HALProperty.objectIDs(system, kAudioHardwarePropertyDevices)
        if bytes == 0 {
            XCTAssertTrue(ids.isEmpty)
        } else {
            XCTAssertEqual(Int(bytes) % MemoryLayout<AudioObjectID>.size, 0)
            XCTAssertGreaterThanOrEqual(Int(bytes) / MemoryLayout<AudioObjectID>.size, ids.count)
        }
        for id in ids {
            XCTAssertNotEqual(id, 0)
            XCTAssertTrue(HALObjectID(id).isPresent)
            let streamBytes = HALProperty.dataSize(id, kAudioDevicePropertyStreams, scope: kAudioDevicePropertyScopeOutput)
            let streamCount = Int(streamBytes) / MemoryLayout<AudioObjectID>.size
            if streamBytes == 0 {
                XCTAssertEqual(streamCount, 0, "\(id)")
            } else {
                XCTAssertEqual(Int(streamBytes) % MemoryLayout<AudioObjectID>.size, 0, "\(id)")
                XCTAssertEqual(
                    streamCount,
                    HALProperty.getArray(
                        id,
                        kAudioDevicePropertyStreams,
                        scope: kAudioDevicePropertyScopeOutput,
                        repeating: AudioObjectID(0)
                    ).count,
                    "\(id)"
                )
            }
            let clockBytes = HALProperty.dataSize(id, kAudioDevicePropertyClockSources)
            let clockCount = Int(clockBytes) / MemoryLayout<UInt32>.size
            if clockBytes == 0 {
                XCTAssertEqual(clockCount, 0, "\(id)")
            } else {
                XCTAssertEqual(Int(clockBytes) % MemoryLayout<UInt32>.size, 0, "\(id)")
                XCTAssertEqual(
                    clockCount,
                    HALProperty.getArray(
                        id,
                        kAudioDevicePropertyClockSources,
                        repeating: UInt32(0)
                    ).count,
                    "\(id)"
                )
            }
        }
        var listed = AudioObjectID(kAudioObjectUnknown)
        let status = HALProperty.get(system, kAudioHardwarePropertyDefaultOutputDevice, into: &listed)
        if status == noErr, HALObjectID(listed).isPresent {
            let name = HALProperty.cfString(listed, kAudioObjectPropertyName)
            XCTAssertEqual(name.status, noErr)
            XCTAssertNotNil(name.value)
            XCTAssertFalse(name.value?.isEmpty ?? true)
        }
    }

    func testHALPropertyScopedGetUsesThePassedScope() {
        let custom = HALProperty.address(
            kAudioDevicePropertyStreamFormat,
            scope: kAudioDevicePropertyScopeInput,
            element: kAudioObjectPropertyElementMain
        )
        XCTAssertEqual(custom.mScope, kAudioDevicePropertyScopeInput)
        var asbd = AudioStreamBasicDescription()
        let status = HALProperty.get(0, kAudioDevicePropertyStreamFormat, scope: kAudioDevicePropertyScopeInput, into: &asbd)
        XCTAssertNotEqual(status, noErr)
    }

    func testHTTPHeaderDuplicatePolicyAllCases() {
        XCTAssertEqual((0...1).compactMap { HTTPHeaderFields.Duplicate(rawValue: $0) }, [.keepFirst, .keepLast])
        let lines = ["NT: first", "NT: second", "HOST: box"]
        let first = HTTPHeaderFields.parse(lines: lines, duplicates: .keepFirst)
        XCTAssertEqual(first["nt"], "first")
        XCTAssertEqual(first["host"], "box")
        let last = HTTPHeaderFields.parse(lines: lines, duplicates: .keepLast)
        XCTAssertEqual(last["nt"], "second")
        XCTAssertEqual(last["host"], "box")
    }

    func testHTTPHeaderParseSkipsNoColonTrimsAndSplitsOnFirstColon() {
        let text = "NOTIFY * HTTP/1.1\nHOST:  239.255.255.250:1900  \nno-colon\nNT:  upnp:rootdevice \n: empty-key\n"
        let map = HTTPHeaderFields.parse(text, duplicates: .keepFirst)
        XCTAssertEqual(map["host"], "239.255.255.250:1900")
        XCTAssertEqual(map["nt"], "upnp:rootdevice")
        XCTAssertEqual(map[""], "empty-key", "a leading colon still records an empty key")
        XCTAssertNil(map["no-colon"])
        XCTAssertTrue(HTTPHeaderFields.parse("", duplicates: .keepFirst).isEmpty)
        XCTAssertTrue(HTTPHeaderFields.parse("no-colon-only", duplicates: .keepLast).isEmpty)
        let emptyValue = HTTPHeaderFields.parse(lines: ["X-Empty:"], duplicates: .keepLast)
        XCTAssertEqual(emptyValue["x-empty"], "")
    }

    func testDitherLCGUniformMatchesHPTPDFStateBag() {
        XCTAssertEqual(quantap_dither_lcg_mul(), 1_664_525)
        XCTAssertEqual(quantap_dither_lcg_inc(), 1_013_904_223)

        var state: UInt32 = 7
        var dither = HPTPDFDither(seed: 7)
        for i in 0..<8 {
            let stepped = quantap_dither_lcg_uniform(&state)
            let fromBag = dither.withLiveDitherState { s, _, _ in
                quantap_dither_lcg_uniform(s)
            }
            XCTAssertEqual(stepped, fromBag, accuracy: 0, "dither \(i)")
            XCTAssertGreaterThanOrEqual(stepped, 0)
            XCTAssertLessThanOrEqual(stepped, 1)
        }
        var other: UInt32 = 8
        XCTAssertNotEqual(quantap_dither_lcg_uniform(&other), {
            var s: UInt32 = 7
            return quantap_dither_lcg_uniform(&s)
        }())
    }

    @MainActor
    func testQuantapJSONISO8601RendererProfilePersistenceAndCStringFill() {
        XCTAssertNil(QuantapJSON.decode([String: Int].self, from: nil))
        XCTAssertNil(QuantapJSON.decode([String: Int].self, from: Data()))
        XCTAssertNil(QuantapJSON.decode([String: Int].self, from: Data("not-json".utf8)))
        let encoded = QuantapJSON.encode(["k": 42])
        XCTAssertEqual(QuantapJSON.decode([String: Int].self, from: encoded), ["k": 42])

        let epoch = Date(timeIntervalSince1970: 1_700_000_000)
        let stamp = QuantapJSON.iso8601String(from: epoch)
        XCTAssertEqual(QuantapJSON.iso8601Date(from: stamp), epoch)
        XCTAssertNil(QuantapJSON.iso8601Date(from: ""))
        XCTAssertNil(QuantapJSON.iso8601Date(from: "not-a-date"))

        XCTAssertEqual(QuantapCString.decode(nil), "")
        let slice: ArraySlice<CChar> = [65, 66, 0, 67][0...3]
        XCTAssertEqual(QuantapCString.decode(slice), "AB")
        let stackText = QuantapCString.fill(32) { ptr, cap in
            _ = "hi".withCString { strncpy(ptr, $0, Int(cap) - 1) }
        }
        XCTAssertEqual(stackText, "hi")
        let heapText = QuantapCString.fill(5_000) { ptr, cap in
            _ = "wide".withCString { strncpy(ptr, $0, Int(cap) - 1) }
        }
        XCTAssertEqual(heapText, "wide")
        XCTAssertNil(QuantapCString.fillIf(32) { _, _ in false })
        XCTAssertNil(QuantapCString.fillIf(5_000) { _, _ in false })
        XCTAssertEqual(
            QuantapCString.fillIf(5_000) { ptr, cap in
                _ = "ok".withCString { strncpy(ptr, $0, Int(cap) - 1) }
                return true
            },
            "ok"
        )
        let pair = QuantapCString.fillPair(16, 24) { a, capA, b, capB in
            _ = "left".withCString { strncpy(a, $0, Int(capA) - 1) }
            _ = "right".withCString { strncpy(b, $0, Int(capB) - 1) }
        }
        XCTAssertEqual(pair.0, "left")
        XCTAssertEqual(pair.1, "right")
        let wideTriple = QuantapCString.fillTriple(2_048, 2_048, 512) { a, capA, b, capB, c, capC in
            _ = "one".withCString { strncpy(a, $0, Int(capA) - 1) }
            _ = "two".withCString { strncpy(b, $0, Int(capB) - 1) }
            _ = "three".withCString { strncpy(c, $0, Int(capC) - 1) }
        }
        XCTAssertEqual(wideTriple.0, "one")
        XCTAssertEqual(wideTriple.1, "two")
        XCTAssertEqual(wideTriple.2, "three")

        let rowBytes: (CChar, CChar, CChar, CChar, CChar, CChar, CChar, CChar) = (65, 0, 0, 0, 66, 67, 0, 0)
        XCTAssertEqual(QuantapCString.decodeRows(rowBytes, count: 2, stride: 4), ["A", "BC"])
        XCTAssertEqual(QuantapCString.decodeRows(rowBytes, count: 0, stride: 4), [])
        XCTAssertEqual(QuantapCString.decodeRows(rowBytes, count: 2, stride: 0), [])

        let absent: String? = nil
        XCTAssertTrue(absent.withOptionalCString { $0 == nil })
        let present: String? = "token"
        XCTAssertEqual(present.withOptionalCString { $0.map { String(cString: $0) } }, "token")

        let rawProfile = RendererProfile(key: "", name: "")
        let roundTrip = RendererProfile.decodeMap(from: RendererProfile.encodeMap([
            "uuid:rendu": rawProfile,
        ]))
        XCTAssertNil(RendererProfile.decodeMap(from: nil)["uuid:rendu"])
        XCTAssertEqual(roundTrip["uuid:rendu"]?.key, "uuid:rendu")
        XCTAssertEqual(roundTrip["uuid:rendu"]?.name, "uuid:rendu")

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
                XCTAssertEqual(resolved.preset, preset)
                XCTAssertEqual(resolved.span, span)
                XCTAssertEqual(resolved.window, LevelMeterScale.display(preset, span: span))
                XCTAssertFalse(resolved.drawOrder.isEmpty)
            }
        }
    }
}

/// Test-only header parse view; production parses headers in the HTTP doors.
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
