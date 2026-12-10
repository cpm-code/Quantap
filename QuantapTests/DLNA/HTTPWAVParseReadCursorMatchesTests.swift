@testable import Quantap
import XCTest

extension HTTPWAVParseTests {
    /// Status line + headers from C++ `HTTPServeDoor` (extras sorted by key).
    private static func header(status: Int, reason: String, contentType: String, bodyCount: Int, close: Bool, extra: [String: String]) -> String {
        let extras = extra.keys.sorted().map { "\($0): \(extra[$0] ?? "")\r\n" }.joined()
        var buf = [CChar](repeating: 0, count: 1_024)
        let written = reason.withCString { r in contentType.withCString { c in extras.withCString { e in
            quantap_http_serve_header_write(&buf, Int32(buf.count), Int32(status), r, c, Int32(bodyCount), close ? 1 : 0, extras.isEmpty ? nil : e)
        } } }
        return String(decoding: buf.prefix(Int(max(written, 0))).map { UInt8(bitPattern: $0) }, as: UTF8.self)
    }

    func testResponseHeaderKeepsContentLengthForHEADAndSortsExtras() throws {
        let header = Self.header(
            status: 405,
            reason: "Method Not Allowed",
            contentType: "text/plain",
            bodyCount: 0,
            close: true,
            extra: ["Allow": QuantapCString.decode(quantap_http_serve_allow_header()), "Accept-Ranges": "none"]
        )
        XCTAssertTrue(header.hasPrefix("HTTP/1.1 405 Method Not Allowed\r\n"), header)
        XCTAssertTrue(header.contains("Content-Length: 0\r\n"), header)
        XCTAssertTrue(header.contains("Connection: close\r\n"), header)
        XCTAssertTrue(header.hasSuffix("\r\n\r\n"), header)
        let accept = try XCTUnwrap(header.range(of: "Accept-Ranges:")?.lowerBound)
        let allow = try XCTUnwrap(header.range(of: "Allow: GET, HEAD, POST\r\n")?.lowerBound)
        XCTAssertLessThan(accept, allow, "extras are emitted in sorted order")

        let keepAlive = Self.header(status: 200, reason: "OK", contentType: "text/xml", bodyCount: 1_234, close: false, extra: [:])
        XCTAssertFalse(keepAlive.contains("Connection: close"))
        XCTAssertTrue(keepAlive.contains("Content-Length: 1234\r\n"), "HEAD advertises the GET length")
    }

    func http(
        _ requestLine: String,
        headers: [String: String] = [:],
        extraLines: [String] = [],
        body: Data = Data()
    ) -> Data {
        var text = requestLine + "\r\n"
        for (key, value) in headers {
            text += "\(key): \(value)\r\n"
        }
        for line in extraLines {
            text += line + "\r\n"
        }
        text += "\r\n"
        var data = Data(text.utf8)
        data.append(body)
        return data
    }

    func le16(_ value: UInt16) -> [UInt8] {
        [UInt8(value & 0xFF), UInt8(value >> 8)]
    }

    func le32(_ value: UInt32) -> [UInt8] {
        [
            UInt8(value & 0xFF),
            UInt8((value >> 8) & 0xFF),
            UInt8((value >> 16) & 0xFF),
            UInt8((value >> 24) & 0xFF),
        ]
    }

    func chunk(_ id: String, _ payload: Data) -> Data {
        var data = Data(id.utf8)
        data.append(contentsOf: le32(UInt32(payload.count)))
        data.append(payload)
        if payload.count % 2 == 1 { data.append(0) }
        return data
    }

    func riff(_ chunks: [Data]) -> Data {
        var body = Data()
        for chunk in chunks {
            body.append(chunk)
        }
        var data = Data("RIFF".utf8)
        data.append(contentsOf: le32(UInt32(4 + body.count)))
        data.append(contentsOf: Data("WAVE".utf8))
        data.append(body)
        return data
    }

    func fmtPayload(channels: Int, rate: Int, depth: Int) -> Data {
        var payload = Data()
        payload.append(contentsOf: le16(1))
        payload.append(contentsOf: le16(UInt16(channels)))
        payload.append(contentsOf: le32(UInt32(rate)))
        let bytesPerFrame = channels * max(depth / 8, 1)
        payload.append(contentsOf: le32(UInt32(rate * bytesPerFrame)))
        payload.append(contentsOf: le16(UInt16(bytesPerFrame)))
        payload.append(contentsOf: le16(UInt16(depth)))
        return payload
    }
}

/// Test-side request parse over C++ `quantap_http_read_verdict` (production reads in C++).
extension HTTPRequest {
    static func parse(_ data: Data) -> HTTPRequest? {
        var cursor = QuantapHTTPReadCursor(scannedCount: 0, headerEndOffset: -1)
        quantap_http_read_cursor_init(&cursor)
        var kind: Int32 = 0, reject: Int32 = 0, methodKind: Int32 = 0, bodyLen: Int32 = 0
        var path = [CChar](repeating: 0, count: 4_096), other = [CChar](repeating: 0, count: 64), pairs = [CChar](repeating: 0, count: 8_192)
        var body = [UInt8](repeating: 0, count: Int(quantap_http_read_max_body_bytes()))
        let ok = data.withUnsafeBytes { raw in
            quantap_http_read_verdict(
                raw.bindMemory(to: UInt8.self).baseAddress, Int32(data.count), &cursor, &kind, &reject, &methodKind,
                &other, Int32(other.count), &path, Int32(path.count), &pairs, Int32(pairs.count), &body, Int32(body.count), &bodyLen
            )
        }
        guard ok != 0, kind == Int32(quantapHTTPReadRequest) else { return nil }
        var headers: [String: String] = [:], index = 0
        while index < pairs.count, pairs[index] != 0 {
            let key = QuantapCString.decode(pairs[index...])
            index += key.utf8.count + 1
            let value = index < pairs.count ? QuantapCString.decode(pairs[index...]) : ""
            headers[key] = value
            index += value.utf8.count + 1
        }
        let method = HTTPRequest.method(methodKind, other: QuantapCString.decode(other))
        return HTTPRequest(method: method, path: QuantapCString.decode(path), headers: headers, body: Data(body.prefix(Int(bodyLen))))
    }
}
