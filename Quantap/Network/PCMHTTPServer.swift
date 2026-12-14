import Foundation

final nonisolated class PCMHTTPServer: @unchecked Sendable {
    let http = TinyHTTPServer(label: "com.quantap.http.server")
    let raw: OpaquePointer
    private let callbackToken: UInt
    var buffer: PCMRingBuffer
    var _format: StreamFormat
    var _ringBytesPerFrame = 0
    var _sourceCaps = RendererCapabilities.unknown
    var _streamBody: HTTPStreamBody = .default
    var _wavUnknownLength = false
    var _prerollSeconds: TimeInterval = HTTPStreamPace.loopbackLeadSeconds
    private struct URLCache {
        var port: UInt16 = 0
        var lanHost = ""
        var body: HTTPStreamBody = .default
        var loopback: URL?
        var lan: URL?
        var description: URL?
    }

    var _didlTitle: String?
    var _didlArtist: String?
    private var _urlCache = URLCache()

    init(buffer: PCMRingBuffer, format: StreamFormat) {
        self.buffer = buffer
        _format = format
        _ringBytesPerFrame = format.bytesPerFrame
        raw = Self.makeRaw(http.queue)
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
        get { http.sync { _format } }
        set { http.sync { _format = newValue; pushState() } }
    }

    var sourceCaps: RendererCapabilities {
        get { http.sync { _sourceCaps } }
        set { http.sync { _sourceCaps = newValue; pushState() } }
    }

    var streamBody: HTTPStreamBody {
        get { http.sync { _streamBody } }
        set { setStreamBody(newValue) }
    }

    var wavUnknownLength: Bool {
        get { http.sync { _wavUnknownLength } }
        set { setWAVUnknownLength(newValue) }
    }

    var prerollSeconds: TimeInterval {
        get { http.sync { _prerollSeconds } }
        set { http.sync { _prerollSeconds = newValue; pushState() } }
    }

    var didlTitle: String? {
        get { http.sync { _didlTitle } }
        set { http.sync { _didlTitle = newValue; pushState() } }
    }

    var didlArtist: String? {
        get { http.sync { _didlArtist } }
        set { http.sync { _didlArtist = newValue; pushState() } }
    }

    private func connectedClientsLocked() -> Int {
        Int(quantap_pcmhttp_server_connected_clients(server))
    }

    private func bytesSentLocked() -> Int {
        Int(quantap_pcmhttp_server_bytes_sent(server))
    }

    var connectedClients: Int {
        http.sync { connectedClientsLocked() }
    }

    var bytesSent: Int {
        http.sync { bytesSentLocked() }
    }

    var port: UInt16 {
        http.port
    }

    var streamURL: URL? {
        loopbackStreamURL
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
            if _urlCache.port != 0 { _urlCache = URLCache() }
            return (nil, nil, nil)
        }
        if _urlCache.port == currentPort, _urlCache.lanHost == lanHost, _urlCache.body == _streamBody {
            return (_urlCache.loopback, _urlCache.lan, _urlCache.description)
        }
        applyPort(currentPort)
        let loopback = urlString(0, nil).flatMap(URL.init(string:))
        let lan = urlString(1, lanHost).flatMap(URL.init(string:))
        let description = urlString(2, lanHost).flatMap(URL.init(string:))
        _urlCache = URLCache(
            port: currentPort,
            lanHost: lanHost,
            body: _streamBody,
            loopback: loopback,
            lan: lan,
            description: description
        )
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
            return (urls.loopback, urls.lan, urls.description, clients, sent, _format)
        }
    }

    func snapshotURLs() -> (loopback: URL?, lan: URL?, description: URL?) {
        http.sync {
            cachedURLsLocked(port: http.port, lanHost: LANAddress.ipv4())
        }
    }

    var hasLiveStreamClient: Bool {
        http.sync { quantap_pcmhttp_server_has_live(server) != 0 }
    }

    func streamNeedsRearm(pcmWaiting: Bool) -> Bool {
        http.sync {
            quantap_pcmhttp_server_needs_rearm(server, ProcessInfo.processInfo.systemUptime, pcmWaiting ? 1 : 0) != 0
        }
    }

    func start(format: StreamFormat, sourceCaps: RendererCapabilities = .unknown, bindAddress: String? = "127.0.0.1") throws {
        try http.sync {
            stopLocked()
            _format = format
            _sourceCaps = sourceCaps
            pushState()
            _ = http.setBindAddress(bindAddress)
            try http.start()
            applyPort(http.port)
        }
    }

    func waitUntilListening(timeout: TimeInterval = 2) async -> URL? {
        let deadline = Date().addingTimeInterval(timeout)
        // start() binds synchronously; this only covers a caller racing start().
        while Date() < deadline {
            if http.port != 0 { return loopbackStreamURL }
            if case .stop = await CancelledWait.sleep(nanoseconds: 20_000_000) { break }
        }
        return http.port != 0 ? loopbackStreamURL : nil
    }

    func stop() {
        http.sync { stopLocked() }
    }

    func stopLocked() {
        http.stop()
        dropLive()
        applyPort(0)
        _urlCache = URLCache()
    }

    func adoptFormat(_ pipe: StreamFormat, sinkContentBits: Int) {
        let next = pipe.httpSinkFormat(contentBits: sinkContentBits)
        http.sync {
            let changed = !_format.matches(next) || _ringBytesPerFrame != pipe.bytesPerFrame
            _ringBytesPerFrame = pipe.bytesPerFrame
            _format = next
            pushState()
            if changed { dropLive() }
        }
        notePipe(next, pipe.bytesPerFrame)
    }

    func setBuffer(_ ring: PCMRingBuffer) {
        http.sync { dropLive(); buffer = ring }
    }

    func setStreamBody(_ body: HTTPStreamBody) {
        http.sync {
            let changed = _streamBody != body
            _streamBody = body
            pushState()
            if changed { dropLive() }
        }
    }

    func setWAVUnknownLength(_ on: Bool) {
        http.sync {
            let changed = _wavUnknownLength != on
            _wavUnknownLength = on
            pushState()
            if changed, _streamBody.sendsWAVHeader { dropLive() }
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
            quantap_pcmhttp_server_handle(server, request.method.kind, pathC, soapC, lan == nil ? nil : lanC, baseC, raw)
        }
    }

    func pushState() {
        let body = _streamBody.policyCode
        let proto: String = if _sourceCaps.rates.isEmpty, _sourceCaps.modes.isEmpty {
            "http-get:*:audio/wav:*,http-get:*:\(_format.dlnaMimeType):*"
        } else {
            _sourceCaps.sinkProtocolInfo
        }
        QuantapCString.withCStrings(proto, _didlTitle ?? "", _didlArtist ?? "") { p, t, a in
            QuantapCString.withCStrings(UPnPIdentity.serverUUID, UPnPIdentity.serverName, UPnPIdentity.manufacturer) { uuid, name, maker in
                quantap_pcmhttp_server_push_state(
                    server, _format.sampleRate, Int32(_format.bitDepth), Int32(_format.channels),
                    Int32(_format.bytesPerFrame), Int32(_ringBytesPerFrame), _format.isFloat ? 1 : 0,
                    body, _wavUnknownLength ? 1 : 0, _prerollSeconds, t, a, p, uuid, name, maker, http.port
                )
            }
        }
    }
}
