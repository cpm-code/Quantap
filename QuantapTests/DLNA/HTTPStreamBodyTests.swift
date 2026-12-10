@testable import Quantap
import XCTest

final class HTTPStreamBodyTests: XCTestCase {
    private let pcm16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
    private let pcm24 = StreamFormat(sampleRate: 88_200, bitDepth: 24, channels: 2)

    func testHTTPRearmReasonLogsIdleAndAbortOnlyNotReadyOutput() {
        let reasons: [HTTPRearmReason] = [.idleOutput, .readyOutput, .abortedReclock]
        XCTAssertEqual(reasons.map(\.rawValue), [0, 1, 2])
        for reason in reasons {
            switch reason {
            case .idleOutput:
                XCTAssertEqual(reason.successLine, "HTTP GET re-armed (HTTP→ was idle)")
            case .readyOutput:
                XCTAssertNil(reason.successLine, "applyReadyOutput already logs the format; no second line")
            case .abortedReclock:
                XCTAssertEqual(reason.successLine, "HTTP GET re-armed after aborted reclock")
            @unknown default:
                XCTFail("reason \(reason)")
            }
        }
        XCTAssertEqual(Set(reasons.compactMap(\.successLine)).count, 2, "distinct lines")
    }

    func testDefaultIsWAVForSignatureRendu() {
        XCTAssertEqual(HTTPStreamBody.default, .wav)
        XCTAssertTrue(HTTPStreamBody.wav.sendsWAVHeader)
        XCTAssertFalse(HTTPStreamBody.lpcm.sendsWAVHeader)
        XCTAssertEqual(HTTPStreamBody.wav.streamPath, "stream.wav")
        XCTAssertEqual(HTTPStreamBody.lpcm.streamPath, "stream.lpcm")
    }

    func testWAVProtocolInfoHasPNWAVAndOP00() {
        let info = HTTPStreamBody.wav.protocolInfo(format: pcm16)
        XCTAssertTrue(info.contains("audio/wav"), info)
        XCTAssertTrue(info.contains("DLNA.ORG_PN=WAV"), info)
        XCTAssertTrue(info.contains("DLNA.ORG_OP=00"), info)
        XCTAssertFalse(info.contains("OP=01"), info)
        XCTAssertFalse(info.contains("PN=LPCM"), info)
        XCTAssertEqual(HTTPStreamBody.wav.contentType(format: pcm16), "audio/wav")
        XCTAssertEqual(HTTPStreamBody.wav.contentType(format: pcm24), "audio/wav")
    }

    func testLPCMProtocolInfoHasPNLPCMAndOP00() {
        let info = HTTPStreamBody.lpcm.protocolInfo(format: pcm24)
        XCTAssertTrue(info.contains("audio/L24;rate=88200;channels=2"), info)
        XCTAssertTrue(info.contains("DLNA.ORG_PN=LPCM"), info)
        XCTAssertTrue(info.contains("DLNA.ORG_OP=00"), info)
        XCTAssertFalse(info.contains("OP=01"), info)
        XCTAssertFalse(info.contains("PN=WAV"), info)
        XCTAssertEqual(HTTPStreamBody.lpcm.contentType(format: pcm16), "audio/L16;rate=44100;channels=2")
        XCTAssertEqual(HTTPStreamBody.lpcm.contentType(format: pcm24), pcm24.dlnaMimeType)
    }

    func testDIDLMatchesBodyAndNeverClaimsSeek() throws {
        let wavURL = try XCTUnwrap(URL(string: "http://127.0.0.1/stream.wav"))
        let wav = HTTPStreamBody.wav.didlLite(streamURL: wavURL, format: pcm16)
        XCTAssertTrue(wav.contains("DLNA.ORG_PN=WAV"), wav)
        XCTAssertTrue(wav.contains("DLNA.ORG_OP=00"), wav)
        XCTAssertFalse(wav.contains("OP=01"), wav)
        XCTAssertTrue(wav.contains(wavURL.absoluteString), wav)
        XCTAssertTrue(wav.contains("<dc:title>Quantap</dc:title>"), wav)
        XCTAssertFalse(wav.contains("upnp:artist"), wav)

        let named = HTTPStreamBody.wav.didlLite(streamURL: wavURL, format: pcm16, title: "A & B <live>", artist: "Someone")
        XCTAssertTrue(named.contains("<dc:title>A &amp; B &lt;live&gt;</dc:title>"), named)
        XCTAssertTrue(named.contains("<dc:creator>Someone</dc:creator>"), named)
        XCTAssertTrue(named.contains("<upnp:artist>Someone</upnp:artist>"), named)
        XCTAssertFalse(named.contains("A & B <live>"), named)

        let lpcmURL = try XCTUnwrap(URL(string: "http://127.0.0.1/stream.lpcm"))
        let blank = HTTPStreamBody.lpcm.didlLite(streamURL: lpcmURL, format: pcm24, title: "   ", artist: nil)
        XCTAssertTrue(blank.contains("<dc:title>Quantap</dc:title>"), blank)
        XCTAssertFalse(blank.contains("upnp:artist"), blank)

        let lpcm = HTTPStreamBody.lpcm.didlLite(streamURL: lpcmURL, format: pcm24)
        XCTAssertTrue(lpcm.contains("DLNA.ORG_PN=LPCM"), lpcm)
        XCTAssertTrue(lpcm.contains("DLNA.ORG_OP=00"), lpcm)
        XCTAssertFalse(lpcm.contains("OP=01"), lpcm)
        XCTAssertTrue(lpcm.contains("audio/L24;rate=88200;channels=2"), lpcm)
        XCTAssertTrue(lpcm.contains(lpcmURL.absoluteString), lpcm)
    }

    func testLANPrerollKeepsNewestSecondsInsteadOfFlushingTheHold() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 8, format: fmt)
        ring.setMode(.hold)
        let oneSecond = fmt.bytesPerFrame * fmt.framesPerSecond
        ring.write(Data(repeating: 0x11, count: oneSecond * 4))
        XCTAssertGreaterThan(ring.bufferedSeconds, 3.9)
        ring.dropToSeconds(HTTPStreamPace.lanLeadSeconds)
        XCTAssertEqual(ring.bufferedSeconds, HTTPStreamPace.lanLeadSeconds, accuracy: 0.05)
        ring.wipe()
        XCTAssertEqual(ring.bufferedSeconds, 0, accuracy: 0.01)
    }

    func testLiveWriteDropsOldestWhenFillExceedsTheCeiling() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 8, format: fmt)
        ring.setMode(.live)
        ring.setLiveSeconds(0.05, fillCeiling: 0.05 + PCMRingBuffer.liveSlackSeconds)
        let chunk = fmt.bytesPerFrame * Int((fmt.sampleRate * 0.1).rounded())
        for _ in 0..<20 {
            ring.write(Data(repeating: 0x22, count: chunk))
        }
        XCTAssertLessThanOrEqual(ring.bufferedSeconds, PCMRingBuffer.minLiveSeconds + PCMRingBuffer.liveSlackSeconds + 0.12)
        XCTAssertGreaterThan(ring.bufferedSeconds, 0.05)
    }

    func testHoldModeKeepsSecondsInsteadOfTheLiveCeiling() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 8, format: fmt)
        ring.resetForSetup(format: fmt)
        let chunk = fmt.bytesPerFrame * fmt.framesPerSecond
        ring.write(Data(repeating: 0x33, count: chunk * 2))
        XCTAssertGreaterThan(ring.bufferedSeconds, 1.8)
    }

    func testGoingLiveTrimsHoldFillDownToTheCeiling() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 8, format: fmt)
        ring.setMode(.hold)
        let chunk = fmt.bytesPerFrame * fmt.framesPerSecond
        ring.write(Data(repeating: 0x44, count: chunk * 2))
        XCTAssertGreaterThan(ring.bufferedSeconds, 1.8)
        ring.setLiveSeconds(0.05, fillCeiling: 0.05 + PCMRingBuffer.liveSlackSeconds)
        ring.setMode(.live)
        XCTAssertLessThanOrEqual(ring.bufferedSeconds, PCMRingBuffer.minLiveSeconds + PCMRingBuffer.liveSlackSeconds + 0.02)
    }

    func testLANGETMayBurstTwoSecondsThenStayAtRealtime() {
        // quantap_http_pace_* belts: native-cpp-tests (HTTPStreamMathPolicyTests).
        let bytesPerSecond = 176_400.0
        let lead = HTTPStreamPace.lanLeadSeconds
        XCTAssertEqual(
            HTTPStreamPace.allowedBytes(
                elapsed: 0,
                bytesPerSecond: bytesPerSecond,
                alreadySent: 0,
                leadSeconds: lead
            ),
            Int(quantap_http_pace_allowed_bytes(0, bytesPerSecond, 0, lead))
        )
    }

    func testFiniteWAVHeaderAdvertises2GiBAndDoesNotOverflowRIFF() {
        // quantap_wav_* size fields: native-cpp-tests (HTTPStreamMathPolicyTests).
        let fmt = StreamFormat(sampleRate: 352_800, bitDepth: 24, channels: 2)
        let data = WAVHeader.make(format: fmt, unknownLength: false)
        XCTAssertEqual(data.count, Int(quantapWAVHeaderBytes))
        XCTAssertEqual(ascii(data, 0, 4), "RIFF")
        XCTAssertEqual(ascii(data, 8, 4), "WAVE")
        XCTAssertEqual(ascii(data, 36, 4), "data")
        let dataSize = le32(data, 40)
        XCTAssertEqual(dataSize, quantap_wav_finite_data_size())
        XCTAssertEqual(dataSize, WAVHeader.finiteDataSize)
        XCTAssertEqual(le32(data, 4), quantap_wav_riff_size(0))
        XCTAssertEqual(le32(data, 4), UInt32(36) &+ dataSize)
        XCTAssertNotEqual(le32(data, 4), 35)
    }

    func testUnknownLengthWAVHeaderUsesFFFFFFFFInBothSizes() {
        let fmt = StreamFormat(sampleRate: 768_000, bitDepth: 24, channels: 2)
        let data = WAVHeader.make(format: fmt, unknownLength: true)
        XCTAssertEqual(data.count, Int(quantapWAVHeaderBytes))
        XCTAssertEqual(le32(data, 4), 0xFFFF_FFFF)
        XCTAssertEqual(le32(data, 40), 0xFFFF_FFFF)
        XCTAssertNotEqual(le32(data, 4), 36 &+ 0xFFFF_FFFF, "36 + 0xFFFFFFFF must not be the RIFF field")
    }

    func testLPCMEmitsL32WhenPipeIsInteger32() {
        let pcm32 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)
        XCTAssertFalse(pcm32.isFloat)
        XCTAssertEqual(pcm32.dlnaMimeType, "audio/L32;rate=44100;channels=2")
        XCTAssertEqual(HTTPStreamBody.lpcm.contentType(format: pcm32), "audio/L32;rate=44100;channels=2")
        let info = HTTPStreamBody.lpcm.protocolInfo(format: pcm32)
        XCTAssertTrue(info.contains("audio/L32;rate=44100;channels=2"), info)
        XCTAssertTrue(info.contains("DLNA.ORG_PN=LPCM"), info)
    }

    func testWAVHeaderIs32BitPCMWithoutChangingUnknownLengthEscape() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)
        var bytes = [UInt8](repeating: 0, count: Int(quantapWAVHeaderBytes))
        let written = bytes.withUnsafeMutableBufferPointer { buf -> Int32 in
            guard let base = buf.baseAddress else { return 0 }
            return quantap_wav_header_write(
                base,
                Int32(buf.count),
                Int32(fmt.channels),
                Int32(fmt.framesPerSecond),
                Int32(fmt.bytesPerFrame),
                Int32(fmt.bitDepth),
                1
            )
        }
        XCTAssertEqual(Int(written), Int(quantapWAVHeaderBytes))
        let data = Data(bytes)
        XCTAssertEqual(data.count, 44)
        XCTAssertEqual(le16(data, 22), 2)
        XCTAssertEqual(le32(data, 24), UInt32(StreamFormat.cdRateHz))
        XCTAssertEqual(le32(data, 28), UInt32(StreamFormat.cdRateHz) * 8)
        XCTAssertEqual(le16(data, 32), 8)
        XCTAssertEqual(le16(data, 34), 32)
        XCTAssertEqual(le32(data, 4), 0xFFFF_FFFF)
        XCTAssertEqual(le32(data, 40), 0xFFFF_FFFF)
        XCTAssertEqual(WAVHeader.make(format: fmt, unknownLength: true), data)
    }

    func testWAVHeaderWriteRejectsShortBufferAndKeepsFmtPCM() {
        var tiny = [UInt8](repeating: 0xAB, count: 8)
        XCTAssertEqual(
            Int(tiny.withUnsafeMutableBufferPointer { buf -> Int32 in
                guard let base = buf.baseAddress else { return -1 }
                return quantap_wav_header_write(base, Int32(buf.count), 2, Int32(StreamFormat.cdRateHz), 4, 16, 0)
            }),
            0
        )
        XCTAssertEqual(tiny, [UInt8](repeating: 0xAB, count: 8), "short buffer must stay untouched")

        var bytes = [UInt8](repeating: 0, count: Int(quantapWAVHeaderBytes))
        XCTAssertEqual(
            Int(bytes.withUnsafeMutableBufferPointer { buf -> Int32 in
                guard let base = buf.baseAddress else { return 0 }
                return quantap_wav_header_write(base, Int32(buf.count), 2, Int32(StreamFormat.dvdRateHz), 6, 24, 0)
            }),
            Int(quantapWAVHeaderBytes)
        )
        let data = Data(bytes)
        XCTAssertEqual(ascii(data, 12, 4), "fmt ")
        XCTAssertEqual(le32(data, 16), 16, "PCM fmt chunk is 16 bytes")
        XCTAssertEqual(le16(data, 20), 1, "audio format = PCM")
        XCTAssertEqual(le32(data, 28), UInt32(StreamFormat.dvdRateHz) * 6)
        XCTAssertEqual(le16(data, 32), 6)
        XCTAssertEqual(le16(data, 34), 24)
        XCTAssertEqual(le32(data, 4), quantap_wav_riff_size(0))
        XCTAssertEqual(le32(data, 40), quantap_wav_data_size(0))
    }

    private func ascii(_ data: Data, _ start: Int, _ count: Int) -> String {
        String(bytes: data[start..<(start + count)], encoding: .ascii) ?? ""
    }

    private func le16(_ data: Data, _ offset: Int) -> UInt16 {
        UInt16(data[offset]) | (UInt16(data[offset + 1]) << 8)
    }

    private func le32(_ data: Data, _ offset: Int) -> UInt32 {
        UInt32(data[offset])
            | (UInt32(data[offset + 1]) << 8)
            | (UInt32(data[offset + 2]) << 16)
            | (UInt32(data[offset + 3]) << 24)
    }
}

/// Test-only reads of the stream body and WAV header C exports the serve door uses.
extension HTTPStreamBody {
    var streamPath: String {
        QuantapCString.fill(32) { ptr, cap in
            _ = quantap_http_stream_body_stream_path(policyCode, ptr, cap)
        }
    }

    func protocolInfo(format: StreamFormat) -> String {
        QuantapCString.fill(256) { ptr, cap in
            format.dlnaMimeType.withCString { mime in
                _ = quantap_http_stream_body_protocol_info(policyCode, mime, ptr, cap)
            }
        }
    }
}

extension HTTPStreamBodyTests {
    func testPolicyCodeSOAPDataTagAndSnapshotURLs() {
        XCTAssertEqual(HTTPStreamBody.wav.policyCode, Int32(quantapHTTPStreamBodyWAV))
        XCTAssertEqual(HTTPStreamBody.lpcm.policyCode, Int32(quantapHTTPStreamBodyLPCM))

        let soapText = "<s:Body><u:SetAVTransportURI xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\"><CurrentURI>http://10.0.0.2/stream.wav</CurrentURI></u:SetAVTransportURI></s:Body>"
        let soap = Data(soapText.utf8)
        XCTAssertEqual(UPnPSOAPAction.tag(soap, prefix: "u:"), "SetAVTransportURI")
        XCTAssertEqual(UPnPSOAPAction.tag(soap, prefix: "u:"), UPnPSOAPAction.tag(soapText, prefix: "u:"))
        XCTAssertNil(UPnPSOAPAction.tag(Data(), prefix: "u:"))
        XCTAssertNil(UPnPSOAPAction.tag(soap, prefix: "m:"))
        XCTAssertNil(UPnPSOAPAction.tag(Data("<u:".utf8), prefix: "u:"))

        let ring = PCMRingBuffer(capacitySeconds: 2, format: pcm16)
        let server = PCMHTTPServer(buffer: ring, format: pcm16)
        let idleURLs = server.snapshotURLs()
        XCTAssertNil(idleURLs.loopback)
        XCTAssertNil(idleURLs.lan)
        XCTAssertNil(idleURLs.description)
    }
}

enum WAVHeader {
    static var finiteDataSize: UInt32 {
        quantap_wav_finite_data_size()
    }

    static func make(format: StreamFormat, unknownLength: Bool) -> Data {
        var bytes = [UInt8](repeating: 0, count: Int(quantapWAVHeaderBytes))
        let written = bytes.withUnsafeMutableBufferPointer { buf -> Int32 in
            guard let base = buf.baseAddress else { return 0 }
            return quantap_wav_header_write(
                base, Int32(buf.count), Int32(format.channels), Int32(format.framesPerSecond),
                Int32(format.bytesPerFrame), Int32(format.bitDepth), unknownLength ? 1 : 0
            )
        }
        return Data(bytes.prefix(Int(written)))
    }
}

extension LANAddress {
    static let excludedInterfacePrefixes = ["lo", "utun", "ipsec", "ppp", "gif", "stf", "awdl", "llw"]

    static func isEligibleInterface(name: String, flags: Int32) -> Bool {
        name.withCString { quantap_lan_interface_eligible($0, flags) != 0 }
    }
}
