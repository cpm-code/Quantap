import Foundation
@testable import QuantapCore
import XCTest

final class LockedBoundedCacheTests: XCTestCase {
    func testMissingKeyReadsNil() {
        let cache = LockedBoundedCache<String, Int>(capacity: 2)
        XCTAssertNil(cache.value(for: "a"))
    }

    func testReplaceKeepsInsertionOrderSoTheOldestKeyIsEvicted() {
        let cache = LockedBoundedCache<String, Int>(capacity: 2)
        cache.store(1, for: "oldest")
        cache.store(2, for: "newer")
        cache.store(9, for: "oldest")
        cache.store(3, for: "third")
        XCTAssertNil(cache.value(for: "oldest"))
        XCTAssertEqual(cache.value(for: "newer"), 2)
        XCTAssertEqual(cache.value(for: "third"), 3)
    }

    func testCapacityOneKeepsOnlyTheLatestNewKey() {
        let cache = LockedBoundedCache<Int, String>(capacity: 1)
        cache.store("a", for: 1)
        cache.store("b", for: 2)
        XCTAssertNil(cache.value(for: 1))
        XCTAssertEqual(cache.value(for: 2), "b")
        cache.store("c", for: 2)
        XCTAssertEqual(cache.value(for: 2), "c")
    }

    func testStoreIfAbsentKeepsTheFirstValue() {
        let cache = LockedBoundedCache<String, Int>(capacity: 1)
        XCTAssertEqual(cache.storeIfAbsent(1, for: "a"), 1)
        XCTAssertEqual(cache.storeIfAbsent(2, for: "a"), 1)
        XCTAssertEqual(cache.value(for: "a"), 1)
        XCTAssertEqual(cache.storeIfAbsent(3, for: "b"), 3)
        XCTAssertNil(cache.value(for: "a"))
        XCTAssertEqual(cache.value(for: "b"), 3)
    }

    func testRemoveDropsTheKeyAndFreesCapacity() {
        let cache = LockedBoundedCache<String, Int>(capacity: 1)
        cache.store(1, for: "a")
        cache.remove("missing")
        cache.remove("a")
        XCTAssertNil(cache.value(for: "a"))
        cache.store(2, for: "b")
        XCTAssertEqual(cache.value(for: "b"), 2)
        XCTAssertNil(cache.value(for: "a"))
    }

    func testRemoveWhereDropsMatchingKeys() {
        let cache = LockedBoundedCache<String, Int>(capacity: 4)
        cache.store(1, for: "keep")
        cache.store(2, for: "drop-a")
        cache.store(3, for: "drop-b")
        cache.remove { $0.hasPrefix("drop") }
        XCTAssertEqual(cache.value(for: "keep"), 1)
        XCTAssertNil(cache.value(for: "drop-a"))
        XCTAssertNil(cache.value(for: "drop-b"))
        cache.store(4, for: "next")
        XCTAssertEqual(cache.value(for: "keep"), 1)
        XCTAssertEqual(cache.value(for: "next"), 4)
    }

    func testRemoveWhereOnAnEmptyMatchLeavesEntries() {
        let cache = LockedBoundedCache<String, Int>(capacity: 2)
        cache.store(1, for: "a")
        cache.remove { $0 == "nope" }
        XCTAssertEqual(cache.value(for: "a"), 1)
    }

    func testRemoveAllClearsEveryKey() {
        let cache = LockedBoundedCache<String, Int>(capacity: 2)
        cache.store(1, for: "a")
        cache.store(2, for: "b")
        cache.removeAll()
        XCTAssertNil(cache.value(for: "a"))
        XCTAssertNil(cache.value(for: "b"))
        cache.store(3, for: "c")
        XCTAssertEqual(cache.value(for: "c"), 3)
    }
}
