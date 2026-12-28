import CoreAudio
import Foundation
import Synchronization

// Quantap's own UPnP MediaRenderer on this Mac; SOAP control and the stream pull run in C++ `UPnPDMRRenderer`.

private func setSourceToSinkEgressAccepting(_ on: Bool) {
    SourceToSinkDeadlineBridge.setEgressAccepting(on)
}

final nonisolated class LocalMediaRenderer: Sendable {
    private struct LoopbackURLCache: Sendable {
        var port: UInt16 = 0
        var location: URL?
        var controlURL: URL?
        var connectionManagerURL: URL?
    }

    private struct CachedURIState: Sendable {
        var generation: UInt64 = 0
        var value: String?
    }

    private struct CallbackSlots: Sendable {
        var onError: (@Sendable (String) -> Void)?
        var onState: (@Sendable (String) -> Void)?
        var streamPort: @Sendable () -> UInt16 = { 0 }
    }

    let http = TinyHTTPServer(label: "com.quantap.http.renderer")
    let playRing = PCMRingBuffer(capacitySeconds: 1.0, format: .fallback)
    private let callbackToken: UInt
    private let loopbackCache = Mutex(LoopbackURLCache())
    private let cachedURI = Mutex(CachedURIState())
    private let callbacks = Mutex(CallbackSlots())
    private let rawHandle: SendableOpaquePointer
    var raw: OpaquePointer {
        rawHandle.pointer
    }

    var outputDeviceID: AudioDeviceID {
        get { readOutputDevice() }
        set { writeOutputDevice(newValue) }
    }

    var formatHint: StreamFormat {
        get { readFormatHint() }
        set { writeFormatHint(newValue) }
    }

    var onError: (@Sendable (String) -> Void)? {
        get { callbacks.withLock { $0.onError } }
        set { callbacks.withLock { $0.onError = newValue } }
    }

    var onState: (@Sendable (String) -> Void)? {
        get { callbacks.withLock { $0.onState } }
        set { callbacks.withLock { $0.onState = newValue } }
    }

    /// Port of Quantap's PCM server, the only stream this renderer pulls.
    var streamPort: @Sendable () -> UInt16 {
        get { callbacks.withLock { $0.streamPort } }
        set { callbacks.withLock { $0.streamPort = newValue } }
    }

    init() {
        let token = CBridgeTokenRegistry.allocate()
        callbackToken = token
        let ptr = quantap_dmr_renderer_create(
            http.queue, Self.eventFn, CBridgeTokenRegistry.rawContext(token)
        )
        rawHandle = SendableOpaquePointer(ptr)
        CBridgeTokenRegistry.bind(token, to: self)
        http.onRequest = { [weak self] request, connection in self?.handle(request, connection) }
    }

    deinit {
        CBridgeTokenRegistry.unregister(callbackToken)
        http.sync {
            http.stopLocked()
            quantap_dmr_renderer_destroy(raw)
        }
    }

    var bytesReceived: Int {
        Int(quantap_dmr_renderer_bytes_received(raw))
    }

    var hopState: DMRTransportState {
        transport(blocking: false)
    }

    var hopURI: String {
        let (gen, cached) = cachedURI.withLock { ($0.generation, $0.value) }
        if let cached {
            return cached
        }
        let uri = QuantapCString.fill(1_024) { quantap_dmr_renderer_uri(raw, $0, $1) }
        cachedURI.withLock { state in
            if state.generation == gen {
                state.value = uri
            }
        }
        return uri
    }

    var device: DLNARenderer? {
        let urls = cachedLoopbackURLs()
        guard let location = urls.location, let controlURL = urls.controlURL else { return nil }
        return DLNARenderer(
            name: UPnPIdentity.rendererName,
            location: location,
            controlURL: controlURL,
            connectionManagerURL: urls.connectionManagerURL,
            kind: .localRenderer
        )
    }

    var lanLocation: URL? {
        let currentPort = http.port
        return currentPort != 0 ? URL(string: "http://\(LANAddress.ipv4()):\(currentPort)/description.xml") : nil
    }

    var controlURL: URL? {
        cachedLoopbackURLs().controlURL
    }

    var connectionManagerURL: URL? {
        cachedLoopbackURLs().connectionManagerURL
    }

    private func cachedLoopbackURLs() -> LoopbackURLCache {
        let port = http.port
        return loopbackCache.withLock { cache in
            if cache.port == port {
                return cache
            }
            if port == 0 {
                cache = LoopbackURLCache()
            } else {
                cache = LoopbackURLCache(
                    port: port,
                    location: URL(string: "http://127.0.0.1:\(port)/description.xml"),
                    controlURL: URL(string: "http://127.0.0.1:\(port)/AVTransport/control"),
                    connectionManagerURL: URL(string: "http://127.0.0.1:\(port)/ConnectionManager/control")
                )
            }
            return cache
        }
    }

    /// Drop an outstanding HTTP GET without touching DAC exclusive or IO.
    func cancelPull() {
        quantap_dmr_renderer_halt(raw)
        cachedURI.withLock {
            $0.generation &+= 1
            $0.value = nil
        }
    }

    func transport(blocking: Bool) -> DMRTransportState {
        var state = DMRTransportState()
        state.kind = quantap_dmr_renderer_state(raw, blocking ? 1 : 0)
        return state
    }

    func start() throws {
        _ = http.setBindAddress("127.0.0.1")
        try http.start()
    }

    func waitUntilListening() async -> DLNARenderer? {
        _ = await http.waitUntilListening()
        return device
    }

    /// A Stop that a Play will follow keeps exclusive and the HALOutput (`LocalDACStopPolicy`).
    func stop(reason _: LocalDACStopReason) async {
        stopNow(cancelExistingPull: true)
    }

    private func stopNow(cancelExistingPull: Bool) {
        if cancelExistingPull {
            cancelPull()
        }
        _ = SourceToSinkDeadlineBridge.releaseRendererRing()
        _ = SourceToSinkControlBridge.bind(SessionExecutionControl.activeLoop.controlLoopRef)
        _ = SourceToSinkControlBridge.enterSilentFrames(SessionExecutionControl.activeLoop.controlLoopRef, MixHuntFade.outFrames)
        playRing.wipe()
    }

    func handle(_ request: HTTPRequest, _ connection: HTTPTCPConnection) {
        let lan = LANAddress.ipv4(), base = "http://\(lan):\(http.port)/", body = request.body
        QuantapCString.withCStrings(request.path, request.action.soap, lan, base) { path, soap, lanC, baseC in
            UPnPIdentity.rendererUUID.withCString { uuid in
                body.withUnsafeBytes { bytes in
                    quantap_dmr_renderer_handle(
                        raw, request.method.kind, path, soap,
                        bytes.bindMemory(to: UInt8.self).baseAddress, Int32(body.count),
                        lanC, baseC, uuid, connection.rawHandle
                    )
                }
            }
        }
        cachedURI.withLock {
            $0.generation &+= 1
            $0.value = nil
        }
    }

    func startSink(format: StreamFormat) {
        guard outputDeviceID != 0 else {
            return onError?("Local renderer has no Local DAC to take exclusive") ?? ()
        }
        let accepting = transport(blocking: true) == .playing
        if !SourceToSinkDeadlineBridge.playRendererRing(
            playRing.cRing, format: format, accepting: accepting
        ) {
            onError?("Local renderer could not adopt the Source→Sink deadline on device \(outputDeviceID)")
            return
        }
        onState?("DMR sink \(format.shortLabel) on device \(outputDeviceID) via Source→Sink HTTP")
    }

    private static let eventFn: QuantapDMRRendererEventFn = { kind, event, ctx in
        guard let renderer = CBridgeTokenRegistry.lookup(ctx, as: LocalMediaRenderer.self) else {
            return 0
        }
        return renderer.on(Int(kind), event.pointee)
    }

    /// Routes C++ pull and SOAP events onto the play ring and Local DAC; Reset returns the frame stride.
    private func on(_ kind: Int, _ e: QuantapDMREvent) -> Int32 {
        let format = e.fromHint != 0 ? formatHint : StreamFormat.live(
            sampleRate: e.rate, bitDepth: Int(e.bits), channels: Int(e.channels)
        )
        switch kind {
        case quantapDMREventWrite:
            if let bytes = e.bytes { playRing.write(bytes: bytes, length: Int(e.len)) }
        case quantapDMREventReset:
            playRing.resetForSetup(format: format)
            playRing.setMode(.live)
            return Int32(format.bytesPerFrame)
        case quantapDMREventSink:
            if e.flag != 0 { setSourceToSinkEgressAccepting(true) }
            startSink(format: format)
        case quantapDMREventEgress:
            setSourceToSinkEgressAccepting(e.flag != 0)
        case quantapDMREventStop:
            stopNow(cancelExistingPull: false)
        case quantapDMREventError, quantapDMREventState:
            (kind == quantapDMREventError ? onError : onState)?(e.text.map { QuantapCString.decode($0) } ?? "")
        case quantapDMREventSinkProtocol:
            if let out = e.out {
                _ = HALAudioDevice.capabilities(of: outputDeviceID).sinkProtocolInfo.withCString {
                    strlcpy(out, $0, Int(e.cap))
                }
            }
        case quantapDMREventStreamPort:
            return Int32(streamPort())
        default:
            break
        }
        return 0
    }
}

extension LocalMediaRenderer {
    func hogAssociatedDAC(format: StreamFormat) {
        formatHint = format
        setFrame(format.bytesPerFrame, clear: false)
        playRing.resetForSetup(format: format)
    }

    func wipePlayRing() {
        setFrame(0, clear: true)
        playRing.wipe()
    }

    func resetPlayRing(to format: StreamFormat) {
        formatHint = format
        setFrame(format.bytesPerFrame, clear: true)
        playRing.reset(to: format)
        playRing.setMode(.live)
    }

    private func setFrame(_ bytesPerFrame: Int, clear: Bool) {
        quantap_dmr_renderer_set_frame(raw, Int32(bytesPerFrame), clear ? 1 : 0)
    }

    private func readOutputDevice() -> AudioDeviceID {
        quantap_dmr_renderer_output_device(raw)
    }

    private func writeOutputDevice(_ deviceID: AudioDeviceID) {
        quantap_dmr_renderer_set_output_device(raw, deviceID)
    }

    private func readFormatHint() -> StreamFormat {
        var rate = 0.0
        var bits: Int32 = 0
        var channels: Int32 = 0
        quantap_dmr_renderer_format_hint(raw, &rate, &bits, &channels)
        return StreamFormat(sampleRate: rate, bitDepth: Int(bits), channels: Int(channels))
    }

    private func writeFormatHint(_ format: StreamFormat) {
        quantap_dmr_renderer_set_format_hint(raw, format.sampleRate, Int32(format.bitDepth), Int32(format.channels))
    }
}
