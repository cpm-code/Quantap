import Foundation
import Network
@testable import Quantap
import Synchronization
import Testing

@Suite("Network Renderer Disconnect & Timeout", .serialized)
@MainActor
final class NetworkRendererDisconnectAndTimeoutTests {
    private func makeRenderer(port: UInt16, udn: String = "uuid:drop-test") throws -> DLNARenderer {
        try DLNARenderer(
            name: "Drop Test Renderer",
            location: #require(URL(string: "http://127.0.0.1:\(port)/desc.xml")),
            controlURL: URL(string: "http://127.0.0.1:\(port)/ctl"),
            connectionManagerURL: URL(string: "http://127.0.0.1:\(port)/cm"),
            kind: .remoteRenderer,
            udn: udn
        )
    }

    @Test func ssdpByebyeWhilePlayingRollsBackSelectionState() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let renderer = try makeRenderer(port: 18_999, udn: "uuid:bye-renderer")
        session.lan.mergeRenderers([renderer])
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        session.lan.setDLNAStatus(.playing)
        #expect(session.lan.selectedRenderer?.id == renderer.id)

        // Discovery drops the disappeared renderer; selection clears when not streaming.
        session.lan.mergeRenderers([])
        #expect(session.lan.dlnaStatus != .noControlURL)
        #expect(session.lan.selectedRenderer == nil)
    }

    @Test func halfClosedTCPResponseDuringPlayFailsCleanlyAndAllowsRetry() async throws {
        let server = HalfCloseSOAPServer()
        try server.start()
        defer { server.stop() }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        try session.http.start(format: StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2))
        let renderer = try makeRenderer(port: server.port)
        session.gridHuntState = .playing
        session.setIsStreaming(true)
        session.lan.mergeRenderers([renderer])
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)

        server.setDropConnection(true)
        await session.output.playRemoteHTTP()
        #expect(session.lan.dlnaStatus != .playing)
        #expect(DashboardStatusBadge.isFailure(session.captureModel.status))

        // Once the renderer accepts requests again, retry succeeds cleanly.
        server.setDropConnection(false)
        await session.output.playRemoteHTTP()
        #expect(session.lan.dlnaStatus == .playing)
    }
}

private final class HalfCloseSOAPServer: Sendable {
    private struct State {
        var listener: NWListener?
        var port: UInt16 = 0
        var dropConnection = true
    }

    private let state = Mutex(State())
    var port: UInt16 {
        state.withLock { $0.port }
    }

    func setDropConnection(_ drop: Bool) {
        state.withLock { $0.dropConnection = drop }
    }

    func start() throws {
        let params = NWParameters.tcp
        params.requiredLocalEndpoint = .hostPort(host: .ipv4(.loopback), port: .any)
        let listener = try NWListener(using: params)
        let ready = DispatchSemaphore(value: 0)
        listener.stateUpdateHandler = { state in
            if case .ready = state { ready.signal() }
            if case .failed = state { ready.signal() }
        }
        listener.newConnectionHandler = { [weak self] connection in
            self?.accept(connection)
        }
        listener.start(queue: DispatchQueue(label: "quantap.test.soap.drop"))
        guard ready.wait(timeout: .now() + 2) == .success, let assigned = listener.port else {
            throw URLError(.cannotConnectToHost)
        }
        state.withLock {
            $0.listener = listener
            $0.port = assigned.rawValue
        }
    }

    func stop() {
        let listener = state.withLock { st -> NWListener? in
            let l = st.listener
            st.listener = nil
            return l
        }
        listener?.cancel()
    }

    private func accept(_ connection: NWConnection) {
        connection.start(queue: DispatchQueue(label: "quantap.test.soap.drop.conn"))
        connection.receive(minimumIncompleteLength: 1, maximumLength: 16_384) { [weak self] data, _, _, _ in
            guard let self else {
                connection.cancel()
                return
            }
            if state.withLock({ $0.dropConnection }) {
                connection.cancel()
                return
            }
            let text = data.flatMap { String(data: $0, encoding: .utf8) } ?? ""
            let action = if text.contains("#Stop") || text.contains(">Stop<") || text.contains("Stop>") {
                "Stop"
            } else if text.contains("SetAVTransportURI") {
                "SetAVTransportURI"
            } else if text.contains("#Play") || text.contains(">Play<") {
                "Play"
            } else {
                "other"
            }
            let soap = "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><u:\(action)Response xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\"/></s:Body></s:Envelope>"
            let response = "HTTP/1.1 200 OK\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nContent-Length: \(soap.utf8.count)\r\nConnection: close\r\n\r\n\(soap)"
            connection.send(content: Data(response.utf8), completion: .contentProcessed { _ in
                connection.cancel()
            })
        }
    }
}
