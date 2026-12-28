import Foundation
@testable import Quantap
import Testing

@Suite("Persisted Settings JSON Corruption Resilience")
struct PersistedSettingsCorruptionTests {
    private static let corruptPayloads: [Data] = [
        Data(),
        Data("not json at all".utf8),
        Data("{truncated".utf8),
        Data("[]".utf8),
        Data("{\"bad\": 123}".utf8),
        Data("null".utf8),
    ]

    @Test func localDACEndpointRecordRejectsCorruptJSON() {
        for payload in Self.corruptPayloads {
            let records = LocalDACEndpointRecord.records(from: payload)
            #expect(records.isEmpty)
        }
        #expect(LocalDACEndpointRecord.records(from: nil).isEmpty)

        // Wrong field types inside an otherwise valid dictionary must fail safely.
        let wrongTypes = Data("{\"dac-1\":{\"dspEnabled\":\"yes\",\"wireBits\":\"24\"}}".utf8)
        #expect(LocalDACEndpointRecord.records(from: wrongTypes).isEmpty)

        let valid = LocalDACEndpointRecord.data(from: ["dac-1": LocalDACEndpointRecord(wireBits: 24, dspEnabled: true)])
        let decoded = LocalDACEndpointRecord.records(from: valid)
        #expect(decoded["dac-1"]?.dspEnabled == true)
        #expect(decoded["dac-1"]?.wireBits == 24)
    }

    @Test func rendererProfileDecodeMapRejectsCorruptJSON() {
        for payload in Self.corruptPayloads {
            let map = RendererProfile.decodeMap(from: payload)
            #expect(map.isEmpty)
        }
        #expect(RendererProfile.decodeMap(from: nil).isEmpty)

        let wrongTypes = Data("{\"r1\":{\"maxRate\":\"fast\",\"dspEnabled\":42}}".utf8)
        #expect(RendererProfile.decodeMap(from: wrongTypes).isEmpty)

        let partial = Data("{\"r-key\":{\"key\":\"\",\"name\":\"\",\"maxRate\":192000,\"maxDepth\":24}}".utf8)
        let decoded = RendererProfile.decodeMap(from: partial)
        #expect(decoded["r-key"]?.key == "r-key")
        #expect(decoded["r-key"]?.name == "r-key")
    }

    @Test func toneEQUserConfigAndCurveRejectCorruptJSONAndClampValues() {
        for payload in Self.corruptPayloads {
            #expect(DSPToneUserConfig.decodeList(from: payload).isEmpty)
            #expect(DSPToneUserConfig.decodeCurve(from: payload) == .default)
        }
        #expect(DSPToneUserConfig.decodeList(from: nil).isEmpty)
        #expect(DSPToneUserConfig.decodeCurve(from: nil) == .default)

        // Valid curve with extreme values must clamp to safe bounds.
        var extreme = DSPToneCurve.default
        extreme.on = true
        extreme.bands[0].enabled = true
        extreme.bands[0].frequency = 999_999
        extreme.bands[0].gainDb = 120
        extreme.bands[0].q = 0.001
        let encoded = DSPToneUserConfig.encodeCurve(extreme)
        let decoded = DSPToneUserConfig.decodeCurve(from: encoded)
        #expect(decoded.bands[0].frequency <= StreamFormat.cdRate / 2)
        #expect(decoded.bands[0].gainDb <= DSPToneBand.maxGainDb)
        #expect(decoded.bands[0].q >= DSPToneBand.minQ)
    }

    @Test func convolutionStoreRejectsMissingCorruptAndOversizedFiles() throws {
        let missingID = UUID()
        #expect(DSPConvolutionStore.load(id: missingID) == nil)

        let dir = DSPConvolutionStore.directory()
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)

        func writeAndCheck(_ data: Data) throws {
            let id = UUID()
            let fileURL = DSPConvolutionStore.url(for: id)
            try data.write(to: fileURL, options: .atomic)
            defer { DSPConvolutionStore.remove(id: id) }
            #expect(DSPConvolutionStore.load(id: id) == nil)
        }

        try writeAndCheck(Data("BAD!0123456789012345678901234567".utf8))
        try writeAndCheck(Data("QIR1".utf8))

        // Valid magic, bogus tap count above maxTaps.
        var oversized = Data("QIR1".utf8)
        var version: Int32 = 1
        var channels: Int32 = 2
        var taps = Int32(DSPConvolutionStore.maxTaps + 1)
        var sr: Double = 48_000
        withUnsafeBytes(of: &version) { oversized.append(contentsOf: $0) }
        withUnsafeBytes(of: &channels) { oversized.append(contentsOf: $0) }
        withUnsafeBytes(of: &taps) { oversized.append(contentsOf: $0) }
        withUnsafeBytes(of: &sr) { oversized.append(contentsOf: $0) }
        oversized.append(contentsOf: [UInt8](repeating: 0, count: 64))
        try writeAndCheck(oversized)
    }
}
