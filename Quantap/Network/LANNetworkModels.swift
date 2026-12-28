import Darwin
import Foundation
import Network
import Synchronization
import SystemConfiguration // links SCNetworkInterface for C++ `quantap_lan_interface_info`

struct LANIPv4Interface: Equatable, Identifiable, Sendable {
    var name: String
    var ip: String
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

    static func systemImage(bsd _: String, interfaceType: String?, displayName: String) -> String {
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
                ip: quantapBridgedFixedCString(row.ip)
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
        let host = (location.host ?? location.absoluteString).lowercased()
        let port = location.port.map(String.init) ?? ""
        return "host:\(host):\(port)|name:\(name.lowercased())"
    }

    var noUDNHostName: String? {
        guard isRemoteRenderer, udn == nil || udn?.isEmpty == true else { return nil }
        let host = (location.host ?? "").lowercased()
        guard !host.isEmpty else { return nil }
        return "\(host)|\(name.lowercased())"
    }

    func matchesNoUDNProfileKey(_ key: String) -> Bool {
        guard let hostName = noUDNHostName, key.hasPrefix("host:"),
              let nameSep = key.range(of: "|name:") else { return false }
        let storedName = String(key[nameSep.upperBound...])
        guard storedName == name.lowercased() else { return false }
        let hostPort = String(key[key.index(key.startIndex, offsetBy: 5)..<nameSep.lowerBound])
        guard let bar = hostName.firstIndex(of: "|") else { return false }
        let host = String(hostName[..<bar])
        return hostPort == host || hostPort.hasPrefix(host + ":")
    }

    func matchesRemoteProfileKey(_ key: String) -> Bool {
        profileKey == key || matchesNoUDNProfileKey(key)
    }

    func sameRemoteBox(as other: DLNARenderer) -> Bool {
        guard isRemoteRenderer, other.isRemoteRenderer else { return false }
        if let udn, !udn.isEmpty, let otherUDN = other.udn, !otherUDN.isEmpty {
            return SSDPBrowser.udnKey(udn) == SSDPBrowser.udnKey(otherUDN)
        }
        if let hostName = noUDNHostName, hostName == other.noUDNHostName {
            return true
        }
        return profileKey == other.profileKey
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

final class SSDPBrowser: Sendable {
    private struct State: Sendable {
        var bonjour: NWBrowser?
        var retrySearchWhenLocalNetworkReady = false
        var searchGeneration = 0
        var seenThisSearch: Set<String> = []
    }

    private let handleRef: SendableOpaquePointer
    private var handle: OpaquePointer {
        handleRef.pointer
    }

    private let callbackToken: UInt
    private let queue = DispatchQueue(label: "com.quantap.ssdp.ui")
    private let queueKey = DispatchSpecificKey<Void>()
    private let state = Mutex(State())
    private let renderersLock = Mutex<[DLNARenderer]>([])
    private let onUpdateLock = Mutex<(@Sendable ([DLNARenderer]) -> Void)?>(nil)
    private let onSearchLock = Mutex<(@Sendable (String) -> Void)?>(nil)
    var renderers: [DLNARenderer] {
        renderersLock.withLock { $0 }
    }

    var onUpdate: (@Sendable ([DLNARenderer]) -> Void)? {
        get { onUpdateLock.withLock { $0 } }
        set { onUpdateLock.withLock { $0 = newValue } }
    }

    var onSearch: (@Sendable (String) -> Void)? {
        get { onSearchLock.withLock { $0 } }
        set { onSearchLock.withLock { $0 = newValue } }
    }

    init() {
        queue.setSpecific(key: queueKey, value: ())
        handleRef = SendableOpaquePointer(quantap_ssdp_browser_create())
        callbackToken = CBridgeTokenRegistry.allocate()
        CBridgeTokenRegistry.bind(callbackToken, to: self)
        installSearchHandler()
        installRendererHandler()
        installByeByeHandler()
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

    private func installByeByeHandler() {
        let ctx = CBridgeTokenRegistry.rawContext(callbackToken)
        quantap_ssdp_browser_set_on_byebye(handle, { usn, ctx in
            guard let browser = CBridgeTokenRegistry.lookup(ctx, as: SSDPBrowser.self) else { return }
            browser.removeByeBye(String(cString: usn))
        }, ctx)
    }

    static func udnKey(_ raw: String) -> String {
        var key = raw
        if let sep = key.range(of: "::") {
            key = String(key[..<sep.lowerBound])
        }
        key = key.lowercased()
        if key.hasPrefix("uuid:") {
            key.removeFirst(5)
        }
        return key
    }

    private func removeByeBye(_ usn: String) {
        let key = Self.udnKey(usn)
        guard !key.isEmpty else { return }
        queue.async { [weak self] in
            guard let self else { return }
            let list: [DLNARenderer]? = renderersLock.withLock { current in
                let before = current.count
                current.removeAll { renderer in
                    guard renderer.isRemoteRenderer else { return false }
                    if let udn = renderer.udn, !udn.isEmpty {
                        return Self.udnKey(udn) == key
                    }
                    return false
                }
                return current.count == before ? nil : current
            }
            guard let list else { return }
            DispatchQueue.main.async { [weak self] in self?.onUpdate?(list) }
        }
    }

    private func add(_ renderer: DLNARenderer) {
        queue.async { [weak self] in
            guard let self else { return }
            state.withLock { s in
                s.seenThisSearch.insert(renderer.id)
                if let udn = renderer.udn, !udn.isEmpty {
                    s.seenThisSearch.insert(Self.udnKey(udn))
                }
            }
            let list: [DLNARenderer]? = renderersLock.withLock { current in
                if let index = current.firstIndex(where: {
                    $0.id == renderer.id
                        || ($0.udn != nil && renderer.udn != nil && Self.udnKey($0.udn!) == Self.udnKey(renderer.udn!))
                        || ($0.noUDNHostName != nil && $0.noUDNHostName == renderer.noUDNHostName)
                }) {
                    if current[index] == renderer { return nil }
                    current[index] = renderer
                    return current
                }
                current.append(renderer)
                return current
            }
            guard let list else { return }
            DispatchQueue.main.async { [weak self] in self?.onUpdate?(list) }
        }
    }

    deinit {
        CBridgeTokenRegistry.unregister(callbackToken)
        onUpdateLock.withLock { $0 = nil }
        onSearchLock.withLock { $0 = nil }
        let cancelBonjour: () -> Void = {
            let browser = self.state.withLock { s -> NWBrowser? in
                let old = s.bonjour
                s.bonjour = nil
                return old
            }
            browser?.stateUpdateHandler = nil
            browser?.cancel()
        }
        if DispatchQueue.getSpecific(key: queueKey) != nil {
            cancelBonjour()
        } else {
            queue.sync(execute: cancelBonjour)
        }
        quantap_ssdp_browser_destroy(handle)
    }

    func stop() {
        queue.async { [weak self] in
            guard let self else { return }
            let browser = state.withLock { s -> NWBrowser? in
                s.retrySearchWhenLocalNetworkReady = false
                s.searchGeneration += 1
                s.seenThisSearch = []
                let old = s.bonjour
                s.bonjour = nil
                return old
            }
            browser?.stateUpdateHandler = nil
            browser?.cancel()
            quantap_ssdp_browser_stop(handle)
        }
    }

    func search(reset: Bool = false) {
        queue.async { [weak self] in
            guard let self else { return }
            startBonjourProbeLocked()
            let generation = state.withLock { s -> Int? in
                s.retrySearchWhenLocalNetworkReady = true
                guard reset else { return nil }
                s.searchGeneration += 1
                s.seenThisSearch = []
                return s.searchGeneration
            }
            if let generation {
                queue.asyncAfter(deadline: .now() + 5) { [weak self] in
                    guard let self else { return }
                    let seen = state.withLock { s -> Set<String>? in
                        guard s.searchGeneration == generation else { return nil }
                        return s.seenThisSearch
                    }
                    guard let seen else { return }
                    let list = renderersLock.withLock { current -> [DLNARenderer] in
                        current.removeAll { renderer in
                            if seen.contains(renderer.id) { return false }
                            if let udn = renderer.udn, !udn.isEmpty, seen.contains(Self.udnKey(udn)) {
                                return false
                            }
                            return true
                        }
                        return current
                    }
                    DispatchQueue.main.async { [weak self] in self?.onUpdate?(list) }
                }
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
        let hasExisting = state.withLock { $0.bonjour != nil }
        guard !hasExisting else { return }
        let browser = NWBrowser(for: .bonjour(type: "_upnp._tcp", domain: nil), using: .tcp)
        let installed = state.withLock { s -> Bool in
            guard s.bonjour == nil else { return false }
            s.bonjour = browser
            return true
        }
        guard installed else {
            browser.cancel()
            return
        }
        browser.stateUpdateHandler = { [weak self] state in
            guard let self else { return }
            queue.async { [weak self] in
                guard let self, case .ready = state else { return }
                let shouldRetry = self.state.withLock { s -> Bool in
                    guard s.retrySearchWhenLocalNetworkReady else { return false }
                    s.retrySearchWhenLocalNetworkReady = false
                    return true
                }
                if shouldRetry {
                    startSearchLocked()
                }
            }
        }
        browser.start(queue: queue)
    }
}
