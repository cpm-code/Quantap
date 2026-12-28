@testable import Quantap
import Testing

@Suite(.serialized)
struct HTTPStreamBodyTests {
    private let pcm16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
    private let pcm24 = StreamFormat(sampleRate: 88_200, bitDepth: 24, channels: 2)

    @Test func hTTPRearmReasonLogsIdleAndAbortOnlyNotReadyOutput() {
        let reasons: [HTTPRearmReason] = [.idleOutput, .readyOutput, .abortedReclock]
        #expect(reasons.map(\.rawValue) == [0, 1, 2])
        for reason in reasons {
            switch reason {
            case .idleOutput:
                #expect(reason.successLine == "HTTP GET re-armed (HTTP→ was idle)")
            case .readyOutput:
                #expect(reason.successLine == nil, "applyReadyOutput already logs the format; no second line")
            case .abortedReclock:
                #expect(reason.successLine == "HTTP GET re-armed after aborted reclock")
            @unknown default:
                Issue.record("reason \(reason)")
            }
        }
        #expect(Set(reasons.compactMap(\.successLine)).count == 2, "distinct lines")
    }

    @Test func defaultIsWAVForSignatureRendu() {
        #expect(HTTPStreamBody.default == .wav)
        #expect(HTTPStreamBody.wav.sendsWAVHeader)
        #expect(!(HTTPStreamBody.lpcm.sendsWAVHeader))
        #expect(HTTPStreamBody.wav.streamPath == "stream.wav")
        #expect(HTTPStreamBody.lpcm.streamPath == "stream.lpcm")
    }

    @Test func wAVProtocolInfoHasPNWAVAndOP00() {
        let info = HTTPStreamBody.wav.protocolInfo(format: pcm16)
        #expect(info.contains("audio/wav"), "\(info)")
        #expect(info.contains("DLNA.ORG_PN=WAV"), "\(info)")
        #expect(info.contains("DLNA.ORG_OP=00"), "\(info)")
        #expect(!(info.contains("OP=01")), "\(info)")
        #expect(!(info.contains("PN=LPCM")), "\(info)")
        #expect(HTTPStreamBody.wav.contentType(format: pcm16) == "audio/wav")
        #expect(HTTPStreamBody.wav.contentType(format: pcm24) == "audio/wav")
    }

    @Test func lPCMProtocolInfoHasPNLPCMAndOP00() {
        let info = HTTPStreamBody.lpcm.protocolInfo(format: pcm24)
        #expect(info.contains("audio/L24;rate=88200;channels=2"), "\(info)")
        #expect(info.contains("DLNA.ORG_PN=LPCM"), "\(info)")
        #expect(info.contains("DLNA.ORG_OP=00"), "\(info)")
        #expect(!(info.contains("OP=01")), "\(info)")
        #expect(!(info.contains("PN=WAV")), "\(info)")
        #expect(HTTPStreamBody.lpcm.contentType(format: pcm16) == "audio/L16;rate=44100;channels=2")
        #expect(HTTPStreamBody.lpcm.contentType(format: pcm24) == pcm24.dlnaMimeType)
    }

    @Test func dIDLMatchesBodyAndNeverClaimsSeek() throws {
        let wavURL = try #require(URL(string: "http://127.0.0.1/stream.wav"))
        let wav = HTTPStreamBody.wav.didlLite(streamURL: wavURL, format: pcm16)
        #expect(wav.contains("DLNA.ORG_PN=WAV"), "\(wav)")
        #expect(wav.contains("DLNA.ORG_OP=00"), "\(wav)")
        #expect(!(wav.contains("OP=01")), "\(wav)")
        #expect(wav.contains(wavURL.absoluteString), "\(wav)")
        #expect(wav.contains("<dc:title>Quantap</dc:title>"), "\(wav)")
        #expect(wav.contains("id=\"1\""), "\(wav)")
        #expect(wav.contains("parentID=\"0\""), "\(wav)")
        #expect(!(wav.contains("upnp:artist")), "\(wav)")

        let named = HTTPStreamBody.wav.didlLite(streamURL: wavURL, format: pcm16, title: "A & B <live>", artist: "Someone")
        #expect(named.contains("<dc:title>A &amp; B &lt;live&gt;</dc:title>"), "\(named)")
        #expect(named.contains("<dc:creator>Someone</dc:creator>"), "\(named)")
        #expect(named.contains("<upnp:artist>Someone</upnp:artist>"), "\(named)")
        #expect(!(named.contains("A & B <live>")), "\(named)")

        let lpcmURL = try #require(URL(string: "http://127.0.0.1/stream.lpcm"))
        let blank = HTTPStreamBody.lpcm.didlLite(streamURL: lpcmURL, format: pcm24, title: "   ", artist: nil)
        #expect(blank.contains("<dc:title>Quantap</dc:title>"), "\(blank)")
        #expect(!(blank.contains("upnp:artist")), "\(blank)")

        let lpcm = HTTPStreamBody.lpcm.didlLite(streamURL: lpcmURL, format: pcm24)
        #expect(lpcm.contains("DLNA.ORG_PN=LPCM"), "\(lpcm)")
        #expect(lpcm.contains("DLNA.ORG_OP=00"), "\(lpcm)")
        #expect(!(lpcm.contains("OP=01")), "\(lpcm)")
        #expect(lpcm.contains("audio/L24;rate=88200;channels=2"), "\(lpcm)")
        #expect(lpcm.contains(lpcmURL.absoluteString), "\(lpcm)")

        let huge = String(repeating: "a", count: 3_000)
        let hugeURL = try #require(URL(string: "http://127.0.0.1/\(huge)"))
        #expect(HTTPStreamBody.wav.didlLite(streamURL: hugeURL, format: pcm16).isEmpty)
    }

    @Test func lANPrerollKeepsNewestSecondsInsteadOfFlushingTheHold() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 8, format: fmt)
        ring.setMode(.hold)
        let oneSecond = fmt.bytesPerFrame * fmt.framesPerSecond
        ring.write(Data(repeating: 0x11, count: oneSecond * 4))
        #expect(ring.bufferedSeconds > 3.9)
        ring.dropToSeconds(HTTPStreamPace.lanLeadSeconds)
        #expect(abs((ring.bufferedSeconds) - (HTTPStreamPace.lanLeadSeconds)) <= 0.05)
        ring.wipe()
        #expect(abs((ring.bufferedSeconds) - 0) <= 0.01)
    }

    @Test func liveWriteDropsOldestWhenFillExceedsTheCeiling() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 8, format: fmt)
        ring.setMode(.live)
        ring.setLiveSeconds(0.05, fillCeiling: 0.05 + PCMRingBuffer.liveSlackSeconds)
        let chunk = fmt.bytesPerFrame * Int((fmt.sampleRate * 0.1).rounded())
        for _ in 0..<20 {
            ring.write(Data(repeating: 0x22, count: chunk))
        }
        #expect(ring.bufferedSeconds <= PCMRingBuffer.minLiveSeconds + PCMRingBuffer.liveSlackSeconds + 0.12)
        #expect(ring.bufferedSeconds > 0.05)
    }

    @Test func holdModeKeepsSecondsInsteadOfTheLiveCeiling() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 8, format: fmt)
        ring.resetForSetup(format: fmt)
        let chunk = fmt.bytesPerFrame * fmt.framesPerSecond
        ring.write(Data(repeating: 0x33, count: chunk * 2))
        #expect(ring.bufferedSeconds > 1.8)
    }

    @Test func goingLiveTrimsHoldFillDownToTheCeiling() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 8, format: fmt)
        ring.setMode(.hold)
        let chunk = fmt.bytesPerFrame * fmt.framesPerSecond
        ring.write(Data(repeating: 0x44, count: chunk * 2))
        #expect(ring.bufferedSeconds > 1.8)
        ring.setLiveSeconds(0.05, fillCeiling: 0.05 + PCMRingBuffer.liveSlackSeconds)
        ring.setMode(.live)
        #expect(ring.bufferedSeconds <= PCMRingBuffer.minLiveSeconds + PCMRingBuffer.liveSlackSeconds + 0.02)
    }

    @Test func lANGETMayBurstTwoSecondsThenStayAtRealtime() {
        // quantap_http_pace_* belts: native-cpp-tests (HTTPStreamMathPolicyTests).
        let bytesPerSecond = 176_400.0
        let lead = HTTPStreamPace.lanLeadSeconds
        #expect(HTTPStreamPace.allowedBytes(
            elapsed: 0,
            bytesPerSecond: bytesPerSecond,
            alreadySent: 0,
            leadSeconds: lead
        ) == Int(quantap_http_pace_allowed_bytes(0, bytesPerSecond, 0, lead)))
    }

    @Test func finiteWAVHeaderAdvertises2GiBAndDoesNotOverflowRIFF() {
        // quantap_wav_* size fields: native-cpp-tests (HTTPStreamMathPolicyTests).
        let fmt = StreamFormat(sampleRate: 352_800, bitDepth: 24, channels: 2)
        let data = WAVHeader.make(format: fmt, unknownLength: false)
        #expect(data.count == Int(quantapWAVHeaderBytes))
        #expect(ascii(data, 0, 4) == "RIFF")
        #expect(ascii(data, 8, 4) == "WAVE")
        #expect(ascii(data, 36, 4) == "data")
        let dataSize = le32(data, 40)
        #expect(dataSize == quantap_wav_finite_data_size())
        #expect(dataSize == WAVHeader.finiteDataSize)
        #expect(le32(data, 4) == quantap_wav_riff_size(0))
        #expect(le32(data, 4) == UInt32(36) &+ dataSize)
        #expect(le32(data, 4) != 35)
    }

    @Test func unknownLengthWAVHeaderUsesFFFFFFFFInBothSizes() {
        let fmt = StreamFormat(sampleRate: 768_000, bitDepth: 24, channels: 2)
        let data = WAVHeader.make(format: fmt, unknownLength: true)
        #expect(data.count == Int(quantapWAVHeaderBytes))
        #expect(le32(data, 4) == 0xFFFF_FFFF)
        #expect(le32(data, 40) == 0xFFFF_FFFF)
        #expect(le32(data, 4) != 36 &+ 0xFFFF_FFFF, "36 + 0xFFFFFFFF must not be the RIFF field")
    }

    @Test func lPCMEmitsL32WhenPipeIsInteger32() {
        let pcm32 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)
        #expect(!(pcm32.isFloat))
        #expect(pcm32.dlnaMimeType == "audio/L32;rate=44100;channels=2")
        #expect(HTTPStreamBody.lpcm.contentType(format: pcm32) == "audio/L32;rate=44100;channels=2")
        let info = HTTPStreamBody.lpcm.protocolInfo(format: pcm32)
        #expect(info.contains("audio/L32;rate=44100;channels=2"), "\(info)")
        #expect(info.contains("DLNA.ORG_PN=LPCM"), "\(info)")
    }

    @Test func wAVHeaderIs32BitPCMWithoutChangingUnknownLengthEscape() {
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
        #expect(Int(written) == Int(quantapWAVHeaderBytes))
        let data = Data(bytes)
        #expect(data.count == 44)
        #expect(le16(data, 22) == 2)
        #expect(le32(data, 24) == UInt32(StreamFormat.cdRateHz))
        #expect(le32(data, 28) == UInt32(StreamFormat.cdRateHz) * 8)
        #expect(le16(data, 32) == 8)
        #expect(le16(data, 34) == 32)
        #expect(le32(data, 4) == 0xFFFF_FFFF)
        #expect(le32(data, 40) == 0xFFFF_FFFF)
        #expect(WAVHeader.make(format: fmt, unknownLength: true) == data)
    }

    @Test func wAVHeaderWriteRejectsShortBufferAndKeepsFmtPCM() {
        var tiny = [UInt8](repeating: 0xAB, count: 8)
        #expect(Int(tiny.withUnsafeMutableBufferPointer { buf -> Int32 in
            guard let base = buf.baseAddress else { return -1 }
            return quantap_wav_header_write(base, Int32(buf.count), 2, Int32(StreamFormat.cdRateHz), 4, 16, 0)
        }) == 0)
        #expect(tiny == [UInt8](repeating: 0xAB, count: 8), "short buffer must stay untouched")

        var bytes = [UInt8](repeating: 0, count: Int(quantapWAVHeaderBytes))
        #expect(Int(bytes.withUnsafeMutableBufferPointer { buf -> Int32 in
            guard let base = buf.baseAddress else { return 0 }
            return quantap_wav_header_write(base, Int32(buf.count), 2, Int32(StreamFormat.dvdRateHz), 6, 24, 0)
        }) == Int(quantapWAVHeaderBytes))
        let data = Data(bytes)
        #expect(ascii(data, 12, 4) == "fmt ")
        #expect(le32(data, 16) == 16, "PCM fmt chunk is 16 bytes")
        #expect(le16(data, 20) == 1, "audio format = PCM")
        #expect(le32(data, 28) == UInt32(StreamFormat.dvdRateHz) * 6)
        #expect(le16(data, 32) == 6)
        #expect(le16(data, 34) == 24)
        #expect(le32(data, 4) == quantap_wav_riff_size(0))
        #expect(le32(data, 40) == quantap_wav_data_size(0))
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

/// Test-only reads of the stream body and WAV header C exports the serve bridge uses.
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
    @Test func policyCodeSOAPDataTagAndSnapshotURLs() {
        #expect(HTTPStreamBody.wav.policyCode == Int32(quantapHTTPStreamBodyWAV))
        #expect(HTTPStreamBody.lpcm.policyCode == Int32(quantapHTTPStreamBodyLPCM))

        let soapText = "<s:Body><u:SetAVTransportURI xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\"><CurrentURI>http://10.0.0.2/stream.wav</CurrentURI></u:SetAVTransportURI></s:Body>"
        let soap = Data(soapText.utf8)
        #expect(UPnPSOAPAction.tag(soap, prefix: "u:") == "SetAVTransportURI")
        #expect(UPnPSOAPAction.tag(soap, prefix: "u:") == UPnPSOAPAction.tag(soapText, prefix: "u:"))
        #expect(UPnPSOAPAction.tag(Data(), prefix: "u:") == nil)
        #expect(UPnPSOAPAction.tag(soap, prefix: "m:") == nil)
        #expect(UPnPSOAPAction.tag(Data("<u:".utf8), prefix: "u:") == nil)

        let ring = PCMRingBuffer(capacitySeconds: 2, format: pcm16)
        let server = PCMHTTPServer(buffer: ring, format: pcm16)
        let idleURLs = server.snapshotURLs()
        #expect(idleURLs.loopback == nil)
        #expect(idleURLs.lan == nil)
        #expect(idleURLs.description == nil)
    }

    @Test(arguments: [
        (raw: "Play", want: UPnPSOAPAction.play),
        (raw: "SetVolume", want: UPnPSOAPAction.setVolume),
        (raw: "CustomAction", want: UPnPSOAPAction.other("CustomAction")),
        (raw: "", want: UPnPSOAPAction.none),
    ])
    func upnpSOAPActionParsesSpecAndCustomTokens(_ c: (raw: String, want: UPnPSOAPAction)) {
        #expect(UPnPSOAPAction.parse(c.raw) == c.want)
    }

    @Test func upnpSOAPReplyAndRemoteRendererSelectionParsing() throws {
        var errResult = QuantapHTTPFetchResult()
        errResult.error = 5
        #expect(throws: UPnPSOAP.SOAPError.self) {
            try UPnPSOAP.reply(errResult)
        }

        var httpResult = QuantapHTTPFetchResult()
        httpResult.status = 500
        #expect(throws: UPnPSOAP.SOAPError.self) {
            try UPnPSOAP.reply(httpResult)
        }

        var okResult = QuantapHTTPFetchResult()
        okResult.status = 200
        let okBytes = Array("<ok/>".utf8)
        let okBuf = malloc(okBytes.count)?.assumingMemoryBound(to: UInt8.self)
        okBytes.withUnsafeBufferPointer { src in
            if let okBuf, let base = src.baseAddress {
                okBuf.initialize(from: base, count: okBytes.count)
            }
        }
        okResult.body = okBuf
        okResult.bodyLen = Int32(okBytes.count)
        #expect(try UPnPSOAP.reply(okResult) == "<ok/>")

        var faultResult = QuantapHTTPFetchResult()
        faultResult.status = 200
        let faultBytes = Array("<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>701</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>".utf8)
        let faultBuf = malloc(faultBytes.count)?.assumingMemoryBound(to: UInt8.self)
        faultBytes.withUnsafeBufferPointer { src in
            if let faultBuf, let base = src.baseAddress {
                faultBuf.initialize(from: base, count: faultBytes.count)
            }
        }
        faultResult.body = faultBuf
        faultResult.bodyLen = Int32(faultBytes.count)
        #expect(throws: UPnPSOAP.SOAPError.fault(701)) {
            try UPnPSOAP.reply(faultResult)
        }

        let chooseRate = RemoteRendererPCMRateMenuSelection.choose
        #expect(RemoteRendererPCMRateMenuSelection.parse(chooseRate.tag) == chooseRate)
        let rate192 = QuantapRemoteRendererPCMRateMenu(isChoose: 0, hertz: 192_000)
        #expect(RemoteRendererPCMRateMenuSelection.parse(rate192.tag) == rate192)
        #expect(RemoteRendererPCMRateMenuSelection.parse("bogus") == nil)
        let chooseDepth = RemoteRendererPCMDepthMenuSelection.choose
        #expect(RemoteRendererPCMDepthMenuSelection.parse(chooseDepth.tag) == chooseDepth)
        let depth24 = RemoteRendererPCMDepthMenuSelection.bits(24)
        #expect(RemoteRendererPCMDepthMenuSelection.parse(depth24.tag) == depth24)
        #expect(RemoteRendererPCMDepthMenuSelection.parse("bogus") == nil)
    }

    @Test @MainActor func rendererProfileKeyMergeAndDIDLXMLEscaping() throws {
        let urlA = try #require(URL(string: "http://192.168.1.50:49152/desc.xml"))
        let ctrlA = try #require(URL(string: "http://192.168.1.50:49152/AVT"))
        let cmA = try #require(URL(string: "http://192.168.1.50:49152/CM"))
        let withUDN = DLNARenderer(
            name: "Living Room",
            location: urlA,
            controlURL: ctrlA,
            connectionManagerURL: cmA,
            udn: "UUID:ABC-123"
        )
        #expect(withUDN.profileKey == "udn:abc-123")
        let noUDN = DLNARenderer(name: "DAC & Amp", location: urlA, controlURL: ctrlA, connectionManagerURL: cmA)
        #expect(noUDN.profileKey == "host:192.168.1.50:49152|name:dac & amp")
        let otherPortLocation = try #require(URL(string: "http://192.168.1.50:8080/desc.xml"))
        let noUDNOtherPort = DLNARenderer(
            name: "DAC & Amp",
            location: otherPortLocation,
            controlURL: ctrlA,
            connectionManagerURL: cmA
        )
        #expect(noUDNOtherPort.profileKey != noUDN.profileKey)
        #expect(noUDN.noUDNHostName == noUDNOtherPort.noUDNHostName)

        let session = StreamSession()
        session.lan.mergeRenderers([withUDN], localDevice: nil)
        #expect(session.lan.renderers.contains(where: { $0.id == withUDN.id }))
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setSelectedRenderer(withUDN)
        session.lan.mergeRenderers([], localDevice: nil)
        #expect(session.lan.selectedRenderer == nil)
        #expect(!(session.lan.renderers.contains(where: { $0.id == withUDN.id })))

        let live = StreamSession(liveRuntimeWithoutHAL: true)
        live.lan.mergeRenderers([withUDN], localDevice: nil)
        live.lan.setOutputModeState(.remoteRenderer)
        live.lan.setSelectedRenderer(withUDN)
        live.setIsStreaming(true)
        live.lan.mergeRenderers([], localDevice: nil)
        #expect(live.lan.selectedRenderer?.id == withUDN.id)
        live.setIsStreaming(false)
        live.lan.mergeRenderers([], localDevice: nil)
        #expect(live.lan.selectedRenderer == nil)

        session.lan.mergeRenderers([withUDN], localDevice: nil)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setSelectedRenderer(withUDN)
        session.lan.retargetLANOnAdapter()
        #expect(session.lan.selectedRenderer?.id == withUDN.id)
        #expect(session.lan.renderers.contains(where: { $0.id == withUDN.id }))

        let urlB = try #require(URL(string: "http://192.168.1.51:49152/desc.xml"))
        let other = DLNARenderer(
            name: "Kitchen",
            location: urlB,
            controlURL: URL(string: "http://192.168.1.51:49152/AVT"),
            connectionManagerURL: URL(string: "http://192.168.1.51:49152/CM"),
            udn: "UUID:DEF-456"
        )
        let previousProfile = AppSettingsStore.defaults.string(forKey: StreamSession.lastRemoteRendererProfileKey)
        defer {
            if let previousProfile {
                AppSettingsStore.defaults.set(previousProfile, forKey: StreamSession.lastRemoteRendererProfileKey)
            } else {
                AppSettingsStore.defaults.removeObject(forKey: StreamSession.lastRemoteRendererProfileKey)
            }
        }
        AppSettingsStore.defaults.removeObject(forKey: StreamSession.lastRemoteRendererProfileKey)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setSelectedRenderer(nil)
        session.lan.mergeRenderers([withUDN, other], localDevice: nil)
        #expect(session.lan.selectedRenderer == nil)
        session.lan.setOutputModeState(.localDAC)
        session.output.setOutputMode(.remoteRenderer)
        #expect(session.lan.selectedRenderer == nil)
        session.lan.setSelectedRenderer(withUDN)
        #expect(session.output.rendererConnectionManagerURL()?.absoluteString == cmA.absoluteString)
        let noCMControl = try #require(URL(string: "http://192.168.1.50:49152/AVTransport/ctrl"))
        let noCM = DLNARenderer(
            name: "No CM",
            location: urlA,
            controlURL: noCMControl,
            connectionManagerURL: nil,
            udn: "UUID:NO-CM"
        )
        session.lan.setSelectedRenderer(noCM)
        #expect(session.output.rendererConnectionManagerURL() == nil)

        let hiRes = StreamFormat(sampleRate: 768_000, bitDepth: 32, channels: 2)
        let streamURL = try #require(URL(string: "http://192.168.1.10:9000/stream.pcm"))
        let didl = HTTPStreamBody.lpcm.didlLite(
            streamURL: streamURL,
            format: hiRes,
            title: "Tom & Jerry <3",
            artist: "A \"B\" 'C'"
        )
        #expect(didl.contains("&amp;"))
        #expect(didl.contains("&lt;3"))
        #expect(didl.contains("768000"))
    }

    struct RemoteRendererIdentityCase: Sendable {
        let name: String
        let location: String
        let udn: String?
        let originalName: String
        let originalLocation: String
        let originalUDN: String?
        let key: String
        let matchesNoUDN: Bool
        let matchesRemote: Bool
        let sameBox: Bool
    }

    @Test(arguments: [
        RemoteRendererIdentityCase(
            name: "DAC & Amp", location: "http://192.168.1.50:8080/desc.xml", udn: nil,
            originalName: "DAC & Amp", originalLocation: "http://192.168.1.50:49152/desc.xml", originalUDN: nil,
            key: "host:192.168.1.50:49152|name:dac & amp",
            matchesNoUDN: true, matchesRemote: true, sameBox: true
        ),
        RemoteRendererIdentityCase(
            name: "DAC & Amp", location: "http://192.168.1.50:49152/desc.xml", udn: nil,
            originalName: "DAC & Amp", originalLocation: "http://192.168.1.50:49152/desc.xml", originalUDN: nil,
            key: "host:192.168.1.50:49152|name:dac & amp",
            matchesNoUDN: true, matchesRemote: true, sameBox: true
        ),
        RemoteRendererIdentityCase(
            name: "DAC & Amp", location: "http://192.168.1.51:49152/desc.xml", udn: nil,
            originalName: "DAC & Amp", originalLocation: "http://192.168.1.50:49152/desc.xml", originalUDN: nil,
            key: "host:192.168.1.50:49152|name:dac & amp",
            matchesNoUDN: false, matchesRemote: false, sameBox: false
        ),
        RemoteRendererIdentityCase(
            name: "Kitchen", location: "http://192.168.1.50:8080/desc.xml", udn: nil,
            originalName: "DAC & Amp", originalLocation: "http://192.168.1.50:49152/desc.xml", originalUDN: nil,
            key: "host:192.168.1.50:49152|name:dac & amp",
            matchesNoUDN: false, matchesRemote: false, sameBox: false
        ),
        RemoteRendererIdentityCase(
            name: "DAC & Amp", location: "http://192.168.1.5:49152/desc.xml", udn: nil,
            originalName: "DAC & Amp", originalLocation: "http://192.168.1.50:49152/desc.xml", originalUDN: nil,
            key: "host:192.168.1.50:49152|name:dac & amp",
            matchesNoUDN: false, matchesRemote: false, sameBox: false
        ),
        RemoteRendererIdentityCase(
            name: "Living Room", location: "http://192.168.1.50:8080/desc.xml", udn: "UUID:ABC-123",
            originalName: "Living Room", originalLocation: "http://192.168.1.50:49152/desc.xml", originalUDN: "uuid:abc-123",
            key: "udn:abc-123",
            matchesNoUDN: false, matchesRemote: true, sameBox: true
        ),
        RemoteRendererIdentityCase(
            name: "Living Room", location: "http://192.168.1.50:8080/desc.xml", udn: "UUID:ABC-123",
            originalName: "Living Room", originalLocation: "http://192.168.1.50:49152/desc.xml", originalUDN: "UUID:ABC-123",
            key: "host:192.168.1.50:49152|name:living room",
            matchesNoUDN: false, matchesRemote: false, sameBox: true
        ),
        RemoteRendererIdentityCase(
            name: "DAC & Amp", location: "http://192.168.1.50:8080/desc.xml", udn: "",
            originalName: "DAC & Amp", originalLocation: "http://192.168.1.50:49152/desc.xml", originalUDN: nil,
            key: "host:192.168.1.50:49152|name:dac & amp",
            matchesNoUDN: true, matchesRemote: true, sameBox: true
        ),
        RemoteRendererIdentityCase(
            name: "DAC & Amp", location: "http://[fe80::1]:8080/desc.xml", udn: nil,
            originalName: "DAC & Amp", originalLocation: "http://[fe80::1]:49152/desc.xml", originalUDN: nil,
            key: "host:fe80::1:49152|name:dac & amp",
            matchesNoUDN: true, matchesRemote: true, sameBox: true
        ),
    ])
    func remoteRendererIdentityMatchesEveryStoredKeyShape(_ c: RemoteRendererIdentityCase) throws {
        let renderer = try DLNARenderer(
            name: c.name,
            location: #require(URL(string: c.location)),
            controlURL: URL(string: "http://192.168.1.50:49152/AVT"),
            connectionManagerURL: nil,
            udn: c.udn
        )
        let original = try DLNARenderer(
            name: c.originalName,
            location: #require(URL(string: c.originalLocation)),
            controlURL: URL(string: "http://192.168.1.50:49152/AVT"),
            connectionManagerURL: nil,
            udn: c.originalUDN
        )
        #expect(renderer.matchesNoUDNProfileKey(c.key) == c.matchesNoUDN)
        #expect(renderer.matchesRemoteProfileKey(c.key) == c.matchesRemote)
        #expect(renderer.sameRemoteBox(as: original) == c.sameBox)
    }

    struct RemoteRendererRematchCase: Sendable {
        let live: Bool
        let streaming: Bool
        let selectNoUDN: Bool
        let discovered: String
        let wantOtherPort: Bool
        let keepSawGet: Bool
        let keepCeiling: Bool
    }

    @Test(arguments: [
        RemoteRendererRematchCase(
            live: true, streaming: false, selectNoUDN: true, discovered: "otherPort",
            wantOtherPort: true, keepSawGet: true, keepCeiling: true
        ),
        RemoteRendererRematchCase(
            live: true, streaming: true, selectNoUDN: true, discovered: "bothPorts",
            wantOtherPort: true, keepSawGet: true, keepCeiling: true
        ),
        RemoteRendererRematchCase(
            live: false, streaming: false, selectNoUDN: true, discovered: "otherPort",
            wantOtherPort: true, keepSawGet: true, keepCeiling: true
        ),
        RemoteRendererRematchCase(
            live: true, streaming: false, selectNoUDN: false, discovered: "udnMoved",
            wantOtherPort: true, keepSawGet: true, keepCeiling: true
        ),
        RemoteRendererRematchCase(
            live: true, streaming: false, selectNoUDN: true, discovered: "otherHost",
            wantOtherPort: false, keepSawGet: false, keepCeiling: false
        ),
        RemoteRendererRematchCase(
            live: true, streaming: true, selectNoUDN: true, discovered: "empty",
            wantOtherPort: false, keepSawGet: true, keepCeiling: true
        ),
        RemoteRendererRematchCase(
            live: false, streaming: false, selectNoUDN: true, discovered: "empty",
            wantOtherPort: false, keepSawGet: false, keepCeiling: false
        ),
    ])
    @MainActor
    func remoteRendererRematchCoversPortHostAndEmptyDiscovery(_ c: RemoteRendererRematchCase) throws {
        let session = c.live ? StreamSession(liveRuntimeWithoutHAL: true) : StreamSession()
        let urlA = try #require(URL(string: "http://192.168.1.50:49152/desc.xml"))
        let ctrlA = URL(string: "http://192.168.1.50:49152/AVT")
        let withUDN = DLNARenderer(
            name: "Living Room", location: urlA, controlURL: ctrlA, connectionManagerURL: nil, udn: "UUID:ABC-123"
        )
        let movedUDN = try DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:8080/desc.xml")),
            controlURL: ctrlA,
            connectionManagerURL: nil,
            udn: "UUID:ABC-123"
        )
        let noUDN = DLNARenderer(name: "DAC & Amp", location: urlA, controlURL: ctrlA, connectionManagerURL: nil)
        let noUDNOtherPort = try DLNARenderer(
            name: "DAC & Amp",
            location: #require(URL(string: "http://192.168.1.50:8080/desc.xml")),
            controlURL: ctrlA,
            connectionManagerURL: nil
        )
        let otherHost = try DLNARenderer(
            name: "DAC & Amp",
            location: #require(URL(string: "http://192.168.1.51:49152/desc.xml")),
            controlURL: URL(string: "http://192.168.1.51:49152/AVT"),
            connectionManagerURL: nil
        )
        let selected = c.selectNoUDN ? noUDN : withUDN
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.mergeRenderers([selected], localDevice: nil)
        session.lan.setSelectedRenderer(selected)
        _ = session.lan.ensureRemoteRendererProfile(selected)
        session.lan.updateSelectedRemoteRendererProfile {
            $0.maxRate = 192_000
            $0.maxDepth = 24
        }
        session.output.setRemoteHTTPSawGet(true)
        session.setIsStreaming(c.streaming)
        let discovered: [DLNARenderer] = switch c.discovered {
        case "otherPort": [noUDNOtherPort]
        case "bothPorts": [noUDN, noUDNOtherPort]
        case "udnMoved": [movedUDN]
        case "otherHost": [otherHost]
        default: []
        }
        session.lan.mergeRenderers(discovered, localDevice: nil)
        if c.discovered == "empty" {
            #expect((session.lan.selectedRenderer != nil) == (c.live && c.streaming))
        } else if c.wantOtherPort {
            #expect(session.lan.selectedRenderer?.location.port == 8_080)
        } else {
            #expect(session.lan.selectedRenderer == nil)
        }
        #expect(session.output.remoteHTTPSawGet == c.keepSawGet)
        if c.keepCeiling {
            #expect(session.lan.ceilingForSelectedRemoteRenderer()?.maxRate == 192_000)
            #expect(session.lan.ceilingForSelectedRemoteRenderer()?.maxDepth == 24)
        } else if session.lan.selectedRenderer == nil {
            #expect(session.lan.ceilingForSelectedRemoteRenderer() == nil)
        }
    }

    struct RemoteRendererStoredPickCase: Sendable {
        let stored: String?
        let discoveredNoUDNOtherPort: Bool
        let wantName: String?
    }

    @Test(arguments: [
        RemoteRendererStoredPickCase(
            stored: "host:192.168.1.50:49152|name:dac & amp",
            discoveredNoUDNOtherPort: true,
            wantName: "DAC & Amp"
        ),
        RemoteRendererStoredPickCase(stored: "udn:abc-123", discoveredNoUDNOtherPort: false, wantName: "Living Room"),
        RemoteRendererStoredPickCase(stored: "udn:missing", discoveredNoUDNOtherPort: true, wantName: nil),
        RemoteRendererStoredPickCase(stored: nil, discoveredNoUDNOtherPort: true, wantName: nil),
        RemoteRendererStoredPickCase(
            stored: "host:192.168.1.51:49152|name:dac & amp",
            discoveredNoUDNOtherPort: true,
            wantName: nil
        ),
    ])
    @MainActor
    func setOutputModeRestoresEveryStoredRemoteKeyShape(_ c: RemoteRendererStoredPickCase) throws {
        let session = StreamSession()
        let urlA = try #require(URL(string: "http://192.168.1.50:49152/desc.xml"))
        let withUDN = DLNARenderer(
            name: "Living Room",
            location: urlA,
            controlURL: URL(string: "http://192.168.1.50:49152/AVT"),
            connectionManagerURL: nil,
            udn: "UUID:ABC-123"
        )
        let noUDNOtherPort = try DLNARenderer(
            name: "DAC & Amp",
            location: #require(URL(string: "http://192.168.1.50:8080/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:8080/AVT"),
            connectionManagerURL: nil
        )
        session.lan.mergeRenderers(c.discoveredNoUDNOtherPort ? [noUDNOtherPort, withUDN] : [withUDN], localDevice: nil)
        let previous = AppSettingsStore.defaults.string(forKey: StreamSession.lastRemoteRendererProfileKey)
        defer {
            if let previous {
                AppSettingsStore.defaults.set(previous, forKey: StreamSession.lastRemoteRendererProfileKey)
            } else {
                AppSettingsStore.defaults.removeObject(forKey: StreamSession.lastRemoteRendererProfileKey)
            }
        }
        if let stored = c.stored {
            AppSettingsStore.defaults.set(stored, forKey: StreamSession.lastRemoteRendererProfileKey)
        } else {
            AppSettingsStore.defaults.removeObject(forKey: StreamSession.lastRemoteRendererProfileKey)
        }
        session.lan.setOutputModeState(.localDAC)
        session.output.setOutputMode(.remoteRenderer)
        #expect(session.lan.selectedRenderer?.name == c.wantName)
    }

    @Test func tinyHTTPServerPortReflectsNativeEnsure() {
        let server = TinyHTTPServer(label: "com.quantap.test.native.ensure")
        defer { server.stop() }
        #expect(server.port == 0)
        quantap_http_tcp_server_set_bind_address(server.serverRaw, "127.0.0.1")
        let started = quantap_http_tcp_server_ensure(server.serverRaw, 0)
        #expect(started != 0)
        #expect(server.port == started)
        quantap_http_tcp_server_stop(server.serverRaw)
        #expect(server.port == 0)
    }

    @Test func readHTTPPumpPreserves24BitSamplesWhenRingFormatIsStale16Bit() {
        let ring = PCMRingBuffer()
        ring.reset(to: StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2))
        ring.setMode(.live)
        // The sink repack reads through thread-local scratch that the HTTP pump thread pre-sizes.
        quantap_pcm_ring_sink_scratch_reserve(quantap_pcm_ring_sink_scratch_arm_bytes())
        // Drain one silent read to clear the reset discontinuity ramp before checking bit-exact words.
        let prime = [UInt8](repeating: 0, count: 8)
        prime.withUnsafeBytes { raw in ring.write(bytes: raw.baseAddress!, length: raw.count) }
        var discard = [UInt8](repeating: 0, count: 6)
        _ = discard.withUnsafeMutableBytes { buf in
            ring.readHTTPPump(into: buf.baseAddress!, maxLength: buf.count, contentBytesPerFrame: 6, ringBytesPerFrame: 8)
        }
        // Two 8-byte stereo frames: 24-bit left-justified in 32-bit LE words with non-zero low 8 bits.
        let words: [UInt32] = [0x4CCC_C100, 0x1234_5600, 0x8000_0100, 0x7FFF_FF00]
        var input = Data()
        for w in words {
            var le = w.littleEndian
            withUnsafeBytes(of: &le) { input.append(contentsOf: $0) }
        }
        input.withUnsafeBytes { raw in
            ring.write(bytes: raw.baseAddress!, length: raw.count)
        }
        var out = [UInt8](repeating: 0, count: 12)
        let got = out.withUnsafeMutableBytes { buf in
            ring.readHTTPPump(
                into: buf.baseAddress!,
                maxLength: buf.count,
                contentBytesPerFrame: 6,
                ringBytesPerFrame: 8
            )
        }
        #expect(got == 12)
        #expect(out == [
            0xC1, 0xCC, 0x4C, 0x56, 0x34, 0x12,
            0x01, 0x00, 0x80, 0xFF, 0xFF, 0x7F,
        ])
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
