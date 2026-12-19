import Darwin
import Foundation
import Network
import Synchronization
import SystemConfiguration // links SCNetworkInterface for C++ `quantap_lan_interface_info`

struct LANIPv4Interface: Equatable, Identifiable, Sendable {
    var name: String
    var ip: String
    var inAddr: in_addr_t
    var id: String {
        "\(name)|\(ip)"
    }

    var pickerLabel: String {
        let pretty = LANAddress.displayName(bsd: name)
        return pretty == name ? "\(name) · \(ip)" : "\(pretty) (\(name) · \(ip))"
    }

    var systemImage: String {
        LANAddress.systemImage(bsd: name)
    }
}

enum LANAddress {
    private static let preferredBSDNameStorage = Mutex<String?>(nil)
    static var preferredBSDName: String? {
        get { preferredBSDNameStorage.withLock { $0 } }
        set {
            let trimmed = newValue?.trimmingCharacters(in: .whitespacesAndNewlines)
            let normalized = (trimmed?.isEmpty == false) ? trimmed : nil
            preferredBSDNameStorage.withLock { $0 = normalized }
        }
    }

    static func ipv4() -> String {
        ipv4(preferring: preferredBSDName)
    }

    static func ipv4(preferring name: String?) -> String {
        QuantapCString.fill(64) { buf, n in
            (name ?? "").withCString { quantap_lan_ipv4($0, buf, n) }
        }
    }

    static func activeInterfaces() -> [LANIPv4Interface] {
        activeInterfaces(preferring: preferredBSDName, from: multicastIPv4Interfaces())
    }

    static func activeInterfaces(preferring name: String?, from nics: [LANIPv4Interface]) -> [LANIPv4Interface] {
        nics.filter { nic in
            QuantapCString.withCStrings(name ?? "", nic.name) { quantap_lan_active_keep($0, $1) != 0 }
        }
    }

    static func displayName(bsd: String) -> String {
        interfaceInfo(bsd).name ?? bsd
    }

    static func interfaceType(bsd: String) -> String? {
        interfaceInfo(bsd).type
    }

    private static func interfaceInfo(_ bsd: String) -> (name: String?, type: String?) {
        var ok: Int32 = 0
        let (pretty, kind) = QuantapCString.fillPair(128, 128) { nBuf, nn, tBuf, _ in
            ok = bsd.withCString { quantap_lan_interface_info($0, nBuf, tBuf, nn) }
        }
        guard ok != 0 else { return (nil, nil) }
        return (pretty.isEmpty ? nil : pretty, kind.isEmpty ? nil : kind)
    }

    static func systemImage(bsd: String) -> String {
        let info = interfaceInfo(bsd)
        return systemImage(bsd: bsd, interfaceType: info.type, displayName: info.name ?? bsd)
    }

    static func systemImage(bsd: String, interfaceType: String?, displayName: String) -> String {
        QuantapCString.fill(32) { buf, n in
            QuantapCString.withCStrings(interfaceType ?? "", displayName) { typ, disp in
                quantap_lan_system_image(typ, disp, buf, n)
            }
        }
    }

    static func multicastIPv4Interfaces() -> [LANIPv4Interface] {
        var rows = [QuantapLANIPv4](repeating: QuantapLANIPv4(), count: 32)
        let n = rows.withUnsafeMutableBufferPointer { quantap_lan_multicast_ipv4_interfaces($0.baseAddress, 32) }
        return (0..<Int(n)).map { i in
            let row = rows[i]
            return LANIPv4Interface(
                name: quantapBridgedFixedCString(row.name),
                ip: quantapBridgedFixedCString(row.ip),
                inAddr: row.inAddr
            )
        }
    }
}

struct DLNARenderer: Identifiable, Equatable, Hashable, Sendable {
    enum Kind: String, Hashable, Sendable {
        case remoteRenderer
        case localRenderer
        case localDAC
    }

    static let localRendererID = "quantap-local-renderer"
    static let localDACID = "quantap-local-dac"
    var name: String
    var location: URL
    var controlURL: URL?
    var connectionManagerURL: URL?
    var renderingControlURL: URL?
    var kind: Kind = .remoteRenderer
    var udn: String?
    var id: String {
        switch kind {
        case .localRenderer: Self.localRendererID
        case .localDAC: Self.localDACID
        case .remoteRenderer: location.absoluteString
        }
    }

    var isLocalDAC: Bool {
        kind == .localDAC
    }

    var isLocalRenderer: Bool {
        kind == .localRenderer
    }

    var isRemoteRenderer: Bool {
        kind == .remoteRenderer
    }

    var profileKey: String {
        if let udn, !udn.isEmpty {
            return "udn:\(udn.lowercased().replacingOccurrences(of: "uuid:", with: ""))"
        }
        return "host:\((location.host ?? location.absoluteString).lowercased())|name:\(name.lowercased())"
    }

    static let localDAC = DLNARenderer(
        name: "Local DAC",
        location: URL(string: "quantap://local-dac")!,
        controlURL: URL(string: "quantap://local-dac/AVTransport")!,
        connectionManagerURL: URL(string: "quantap://local-dac/ConnectionManager")!,
        kind: .localDAC
    )
    static let localRenderer = DLNARenderer(
        name: UPnPIdentity.rendererName,
        location: URL(string: "quantap://local-renderer")!,
        controlURL: URL(string: "quantap://local-renderer/AVTransport")!,
        connectionManagerURL: URL(string: "quantap://local-renderer/ConnectionManager")!,
        kind: .localRenderer
    )
}

final class SSDPBrowser: @unchecked Sendable {
    private let handle: OpaquePointer
    private let callbackToken: UInt
    private var bonjour: NWBrowser?
    private var retrySearchWhenLocalNetworkReady = false
    private let queue = DispatchQueue(label: "com.quantap.ssdp.ui")
    private let renderersLock = Mutex<[DLNARenderer]>([])
    var renderers: [DLNARenderer] {
        renderersLock.withLock { $0 }
    }

    var onUpdate: (([DLNARenderer]) -> Void)?
    var onSearch: ((String) -> Void)?

    init() {
        handle = quantap_ssdp_browser_create()
        callbackToken = CBridgeTokenRegistry.allocate()
        CBridgeTokenRegistry.bind(callbackToken, to: self)
        installSearchHandler()
        installRendererHandler()
    }

    private func installSearchHandler() {
        let ctx = CBridgeTokenRegistry.rawContext(callbackToken)
        quantap_ssdp_browser_set_on_search(handle, { text, ctx in
            guard let browser = CBridgeTokenRegistry.lookup(ctx, as: SSDPBrowser.self) else { return }
            let line = String(cString: text)
            DispatchQueue.main.async { [weak browser] in browser?.onSearch?(line) }
        }, ctx)
    }

    private func installRendererHandler() {
        let ctx = CBridgeTokenRegistry.rawContext(callbackToken)
        quantap_ssdp_browser_set_on_renderer(handle, UPnPIdentity.rendererUUID, { name, location, control, cm, rc, udn, ctx in
            guard let browser = CBridgeTokenRegistry.lookup(ctx, as: SSDPBrowser.self),
                  let url = URL(string: String(cString: location)),
                  let controlURL = URL(string: String(cString: control))
            else { return }
            let label = String(cString: name)
            let cmText = String(cString: cm)
            let rcText = String(cString: rc)
            let id = String(cString: udn)
            browser.add(
                DLNARenderer(
                    name: label.isEmpty ? url.host ?? "DLNA renderer" : label,
                    location: url,
                    controlURL: controlURL,
                    connectionManagerURL: cmText.isEmpty ? nil : URL(string: cmText),
                    renderingControlURL: rcText.isEmpty ? nil : URL(string: rcText),
                    kind: .remoteRenderer,
                    udn: id.isEmpty ? nil : id
                )
            )
        }, ctx)
    }

    private func add(_ renderer: DLNARenderer) {
        queue.async { [weak self] in
            guard let self else { return }
            let list: [DLNARenderer]? = renderersLock.withLock { current in
                guard !current.contains(where: { $0.id == renderer.id }) else { return nil }
                current.append(renderer)
                return current
            }
            guard let list else { return }
            DispatchQueue.main.async { [weak self] in self?.onUpdate?(list) }
        }
    }

    deinit {
        CBridgeTokenRegistry.unregister(callbackToken)
        bonjour?.stateUpdateHandler = nil
        bonjour?.cancel()
        bonjour = nil
        quantap_ssdp_browser_destroy(handle)
    }

    func stop() {
        queue.async { [weak self] in
            guard let self else { return }
            retrySearchWhenLocalNetworkReady = false
            bonjour?.stateUpdateHandler = nil
            bonjour?.cancel()
            bonjour = nil
            quantap_ssdp_browser_stop(handle)
        }
    }

    func search(reset: Bool = false) {
        queue.async { [weak self] in
            guard let self else { return }
            startBonjourProbeLocked()
            retrySearchWhenLocalNetworkReady = true
            if reset {
                renderersLock.withLock { $0 = [] }
                DispatchQueue.main.async { [weak self] in self?.onUpdate?([]) }
            }
            startSearchLocked()
        }
    }

    private func startSearchLocked() {
        quantap_ssdp_browser_search(handle, LANAddress.preferredBSDName)
    }

    func ingestPacket(_ data: Data, sourceHost: String) {
        data.withUnsafeBytes { raw in
            guard let base = raw.baseAddress?.assumingMemoryBound(to: UInt8.self) else { return }
            sourceHost.withCString { host in
                quantap_ssdp_browser_ingest(handle, base, Int32(data.count), host)
            }
        }
    }

    private func startBonjourProbeLocked() {
        guard bonjour == nil else { return }
        let browser = NWBrowser(for: .bonjour(type: "_upnp._tcp", domain: nil), using: .tcp)
        bonjour = browser
        browser.stateUpdateHandler = { [weak self] state in
            guard let self else { return }
            queue.async {
                guard case .ready = state, self.retrySearchWhenLocalNetworkReady else { return }
                self.retrySearchWhenLocalNetworkReady = false
                self.startSearchLocked()
            }
        }
        browser.start(queue: queue)
    }
}
