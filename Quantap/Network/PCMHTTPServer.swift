import Foundation
import Synchronization

final nonisolated class PCMHTTPServer: Sendable {
    let http = TinyHTTPServer(label: "com.quantap.http.server")
    private let rawHandle: SendableOpaquePointer
    var raw: OpaquePointer {
        rawHandle.pointer
    }

    private let callbackToken: UInt
    private let bufferLock: Mutex<PCMRingBuffer>
    var buffer: PCMRingBuffer {
        get { bufferLock.withLock { $0 } }
        set { bufferLock.withLock { $0 = newValue } }
    }

    private struct URLCache: Sendable {
        var port: UInt16 = 0
        var lanHost = ""
        var body: HTTPStreamBody = .default
        var loopback: URL?
        var lan: URL?
        var description: URL?
    }

    private struct State: Sendable {
        var format: StreamFormat
        var ringBytesPerFrame: Int
        var sourceCaps = RendererCapabilities.unknown
        var streamBody: HTTPStreamBody = .default
        var wavUnknownLength = false
        var prerollSeconds: TimeInterval = HTTPStreamPace.loopbackLeadSeconds
        var didlTitle: String?
        var didlArtist: String?
        var urlCache = URLCache()
    }

    private let state: Mutex<State>

    init(buffer: PCMRingBuffer, format: StreamFormat) {
        bufferLock = Mutex(buffer)
        state = Mutex(State(format: format, ringBytesPerFrame: format.bytesPerFrame))
        rawHandle = SendableOpaquePointer(Self.makeRaw(http.queue))
        callbackToken = CBridgeTokenRegistry.allocate()
        CBridgeTokenRegistry.bind(callbackToken, to: self)
        Self.installRing(raw, callbackToken)
        http.onRequest = { [weak self] request, connection in self?.handle(request, connection) }
    }

    deinit {
        CBridgeTokenRegistry.unregister(callbackToken)
        http.sync {
            stopLocked()
            quantap_pcmhttp_server_destroy(raw)
        }
    }

    var server: OpaquePointer {
        raw
    }

    private static func makeRaw(_ queue: DispatchQueue) -> OpaquePointer {
        quantap_pcmhttp_server_create(queue)
    }

    private static func installRing(_ raw: OpaquePointer, _ token: UInt) {
        let ops = QuantapPCMHTTPRingOps(
            readFn: Self.readFn, dropFn: Self.dropFn, secondsFn: Self.secondsFn,
            ctx: CBridgeTokenRegistry.rawContext(token)
        )
        quantap_pcmhttp_server_set_ring_ops(raw, ops)
    }

    private static let readFn: QuantapPCMHTTPReadFn = { dest, maxLen, contentBpf, ringBpf, ctx in
        guard let dest,
              let server = CBridgeTokenRegistry.lookup(ctx, as: PCMHTTPServer.self)
        else { return 0 }
        return Int32(server.buffer.readHTTPPump(
            into: dest, maxLength: Int(maxLen), contentBytesPerFrame: Int(contentBpf), ringBytesPerFrame: Int(ringBpf)
        ))
    }

    private static let dropFn: QuantapPCMHTTPDropFn = { kind, seconds, ctx in
        guard let server = CBridgeTokenRegistry.lookup(ctx, as: PCMHTTPServer.self) else { return }
        if kind == 0 { server.buffer.dropAvailable() }
        else if kind == 1 { server.buffer.dropToLive() }
        else { server.buffer.dropToSeconds(seconds) }
    }

    private static let secondsFn: QuantapPCMHTTPSecondsFn = { kind, ctx in
        guard let server = CBridgeTokenRegistry.lookup(ctx, as: PCMHTTPServer.self) else { return 0 }
        return kind == 0 ? server.buffer.bufferedSeconds : server.buffer.liveSeconds
    }

    private(set) var format: StreamFormat {
        get { http.sync { state.withLock { $0.format } } }
        set {
            http.sync {
                state.withLock { $0.format = newValue }
                pushState()
            }
        }
    }

    var sourceCaps: RendererCapabilities {
        get { http.sync { state.withLock { $0.sourceCaps } } }
        set {
            http.sync {
                state.withLock { $0.sourceCaps = newValue }
                pushState()
            }
        }
    }

    var streamBody: HTTPStreamBody {
        get { http.sync { state.withLock { $0.streamBody } } }
        set { setStreamBody(newValue) }
    }

    var wavUnknownLength: Bool {
        get { http.sync { state.withLock { $0.wavUnknownLength } } }
        set { setWAVUnknownLength(newValue) }
    }

    var prerollSeconds: TimeInterval {
        get { http.sync { state.withLock { $0.prerollSeconds } } }
        set {
            http.sync {
                state.withLock { $0.prerollSeconds = newValue }
                pushState()
            }
        }
    }

    var didlTitle: String? {
        get { http.sync { state.withLock { $0.didlTitle } } }
        set {
            http.sync {
                state.withLock { $0.didlTitle = newValue }
                pushState()
            }
        }
    }

    var didlArtist: String? {
        get { http.sync { state.withLock { $0.didlArtist } } }
        set {
            http.sync {
                state.withLock { $0.didlArtist = newValue }
                pushState()
            }
        }
    }

    private func connectedClientsLocked() -> Int {
        Int(quantap_pcmhttp_server_connected_clients(server))
    }

    private func bytesSentLocked() -> Int {
        Int(quantap_pcmhttp_server_bytes_sent(server))
    }

    var bytesSent: Int {
        http.sync { bytesSentLocked() }
    }

    var port: UInt16 {
        http.port
    }

    var loopbackStreamURL: URL? {
        http.sync { makeURL(0, nil) }
    }

    var lanStreamURL: URL? {
        guard http.port != 0 else { return nil }
        let host = LANAddress.ipv4()
        return http.sync { makeURL(1, host) }
    }

    var descriptionURL: URL? {
        guard http.port != 0 else { return nil }
        let host = LANAddress.ipv4()
        return http.sync { makeURL(2, host) }
    }

    private func cachedURLsLocked(port currentPort: UInt16, lanHost: String) -> (loopback: URL?, lan: URL?, description: URL?) {
        guard currentPort != 0 else {
            state.withLock {
                if $0.urlCache.port != 0 { $0.urlCache = URLCache() }
            }
            return (nil, nil, nil)
        }
        let (cached, body) = state.withLock { ($0.urlCache, $0.streamBody) }
        if cached.port == currentPort, cached.lanHost == lanHost, cached.body == body {
            return (cached.loopback, cached.lan, cached.description)
        }
        applyPort(currentPort)
        let loopback = urlString(0, nil).flatMap(URL.init(string:))
        let lan = urlString(1, lanHost).flatMap(URL.init(string:))
        let description = urlString(2, lanHost).flatMap(URL.init(string:))
        state.withLock {
            $0.urlCache = URLCache(
                port: currentPort,
                lanHost: lanHost,
                body: body,
                loopback: loopback,
                lan: lan,
                description: description
            )
        }
        return (loopback, lan, description)
    }

    func chromeSnapshot(lanHost: String) -> (
        loopback: URL?,
        lan: URL?,
        description: URL?,
        connectedClients: Int,
        bytesSent: Int,
        format: StreamFormat
    ) {
        http.sync {
            let clients = connectedClientsLocked()
            let sent = bytesSentLocked()
            let urls = cachedURLsLocked(port: http.port, lanHost: lanHost)
            let format = state.withLock { $0.format }
            return (urls.loopback, urls.lan, urls.description, clients, sent, format)
        }
    }

    func snapshotURLs() -> (loopback: URL?, lan: URL?, description: URL?) {
        http.sync {
            cachedURLsLocked(port: http.port, lanHost: LANAddress.ipv4())
        }
    }

    func streamNeedsRearm(pcmWaiting: Bool) -> Bool {
        http.sync {
            quantap_pcmhttp_server_needs_rearm(server, ProcessInfo.processInfo.systemUptime, pcmWaiting ? 1 : 0) != 0
        }
    }

    func start(format: StreamFormat, sourceCaps: RendererCapabilities = .unknown, bindAddress: String? = "127.0.0.1") throws {
        try http.sync {
            stopLocked()
            state.withLock {
                $0.format = format
                $0.ringBytesPerFrame = format.bytesPerFrame
                $0.sourceCaps = sourceCaps
            }
            pushState()
            _ = http.setBindAddress(bindAddress)
            try http.start()
            applyPort(http.port)
        }
        notePipe(format, format.bytesPerFrame)
    }

    func stop() {
        http.sync { stopLocked() }
    }

    func stopLocked() {
        http.stop()
        dropLive()
        applyPort(0)
        state.withLock { $0.urlCache = URLCache() }
    }

    func adoptFormat(_ pipe: StreamFormat, sinkContentBits: Int) {
        let next = pipe.httpSinkFormat(contentBits: sinkContentBits)
        var changed = false
        http.sync {
            changed = state.withLock { s in
                let didChange = !s.format.matches(next) || s.ringBytesPerFrame != pipe.bytesPerFrame
                s.ringBytesPerFrame = pipe.bytesPerFrame
                s.format = next
                return didChange
            }
            pushState()
            if changed { dropLive() }
        }
        if changed {
            notePipe(next, pipe.bytesPerFrame)
        }
    }

    func setBuffer(_ ring: PCMRingBuffer) {
        http.sync { dropLive(); buffer = ring }
    }

    func setStreamBody(_ body: HTTPStreamBody) {
        http.sync {
            let changed = state.withLock { s in
                let didChange = s.streamBody != body
                s.streamBody = body
                return didChange
            }
            pushState()
            if changed { dropLive() }
        }
    }

    func setWAVUnknownLength(_ on: Bool) {
        http.sync {
            let shouldDrop = state.withLock { s in
                let changed = s.wavUnknownLength != on
                s.wavUnknownLength = on
                return changed && s.streamBody.sendsWAVHeader
            }
            pushState()
            if shouldDrop { dropLive() }
        }
    }

    func dropLive() {
        quantap_pcmhttp_server_drop_live(server)
    }

    func dropToLive() {
        http.sync { buffer.dropToLive() }
    }

    func applyPort(_ port: UInt16) {
        quantap_pcmhttp_server_set_port(server, port)
    }

    func notePipe(_ format: StreamFormat, _ ringBpf: Int) {
        quantap_http_packed_pipe_note(format.sampleRate, Int32(format.bitDepth), Int32(format.channels), Int32(ringBpf))
    }

    func makeURL(_ which: Int32, _ host: String?) -> URL? {
        applyPort(http.port)
        return urlString(which, host).flatMap(URL.init(string:))
    }

    func urlString(_ which: Int32, _ host: String?) -> String? {
        QuantapCString.fillIf(256) { buf, n in
            host.withOptionalCString { quantap_pcmhttp_server_url(server, $0, which, buf, n) == 0 }
        }
    }

    func handle(_ request: HTTPRequest, _ connection: HTTPTCPConnection) {
        guard let raw = connection.rawHandle else { return }
        let currentPort = http.port
        let host = LANAddress.ipv4()
        let lan: String? = http.sync {
            guard currentPort != 0 else { return nil }
            applyPort(currentPort)
            return urlString(1, host)
        }
        let base = "http://\(host):\(currentPort)/"
        QuantapCString.withCStrings(request.path, request.action.soap, lan ?? "", base) { pathC, soapC, lanC, baseC in
            request.body.withUnsafeBytes { rawBody in
                quantap_pcmhttp_server_handle(
                    server,
                    request.method.kind,
                    pathC,
                    soapC,
                    rawBody.bindMemory(to: UInt8.self).baseAddress,
                    Int32(request.body.count),
                    lan == nil ? nil : lanC,
                    baseC,
                    raw
                )
            }
        }
    }

    func pushState() {
        let s = state.withLock { $0 }
        let body = s.streamBody.policyCode
        let proto: String = if s.sourceCaps.rates.isEmpty, s.sourceCaps.modes.isEmpty {
            "http-get:*:audio/wav:*,http-get:*:\(s.format.dlnaMimeType):*"
        } else {
            s.sourceCaps.sinkProtocolInfo
        }
        let port = http.port
        QuantapCString.withCStrings(proto, s.didlTitle ?? "", s.didlArtist ?? "") { p, t, a in
            QuantapCString.withCStrings(UPnPIdentity.serverUUID, UPnPIdentity.serverName, UPnPIdentity.manufacturer) { uuid, name, maker in
                quantap_pcmhttp_server_push_state(
                    server, s.format.sampleRate, Int32(s.format.bitDepth), Int32(s.format.channels),
                    Int32(s.format.bytesPerFrame), Int32(s.ringBytesPerFrame), s.format.isFloat ? 1 : 0,
                    body, s.wavUnknownLength ? 1 : 0, s.prerollSeconds, t, a, p, uuid, name, maker, port
                )
            }
        }
    }
}
