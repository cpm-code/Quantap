import Darwin
@testable import Quantap
import XCTest

extension UPnPDiscoveryTests {
    func testNamedAdapterDoesNotFallBackToOtherNICs() {
        let wifi = LANIPv4Interface(name: "en0", ip: "192.168.86.12", inAddr: 0)
        let usb = LANIPv4Interface(name: "en8", ip: "192.168.2.10", inAddr: 0)
        let nics = [wifi, usb]
        XCTAssertEqual(LANAddress.activeInterfaces(preferring: nil, from: nics).map(\.name), ["en0", "en8"])
        XCTAssertEqual(LANAddress.activeInterfaces(preferring: "en8", from: nics).map(\.ip), ["192.168.2.10"])
        XCTAssertTrue(LANAddress.activeInterfaces(preferring: "en9", from: nics).isEmpty)
    }

    func testLANAdapterSystemImageFromTypeAndDisplayName() {
        XCTAssertEqual(LANAddress.systemImage(bsd: "en0", interfaceType: "IEEE80211", displayName: "Wi-Fi"), "wifi")
        XCTAssertEqual(
            LANAddress.systemImage(bsd: "en8", interfaceType: "Ethernet", displayName: "USB 10/100/1000 LAN"),
            "cable.connector"
        )
        XCTAssertEqual(LANAddress.systemImage(bsd: "en0", interfaceType: nil, displayName: "Wi-Fi"), "wifi")
        XCTAssertEqual(
            LANAddress.systemImage(bsd: "bridge0", interfaceType: nil, displayName: "Thunderbolt Bridge"),
            "cable.connector"
        )
        XCTAssertEqual(LANAddress.systemImage(bsd: "utun0", interfaceType: nil, displayName: "utun0"), "network")
    }

    func testPreferredBSDNameTrimsEmptyAndPickerLabel() {
        LANAddress.preferredBSDName = "  "
        XCTAssertNil(LANAddress.preferredBSDName)
        LANAddress.preferredBSDName = "en8"
        XCTAssertEqual(LANAddress.preferredBSDName, "en8")
        LANAddress.preferredBSDName = ""
        XCTAssertNil(LANAddress.preferredBSDName)
        XCTAssertEqual(LANAddress.ipv4(preferring: ""), LANAddress.ipv4(preferring: nil))
        XCTAssertEqual(
            LANAddress.activeInterfaces(preferring: "", from: [
                LANIPv4Interface(name: "en0", ip: "10.0.0.1", inAddr: 0),
            ]).map(\.name),
            ["en0"]
        )
        let nic = LANIPv4Interface(name: "en99fake", ip: "10.0.0.8", inAddr: 0)
        XCTAssertEqual(nic.id, "en99fake|10.0.0.8")
        XCTAssertEqual(LANAddress.ipv4(preferring: "en9999notreal"), "127.0.0.1")
        let pretty = LANAddress.displayName(bsd: nic.name)
        if pretty == nic.name {
            XCTAssertEqual(nic.pickerLabel, "en99fake · 10.0.0.8")
        } else {
            XCTAssertEqual(nic.pickerLabel, "\(pretty) (en99fake · 10.0.0.8)")
        }
        XCTAssertEqual(LANAddress.systemImage(bsd: "en0", interfaceType: nil, displayName: "USB WLAN"), "wifi")
        XCTAssertEqual(LANAddress.systemImage(bsd: "en8", interfaceType: nil, displayName: "USB dongle"), "cable.connector")
        XCTAssertEqual(LANAddress.systemImage(bsd: "en8", interfaceType: nil, displayName: "Ethernet"), "cable.connector")
    }

    func testSOAPErrorDeviceDescriptionAndParseRendererHoles() throws {
        XCTAssertEqual(UPnPSOAP.SOAPError.http(500).errorDescription, "UPnP SOAP HTTP 500")
        XCTAssertEqual(UPnPIdentity.manufacturer, "Quantap")
        XCTAssertEqual(UPnPSOAPAction.tag("<InstanceID/>", "InstanceID"), "")
        XCTAssertNil(UPnPSOAPAction.tag("<s:Body><u:></u:></s:Body>", prefix: "u:"))
        XCTAssertEqual(UPnPSOAPAction.tag("<s:Body><u:Play/></s:Body>", prefix: "u:"), "Play")
        XCTAssertNil(UPnPSOAPAction.element("Play is not a tag", localName: "Play"))
        XCTAssertNil(UPnPSOAPAction.element("<Play>open", localName: "Play"))

        let location = try XCTUnwrap(URL(string: "http://192.168.1.9:9000/desc.xml"))
        XCTAssertNil(UPnPDevice.parseRenderer(xml: "<root>MediaServer</root>", location: location))
        XCTAssertNil(
            UPnPDevice.parseRenderer(
                xml: """
                <deviceType>MediaRenderer</deviceType>
                <friendlyName>Box</friendlyName>
                <service><serviceType>RenderingControl</serviceType><controlURL>/rc</controlURL></service>
                """,
                location: location
            )
        )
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
        XCTAssertEqual(nameless?.name, "192.168.1.9")
        XCTAssertNil(nameless?.connectionManagerURL)
        XCTAssertEqual(nameless?.controlURL?.path, "/AVTransport/ctrl")

        XCTAssertNil(
            UPnPDevice.parseRenderer(
                xml: "MediaRenderer \(UPnPIdentity.rendererUUID)",
                location: location
            ),
            "own renderer UUID is not a LAN box"
        )
        XCTAssertNil(
            UPnPDevice.parseRenderer(
                xml: """
                <deviceType>MediaRenderer</deviceType>
                <friendlyName>Box</friendlyName>
                <service>
                  <serviceType>AVTransport</serviceType>
                </service>
                """,
                location: location
            ),
            "AVTransport without controlURL is not a renderer"
        )
        XCTAssertNil(
            UPnPDevice.parseRenderer(
                xml: """
                <deviceType>MediaRenderer</deviceType>
                <friendlyName>Box</friendlyName>
                <service><serviceType>AVTransport</serviceType><controlURL>/c</controlURL>
                """,
                location: location
            ),
            "unclosed service block cannot yield a control URL"
        )
        XCTAssertEqual(UPnPSOAPAction.unescape("&quot;x&apos;"), "\"x'")
        XCTAssertEqual(UPnPSOAPAction.unescape("&amp;lt;"), "&lt;", "amp last — same as the five replacingOccurrences")
        XCTAssertEqual(UPnPSOAPAction.unescape("&amp;amp;"), "&amp;")
        XCTAssertEqual(UPnPSOAPAction.unescape("&lt;&amp;"), "<&")
        XCTAssertEqual(UPnPSOAPAction.unescape("&gt;"), ">")
        XCTAssertEqual(UPnPSOAPAction.unescape("&am"), "&am")
        XCTAssertEqual(UPnPSOAPAction.unescape("&lt"), "&lt")
        XCTAssertEqual(UPnPSOAPAction.unescape("a&b"), "a&b")
        XCTAssertEqual(UPnPSOAPAction.unescape("a&amp;b&lt;c&gt;&quot;&apos;d"), "a&b<c>\"'d")
        XCTAssertEqual(UPnPSOAPAction.unescape("plain"), "plain")
        XCTAssertEqual(UPnPSOAPAction.unescape("&amp;"), "&")
        XCTAssertEqual(UPnPSOAPAction.unescape("&"), "&")
        XCTAssertEqual(UPnPSOAPAction.tag("<Play xmlns=\"urn\">Go</Play>", "Play"), "Go")
        XCTAssertEqual(UPnPSOAPAction.tag("<Play><Speed>1</Speed></Play>", "Play"), "<Speed>1</Speed>")
        XCTAssertEqual(UPnPSOAPAction.tag("<u:Play>1</u:Play>", "Play"), "1")
        XCTAssertEqual(UPnPIdentity.serverName, "Quantap")
        XCTAssertEqual(UPnPIdentity.rendererName, "Quantap Test")
        XCTAssertFalse(UPnPIdentity.serverUUID.isEmpty)
        XCTAssertFalse(UPnPIdentity.rendererUUID.isEmpty)
    }

    func testMissingPreferredAdapterDoesNotAdvertiseWiFiAddress() {
        LANAddress.preferredBSDName = "en9999notreal"
        defer { LANAddress.preferredBSDName = nil }
        XCTAssertTrue(LANAddress.activeInterfaces().isEmpty)
        XCTAssertEqual(LANAddress.ipv4(), "127.0.0.1")
    }

    func testControlURLStaysOnTheDescriptionHost() throws {
        let location = try XCTUnwrap(URL(string: "http://192.168.1.20:8080/desc.xml"))
        let same = UPnPDevice.url("/AVTransport/ctrl", relativeTo: location)
        XCTAssertEqual(same?.host, "192.168.1.20")
        XCTAssertNil(UPnPDevice.url("http://127.0.0.1/ctrl", relativeTo: location))
        XCTAssertNil(UPnPDevice.url("file:///tmp/ctrl", relativeTo: location))
    }
}

/// Test-only reads of the renderer description C exports the SSDP browser door uses.
enum UPnPDevice {
    static func parseRenderer(xml: String, location: URL) -> DLNARenderer? {
        var name = [CChar](repeating: 0, count: 512), control = name, cm = name, udn = name
        let ok = xml.withCString { x in
            location.absoluteString.withCString { loc in
                UPnPIdentity.rendererUUID.withCString {
                    quantap_upnp_device_renderer(x, Int32(xml.utf8.count), loc, $0, &name, &control, &cm, &udn, 512)
                }
            }
        }
        guard ok != 0, let controlURL = URL(string: QuantapCString.decode(control)) else { return nil }
        let label = QuantapCString.decode(name), cmText = QuantapCString.decode(cm), id = QuantapCString.decode(udn)
        return DLNARenderer(
            name: label.isEmpty ? location.host ?? "DLNA renderer" : label,
            location: location,
            controlURL: controlURL,
            connectionManagerURL: cmText.isEmpty ? nil : URL(string: cmText),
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
