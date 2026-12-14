import Foundation
import Synchronization

typealias HTTPRearmReason = QuantapHTTPRearmReason

typealias HTTPMethod = QuantapHTTPMethod

extension QuantapHTTPMethod: Equatable {
    private func otherString() -> String {
        withUnsafeBytes(of: otherBuf) { raw in
            let bytes = raw.prefix { $0 != 0 }
            return String(decoding: bytes, as: UTF8.self)
        }
    }

    public static func == (lhs: QuantapHTTPMethod, rhs: QuantapHTTPMethod) -> Bool {
        lhs.kind == rhs.kind && lhs.otherString() == rhs.otherString()
    }
}

extension QuantapHTTPMethod {
    static let get = make(kind: 0, other: "")
    static let head = make(kind: 1, other: "")
    static let post = make(kind: 2, other: "")
    static let knownCases: [HTTPMethod] = [.get, .head, .post]

    static func other(_ raw: String) -> HTTPMethod {
        make(kind: 3, other: raw)
    }

    private static func make(kind: Int32, other: String) -> HTTPMethod {
        var method = HTTPMethod()
        other.withCString { quantap_http_method_make(kind, $0, &method) }
        return method
    }

    var token: String {
        QuantapCString.fill(48) { quantap_http_method_token_paint(self, $0, $1) }
    }

    var isPost: Bool {
        kind == 2
    }

    static func parse(_ raw: String) -> HTTPMethod {
        var method = HTTPMethod()
        raw.withCString { quantap_http_method_parse($0, &method) }
        return method
    }
}

struct HTTPRequest: Equatable {
    private static let soapQuoteTrim = CharacterSet(charactersIn: "\"")

    var method: HTTPMethod
    var path: String
    var headers: [String: String]
    var body: Data

    var action: UPnPSOAPAction {
        if let soap = headers["soapaction"] {
            if let hash = soap.lastIndex(of: "#") {
                return UPnPSOAPAction.parse(String(soap[soap.index(after: hash)...].trimmingCharacters(in: Self.soapQuoteTrim)))
            }
            return UPnPSOAPAction.parse(soap.trimmingCharacters(in: Self.soapQuoteTrim))
        }
        if let match = UPnPSOAPAction.tag(body, prefix: "u:") {
            return UPnPSOAPAction.parse(match)
        }
        return .none
    }

    static func method(_ kind: Int32, other: String) -> HTTPMethod {
        switch kind {
        case Int32(quantapHTTPMethodGet): .get
        case Int32(quantapHTTPMethodHead): .head
        case Int32(quantapHTTPMethodPost): .post
        default: .other(other)
        }
    }
}

private typealias OpaquePointerHandle = UncheckedSendableBox<OpaquePointer?>

final nonisolated class TinyHTTPServer: Sendable {
    private struct State: Sendable {
        var server = OpaquePointerHandle(nil)
        var boundPort: UInt16 = 0
        var onRequest: (@Sendable (HTTPRequest, HTTPTCPConnection) -> Void)?
    }

    let queue: DispatchQueue
    private let state = Mutex(State())
    private let callbackToken: UInt
    private let requestCB: QuantapHTTPTCPRequestCallback

    var serverRaw: OpaquePointer? {
        state.withLock { $0.server }.value
    }

    var boundPort: UInt16 {
        get { state.withLock { $0.boundPort } }
        set { state.withLock { $0.boundPort = newValue } }
    }

    var onRequest: (@Sendable (HTTPRequest, HTTPTCPConnection) -> Void)? {
        get { state.withLock { $0.onRequest } }
        set { state.withLock { $0.onRequest = newValue } }
    }

    init(label: String = "com.quantap.http") {
        queue = DispatchQueue.quantapSerial(label: label, qos: .userInteractive)
        let token = CBridgeTokenRegistry.allocate()
        callbackToken = token
        requestCB = { conn, methodKind, methodOther, path, headerPairs, body, bodyLen, ctx in
            CBridgeTokenRegistry.lookup(ctx, as: TinyHTTPServer.self)?.deliverRequest(
                conn, methodKind, methodOther, path, headerPairs, body, bodyLen
            )
        }
        CBridgeTokenRegistry.bind(token, to: self)
        let raw = Self.createRaw(queue, requestCB, CBridgeTokenRegistry.rawContext(token))
        state.withLock { $0.server = OpaquePointerHandle(raw) }
    }

    private static func createRaw(
        _ queue: DispatchQueue,
        _ requestCB: @escaping QuantapHTTPTCPRequestCallback,
        _ ctx: UnsafeMutableRawPointer
    ) -> OpaquePointer? {
        quantap_http_listener_create(queue, requestCB, nil, ctx)
    }

    deinit {
        CBridgeTokenRegistry.unregister(callbackToken)
        sync {
            if let raw = serverRaw {
                quantap_http_tcp_server_destroy(raw)
            }
        }
    }

    var isOnQueue: Bool {
        queue.isCurrentQuantapSerial
    }

    func sync<T>(_ body: () throws -> T) rethrows -> T {
        try queue.syncReentrant(body)
    }

    var port: UInt16 {
        boundPort
    }

    func setBindAddress(_ ipv4: String?) -> Bool {
        sync {
            guard let serverRaw else { return false }
            return ipv4.withOptionalCString { quantap_http_tcp_server_set_bind_address(serverRaw, $0) != 0 }
        }
    }

    func start() throws {
        try sync { try startLocked() }
    }

    private func readServerPortLocked() -> UInt16 {
        serverRaw.map { quantap_http_tcp_server_port($0) } ?? 0
    }

    func startLocked() throws {
        stopLocked()
        _ = quantap_http_tcp_server_ensure(serverRaw, 0)
        boundPort = readServerPortLocked()
        guard boundPort != 0 else { throw URLError(.cannotConnectToHost) }
    }

    func waitUntilListening(timeout: TimeInterval = 2) async -> UInt16 {
        let deadline = ContinuousClock.now + .seconds(timeout)
        // start() binds synchronously; this only covers a caller racing start().
        while ContinuousClock.now < deadline {
            if port != 0 { return port }
            if case .stop = await CancelledWait.sleep(nanoseconds: 20_000_000) { return port }
        }
        return port
    }

    func stop() {
        sync { stopLocked() }
    }

    func stopLocked() {
        if let serverRaw { quantap_http_tcp_server_stop(serverRaw) }
        boundPort = 0
    }

    func deliverRequest(
        _ conn: OpaquePointer?,
        _ methodKind: Int32,
        _ methodOther: UnsafePointer<CChar>?,
        _ path: UnsafePointer<CChar>?,
        _ headerPairs: UnsafePointer<CChar>?,
        _ body: UnsafePointer<UInt8>?,
        _ bodyLen: Int32
    ) {
        guard let conn, let path else { return }
        onRequest?(
            HTTPRequest(
                method: HTTPRequest.method(
                    methodKind,
                    other: methodOther.map { QuantapCString.decode($0) } ?? ""
                ),
                path: QuantapCString.decode(path),
                headers: quantap_http_header_pairs_find(headerPairs, "soapaction")
                    .map { ["soapaction": QuantapCString.decode($0)] } ?? [:],
                body: (bodyLen > 0 && body != nil) ? Data(bytes: body!, count: Int(bodyLen)) : Data()
            ),
            HTTPTCPConnection(takingOwnership: conn)
        )
    }
}

final class HTTPTCPConnection: Sendable {
    private let handle: OpaquePointerHandle

    init(takingOwnership conn: OpaquePointer) {
        handle = OpaquePointerHandle(conn)
    }

    deinit {
        if let raw = handle.value {
            quantap_http_tcp_connection_release(raw)
        }
    }

    var rawHandle: OpaquePointer? {
        handle.value
    }
}
