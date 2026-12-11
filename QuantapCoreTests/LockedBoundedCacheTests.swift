import Foundation
@testable import QuantapCore
import Testing

@Suite
struct LockedBoundedCacheTests {
    @Test func testMissingKeyReadsNil() {
        let cache = LockedBoundedCache<String, Int>(capacity: 2)
        #expect(cache.value(for: "a") == nil)
    }

    @Test func testReplaceKeepsInsertionOrderSoTheOldestKeyIsEvicted() {
        let cache = LockedBoundedCache<String, Int>(capacity: 2)
        cache.store(1, for: "oldest")
        cache.store(2, for: "newer")
        cache.store(9, for: "oldest")
        cache.store(3, for: "third")
        #expect(cache.value(for: "oldest") == nil)
        #expect(cache.value(for: "newer") == 2)
        #expect(cache.value(for: "third") == 3)
    }

    @Test func testCapacityOneKeepsOnlyTheLatestNewKey() {
        let cache = LockedBoundedCache<Int, String>(capacity: 1)
        cache.store("a", for: 1)
        cache.store("b", for: 2)
        #expect(cache.value(for: 1) == nil)
        #expect(cache.value(for: 2) == "b")
        cache.store("c", for: 2)
        #expect(cache.value(for: 2) == "c")
    }

    @Test func testStoreIfAbsentKeepsTheFirstValue() {
        let cache = LockedBoundedCache<String, Int>(capacity: 1)
        #expect(cache.storeIfAbsent(1, for: "a") == 1)
        #expect(cache.storeIfAbsent(2, for: "a") == 1)
        #expect(cache.value(for: "a") == 1)
        #expect(cache.storeIfAbsent(3, for: "b") == 3)
        #expect(cache.value(for: "a") == nil)
        #expect(cache.value(for: "b") == 3)
    }

    @Test func testRemoveDropsTheKeyAndFreesCapacity() {
        let cache = LockedBoundedCache<String, Int>(capacity: 1)
        cache.store(1, for: "a")
        cache.remove("missing")
        cache.remove("a")
        #expect(cache.value(for: "a") == nil)
        cache.store(2, for: "b")
        #expect(cache.value(for: "b") == 2)
        #expect(cache.value(for: "a") == nil)
    }

    @Test func testRemoveWhereDropsMatchingKeys() {
        let cache = LockedBoundedCache<String, Int>(capacity: 4)
        cache.store(1, for: "keep")
        cache.store(2, for: "drop-a")
        cache.store(3, for: "drop-b")
        cache.remove { $0.hasPrefix("drop") }
        #expect(cache.value(for: "keep") == 1)
        #expect(cache.value(for: "drop-a") == nil)
        #expect(cache.value(for: "drop-b") == nil)
        cache.store(4, for: "next")
        #expect(cache.value(for: "keep") == 1)
        #expect(cache.value(for: "next") == 4)
    }

    @Test func testRemoveWhereOnAnEmptyMatchLeavesEntries() {
        let cache = LockedBoundedCache<String, Int>(capacity: 2)
        cache.store(1, for: "a")
        cache.remove { $0 == "nope" }
        #expect(cache.value(for: "a") == 1)
    }

    @Test func testRemoveAllClearsEveryKey() {
        let cache = LockedBoundedCache<String, Int>(capacity: 2)
        cache.store(1, for: "a")
        cache.store(2, for: "b")
        cache.removeAll()
        #expect(cache.value(for: "a") == nil)
        #expect(cache.value(for: "b") == nil)
        cache.store(3, for: "c")
        #expect(cache.value(for: "c") == 3)
    }
}
