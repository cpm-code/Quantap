import Darwin
@testable import Quantap
import Testing

extension UPnPDiscoveryTests {
    @Test func namedAdapterDoesNotFallBackToOtherNICs() {
        let wifi = LANIPv4Interface(name: "en0", ip: "192.168.86.12", inAddr: 0)
        let usb = LANIPv4Interface(name: "en8", ip: "192.168.2.10", inAddr: 0)
        let nics = [wifi, usb]
        #expect(LANAddress.activeInterfaces(preferring: nil, from: nics).map(\.name) == ["en0", "en8"])
        #expect(LANAddress.activeInterfaces(preferring: "en8", from: nics).map(\.ip) == ["192.168.2.10"])
        #expect(LANAddress.activeInterfaces(preferring: "en9", from: nics).isEmpty)
    }

    @Test func lANAdapterSystemImageFromTypeAndDisplayName() {
        #expect(LANAddress.systemImage(bsd: "en0", interfaceType: "IEEE80211", displayName: "Wi-Fi") == "wifi")
        #expect(LANAddress.systemImage(bsd: "en8", interfaceType: "Ethernet", displayName: "USB 10/100/1000 LAN") == "cable.connector")
        #expect(LANAddress.systemImage(bsd: "en0", interfaceType: nil, displayName: "Wi-Fi") == "wifi")
        #expect(LANAddress.systemImage(bsd: "bridge0", interfaceType: nil, displayName: "Thunderbolt Bridge") == "cable.connector")
        #expect(LANAddress.systemImage(bsd: "utun0", interfaceType: nil, displayName: "utun0") == "network")
    }

    @Test func preferredBSDNameTrimsEmptyAndPickerLabel() {
        LANAddress.preferredBSDName = "  "
        #expect(LANAddress.preferredBSDName == nil)
        LANAddress.preferredBSDName = "en8"
        #expect(LANAddress.preferredBSDName == "en8")
        LANAddress.preferredBSDName = ""
        #expect(LANAddress.preferredBSDName == nil)
        #expect(LANAddress.ipv4(preferring: "") == LANAddress.ipv4(preferring: nil))
        #expect(LANAddress.activeInterfaces(preferring: "", from: [
            LANIPv4Interface(name: "en0", ip: "10.0.0.1", inAddr: 0),
        ]).map(\.name) == ["en0"])
        let nic = LANIPv4Interface(name: "en99fake", ip: "10.0.0.8", inAddr: 0)
        #expect(nic.id == "en99fake|10.0.0.8")
        #expect(LANAddress.ipv4(preferring: "en9999notreal") == "127.0.0.1")
        let pretty = LANAddress.displayName(bsd: nic.name)
        if pretty == nic.name {
            #expect(nic.pickerLabel == "en99fake · 10.0.0.8")
        } else {
            #expect(nic.pickerLabel == "\(pretty) (en99fake · 10.0.0.8)")
        }
        #expect(LANAddress.systemImage(bsd: "en0", interfaceType: nil, displayName: "USB WLAN") == "wifi")
        #expect(LANAddress.systemImage(bsd: "en8", interfaceType: nil, displayName: "USB dongle") == "cable.connector")
        #expect(LANAddress.systemImage(bsd: "en8", interfaceType: nil, displayName: "Ethernet") == "cable.connector")
    }

    @Test func sOAPErrorDeviceDescriptionAndParseRendererHoles() throws {
        #expect(UPnPSOAP.SOAPError.http(500).errorDescription == "UPnP SOAP HTTP 500")
        #expect(UPnPSOAP.SOAPError.unreadable.errorDescription == "UPnP SOAP reply was unreadable")
        #expect(UPnPSOAP.SOAPError.fault(0).errorDescription == "UPnP SOAP fault")
        #expect(UPnPSOAP.SOAPError.fault(701).errorDescription == "UPnP SOAP fault 701")
        #expect(SSDPBrowser.udnKey("uuid:ABCD::urn:schemas-upnp-org:device:MediaRenderer:1") == "abcd")
        #expect(SSDPBrowser.udnKey("uuid:abcd") == "abcd")
        #expect(UPnPIdentity.manufacturer == "Quantap")
        #expect(UPnPSOAPAction.tag("<InstanceID/>", "InstanceID") == "")
        #expect(UPnPSOAPAction.tag("<s:Body><u:></u:></s:Body>", prefix: "u:") == nil)
        #expect(UPnPSOAPAction.tag("<s:Body><u:Play/></s:Body>", prefix: "u:") == "Play")
        #expect(UPnPSOAPAction.element("Play is not a tag", localName: "Play") == nil)
        #expect(UPnPSOAPAction.element("<Play>open", localName: "Play") == nil)

        let location = try #require(URL(string: "http://192.168.1.9:9000/desc.xml"))
        #expect(UPnPDevice.parseRenderer(xml: "<root>MediaServer</root>", location: location) == nil)
        #expect(UPnPDevice.parseRenderer(
            xml: """
            <deviceType>MediaRenderer</deviceType>
            <friendlyName>Box</friendlyName>
            <service><serviceType>RenderingControl</serviceType><controlURL>/rc</controlURL></service>
            """,
            location: location
        ) == nil)
        let nameless = UPnPDevice.parseRenderer(
            xml: """
            <deviceType>MediaRenderer</deviceType>
            <service>
              <serviceType>AVTransport</serviceType>
              <controlURL>/AVTransport/ctrl</controlURL>
            </service>
            """,
            location: location
        )
        #expect(nameless?.name == "192.168.1.9")
        #expect(nameless?.connectionManagerURL == nil)
        #expect(nameless?.renderingControlURL == nil)
        #expect(nameless?.controlURL?.path == "/AVTransport/ctrl")

        #expect(UPnPDevice.parseRenderer(
            xml: "MediaRenderer \(UPnPIdentity.rendererUUID)",
            location: location
        ) == nil, "own renderer UUID is not a LAN box")
        #expect(UPnPDevice.parseRenderer(
            xml: """
            <deviceType>MediaRenderer</deviceType>
            <friendlyName>Box</friendlyName>
            <service>
              <serviceType>AVTransport</serviceType>
            </service>
            """,
            location: location
        ) == nil, "AVTransport without controlURL is not a renderer")
        let withRC = UPnPDevice.parseRenderer(
            xml: """
            <deviceType>MediaRenderer</deviceType>
            <friendlyName>Box</friendlyName>
            <service>
              <serviceType>AVTransport</serviceType>
              <controlURL>/AVTransport/ctrl</controlURL>
            </service>
            <service>
              <serviceType>RenderingControl</serviceType>
              <controlURL>/RenderingControl/ctrl</controlURL>
            </service>
            """,
            location: location
        )
        #expect(withRC?.renderingControlURL?.absoluteString == "http://192.168.1.9:9000/RenderingControl/ctrl")
        let foreignRC = UPnPDevice.parseRenderer(
            xml: """
            <deviceType>MediaRenderer</deviceType>
            <friendlyName>Box</friendlyName>
            <service>
              <serviceType>AVTransport</serviceType>
              <controlURL>/AVTransport/ctrl</controlURL>
            </service>
            <service>
              <serviceType>RenderingControl</serviceType>
              <controlURL>http://10.0.0.9/RenderingControl/ctrl</controlURL>
            </service>
            """,
            location: location
        )
        #expect(foreignRC?.controlURL?.path == "/AVTransport/ctrl")
        #expect(foreignRC?.renderingControlURL == nil, "RenderingControl on another host is ignored")
        let hostnameRC = UPnPDevice.parseRenderer(
            xml: """
            <deviceType>MediaRenderer</deviceType>
            <friendlyName>Box</friendlyName>
            <service>
              <serviceType>AVTransport</serviceType>
              <controlURL>/AVTransport/ctrl</controlURL>
            </service>
            <service>
              <serviceType>ConnectionManager</serviceType>
              <controlURL>http://livingroom.local:9000/ConnectionManager/ctrl</controlURL>
            </service>
            <service>
              <serviceType>RenderingControl</serviceType>
              <controlURL>http://livingroom.local:9000/RenderingControl/ctrl</controlURL>
            </service>
            """,
            location: location
        )
        #expect(hostnameRC?.connectionManagerURL?.absoluteString == "http://192.168.1.9:9000/ConnectionManager/ctrl")
        #expect(hostnameRC?.renderingControlURL?.absoluteString == "http://192.168.1.9:9000/RenderingControl/ctrl")
        let rcWithoutURL = UPnPDevice.parseRenderer(
            xml: """
            <deviceType>MediaRenderer</deviceType>
            <friendlyName>Box</friendlyName>
            <service>
              <serviceType>AVTransport</serviceType>
              <controlURL>/AVTransport/ctrl</controlURL>
            </service>
            <service>
              <serviceType>RenderingControl</serviceType>
            </service>
            """,
            location: location
        )
        #expect(rcWithoutURL?.renderingControlURL == nil)
        #expect(UPnPDevice.parseRenderer(
            xml: """
            <deviceType>MediaRenderer</deviceType>
            <friendlyName>Box</friendlyName>
            <service><serviceType>AVTransport</serviceType><controlURL>/c</controlURL>
            """,
            location: location
        ) == nil, "unclosed service block cannot yield a control URL")
        #expect(UPnPSOAPAction.unescape("&quot;x&apos;") == "\"x'")
        #expect(UPnPSOAPAction.unescape("&amp;lt;") == "&lt;", "amp last — same as the five replacingOccurrences")
        #expect(UPnPSOAPAction.unescape("&amp;amp;") == "&amp;")
        #expect(UPnPSOAPAction.unescape("&lt;&amp;") == "<&")
        #expect(UPnPSOAPAction.unescape("&gt;") == ">")
        #expect(UPnPSOAPAction.unescape("&am") == "&am")
        #expect(UPnPSOAPAction.unescape("&lt") == "&lt")
        #expect(UPnPSOAPAction.unescape("a&b") == "a&b")
        #expect(UPnPSOAPAction.unescape("a&amp;b&lt;c&gt;&quot;&apos;d") == "a&b<c>\"'d")
        #expect(UPnPSOAPAction.unescape("plain") == "plain")
        #expect(UPnPSOAPAction.unescape("&amp;") == "&")
        #expect(UPnPSOAPAction.unescape("&") == "&")
        #expect(UPnPSOAPAction.tag("<Play xmlns=\"urn\">Go</Play>", "Play") == "Go")
        #expect(UPnPSOAPAction.tag("<Play><Speed>1</Speed></Play>", "Play") == "<Speed>1</Speed>")
        #expect(UPnPSOAPAction.tag("<u:Play>1</u:Play>", "Play") == "1")
        #expect(UPnPIdentity.serverName == "Quantap")
        #expect(UPnPIdentity.rendererName == "Quantap Test")
        #expect(!(UPnPIdentity.serverUUID.isEmpty))
        #expect(!(UPnPIdentity.rendererUUID.isEmpty))
    }

    @Test func missingPreferredAdapterDoesNotAdvertiseWiFiAddress() {
        LANAddress.preferredBSDName = "en9999notreal"
        defer { LANAddress.preferredBSDName = nil }
        #expect(LANAddress.activeInterfaces().isEmpty)
        #expect(LANAddress.ipv4() == "127.0.0.1")
    }

    @Test func controlURLStaysOnTheDescriptionHost() throws {
        let location = try #require(URL(string: "http://192.168.1.20:8080/desc.xml"))
        let same = UPnPDevice.url("/AVTransport/ctrl", relativeTo: location)
        #expect(same?.host == "192.168.1.20")
        #expect(UPnPDevice.url("http://127.0.0.1/ctrl", relativeTo: location) == nil)
        #expect(UPnPDevice.url("file:///tmp/ctrl", relativeTo: location) == nil)
    }
}

/// Test-only reads of the renderer description C exports the SSDP browser door uses.
enum UPnPDevice {
    static func parseRenderer(xml: String, location: URL) -> DLNARenderer? {
        var name = [CChar](repeating: 0, count: 512), control = name, cm = name, rc = name, udn = name
        let ok = xml.withCString { x in
            location.absoluteString.withCString { loc in
                UPnPIdentity.rendererUUID.withCString {
                    quantap_upnp_device_renderer(x, Int32(xml.utf8.count), loc, $0, &name, &control, &cm, &rc, &udn, 512)
                }
            }
        }
        guard ok != 0, let controlURL = URL(string: QuantapCString.decode(control)) else { return nil }
        let label = QuantapCString.decode(name)
        let cmText = QuantapCString.decode(cm)
        let rcText = QuantapCString.decode(rc)
        let id = QuantapCString.decode(udn)
        return DLNARenderer(
            name: label.isEmpty ? location.host ?? "DLNA renderer" : label,
            location: location,
            controlURL: controlURL,
            connectionManagerURL: cmText.isEmpty ? nil : URL(string: cmText),
            renderingControlURL: rcText.isEmpty ? nil : URL(string: rcText),
            kind: .remoteRenderer,
            udn: id.isEmpty ? nil : id
        )
    }

    static func url(_ raw: String, relativeTo location: URL) -> URL? {
        var out = [CChar](repeating: 0, count: 512)
        let ok = raw.withCString { r in
            location.absoluteString.withCString { quantap_upnp_device_resolve_url(r, $0, &out, 512) }
        }
        return ok != 0 ? URL(string: QuantapCString.decode(out)) : nil
    }
}

extension UPnPDiscoveryTests {
    struct RendererControlURLCase: Sendable {
        let avt: String
        let cm: String?
        let rc: String?
        let wantControl: String?
        let wantCM: String?
        let wantRC: String?
        let accepted: Bool
    }

    @Test(arguments: [
        RendererControlURLCase(
            avt: "/AVTransport/ctrl", cm: "/ConnectionManager/ctrl", rc: "/RenderingControl/ctrl",
            wantControl: "http://192.168.1.9:9000/AVTransport/ctrl",
            wantCM: "http://192.168.1.9:9000/ConnectionManager/ctrl",
            wantRC: "http://192.168.1.9:9000/RenderingControl/ctrl",
            accepted: true
        ),
        RendererControlURLCase(
            avt: "http://192.168.1.9:9000/AVTransport/ctrl",
            cm: "http://192.168.1.9:9000/ConnectionManager/ctrl",
            rc: "http://192.168.1.9:9000/RenderingControl/ctrl",
            wantControl: "http://192.168.1.9:9000/AVTransport/ctrl",
            wantCM: "http://192.168.1.9:9000/ConnectionManager/ctrl",
            wantRC: "http://192.168.1.9:9000/RenderingControl/ctrl",
            accepted: true
        ),
        RendererControlURLCase(
            avt: "http://livingroom.local:9000/AVTransport/ctrl",
            cm: "http://livingroom.local:9000/ConnectionManager/ctrl",
            rc: "http://LIVINGROOM.local:9000/RenderingControl/ctrl",
            wantControl: "http://192.168.1.9:9000/AVTransport/ctrl",
            wantCM: "http://192.168.1.9:9000/ConnectionManager/ctrl",
            wantRC: "http://192.168.1.9:9000/RenderingControl/ctrl",
            accepted: true
        ),
        RendererControlURLCase(
            avt: "/AVTransport/ctrl",
            cm: "http://10.0.0.9/ConnectionManager/ctrl",
            rc: "http://10.0.0.9/RenderingControl/ctrl",
            wantControl: "http://192.168.1.9:9000/AVTransport/ctrl",
            wantCM: nil,
            wantRC: nil,
            accepted: true
        ),
        RendererControlURLCase(
            avt: "http://10.0.0.9/AVTransport/ctrl",
            cm: nil, rc: nil,
            wantControl: "http://192.168.1.9/AVTransport/ctrl",
            wantCM: nil, wantRC: nil,
            accepted: true
        ),
        RendererControlURLCase(
            avt: "/AVTransport/ctrl",
            cm: "http://livingroom.local:9000/ConnectionManager/ctrl",
            rc: "http://10.0.0.9/RenderingControl/ctrl",
            wantControl: "http://192.168.1.9:9000/AVTransport/ctrl",
            wantCM: "http://192.168.1.9:9000/ConnectionManager/ctrl",
            wantRC: nil,
            accepted: true
        ),
    ])
    func parseRendererPinsEveryControlURLHostShape(_ c: RendererControlURLCase) throws {
        let location = try #require(URL(string: "http://192.168.1.9:9000/desc.xml"))
        var xml = """
        <deviceType>MediaRenderer</deviceType>
        <friendlyName>Box</friendlyName>
        <service>
          <serviceType>AVTransport</serviceType>
          <controlURL>\(c.avt)</controlURL>
        </service>
        """
        if let cm = c.cm {
            xml += """
            <service>
              <serviceType>ConnectionManager</serviceType>
              <controlURL>\(cm)</controlURL>
            </service>
            """
        }
        if let rc = c.rc {
            xml += """
            <service>
              <serviceType>RenderingControl</serviceType>
              <controlURL>\(rc)</controlURL>
            </service>
            """
        }
        let parsed = UPnPDevice.parseRenderer(xml: xml, location: location)
        #expect((parsed != nil) == c.accepted)
        #expect(parsed?.controlURL?.absoluteString == c.wantControl)
        #expect(parsed?.connectionManagerURL?.absoluteString == c.wantCM)
        #expect(parsed?.renderingControlURL?.absoluteString == c.wantRC)
    }
}

extension UPnPDiscoveryTests {
    struct SOAPReplyCase: Sendable {
        var status: Int32
        var body: String?
        var transport: Int32
        var wantOK: String?
        var wantFault: Int?
        var wantHTTP: Int?
        var wantTransport: Bool
    }

    @Test(arguments: [
        SOAPReplyCase(status: 200, body: "<ok/>", transport: 0, wantOK: "<ok/>", wantFault: nil, wantHTTP: nil, wantTransport: false),
        SOAPReplyCase(
            status: 200,
            body: "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>701</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>",
            transport: 0, wantOK: nil, wantFault: 701, wantHTTP: nil, wantTransport: false
        ),
        SOAPReplyCase(
            status: 500,
            body: "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>701</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>",
            transport: 0, wantOK: nil, wantFault: 701, wantHTTP: nil, wantTransport: false
        ),
        SOAPReplyCase(
            status: 500,
            body: "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>501</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>",
            transport: 0, wantOK: nil, wantFault: 501, wantHTTP: nil, wantTransport: false
        ),
        SOAPReplyCase(status: 500, body: nil, transport: 0, wantOK: nil, wantFault: nil, wantHTTP: 500, wantTransport: false),
        SOAPReplyCase(status: 500, body: "<html>nope</html>", transport: 0, wantOK: nil, wantFault: nil, wantHTTP: 500, wantTransport: false),
        SOAPReplyCase(status: 500, body: "<html>nope</html>", transport: 500, wantOK: nil, wantFault: nil, wantHTTP: 500, wantTransport: false),
        SOAPReplyCase(
            status: 500,
            body: "<s:Fault><detail><UPnPError><errorCode>701</errorCode></UPnPError></detail></s:Fault>",
            transport: 500,
            wantOK: nil,
            wantFault: 701,
            wantHTTP: nil,
            wantTransport: false
        ),
        SOAPReplyCase(status: 200, body: "<ok/>", transport: 5, wantOK: nil, wantFault: nil, wantHTTP: nil, wantTransport: true),
        SOAPReplyCase(status: 0, body: nil, transport: -1_001, wantOK: nil, wantFault: nil, wantHTTP: nil, wantTransport: true),
    ])
    func soapReplyReadsFaultsOnHTTPSuccessAndFailure(_ c: SOAPReplyCase) throws {
        var result = QuantapHTTPFetchResult()
        result.status = c.status
        result.error = c.transport
        if let body = c.body {
            let bytes = Array(body.utf8)
            let buf = malloc(bytes.count)?.assumingMemoryBound(to: UInt8.self)
            bytes.withUnsafeBufferPointer { src in
                if let buf, let base = src.baseAddress {
                    buf.initialize(from: base, count: bytes.count)
                }
            }
            result.body = buf
            result.bodyLen = Int32(bytes.count)
        }
        if let wantOK = c.wantOK {
            #expect(try UPnPSOAP.reply(result) == wantOK)
        } else if let wantFault = c.wantFault {
            #expect(throws: UPnPSOAP.SOAPError.fault(wantFault)) {
                try UPnPSOAP.reply(result)
            }
        } else if let wantHTTP = c.wantHTTP {
            #expect(throws: UPnPSOAP.SOAPError.http(wantHTTP)) {
                try UPnPSOAP.reply(result)
            }
        } else {
            #expect(c.wantTransport)
            #expect(throws: UPnPSOAP.SOAPError.transport(c.transport)) {
                try UPnPSOAP.reply(result)
            }
        }
    }
}
