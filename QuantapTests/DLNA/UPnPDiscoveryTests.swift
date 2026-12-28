import Darwin
@testable import Quantap
import Testing

final class UPnPDiscoveryTests {
    deinit {
        LANAddress.preferredBSDName = nil
    }

    @Test func sOAPDoesNotBlockStartForEightSeconds() {
        #expect(abs((UPnPSOAP.defaultTimeout) - 4) <= 0.01)
        #expect(abs((UPnPSOAP.protocolInfoTimeout) - 2) <= 0.01)
        #expect(UPnPSOAP.defaultTimeout < 8)
        #expect(UPnPSOAP.protocolInfoTimeout < UPnPSOAP.defaultTimeout)
    }

    @Test func sOAPTagLookupStaysLinearOnHostileBodies() {
        #expect(UPnPSOAPAction.tag("<a><u:Name>x</u:Name></a>", "Name") == "x")
        #expect(UPnPSOAPAction.tag("<Name>x <Name>y</Name>", "Name") == nil, "unclosed nested open returns nil")
        #expect(UPnPSOAPAction.tag("<Name>x <Name>y</Name></Name>", "Name") == "x <Name>y</Name>", "matching nested open/close pairs")
        #expect(UPnPSOAPAction.tag("<Name>x<Name>y", "Name") == nil)
        let longPrefix = String(repeating: "p", count: 128 + 8)
        #expect(UPnPSOAPAction.tag("<Name>x</\(longPrefix):Name>", "Name") == nil, "an over-long close name is not read to its end")

        let budget = Int(quantap_http_read_max_body_bytes())
        let opens = String(repeating: "<Name>", count: budget / 6)
        let closes = "<Name>" + String(repeating: "</", count: (budget - 6) / 2)
        let started = Date()
        #expect(UPnPSOAPAction.tag(opens, "Name") == nil, "unclosed opens")
        #expect(UPnPSOAPAction.tag(closes, "Name") == nil, "a run of bare close markers")
        #expect(Date().timeIntervalSince(started) < 5, "a max-size SOAP body parses in linear time")
    }

    @Test func kEFLSXDeviceDescriptionIsAMediaRenderer() throws {
        let location = try #require(URL(string: "http://192.168.86.200:9000/DeviceDescription.xml"))
        let renderer = UPnPDevice.parseRenderer(xml: Self.lsxDescription, location: location)
        #expect(renderer?.name == "LSX")
        #expect(renderer?.kind == .remoteRenderer)
        #expect(renderer?.udn == "uuid:5f9ec1b3-ed59-1900-4530-000000000000")
        #expect(renderer?.profileKey == "udn:5f9ec1b3-ed59-1900-4530-000000000000")
        #expect(renderer?.controlURL?.absoluteString == "http://192.168.86.200:9000/AVTransport/ctrl")
        #expect(renderer?.connectionManagerURL?.absoluteString == "http://192.168.86.200:9000/ConnectionManager/ctrl")
        #expect(renderer?.renderingControlURL?.absoluteString == "http://192.168.86.200:9000/RenderingControl/ctrl")
    }

    @Test func prefixedSinkProtocolInfoIsRead() {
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
        #expect(sink != nil)
        let caps = RendererCapabilities.parse(sinkProtocolInfo: sink ?? "")
        #expect(caps.containsRate(96_000))
        #expect(caps.dspPointless(nativeRate: StreamFormat.dvdRate, allowed: [2, 4, 8, 16]), "L16-only sink cannot take Source×2 int24 — DSP is pointless")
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
    @Test func rendererKindsAreLocalDACLocalRendererRemoteRenderer() throws {
        let kinds: [DLNARenderer.Kind] = [.localDAC, .localRenderer, .remoteRenderer]
        #expect(kinds.map(\.rawValue) == ["localDAC", "localRenderer", "remoteRenderer"])

        let dac = DLNARenderer.localDAC
        #expect(dac.kind == .localDAC)
        #expect(dac.name == "Local DAC")
        #expect(dac.id == DLNARenderer.localDACID)
        #expect(dac.id == "quantap-local-dac")
        #expect(dac.location.scheme == "quantap")
        #expect(dac.location.host == "local-dac")
        #expect(dac.isLocalDAC)
        #expect(!(dac.isLocalRenderer))
        #expect(!(dac.isRemoteRenderer))

        let local = DLNARenderer.localRenderer
        #expect(local.kind == .localRenderer)
        #expect(local.name == UPnPIdentity.rendererName)
        #expect(local.id == DLNARenderer.localRendererID)
        #expect(local.id == "quantap-local-renderer")
        #expect(local.location.host == "local-renderer")
        #expect(local.controlURL?.path == "/AVTransport")
        #expect(local.connectionManagerURL?.path == "/ConnectionManager")
        #expect(!(local.isLocalDAC))
        #expect(local.isLocalRenderer)
        #expect(!(local.isRemoteRenderer))

        let remoteURL = try #require(URL(string: "http://192.168.86.200:9000/DeviceDescription.xml"))
        let remote = DLNARenderer(name: "LSX", location: remoteURL)
        #expect(remote.kind == .remoteRenderer, "SSDP rows default to remote")
        #expect(remote.id == remoteURL.absoluteString, "remote id is the LOCATION")
        #expect(!(remote.isLocalDAC))
        #expect(!(remote.isLocalRenderer))
        #expect(remote.isRemoteRenderer)

        // A different-port copy of the local rows still resolves to the fixed ids.
        var moved = local
        moved.location = try #require(URL(string: "http://127.0.0.1:49152/description.xml"))
        #expect(moved.id == DLNARenderer.localRendererID)
        #expect(Set([dac.id, local.id, remote.id]).count == 3)

        for word in ["direct", "internal", "dummy", "lan"] {
            for row in [dac, local] {
                #expect(!(row.id.lowercased().contains(word)), "\(row.id) leaks \(word)")
                #expect(!(row.name.lowercased().contains(word)), "\(row.name) leaks \(word)")
                #expect(!(row.location.absoluteString.lowercased().contains(word)))
            }
            #expect(!(kinds.contains { $0.rawValue.lowercased().contains(word) }))
        }
    }

    @Test func rendererProfileKeyIgnoresPort() throws {
        let a = try #require(URL(string: "http://192.168.86.200:9000/DeviceDescription.xml"))
        let b = try #require(URL(string: "http://192.168.86.200:8080/description.xml"))
        let left = UPnPDevice.parseRenderer(xml: Self.lsxDescription, location: a)
        let right = UPnPDevice.parseRenderer(xml: Self.lsxDescription, location: b)
        #expect(left?.profileKey == right?.profileKey)
        #expect(left?.id != right?.id)
    }

    @Test func multicastInterfacesSkipLoopback() {
        for nic in LANAddress.multicastIPv4Interfaces() {
            #expect(nic.ip != "127.0.0.1")
            #expect(!(nic.name.hasPrefix("lo")))
            #expect(!(nic.name.hasPrefix("utun")), "\(nic.name)")
            #expect(!(nic.name.hasPrefix("awdl")), "\(nic.name)")
            #expect(!(nic.name.hasPrefix("llw")), "\(nic.name)")
        }
    }

    @Test func interfaceEligibilityDropsTunnelsAndPeerLinks() {
        let lan = IFF_UP | IFF_MULTICAST | IFF_BROADCAST | IFF_RUNNING
        #expect(LANAddress.isEligibleInterface(name: "en0", flags: lan))
        #expect(LANAddress.isEligibleInterface(name: "en8", flags: lan))
        #expect(LANAddress.isEligibleInterface(name: "bridge0", flags: lan), "Thunderbolt Bridge is a LAN")
        #expect(LANAddress.isEligibleInterface(name: "anpi0", flags: lan))

        #expect(!(LANAddress.isEligibleInterface(name: "en0", flags: IFF_MULTICAST)), "down")
        #expect(!(LANAddress.isEligibleInterface(name: "en0", flags: IFF_UP)), "no multicast")
        #expect(!(LANAddress.isEligibleInterface(name: "lo0", flags: lan | IFF_LOOPBACK)))
        #expect(!(LANAddress.isEligibleInterface(name: "en0", flags: lan | IFF_POINTOPOINT)), "P2P is a tunnel")

        for name in ["lo0", "utun0", "utun12", "ipsec0", "ppp0", "gif0", "stf0", "awdl0", "llw0", "UTUN3"] {
            #expect(!(LANAddress.isEligibleInterface(name: name, flags: lan)), "\(name)")
        }
        for prefix in LANAddress.excludedInterfacePrefixes {
            #expect(!(LANAddress.isEligibleInterface(name: prefix, flags: lan)), "bare \(prefix)")
            #expect(!(LANAddress.isEligibleInterface(name: prefix + "7", flags: lan)), "\(prefix)")
        }
        #expect(LANAddress.isEligibleInterface(name: "lom0", flags: lan), "prefix match is prefix + digits, not any longer name")
        #expect(LANAddress.isEligibleInterface(name: "stfx", flags: lan))
    }
}
