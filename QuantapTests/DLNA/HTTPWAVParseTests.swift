@testable import Quantap
import XCTest

/// HTTP request parse + WAV unwrap. TinyHTTPServer / sockets stay not-CI.
final class HTTPWAVParseTests: XCTestCase {
    let fallback = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 24, channels: 2)

    func testParseNilWithoutHeaderEndShortBodyAndBareRequestLine() {
        XCTAssertNil(HTTPRequest.parse(Data()))
        XCTAssertNil(HTTPRequest.parse(Data("GET /stream.wav HTTP/1.1\r\nHost: x".utf8)))
        XCTAssertNil(HTTPRequest.parse(Data("GET /stream.wav HTTP/1.1\n\n".utf8)))
        XCTAssertNil(HTTPRequest.parse(Data("\r\n\r\n".utf8)))
        XCTAssertNil(HTTPRequest.parse(Data("GET\r\n\r\n".utf8)))
        var badUTF8 = Data("GET /x HTTP/1.1\r\nX-Bin: ".utf8)
        badUTF8.append(contentsOf: [0xFF, 0xFE])
        badUTF8.append(contentsOf: Data("\r\n\r\n".utf8))
        XCTAssertNil(HTTPRequest.parse(badUTF8))

        let short = http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "8"], body: Data("abcd".utf8))
        XCTAssertNil(HTTPRequest.parse(short))
    }

    func testParseStripsQueryUppercasesMethodAndTruncatesBody() {
        let get = HTTPRequest.parse(http("get /stream.wav?x=1&y=2 HTTP/1.1"))
        XCTAssertEqual(get?.method, .get)
        XCTAssertEqual(get?.path, "/stream.wav")
        XCTAssertEqual(get?.body, Data())
        XCTAssertEqual(get?.action, UPnPSOAPAction.none)

        let twoToken = HTTPRequest.parse(http("POST /AVTransport/control"))
        XCTAssertEqual(twoToken?.method, .post)
        XCTAssertEqual(twoToken?.path, "/AVTransport/control")

        let skipColon = http("POST /ctrl HTTP/1.1", extraLines: ["not-a-header", "Content-Length: 4"], body: Data("ABCDXXXX".utf8))
        let parsed = HTTPRequest.parse(skipColon)
        XCTAssertEqual(parsed?.headers["content-length"], "4")
        XCTAssertEqual(String(data: parsed?.body ?? Data(), encoding: .utf8), "ABCD")
        XCTAssertNil(parsed?.headers["not-a-header"])

        let junkLen = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "nope"], body: Data("xx".utf8)))
        XCTAssertNil(junkLen, "a content-length that is not an integer is rejected")

        let zero = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "0"], body: Data("xx".utf8)))
        XCTAssertEqual(zero?.body, Data())
    }

    func testActionPrefersSOAPActionHashThenBareThenBodyTag() {
        let hashed = HTTPRequest.parse(
            http(
                "POST /AVTransport/control HTTP/1.1",
                headers: [
                    "SOAPACTION": "\"urn:schemas-upnp-org:service:AVTransport:1#Pause\"",
                ]
            )
        )
        XCTAssertEqual(hashed?.action, .pause)

        let unquoted = HTTPRequest.parse(
            http(
                "POST /AVTransport/control HTTP/1.1",
                headers: ["SOAPAction": "urn:schemas-upnp-org:service:AVTransport:1#Stop"]
            )
        )
        XCTAssertEqual(unquoted?.action, .stop)

        let bare = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["SOAPAction": "\"GetProtocolInfo\""]))
        XCTAssertEqual(bare?.action, .getProtocolInfo)

        let emptyHash = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["SOAPAction": "urn:#"]))
        XCTAssertEqual(emptyHash?.action, UPnPSOAPAction.none)

        let body = Data("<s:Body><u:Play xmlns:u=\"urn:x\"></u:Play></s:Body>".utf8)
        let fromBody = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "\(body.count)"], body: body))
        XCTAssertEqual(fromBody?.action, .play)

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
        XCTAssertEqual(soapWins?.action, .setAVTransportURI)

        let noTag = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "5"], body: Data("<xml>".utf8)))
        XCTAssertEqual(noTag?.action, UPnPSOAPAction.none)

        let lastHash = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["SOAPAction": "urn:x#Play#extra"]))
        XCTAssertEqual(lastHash?.action, .other("extra"))

        let emptySOAP = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["SOAPAction": ""]))
        XCTAssertEqual(emptySOAP?.action, UPnPSOAPAction.none)

        let upperBody = Data("<s:Body><U:Stop></U:Stop></s:Body>".utf8)
        let fromUpper = HTTPRequest.parse(
            http(
                "POST /ctrl HTTP/1.1",
                headers: ["Content-Length": "\(upperBody.count)"],
                body: upperBody
            )
        )
        XCTAssertEqual(fromUpper?.action, .stop)
    }

    func testParseMissingLengthDuplicateHeadersAndBareQuery() {
        let leftover = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", extraLines: ["Host: x"], body: Data("LEFT".utf8)))
        XCTAssertEqual(leftover?.body, Data())
        XCTAssertEqual(leftover?.path, "/ctrl")

        let queryOnly = HTTPRequest.parse(http("GET /stream.wav? HTTP/1.1"))
        XCTAssertEqual(queryOnly?.path, "/stream.wav")

        let dup = http("GET /x HTTP/1.1", extraLines: ["SOAPAction: first", "SOAPAction: urn:x#Second"])
        XCTAssertEqual(HTTPRequest.parse(dup)?.action, .other("Second"))

        let emptyHeader = HTTPRequest.parse(http("GET /x HTTP/1.1", extraLines: ["X-Empty:"]))
        XCTAssertEqual(emptyHeader?.headers["x-empty"], "")
    }

    func testHTTPStreamPaceSwiftWrapperForwardsC() {
        // quantap_http_pace_* guards: native-cpp-tests (HTTPStreamMathPolicyTests).
        XCTAssertEqual(HTTPStreamPace.lanLeadSeconds, quantap_http_pace_lan_lead_seconds())
        XCTAssertEqual(HTTPStreamPace.loopbackLeadSeconds, quantap_http_pace_loopback_lead_seconds())
        let bps = 176_400.0
        XCTAssertEqual(
            HTTPStreamPace.allowedBytes(
                elapsed: 1,
                bytesPerSecond: bps,
                alreadySent: 0,
                leadSeconds: 0
            ),
            Int(quantap_http_pace_allowed_bytes(1, bps, 0, 0))
        )
    }

    @MainActor
    func testLocalRendererOnlyPullsFromTheSessionPCMServerPort() {
        let bare = LocalMediaRenderer()
        XCTAssertEqual(bare.streamPort(), 0)
        bare.streamPort = { 9 }
        XCTAssertEqual(bare.streamPort(), 9)

        let session = StreamSession(preview: .idle)
        defer {
            session.http.stop()
            session.isStreaming = false
        }
        XCTAssertEqual(session.localRenderer.streamPort(), session.http.port)
    }

    func testParseRootPathNegativeLengthAndSOAPWhitespace() {
        XCTAssertEqual(HTTPRequest.parse(http("GET / HTTP/1.1"))?.path, "/")
        XCTAssertEqual(HTTPRequest.parse(http("patch /x HTTP/1.1"))?.method, .other("PATCH"))
        let negative = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["Content-Length": "-1"], body: Data("xx".utf8)))
        XCTAssertNil(negative, "a negative content-length is rejected")
        let spaces = HTTPRequest.parse(http("POST /ctrl HTTP/1.1", headers: ["SOAPAction": "   "]))
        XCTAssertEqual(spaces?.action, UPnPSOAPAction.none)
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
        XCTAssertEqual(emptyHeaderWins?.action, UPnPSOAPAction.none, "empty SOAPAction still wins over a u: body tag")
    }

    func testFFICallbackOwnersTearDownCleanlyWithPendingQueueWork() {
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
        XCTAssertNil(weakServer)
        XCTAssertNil(weakRenderer)
        XCTAssertNil(weakAdvertiser)
        XCTAssertNil(weakBrowser)
        XCTAssertNil(weakPump)
        XCTAssertNil(weakWatcher)
    }

    // The resumable terminator search finds exactly the range a from-zero
    // `range(of:)` finds, for every way a head can be cut across reads
    // including a CRLFCRLF split 1 / 2 / 3 bytes from a read boundary and
    // near-misses (`\r\n\r\r\n`) that must not be taken for a terminator.
}
