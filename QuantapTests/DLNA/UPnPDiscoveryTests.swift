import Darwin
@testable import Quantap
import XCTest

final class UPnPDiscoveryTests: XCTestCase {
    override func tearDown() {
        LANAddress.preferredBSDName = nil
        super.tearDown()
    }

    func testSOAPDoesNotBlockStartForEightSeconds() {
        XCTAssertEqual(UPnPSOAP.defaultTimeout, 4, accuracy: 0.01)
        XCTAssertEqual(UPnPSOAP.protocolInfoTimeout, 2, accuracy: 0.01)
        XCTAssertLessThan(UPnPSOAP.defaultTimeout, 8)
        XCTAssertLessThan(UPnPSOAP.protocolInfoTimeout, UPnPSOAP.defaultTimeout)
    }

    func testSOAPTagLookupStaysLinearOnHostileBodies() {
        XCTAssertEqual(UPnPSOAPAction.tag("<a><u:Name>x</u:Name></a>", "Name"), "x")
        XCTAssertEqual(UPnPSOAPAction.tag("<Name>x <Name>y</Name>", "Name"), "x <Name>y", "first open pairs with the first close")
        XCTAssertNil(UPnPSOAPAction.tag("<Name>x<Name>y", "Name"))
        XCTAssertEqual(Int(quantap_upnp_xml_max_close_name()), 128)
        let longPrefix = String(repeating: "p", count: Int(quantap_upnp_xml_max_close_name()) + 8)
        XCTAssertNil(UPnPSOAPAction.tag("<Name>x</\(longPrefix):Name>", "Name"), "an over-long close name is not read to its end")

        let budget = Int(quantap_http_read_max_body_bytes())
        let opens = String(repeating: "<Name>", count: budget / 6)
        let closes = "<Name>" + String(repeating: "</", count: (budget - 6) / 2)
        let started = Date()
        XCTAssertNil(UPnPSOAPAction.tag(opens, "Name"), "unclosed opens")
        XCTAssertNil(UPnPSOAPAction.tag(closes, "Name"), "a run of bare close markers")
        XCTAssertLessThan(Date().timeIntervalSince(started), 5, "a max-size SOAP body parses in linear time")
    }

    func testKEFLSXDeviceDescriptionIsAMediaRenderer() throws {
        let location = try XCTUnwrap(URL(string: "http://192.168.86.200:9000/DeviceDescription.xml"))
        let renderer = UPnPDevice.parseRenderer(xml: Self.lsxDescription, location: location)
        XCTAssertEqual(renderer?.name, "LSX")
        XCTAssertEqual(renderer?.kind, .remoteRenderer)
        XCTAssertEqual(renderer?.udn, "uuid:5f9ec1b3-ed59-1900-4530-000000000000")
        XCTAssertEqual(renderer?.profileKey, "udn:5f9ec1b3-ed59-1900-4530-000000000000")
        XCTAssertEqual(renderer?.controlURL?.absoluteString, "http://192.168.86.200:9000/AVTransport/ctrl")
        XCTAssertEqual(
            renderer?.connectionManagerURL?.absoluteString,
            "http://192.168.86.200:9000/ConnectionManager/ctrl"
        )
    }

    func testPrefixedSinkProtocolInfoIsRead() {
        let prefixed = """
        <s:Envelope>
          <s:Body>
            <u:GetProtocolInfoResponse>
              <u:SinkProtocolInfo>http-get:*:audio/L16;rate=44100;channels=2:*,http-get:*:audio/L16;rate=96000;channels=2:*</u:SinkProtocolInfo>
            </u:GetProtocolInfoResponse>
          </s:Body>
        </s:Envelope>
        """
        let sink = UPnPSOAPAction.element(prefixed, localName: "SinkProtocolInfo")
        XCTAssertNotNil(sink)
        let caps = RendererCapabilities.parse(sinkProtocolInfo: sink ?? "")
        XCTAssertTrue(caps.containsRate(96_000))
        XCTAssertTrue(
            caps.dspPointless(nativeRate: StreamFormat.dvdRate, allowed: [2, 4, 8, 16]),
            "L16-only sink cannot take Source×2 int24 — DSP is pointless"
        )
    }

    static let lsxDescription = """
    <?xml version="1.0"?>
    <root xmlns="urn:schemas-upnp-org:device-1-0">
      <specVersion><major>1</major><minor>0</minor></specVersion>
      <device>
        <dlna:X_DLNADOC xmlns:dlna="urn:schemas-dlna-org:device-1-0">DMR-1.51</dlna:X_DLNADOC>
        <deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>
        <friendlyName>LSX</friendlyName>
        <manufacturer>KEF</manufacturer>
        <modelName>SP3994</modelName>
        <UDN>uuid:5f9ec1b3-ed59-1900-4530-000000000000</UDN>
        <serviceList>
          <service>
            <serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType>
            <controlURL>/RenderingControl/ctrl</controlURL>
          </service>
          <service>
            <serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType>
            <controlURL>/ConnectionManager/ctrl</controlURL>
          </service>
          <service>
            <serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>
            <controlURL>/AVTransport/ctrl</controlURL>
          </service>
        </serviceList>
        <presentationURL>http://192.168.86.200</presentationURL>
      </device>
    </root>
    """
}

extension UPnPDiscoveryTests {
    func testRendererKindsAreLocalDACLocalRendererRemoteRenderer() throws {
        let kinds: [DLNARenderer.Kind] = [.localDAC, .localRenderer, .remoteRenderer]
        XCTAssertEqual(kinds.map(\.rawValue), ["localDAC", "localRenderer", "remoteRenderer"])

        let dac = DLNARenderer.localDAC
        XCTAssertEqual(dac.kind, .localDAC)
        XCTAssertEqual(dac.name, "Local DAC")
        XCTAssertEqual(dac.id, DLNARenderer.localDACID)
        XCTAssertEqual(dac.id, "quantap-local-dac")
        XCTAssertEqual(dac.location.scheme, "quantap")
        XCTAssertEqual(dac.location.host, "local-dac")
        XCTAssertTrue(dac.isLocalDAC)
        XCTAssertFalse(dac.isLocalRenderer)
        XCTAssertFalse(dac.isRemoteRenderer)

        let local = DLNARenderer.localRenderer
        XCTAssertEqual(local.kind, .localRenderer)
        XCTAssertEqual(local.name, UPnPIdentity.rendererName)
        XCTAssertEqual(local.id, DLNARenderer.localRendererID)
        XCTAssertEqual(local.id, "quantap-local-renderer")
        XCTAssertEqual(local.location.host, "local-renderer")
        XCTAssertEqual(local.controlURL?.path, "/AVTransport")
        XCTAssertEqual(local.connectionManagerURL?.path, "/ConnectionManager")
        XCTAssertFalse(local.isLocalDAC)
        XCTAssertTrue(local.isLocalRenderer)
        XCTAssertFalse(local.isRemoteRenderer)

        let remoteURL = try XCTUnwrap(URL(string: "http://192.168.86.200:9000/DeviceDescription.xml"))
        let remote = DLNARenderer(name: "LSX", location: remoteURL)
        XCTAssertEqual(remote.kind, .remoteRenderer, "SSDP rows default to remote")
        XCTAssertEqual(remote.id, remoteURL.absoluteString, "remote id is the LOCATION")
        XCTAssertFalse(remote.isLocalDAC)
        XCTAssertFalse(remote.isLocalRenderer)
        XCTAssertTrue(remote.isRemoteRenderer)

        // A different-port copy of the local rows still resolves to the fixed ids.
        var moved = local
        moved.location = try XCTUnwrap(URL(string: "http://127.0.0.1:49152/description.xml"))
        XCTAssertEqual(moved.id, DLNARenderer.localRendererID)
        XCTAssertEqual(Set([dac.id, local.id, remote.id]).count, 3)

        for word in ["direct", "internal", "dummy", "lan"] {
            for row in [dac, local] {
                XCTAssertFalse(row.id.lowercased().contains(word), "\(row.id) leaks \(word)")
                XCTAssertFalse(row.name.lowercased().contains(word), "\(row.name) leaks \(word)")
                XCTAssertFalse(row.location.absoluteString.lowercased().contains(word))
            }
            XCTAssertFalse(kinds.contains { $0.rawValue.lowercased().contains(word) })
        }
    }

    func testRendererProfileKeyIgnoresPort() throws {
        let a = try XCTUnwrap(URL(string: "http://192.168.86.200:9000/DeviceDescription.xml"))
        let b = try XCTUnwrap(URL(string: "http://192.168.86.200:8080/description.xml"))
        let left = UPnPDevice.parseRenderer(xml: Self.lsxDescription, location: a)
        let right = UPnPDevice.parseRenderer(xml: Self.lsxDescription, location: b)
        XCTAssertEqual(left?.profileKey, right?.profileKey)
        XCTAssertNotEqual(left?.id, right?.id)
    }

    func testMulticastInterfacesSkipLoopback() {
        for nic in LANAddress.multicastIPv4Interfaces() {
            XCTAssertNotEqual(nic.ip, "127.0.0.1")
            XCTAssertFalse(nic.name.hasPrefix("lo"))
            XCTAssertFalse(nic.name.hasPrefix("utun"), nic.name)
            XCTAssertFalse(nic.name.hasPrefix("awdl"), nic.name)
            XCTAssertFalse(nic.name.hasPrefix("llw"), nic.name)
        }
    }

    func testInterfaceEligibilityDropsTunnelsAndPeerLinks() {
        let lan = IFF_UP | IFF_MULTICAST | IFF_BROADCAST | IFF_RUNNING
        XCTAssertTrue(LANAddress.isEligibleInterface(name: "en0", flags: lan))
        XCTAssertTrue(LANAddress.isEligibleInterface(name: "en8", flags: lan))
        XCTAssertTrue(LANAddress.isEligibleInterface(name: "bridge0", flags: lan), "Thunderbolt Bridge is a LAN")
        XCTAssertTrue(LANAddress.isEligibleInterface(name: "anpi0", flags: lan))

        XCTAssertFalse(LANAddress.isEligibleInterface(name: "en0", flags: IFF_MULTICAST), "down")
        XCTAssertFalse(LANAddress.isEligibleInterface(name: "en0", flags: IFF_UP), "no multicast")
        XCTAssertFalse(LANAddress.isEligibleInterface(name: "lo0", flags: lan | IFF_LOOPBACK))
        XCTAssertFalse(LANAddress.isEligibleInterface(name: "en0", flags: lan | IFF_POINTOPOINT), "P2P is a tunnel")

        for name in ["lo0", "utun0", "utun12", "ipsec0", "ppp0", "gif0", "stf0", "awdl0", "llw0", "UTUN3"] {
            XCTAssertFalse(LANAddress.isEligibleInterface(name: name, flags: lan), name)
        }
        for prefix in LANAddress.excludedInterfacePrefixes {
            XCTAssertFalse(LANAddress.isEligibleInterface(name: prefix, flags: lan), "bare \(prefix)")
            XCTAssertFalse(LANAddress.isEligibleInterface(name: prefix + "7", flags: lan), prefix)
        }
        XCTAssertTrue(LANAddress.isEligibleInterface(name: "lom0", flags: lan), "prefix match is prefix + digits, not any longer name")
        XCTAssertTrue(LANAddress.isEligibleInterface(name: "stfx", flags: lan))
    }
}
