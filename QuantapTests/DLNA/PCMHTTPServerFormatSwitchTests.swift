import Foundation
import Network
@testable import Quantap
import Synchronization
import Testing

@Suite("PCMHTTPServer Mid-Stream Format Switch", .serialized)
struct PCMHTTPServerFormatSwitchTests {
    private func openRawStreamClient(url: URL) async throws -> (NWConnection, Data) {
        let host = NWEndpoint.Host(url.host ?? "127.0.0.1")
        let port = try #require(NWEndpoint.Port(rawValue: UInt16(url.port ?? 0)))
        let path = url.path.isEmpty ? "/" : url.path
        let conn = NWConnection(host: host, port: port, using: .tcp)
        let q = DispatchQueue(label: "quantap.test.http.client")
        conn.start(queue: q)

        try await withCheckedThrowingContinuation { (cont: CheckedContinuation<Void, Error>) in
            let done = Mutex(false)
            conn.stateUpdateHandler = { state in
                switch state {
                case .ready:
                    if done.withLock({ let was = $0; $0 = true; return !was }) {
                        cont.resume()
                    }
                case .failed(let error):
                    if done.withLock({ let was = $0; $0 = true; return !was }) {
                        cont.resume(throwing: error)
                    }
                default:
                    break
                }
            }
        }

        let request = Data("GET \(path) HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n".utf8)
        try await withCheckedThrowingContinuation { (cont: CheckedContinuation<Void, Error>) in
            conn.send(content: request, completion: .contentProcessed { error in
                if let error {
                    cont.resume(throwing: error)
                } else {
                    cont.resume()
                }
            })
        }

        var collected = Data()
        while collected.count < 512 {
            let chunk: Data? = try await withCheckedThrowingContinuation { cont in
                conn.receive(minimumIncompleteLength: 1, maximumLength: 2_048) { data, _, isComplete, error in
                    if let error {
                        cont.resume(throwing: error)
                    } else if let data, !data.isEmpty {
                        cont.resume(returning: data)
                    } else if isComplete {
                        cont.resume(returning: nil)
                    } else {
                        cont.resume(returning: Data())
                    }
                }
            }
            guard let chunk else { break }
            collected.append(chunk)
            if collected.range(of: Data("\r\n\r\n".utf8)) != nil, collected.count >= 128 {
                break
            }
        }
        return (conn, collected)
    }

    private func waitUntil(timeoutSeconds: Double = 2.0, _ predicate: () -> Bool) async -> Bool {
        let deadline = Date().addingTimeInterval(timeoutSeconds)
        while Date() < deadline {
            if predicate() { return true }
            try? await Task.sleep(for: .milliseconds(20))
        }
        return predicate()
    }

    private func wavHeaderBody(from response: Data) -> Data? {
        guard let sep = response.range(of: Data("\r\n\r\n".utf8)) else { return nil }
        return Data(response[sep.upperBound...])
    }

    private func readUInt32LE(_ data: Data, at offset: Int) -> UInt32? {
        guard offset + 4 <= data.count else { return nil }
        var value: UInt32 = 0
        _ = withUnsafeMutableBytes(of: &value) { dest in
            data.copyBytes(to: dest, from: offset..<(offset + 4))
        }
        return UInt32(littleEndian: value)
    }

    private func readUInt16LE(_ data: Data, at offset: Int) -> UInt16? {
        guard offset + 2 <= data.count else { return nil }
        var value: UInt16 = 0
        _ = withUnsafeMutableBytes(of: &value) { dest in
            data.copyBytes(to: dest, from: offset..<(offset + 2))
        }
        return UInt16(littleEndian: value)
    }

    @Test func midStreamAdoptFormatDropsClientAndServesNewWAVHeader() async throws {
        let fmt44 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let fmt96 = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 2.0, format: fmt44)
        let server = PCMHTTPServer(buffer: ring, format: fmt44)
        server.setStreamBody(.wav)
        try server.start(format: fmt44, bindAddress: "127.0.0.1")
        defer { server.stop() }

        let url = try #require(server.loopbackStreamURL)
        let (firstConn, firstResponse) = try await openRawStreamClient(url: url)
        defer { firstConn.cancel() }

        let firstHeaderText = String(decoding: firstResponse, as: UTF8.self)
        #expect(firstHeaderText.contains("200 OK"))
        let firstBody = try #require(wavHeaderBody(from: firstResponse))
        #expect(String(decoding: firstBody.prefix(4), as: UTF8.self) == "RIFF")
        #expect(readUInt32LE(firstBody, at: 24) == 44_100)
        #expect(readUInt16LE(firstBody, at: 34) == 16)

        // Mid-stream format switch must drop the live client and update the advertised format.
        ring.reset(to: fmt96)
        server.adoptFormat(fmt96, sinkContentBits: 24)
        #expect(server.format.matches(fmt96))
        let dropped = await waitUntil { server.chromeSnapshot(lanHost: "127.0.0.1").connectedClients == 0 }
        #expect(dropped)

        let secondURL = try #require(server.loopbackStreamURL)
        let (secondConn, secondResponse) = try await openRawStreamClient(url: secondURL)
        defer { secondConn.cancel() }

        let secondHeaderText = String(decoding: secondResponse, as: UTF8.self)
        #expect(secondHeaderText.contains("200 OK"))
        let secondBody = try #require(wavHeaderBody(from: secondResponse))
        #expect(String(decoding: secondBody.prefix(4), as: UTF8.self) == "RIFF")
        #expect(readUInt32LE(secondBody, at: 24) == 96_000)
        #expect(readUInt16LE(secondBody, at: 34) == 24)
    }

    @Test func midStreamBodySwitchToLPCMUpdatesServerState() async throws {
        let fmt = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 24, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 2.0, format: fmt)
        let server = PCMHTTPServer(buffer: ring, format: fmt)
        server.setStreamBody(.wav)
        try server.start(format: fmt, bindAddress: "127.0.0.1")
        defer { server.stop() }

        let url = try #require(server.loopbackStreamURL)
        let (conn, response) = try await openRawStreamClient(url: url)
        defer { conn.cancel() }
        #expect(String(decoding: response, as: UTF8.self).contains("200 OK"))

        server.setStreamBody(.lpcm)
        #expect(server.streamBody == .lpcm)
        let dropped = await waitUntil { server.chromeSnapshot(lanHost: "127.0.0.1").connectedClients == 0 }
        #expect(dropped)
    }
}
