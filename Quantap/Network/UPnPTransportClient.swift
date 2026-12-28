import Foundation
import Synchronization

final nonisolated class SSDPAdvertiser: Sendable {
    private let handleRef: SendableOpaquePointer
    private var handle: OpaquePointer {
        handleRef.pointer
    }

    private let callbackToken: UInt
    private let onDatagramLock = Mutex<(@Sendable (Data, String) -> Void)?>(nil)

    var onDatagram: (@Sendable (Data, String) -> Void)? {
        get { onDatagramLock.withLock { $0 } }
        set { onDatagramLock.withLock { $0 = newValue } }
    }

    init() {
        handleRef = SendableOpaquePointer(quantap_ssdp_advertiser_create())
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
            let handler = advertiser.onDatagram
            handler?(Data(bytes: data, count: Int(len)), String(cString: host))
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
    static let renderingControl = "urn:schemas-upnp-org:service:RenderingControl:1"

    static let serverUUID = persisted("upnp.server.uuid")
    static let rendererUUID = persisted("upnp.renderer.uuid")

    private static func persisted(_ key: String) -> String {
        if let value = AppSettingsStore.defaults.string(forKey: key), !value.isEmpty { return value }
        let value = UUID().uuidString
        AppSettingsStore.defaults.set(value, forKey: key)
        return value
    }
}

enum HTTPFetchBridge {
    struct Result: Sendable {
        var status: Int
        var body: Data
        var error: Int32
        var retryAfter: String?
        var ok: Bool {
            error == 0 && (200..<300).contains(status)
        }
    }

    private final class AsyncFetchBox: Sendable {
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
                let token = CBridgeTokenRegistry.retainRegister(box)
                let ctx = CBridgeTokenRegistry.rawContext(token)
                let taskID = startFetch(url, headers, body, timeout, maxBytes, noRedirect, isPost, queue, ctx) { status, bytes, len, error, retryAfterC, rawCtx in
                    guard let box = CBridgeTokenRegistry.takeRetained(rawCtx, as: AsyncFetchBox.self) else { return }
                    let data = if let bytes, len > 0 {
                        Data(bytes: bytes, count: Int(len))
                    } else {
                        Data()
                    }
                    let retryAfter = retryAfterC.map { String(cString: $0) }
                    let contToResume = box.state.withLock { s -> CheckedContinuation<Result, Never>? in
                        let c = s.continuation
                        s.continuation = nil
                        return c
                    }
                    contToResume?.resume(returning: Result(status: Int(status), body: data, error: error, retryAfter: retryAfter))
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
        _ cb: @escaping @convention(c) (Int32, UnsafePointer<UInt8>?, Int32, Int32, UnsafePointer<CChar>?, UnsafeMutableRawPointer?) -> Void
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

    enum SOAPError: LocalizedError, Equatable {
        case http(Int)
        case transport(Int32)
        case unreadable
        case fault(Int)
        var errorDescription: String? {
            switch self {
            case .http(let code):
                "UPnP SOAP HTTP \(code)"
            case .transport(let code):
                "UPnP SOAP transport error \(code)"
            case .unreadable:
                "UPnP SOAP reply was unreadable"
            case .fault(let code):
                code > 0 ? "UPnP SOAP fault \(code)" : "UPnP SOAP fault"
            }
        }
    }

    static var defaultTimeout: TimeInterval {
        quantap_upnp_soap_default_timeout()
    }

    static var protocolInfoTimeout: TimeInterval {
        quantap_upnp_soap_protocol_info_timeout()
    }

    private static let envelopeOpen =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
            + "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
            + "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">\n"
            + "  <s:Body>\n"
    private static let envelopeClose = "  </s:Body>\n</s:Envelope>\n"

    static func invoke(
        controlURL: URL,
        service: String,
        action: UPnPSOAPAction,
        body: String = "",
        timeout: TimeInterval = defaultTimeout,
        queue: DispatchQueue = ioQueue
    ) async throws -> String {
        let act = action.soap
        let envelope = envelopeOpen + "    <u:\(act) xmlns:u=\"\(service)\">\(body)</u:\(act)>\n" + envelopeClose
        let headers = "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPACTION: \"\(service)#\(act)\"\r\n"
        let result = await HTTPFetchBridge.post(
            url: controlURL,
            headers: headers,
            body: Data(envelope.utf8),
            timeout: timeout,
            maxBytes: Int(quantap_http_read_max_body_bytes()),
            noRedirect: true,
            queue: queue
        )
        return try reply(status: result.status, text: String(decoding: result.body, as: UTF8.self), error: result.error)
    }

    static func reply(_ out: QuantapHTTPFetchResult) throws -> String {
        let text = out.body.map {
            String(decoding: UnsafeBufferPointer(start: $0, count: Int(out.bodyLen)), as: UTF8.self)
        } ?? ""
        free(out.body)
        return try reply(status: Int(out.status), text: text, error: out.error)
    }

    static func reply(status: Int, text: String, error: Int32) throws -> String {
        if error == Int32(NSURLErrorCancelled) {
            throw CancellationError()
        }
        if error != 0, status == 0 || error != Int32(status) {
            throw SOAPError.transport(error)
        }
        let fault = text.withCString { xml in
            quantap_upnp_soap_body_is_fault(xml, Int32(text.utf8.count))
        }
        if fault != 0 {
            throw SOAPError.fault(faultCode(text))
        }
        guard (200..<300).contains(status) else {
            throw SOAPError.http(status)
        }
        return text
    }

    static func faultCode(_ text: String) -> Int {
        text.withCString { xml in
            Int(quantap_upnp_soap_fault_error_code(xml, Int32(text.utf8.count)))
        }
    }
}

enum AVTransport {
    private static let service = "urn:schemas-upnp-org:service:AVTransport:1"
    private static let transportQueue = DispatchQueue(label: "com.quantap.upnp.avtransport", qos: .userInitiated)

    static func setURI(controlURL: URL, streamURL: URL, format: StreamFormat, body: HTTPStreamBody = .default, title: String? = nil, artist: String? = nil) async throws {
        let didl = body.didlLite(streamURL: streamURL, format: format, title: title, artist: artist)
        guard !didl.isEmpty else { throw UPnPSOAP.SOAPError.unreadable }
        try await sendAsync(controlURL, .setAVTransportURI, streamURL.absoluteString, didl)
    }

    static func play(controlURL: URL) async throws {
        try await sendAsync(controlURL, .play)
    }

    static func stop(controlURL: URL) async throws {
        try await sendAsync(controlURL, .stop)
    }

    static func stopNow(controlURL: URL, timeout: TimeInterval = UPnPSOAP.defaultTimeout) throws {
        try send(controlURL, .stop, timeout: timeout)
    }

    static func isCancellationError(_ error: Error) -> Bool {
        Task.isCancelled || error is CancellationError || (error as? URLError)?.code == .cancelled
    }

    private static func escapeXML(_ raw: String) -> String {
        raw
            .replacingOccurrences(of: "&", with: "&amp;")
            .replacingOccurrences(of: "<", with: "&lt;")
            .replacingOccurrences(of: ">", with: "&gt;")
            .replacingOccurrences(of: "\"", with: "&quot;")
            .replacingOccurrences(of: "'", with: "&apos;")
    }

    private static func sendAsync(_ control: URL, _ action: UPnPSOAPAction, _ stream: String = "", _ didl: String = "") async throws {
        var inner = "<InstanceID>0</InstanceID>"
        switch action {
        case .play:
            inner += "<Speed>1</Speed>"
        case .setAVTransportURI:
            inner += "<CurrentURI>\(escapeXML(stream))</CurrentURI><CurrentURIMetaData>\(escapeXML(didl))</CurrentURIMetaData>"
        default:
            break
        }
        _ = try await UPnPSOAP.invoke(
            controlURL: control,
            service: service,
            action: action,
            body: inner,
            timeout: UPnPSOAP.defaultTimeout,
            queue: transportQueue
        )
    }

    private static func send(
        _ control: URL,
        _ action: UPnPSOAPAction,
        _ stream: String = "",
        _ didl: String = "",
        timeout: TimeInterval = UPnPSOAP.defaultTimeout
    ) throws {
        var out = QuantapHTTPFetchResult()
        QuantapCString.withCStrings(control.absoluteString, stream, didl) { c, s, d in
            quantap_upnp_av_invoke(c, action.policyCode, s, d, timeout, &out)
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

/// ConnectionManager handshake: renderer SinkProtocolInfo is the DAC cap.
enum ConnectionManager {
    static func getProtocolInfo(controlURL: URL) async throws -> RendererCapabilities {
        let xml = try await UPnPSOAP.invoke(
            controlURL: controlURL,
            service: UPnPIdentity.connectionManager,
            action: UPnPSOAPAction.getProtocolInfo,
            timeout: UPnPSOAP.protocolInfoTimeout
        )
        let sink = UPnPSOAPAction.element(xml, localName: "SinkProtocolInfo")
            ?? UPnPSOAPAction.element(xml, localName: "Sink")
            ?? ""
        return RendererCapabilities.parse(sinkProtocolInfo: UPnPSOAPAction.unescape(sink))
    }
}

typealias DMRTransportState = QuantapDMRTransportState
typealias DLNATransportStatus = QuantapDLNATransportStatus

extension QuantapDLNATransportStatus: Equatable, CaseIterable {
    public static func == (lhs: QuantapDLNATransportStatus, rhs: QuantapDLNATransportStatus) -> Bool {
        lhs.kind == rhs.kind && lhs.failedMessage == rhs.failedMessage
    }

    private var failedMessage: String {
        kind == Int32(quantapDLNATransportFailed) ? quantapBridgedFixedCString(failedMessageBuf) : ""
    }

    private static func make(_ kind: Int32) -> QuantapDLNATransportStatus {
        var status = QuantapDLNATransportStatus()
        status.kind = kind
        return status
    }

    static let idle = make(Int32(quantapDLNATransportIdle))
    static let searching = make(Int32(quantapDLNATransportSearching))
    static let selected = make(Int32(quantapDLNATransportSelected))
    static let serverOnly = make(Int32(quantapDLNATransportServerOnly))
    static let settingURI = make(Int32(quantapDLNATransportSettingURI))
    static let playing = make(Int32(quantapDLNATransportPlaying))
    static let stopped = make(Int32(quantapDLNATransportStopped))
    static let switching = make(Int32(quantapDLNATransportSwitching))
    static let noControlURL = make(Int32(quantapDLNATransportNoControlURL))

    static func failed(_ message: String) -> QuantapDLNATransportStatus {
        var status = make(Int32(quantapDLNATransportFailed))
        quantapBridgedCopyFixedCString(&status.failedMessageBuf, message)
        return status
    }

    public static var allCases: [QuantapDLNATransportStatus] {
        [
            .idle, .searching, .selected, .serverOnly, .settingURI,
            .playing, .stopped, .switching, .noControlURL, .failed(""),
        ]
    }

    var label: String {
        QuantapCString.fill(256) { buf, n in
            _ = failedMessage.withCString { quantap_dlna_transport_status_label(kind, $0, buf, n) }
        }
    }
}

/// Local DMR, MediaServer, and AVTransport match on this token instead of string equality.
enum UPnPSOAPAction: Equatable, Hashable, Sendable {
    case none
    case getProtocolInfo
    case getCurrentConnectionIDs
    case getCurrentConnectionInfo
    case browse
    case search
    case getSearchCapabilities
    case getSortCapabilities
    case getSystemUpdateID
    case setAVTransportURI
    case play
    case pause
    case stop
    case getTransportInfo
    case getPositionInfo
    case getDeviceCapabilities
    case getTransportSettings
    case getMediaInfo
    case seek
    case next
    case previous
    case setVolume
    case getVolume
    case setMute
    case getMute
    case getCurrentTransportActions
    case other(String)

    /// Spec tokens. `none` / `other` are parse-only.
    static let soapCases: [UPnPSOAPAction] = [
        .getProtocolInfo, .getCurrentConnectionIDs, .getCurrentConnectionInfo,
        .browse, .search, .getSearchCapabilities, .getSortCapabilities, .getSystemUpdateID,
        .setAVTransportURI, .play, .pause, .stop,
        .getTransportInfo, .getPositionInfo,
        .getDeviceCapabilities, .getTransportSettings, .getMediaInfo,
        .seek, .next, .previous,
        .setVolume, .getVolume, .setMute, .getMute,
        .getCurrentTransportActions,
    ]

    var wireName: String? {
        guard let cstr = quantap_soap_action_wire(policyCode) else { return nil }
        return QuantapCString.decode(cstr)
    }

    var soap: String {
        switch self {
        case .none: ""
        case .other(let raw): raw
        default: wireName ?? ""
        }
    }

    static func parse(_ raw: String) -> UPnPSOAPAction {
        let code = raw.withCString { quantap_soap_action_parse($0) }
        if code == Int32(quantapSOAPActionOther) { return .other(raw) }
        return fromPolicy(code)
    }

    var policyCode: Int32 {
        switch self {
        case .none: Int32(quantapSOAPActionNone)
        case .getProtocolInfo: Int32(quantapSOAPActionGetProtocolInfo)
        case .getCurrentConnectionIDs: Int32(quantapSOAPActionGetCurrentConnectionIDs)
        case .getCurrentConnectionInfo: Int32(quantapSOAPActionGetCurrentConnectionInfo)
        case .browse: Int32(quantapSOAPActionBrowse)
        case .search: Int32(quantapSOAPActionSearch)
        case .getSearchCapabilities: Int32(quantapSOAPActionGetSearchCapabilities)
        case .getSortCapabilities: Int32(quantapSOAPActionGetSortCapabilities)
        case .getSystemUpdateID: Int32(quantapSOAPActionGetSystemUpdateID)
        case .setAVTransportURI: Int32(quantapSOAPActionSetAVTransportURI)
        case .play: Int32(quantapSOAPActionPlay)
        case .pause: Int32(quantapSOAPActionPause)
        case .stop: Int32(quantapSOAPActionStop)
        case .getTransportInfo: Int32(quantapSOAPActionGetTransportInfo)
        case .getPositionInfo: Int32(quantapSOAPActionGetPositionInfo)
        case .getDeviceCapabilities: Int32(quantapSOAPActionGetDeviceCapabilities)
        case .getTransportSettings: Int32(quantapSOAPActionGetTransportSettings)
        case .getMediaInfo: Int32(quantapSOAPActionGetMediaInfo)
        case .seek: Int32(quantapSOAPActionSeek)
        case .next: Int32(quantapSOAPActionNext)
        case .previous: Int32(quantapSOAPActionPrevious)
        case .setVolume: Int32(quantapSOAPActionSetVolume)
        case .getVolume: Int32(quantapSOAPActionGetVolume)
        case .setMute: Int32(quantapSOAPActionSetMute)
        case .getMute: Int32(quantapSOAPActionGetMute)
        case .getCurrentTransportActions: Int32(quantapSOAPActionGetCurrentTransportActions)
        case .other: Int32(quantapSOAPActionOther)
        }
    }

    fileprivate static func fromPolicy(_ code: Int32) -> UPnPSOAPAction {
        switch code {
        case Int32(quantapSOAPActionNone): .none
        case Int32(quantapSOAPActionGetProtocolInfo): .getProtocolInfo
        case Int32(quantapSOAPActionGetCurrentConnectionIDs): .getCurrentConnectionIDs
        case Int32(quantapSOAPActionGetCurrentConnectionInfo): .getCurrentConnectionInfo
        case Int32(quantapSOAPActionBrowse): .browse
        case Int32(quantapSOAPActionSearch): .search
        case Int32(quantapSOAPActionGetSearchCapabilities): .getSearchCapabilities
        case Int32(quantapSOAPActionGetSortCapabilities): .getSortCapabilities
        case Int32(quantapSOAPActionGetSystemUpdateID): .getSystemUpdateID
        case Int32(quantapSOAPActionSetAVTransportURI): .setAVTransportURI
        case Int32(quantapSOAPActionPlay): .play
        case Int32(quantapSOAPActionPause): .pause
        case Int32(quantapSOAPActionStop): .stop
        case Int32(quantapSOAPActionGetTransportInfo): .getTransportInfo
        case Int32(quantapSOAPActionGetPositionInfo): .getPositionInfo
        case Int32(quantapSOAPActionGetDeviceCapabilities): .getDeviceCapabilities
        case Int32(quantapSOAPActionGetTransportSettings): .getTransportSettings
        case Int32(quantapSOAPActionGetMediaInfo): .getMediaInfo
        case Int32(quantapSOAPActionSeek): .seek
        case Int32(quantapSOAPActionNext): .next
        case Int32(quantapSOAPActionPrevious): .previous
        case Int32(quantapSOAPActionSetVolume): .setVolume
        case Int32(quantapSOAPActionGetVolume): .getVolume
        case Int32(quantapSOAPActionSetMute): .setMute
        case Int32(quantapSOAPActionGetMute): .getMute
        case Int32(quantapSOAPActionGetCurrentTransportActions): .getCurrentTransportActions
        default: .none
        }
    }
}
