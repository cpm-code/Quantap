import Foundation
import Synchronization

final nonisolated class SSDPAdvertiser: @unchecked Sendable {
    private let handle: OpaquePointer
    private let callbackToken: UInt
    var onDatagram: ((Data, String) -> Void)?

    init() {
        handle = quantap_ssdp_advertiser_create()
        callbackToken = CBridgeTokenRegistry.allocate()
        CBridgeTokenRegistry.bind(callbackToken, to: self)
        installDatagramHandler()
    }

    private func installDatagramHandler() {
        let ctx = CBridgeTokenRegistry.rawContext(callbackToken)
        quantap_ssdp_advertiser_set_on_datagram(handle, { data, len, host, ctx in
            guard len > 0,
                  let advertiser = CBridgeTokenRegistry.lookup(ctx, as: SSDPAdvertiser.self)
            else { return }
            advertiser.onDatagram?(Data(bytes: data, count: Int(len)), String(cString: host))
        }, ctx)
    }

    deinit {
        CBridgeTokenRegistry.unregister(callbackToken)
        quantap_ssdp_advertiser_destroy(handle)
    }

    func start() {
        quantap_ssdp_advertiser_start(handle, LANAddress.preferredBSDName)
    }

    func refreshMembership() {
        quantap_ssdp_advertiser_refresh(handle, LANAddress.preferredBSDName)
    }

    func stop() {
        quantap_ssdp_advertiser_stop(handle)
    }

    func setServer(location: URL?) {
        setRole(0, UPnPIdentity.serverUUID, location)
    }

    func setRenderer(location: URL?) {
        setRole(1, UPnPIdentity.rendererUUID, location)
    }

    private func setRole(_ renderer: Int32, _ uuid: String, _ location: URL?) {
        QuantapCString.withCStrings(uuid, location?.absoluteString ?? "") { u, loc in
            quantap_ssdp_advertiser_set_role(handle, renderer, u, loc)
        }
    }
}

enum UPnPIdentity {
    static let manufacturer = "Quantap"
    static let serverName = "Quantap"
    static let rendererName = "Quantap Test"
    static let connectionManager = "urn:schemas-upnp-org:service:ConnectionManager:1"

    static let serverUUID = persisted("upnp.server.uuid")
    static let rendererUUID = persisted("upnp.renderer.uuid")

    private static func persisted(_ key: String) -> String {
        if let value = AppSettingsStore.defaults.string(forKey: key), !value.isEmpty { return value }
        let value = UUID().uuidString
        AppSettingsStore.defaults.set(value, forKey: key)
        return value
    }
}

enum HTTPFetchDoor {
    struct Result: Sendable {
        var status: Int
        var body: Data
        var error: Int32
        var ok: Bool {
            error == 0 && (200..<300).contains(status)
        }
    }

    private final class AsyncFetchBox: @unchecked Sendable {
        struct State {
            var taskID: Int64 = 0
            var cancelled = false
            var continuation: CheckedContinuation<Result, Never>?
        }

        let state = Mutex(State())
    }

    static func get(
        url: URL,
        headers: String? = nil,
        timeout: TimeInterval,
        maxBytes: Int,
        noRedirect: Bool,
        queue: DispatchQueue
    ) async -> Result {
        await runAsync(url, headers, Data(), timeout, maxBytes, noRedirect, false, queue)
    }

    static func post(
        url: URL,
        headers: String?,
        body: Data,
        timeout: TimeInterval,
        maxBytes: Int,
        noRedirect: Bool,
        queue: DispatchQueue
    ) async -> Result {
        await runAsync(url, headers, body, timeout, maxBytes, noRedirect, true, queue)
    }

    private static func runAsync(
        _ url: URL,
        _ headers: String?,
        _ body: Data,
        _ timeout: TimeInterval,
        _ maxBytes: Int,
        _ noRedirect: Bool,
        _ isPost: Bool,
        _ queue: DispatchQueue
    ) async -> Result {
        let box = AsyncFetchBox()
        return await withTaskCancellationHandler {
            await withCheckedContinuation { cont in
                let earlyCancel = box.state.withLock { s -> Bool in
                    s.continuation = cont
                    return s.cancelled
                }
                if earlyCancel {
                    let contToResume = box.state.withLock { s -> CheckedContinuation<Result, Never>? in
                        let c = s.continuation
                        s.continuation = nil
                        return c
                    }
                    contToResume?.resume(returning: Result(status: 0, body: Data(), error: Int32(NSURLErrorCancelled)))
                    return
                }
                let ctx = Unmanaged.passRetained(box).toOpaque()
                let taskID = startFetch(url, headers, body, timeout, maxBytes, noRedirect, isPost, queue, ctx) { status, bytes, len, error, rawCtx in
                    guard let rawCtx else { return }
                    let box = Unmanaged<AsyncFetchBox>.fromOpaque(rawCtx).takeRetainedValue()
                    let data = (bytes != nil && len > 0) ? Data(bytes: bytes!, count: Int(len)) : Data()
                    let contToResume = box.state.withLock { s -> CheckedContinuation<Result, Never>? in
                        let c = s.continuation
                        s.continuation = nil
                        return c
                    }
                    contToResume?.resume(returning: Result(status: Int(status), body: data, error: error))
                }
                let shouldCancel = box.state.withLock { s -> Bool in
                    s.taskID = taskID
                    return s.cancelled && taskID > 0
                }
                if shouldCancel {
                    cancelFetch(taskID)
                }
            }
        } onCancel: {
            let taskID = box.state.withLock { s -> Int64 in
                s.cancelled = true
                return s.taskID
            }
            if taskID > 0 {
                cancelFetch(taskID)
            }
        }
    }

    private static func startFetch(
        _ url: URL,
        _ headers: String?,
        _ body: Data,
        _ timeout: TimeInterval,
        _ maxBytes: Int,
        _ noRedirect: Bool,
        _ isPost: Bool,
        _ queue: DispatchQueue,
        _ ctx: UnsafeMutableRawPointer,
        _ cb: @escaping @convention(c) (Int32, UnsafePointer<UInt8>?, Int32, Int32, UnsafeMutableRawPointer?) -> Void
    ) -> Int64 {
        QuantapCString.withCStrings(url.absoluteString, headers ?? "") { urlC, headerC in
            body.withUnsafeBytes { raw in
                quantap_http_fetch_start(
                    isPost ? 1 : 0, urlC, headers == nil ? nil : headerC,
                    raw.baseAddress?.assumingMemoryBound(to: UInt8.self), Int32(body.count),
                    timeout, Int32(maxBytes), noRedirect ? 1 : 0, queue, cb, ctx
                )
            }
        }
    }

    private static func cancelFetch(_ taskID: Int64) {
        quantap_http_fetch_cancel(taskID)
    }
}

enum UPnPSOAP {
    private static let ioQueue = DispatchQueue(label: "com.quantap.upnp.soap", qos: .userInitiated, attributes: .concurrent)

    enum SOAPError: LocalizedError {
        case http(Int)
        case transport(Int32)
        var errorDescription: String? {
            switch self {
            case .http(let code):
                "UPnP SOAP HTTP \(code)"
            case .transport(let code):
                "UPnP SOAP transport error \(code)"
            }
        }
    }

    static var defaultTimeout: TimeInterval {
        quantap_upnp_soap_default_timeout()
    }

    static var protocolInfoTimeout: TimeInterval {
        quantap_upnp_soap_protocol_info_timeout()
    }

    static func invoke(
        controlURL: URL,
        service: String,
        action: UPnPSOAPAction,
        body: String = "",
        timeout: TimeInterval = defaultTimeout
    ) async throws -> String {
        try await withCheckedThrowingContinuation { continuation in
            ioQueue.async {
                var out = QuantapHTTPFetchResult()
                controlURL.absoluteString.withCString { u in service.withCString { s in action.soap.withCString { a in body.withCString {
                    quantap_upnp_soap_invoke(u, s, a, $0, timeout, &out)
                } } } }
                do {
                    try continuation.resume(returning: reply(out))
                } catch {
                    continuation.resume(throwing: error)
                }
            }
        }
    }

    static func reply(_ out: QuantapHTTPFetchResult) throws -> String {
        let text = out.body.map {
            String(decoding: UnsafeBufferPointer(start: $0, count: Int(out.bodyLen)), as: UTF8.self)
        } ?? ""
        free(out.body)
        if out.error != 0 {
            throw SOAPError.transport(out.error)
        }
        guard (200..<300).contains(Int(out.status)) else {
            throw SOAPError.http(Int(out.status))
        }
        return text
    }
}

enum AVTransport {
    private static let ioQueue = DispatchQueue(label: "com.quantap.upnp.avtransport", qos: .userInitiated, attributes: .concurrent)

    static func setURI(controlURL: URL, streamURL: URL, format: StreamFormat, body: HTTPStreamBody = .default, title: String? = nil, artist: String? = nil) async throws {
        let didl = body.didlLite(streamURL: streamURL, format: format, title: title, artist: artist)
        try await sendAsync(controlURL, .setAVTransportURI, streamURL.absoluteString, didl)
    }

    static func setURINow(controlURL: URL, streamURL: URL, format: StreamFormat, body: HTTPStreamBody = .default, title: String? = nil, artist: String? = nil) throws {
        try send(controlURL, .setAVTransportURI, streamURL.absoluteString, body.didlLite(streamURL: streamURL, format: format, title: title, artist: artist))
    }

    static func play(controlURL: URL) async throws {
        try await sendAsync(controlURL, .play)
    }

    static func playNow(controlURL: URL) throws {
        try send(controlURL, .play)
    }

    static func stop(controlURL: URL) async throws {
        try await sendAsync(controlURL, .stop)
    }

    private static func sendAsync(_ control: URL, _ action: UPnPSOAPAction, _ stream: String = "", _ didl: String = "") async throws {
        try await withCheckedThrowingContinuation { continuation in
            ioQueue.async {
                do {
                    try send(control, action, stream, didl)
                    continuation.resume()
                } catch {
                    continuation.resume(throwing: error)
                }
            }
        }
    }

    private static func send(_ control: URL, _ action: UPnPSOAPAction, _ stream: String = "", _ didl: String = "") throws {
        var out = QuantapHTTPFetchResult()
        QuantapCString.withCStrings(control.absoluteString, stream, didl) { c, s, d in
            quantap_upnp_av_invoke(c, action.policyCode, s, d, UPnPSOAP.defaultTimeout, &out)
        }
        _ = try UPnPSOAP.reply(out)
    }
}

typealias RemoteRendererPCMRateMenuSelection = QuantapRemoteRendererPCMRateMenu

extension QuantapRemoteRendererPCMRateMenu: Hashable {
    public static func == (lhs: Self, rhs: Self) -> Bool {
        lhs.isChoose == rhs.isChoose && lhs.hertz == rhs.hertz
    }

    public func hash(into hasher: inout Hasher) {
        hasher.combine(isChoose)
        hasher.combine(hertz)
    }

    static let choose = QuantapRemoteRendererPCMRateMenu(isChoose: 1, hertz: 0)

    static func hertz(_ hz: Int) -> QuantapRemoteRendererPCMRateMenu {
        QuantapRemoteRendererPCMRateMenu(isChoose: 0, hertz: Int32(hz))
    }

    var tag: String {
        QuantapCString.fill(24) { quantap_remote_renderer_pcm_rate_menu_tag(isChoose, hertz, $0, $1) }
    }

    static func parse(_ tag: String) -> RemoteRendererPCMRateMenuSelection? {
        var out = QuantapRemoteRendererPCMRateMenu()
        guard quantap_remote_renderer_pcm_rate_menu_parse(tag, &out) != 0 else { return nil }
        return out
    }
}

typealias RemoteRendererPCMDepthMenuSelection = QuantapRemoteRendererPCMDepthMenu

extension QuantapRemoteRendererPCMDepthMenu: Hashable {
    public static func == (lhs: Self, rhs: Self) -> Bool {
        lhs.isChoose == rhs.isChoose && lhs.bits == rhs.bits
    }

    public func hash(into hasher: inout Hasher) {
        hasher.combine(isChoose)
        hasher.combine(bits)
    }

    static let legalBits = [16, 24, 32]
    static let choose = QuantapRemoteRendererPCMDepthMenu(isChoose: 1, bits: 0)

    static func bits(_ bits: Int) -> QuantapRemoteRendererPCMDepthMenu {
        QuantapRemoteRendererPCMDepthMenu(isChoose: 0, bits: Int32(bits))
    }

    var tag: String {
        QuantapCString.fill(24) { quantap_remote_renderer_pcm_depth_menu_tag(isChoose, bits, $0, $1) }
    }

    static func parse(_ tag: String) -> RemoteRendererPCMDepthMenuSelection? {
        var out = QuantapRemoteRendererPCMDepthMenu()
        guard quantap_remote_renderer_pcm_depth_menu_parse(tag, &out) != 0 else { return nil }
        return out
    }
}
