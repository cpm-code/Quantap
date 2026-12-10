import Foundation
@testable import QuantapCore
import XCTest

final class FileStatStampTests: XCTestCase {
    func testReadReturnsNilForMissingPathAndMatchesExistingFile() throws {
        XCTAssertNil(FileStatStamp.read(path: "/nonexistent/quantap/missing-\(UUID().uuidString)"))
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-stat-\(UUID().uuidString).tmp")
        defer { try? FileManager.default.removeItem(at: url) }
        try Data([1, 2, 3, 4]).write(to: url)
        let first = try XCTUnwrap(FileStatStamp.read(path: url.path))
        XCTAssertEqual(first.size, 4)
        XCTAssertEqual(FileStatStamp.read(path: url.path), first)
        try Data([1, 2, 3, 4, 5, 6]).write(to: url)
        let second = try XCTUnwrap(FileStatStamp.read(path: url.path))
        XCTAssertEqual(second.size, 6)
        XCTAssertNotEqual(first, second)
    }
}
