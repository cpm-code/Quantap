import Foundation
@testable import QuantapCore
import Testing

@Suite
struct FileStatStampTests {
    @Test func testReadReturnsNilForMissingPathAndMatchesExistingFile() throws {
        #expect(FileStatStamp.read(path: "/nonexistent/quantap/missing-\(UUID().uuidString)") == nil)
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-stat-\(UUID().uuidString).tmp")
        defer { try? FileManager.default.removeItem(at: url) }
        try Data([1, 2, 3, 4]).write(to: url)
        let first = try #require(FileStatStamp.read(path: url.path))
        #expect(first.size == 4)
        #expect(FileStatStamp.read(path: url.path) == first)
        try Data([1, 2, 3, 4, 5, 6]).write(to: url)
        let second = try #require(FileStatStamp.read(path: url.path))
        #expect(second.size == 6)
        #expect(first != second)
    }
}
