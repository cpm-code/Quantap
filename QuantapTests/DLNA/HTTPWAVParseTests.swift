@testable import Quantap
import Testing

/// HTTP request parse + WAV unwrap. TinyHTTPServer / sockets stay not-CI.
struct HTTPWAVParseTests {
    let fallback = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 24, channels: 2)

    @Test func parseNilWithoutHeaderEndShortBodyAndBareRequestLine() {
        #expect(HTTPRequest.parse(Data()) == nil)
        #expect(HTTPRequest.parse(Data("GET /stream.wav HTTP/1.1\r\nHost: x".utf8)) == nil)
        #expect(HTTPRequest.parse(Data("GET /stream.wav HTTP/1.1\n\n".utf8)) == nil)
        #expect(HTTPRequest.parse(Data("\r\n\r\n".utf8)) == nil)
        #expect(HTTPRequest.parse(Data("GET\r\n\r\n".utf8)) == nil)
        var badUTF8 = Data("GET /x HTTP/1.1\r\nX-Bin: ".utf8)
        badUTF8.append(contentsOf: [0xFF, 0xFE])
        badUTF8.append(contentsOf: Data("\r\n\r\n".utf8))
        #expect(HTTPRequest.parse(badUTF8) == nil)

        let short = http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "8"], body: Data("abcd".utf8))
        #expect(HTTPRequest.parse(short) == nil)
    }

    @Test func parseStripsQueryUppercasesMethodAndTruncatesBody() {
        let get = HTTPRequest.parse(http("get /stream.wav?x=1&y=2 HTTP/1.1"))
        #expect(get?.method == .get)
        #expect(get?.path == "/stream.wav")
        #expect(get?.body == Data())
        #expect(get?.action == UPnPSOAPAction.none)

        let twoToken = HTTPRequest.parse(http("POST /AVTransport/control"))
        #expect(twoToken?.method == .post)
        #expect(twoToken?.path == "/AVTransport/control")

        let skipColon = http("POST /ctrl HTTP/1.1", extraLines: ["not-a-header", "Content-Length: 4"], body: Data("ABCDXXXX".utf8))
        let parsed = HTTPRequest.parse(skipColon)
        #expect(parsed?.headers["content-length"] == "4")
        #expect(String(data: parsed?.body ?? Data(), encoding: .utf8) == "ABCD")
        #expect(parsed?.headers["not-a-header"] == nil)

        let junkLen = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "nope"], body: Data("xx".utf8)))
        #expect(junkLen == nil, "a content-length that is not an integer is rejected")

        let zero = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "0"], body: Data("xx".utf8)))
        #expect(zero?.body == Data())
    }

    @Test func actionPrefersSOAPActionHashThenBareThenBodyTag() {
        let hashed = HTTPRequest.parse(
            http(
                "POST /AVTransport/control HTTP/1.1",
                headers: [
                    "SOAPACTION": "\"urn:schemas-upnp-org:service:AVTransport:1#Pause\"",
                ]
            )
        )
        #expect(hashed?.action == .pause)

        let unquoted = HTTPRequest.parse(
            http(
                "POST /AVTransport/control HTTP/1.1",
                headers: ["SOAPAction": "urn:schemas-upnp-org:service:AVTransport:1#Stop"]
            )
        )
        #expect(unquoted?.action == .stop)

        let bare = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["SOAPAction": "\"GetProtocolInfo\""]))
        #expect(bare?.action == .getProtocolInfo)

        let emptyHash = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["SOAPAction": "urn:#"]))
        #expect(emptyHash?.action == UPnPSOAPAction.none)

        let body = Data("<s:Body><u:Play xmlns:u=\"urn:x\"></u:Play></s:Body>".utf8)
        let fromBody = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "\(body.count)"], body: body))
        #expect(fromBody?.action == .play)

        let soapWins = HTTPRequest.parse(
            http(
                "POST /ctrl HTTP/1.1",
                headers: [
                    "SOAPAction": "\"urn:x#SetAVTransportURI\"",
                    "Content-Length": "\(body.count)",
                ],
                body: body
            )
        )
        #expect(soapWins?.action == .setAVTransportURI)

        let noTag = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "5"], body: Data("<xml>".utf8)))
        #expect(noTag?.action == UPnPSOAPAction.none)

        let lastHash = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["SOAPAction": "urn:x#Play#extra"]))
        #expect(lastHash?.action == .other("extra"))

        let emptySOAP = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["SOAPAction": ""]))
        #expect(emptySOAP?.action == UPnPSOAPAction.none)

        let upperBody = Data("<s:Body><U:Stop></U:Stop></s:Body>".utf8)
        let fromUpper = HTTPRequest.parse(
            http(
                "POST /ctrl HTTP/1.1",
                headers: ["Content-Length": "\(upperBody.count)"],
                body: upperBody
            )
        )
        #expect(fromUpper?.action == .stop)
    }

    @Test func parseMissingLengthDuplicateHeadersAndBareQuery() {
        let leftover = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", extraLines: ["Host: x"], body: Data("LEFT".utf8)))
        #expect(leftover?.body == Data())
        #expect(leftover?.path == "/ctrl")

        let queryOnly = HTTPRequest.parse(http("GET /stream.wav? HTTP/1.1"))
        #expect(queryOnly?.path == "/stream.wav")

        let dup = http("GET /x HTTP/1.1", extraLines: ["SOAPAction: first", "SOAPAction: urn:x#Second"])
        #expect(HTTPRequest.parse(dup)?.action == .other("Second"))

        let emptyHeader = HTTPRequest.parse(http("GET /x HTTP/1.1", extraLines: ["X-Empty:"]))
        #expect(emptyHeader?.headers["x-empty"] == "")
    }

    @Test func hTTPStreamPaceSwiftWrapperForwardsC() {
        // quantap_http_pace_* guards: native-cpp-tests (HTTPStreamMathPolicyTests).
        #expect(HTTPStreamPace.lanLeadSeconds == quantap_http_pace_lan_lead_seconds())
        #expect(HTTPStreamPace.loopbackLeadSeconds == quantap_http_pace_loopback_lead_seconds())
        let bps = 176_400.0
        #expect(HTTPStreamPace.allowedBytes(
            elapsed: 1,
            bytesPerSecond: bps,
            alreadySent: 0,
            leadSeconds: 0
        ) == Int(quantap_http_pace_allowed_bytes(1, bps, 0, 0)))
    }

    @MainActor
    @Test func localRendererOnlyPullsFromTheSessionPCMServerPort() {
        let bare = LocalMediaRenderer()
        #expect(bare.streamPort() == 0)
        bare.streamPort = { 9 }
        #expect(bare.streamPort() == 9)

        let session = StreamSession(preview: .idle)
        defer {
            session.http.stop()
            session.isStreaming = false
        }
        #expect(session.localRenderer.streamPort() == session.http.port)
    }

    @Test func parseRootPathNegativeLengthAndSOAPWhitespace() {
        #expect(HTTPRequest.parse(http("GET / HTTP/1.1"))?.path == "/")
        #expect(HTTPRequest.parse(http("patch /x HTTP/1.1"))?.method == .other("PATCH"))
        let negative = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "-1"], body: Data("xx".utf8)))
        #expect(negative == nil, "a negative content-length is rejected")
        let spaces = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["SOAPAction": "   "]))
        #expect(spaces?.action == UPnPSOAPAction.none)
        let play = Data("<s:Body><u:Play xmlns:u=\"urn:x\"></u:Play></s:Body>".utf8)
        let emptyHeaderWins = HTTPRequest.parse(
            http(
                "POST /ctrl HTTP/1.1",
                headers: [
                    "SOAPAction": "",
                    "Content-Length": "\(play.count)",
                ],
                body: play
            )
        )
        #expect(emptyHeaderWins?.action == UPnPSOAPAction.none, "empty SOAPAction still wins over a u: body tag")
    }

    @Test func fFICallbackOwnersTearDownCleanlyWithPendingQueueWork() {
        weak var weakServer: PCMHTTPServer?
        weak var weakRenderer: LocalMediaRenderer?
        weak var weakAdvertiser: SSDPAdvertiser?
        weak var weakBrowser: SSDPBrowser?
        weak var weakPump: VUMeterPump?
        weak var weakWatcher: HALDeviceWatcher?
        do {
            let ring = PCMRingBuffer(capacitySeconds: 0.25, format: fallback)
            let server = PCMHTTPServer(buffer: ring, format: fallback)
            server.adoptFormat(fallback, sinkContentBits: 24)
            weakServer = server

            let renderer = LocalMediaRenderer()
            renderer.hogAssociatedDAC(format: fallback)
            renderer.cancelPull()
            weakRenderer = renderer

            let advertiser = SSDPAdvertiser()
            advertiser.setServer(location: URL(string: "http://127.0.0.1:8080/description.xml"))
            advertiser.setRenderer(location: nil)
            weakAdvertiser = advertiser

            let browser = SSDPBrowser()
            let packet = Data("NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n\r\n".utf8)
            browser.ingestPacket(packet, sourceHost: "127.0.0.1")
            weakBrowser = browser

            let pump = VUMeterPump(captureRing: ring, playRing: renderer.playRing, store: VUMeterStore())
            pump.start()
            pump.setSpectrumEnable(.on)
            weakPump = pump

            let watcher = HALDeviceWatcher()
            watcher.start()
            watcher.stop()
            weakWatcher = watcher
        }
        #expect(weakServer == nil)
        #expect(weakRenderer == nil)
        #expect(weakAdvertiser == nil)
        #expect(weakBrowser == nil)
        #expect(weakPump == nil)
        #expect(weakWatcher == nil)
    }

    // The resumable terminator search finds exactly the range a from-zero
    // `range(of:)` finds, for every way a head can be cut across reads
    // including a CRLFCRLF split 1 / 2 / 3 bytes from a read boundary and
    // near-misses (`\r\n\r\r\n`) that must not be taken for a terminator.
}
