@testable import Quantap
import XCTest

final class HPSSDSPTests: XCTestCase {
    private let frames = 1_024

    func testMeasureFramesMatchTheLiveCFFTCap() {
        guard let atCap = quantap_hpss_create(frames) else {
            return XCTFail("quantap_hpss_create")
        }
        defer { quantap_hpss_destroy(atCap) }
        XCTAssertEqual(Int(quantap_hpss_fft_n(atCap)), frames)
        XCTAssertEqual(Int(quantap_hpss_hop(atCap)), frames / 2)
        guard let live = quantap_hpss_create(DSPLive.blockFrames) else {
            return XCTFail("quantap_hpss_create live")
        }
        defer { quantap_hpss_destroy(live) }
        XCTAssertEqual(Int(quantap_hpss_fft_n(live)), frames)
        XCTAssertEqual(Int(quantap_hpss_hop(live)), frames / 2)
    }

    func testSortedWindowTracksTheLiveMultisetAndItsMedian() {
        XCTAssertEqual(Int(quantap_hpss_history_hops()), 17)
        XCTAssertEqual(Int(quantap_hpss_median_bins()), 17)
        let cap = Int(Int(quantap_hpss_history_hops()))
        var rng = SplitMix64(seed: 0x5EED)
        var sorted = [Double](repeating: 0, count: cap + 1)
        var count = 0
        var live: [Double] = []
        var evenSeen = 0
        var oddSeen = 0
        for _ in 0..<4_000 {
            let insert = live.isEmpty || (count < cap && rng.nextDouble() < 0.6)
            if insert {
                // Ties are common in HPSS (silent bins) so a third of values are integers.
                let v = rng.nextDouble() < 0.3 ? (rng.nextDouble() * 3).rounded() : rng.nextDouble()
                var n = count
                quantap_hpss_sorted_insert(&sorted, &n, v)
                count = n
                live.append(v)
            } else {
                let idx = Int(rng.nextDouble() * Double(live.count)) % live.count
                var n = count
                quantap_hpss_sorted_remove(&sorted, &n, live[idx])
                count = n
                live.remove(at: idx)
            }
            let ref = live.sorted()
            XCTAssertEqual(count, ref.count)
            XCTAssertEqual(Array(sorted.prefix(count)), ref)
            let median = quantap_hpss_sorted_median(sorted, count)
            if ref.isEmpty {
                XCTAssertEqual(median, 0)
            } else if ref.count % 2 == 1 {
                oddSeen += 1
                XCTAssertEqual(median.bitPattern, ref[ref.count / 2].bitPattern)
            } else {
                evenSeen += 1
                let lo = ref[ref.count / 2 - 1]
                let hi = ref[ref.count / 2]
                XCTAssertEqual(median.bitPattern, (0.5 * (lo + hi)).bitPattern)
            }
        }
        XCTAssertGreaterThan(evenSeen, 100)
        XCTAssertGreaterThan(oddSeen, 100)
    }

    func testSortedWindowEdges() {
        var sorted = [Double](repeating: 0, count: 18)
        var count = 0
        XCTAssertEqual(quantap_hpss_sorted_median(sorted, 0), 0)
        quantap_hpss_sorted_remove(&sorted, &count, 1)
        XCTAssertEqual(count, 0)
        quantap_hpss_sorted_insert(&sorted, &count, .nan)
        XCTAssertEqual(count, 1)
        XCTAssertTrue(quantap_hpss_sorted_median(sorted, 1).isNaN)
        quantap_hpss_sorted_insert(&sorted, &count, 3)
        quantap_hpss_sorted_insert(&sorted, &count, 1)
        quantap_hpss_sorted_insert(&sorted, &count, .infinity)
        quantap_hpss_sorted_insert(&sorted, &count, 2)
        XCTAssertEqual(Array(sorted.prefix(4)), [1, 2, 3, .infinity])
        XCTAssertTrue(sorted[4].isNaN)
        XCTAssertEqual(count, 5)
        XCTAssertEqual(quantap_hpss_sorted_median(sorted, count), 3)
        quantap_hpss_sorted_remove(&sorted, &count, .nan)
        XCTAssertEqual(count, 4)
        XCTAssertEqual(Array(sorted.prefix(4)), [1, 2, 3, .infinity])
        quantap_hpss_sorted_insert(&sorted, &count, .nan)
        quantap_hpss_sorted_insert(&sorted, &count, Double(bitPattern: 0x7FF8_0000_0000_0001))
        XCTAssertEqual(count, 6)
        XCTAssertTrue(sorted[4].isNaN)
        XCTAssertEqual(sorted[5].bitPattern, 0x7FF8_0000_0000_0001)
        quantap_hpss_sorted_remove(&sorted, &count, Double(bitPattern: 0x7FF8_0000_0000_0001))
        quantap_hpss_sorted_remove(&sorted, &count, .nan)
        XCTAssertEqual(count, 4)
        quantap_hpss_sorted_insert(&sorted, &count, 0)
        quantap_hpss_sorted_insert(&sorted, &count, -0.0)
        XCTAssertEqual(count, 6)
        quantap_hpss_sorted_remove(&sorted, &count, -0.0)
        XCTAssertEqual(count, 5)
        XCTAssertEqual(sorted[0].sign, .plus, "the +0 stays when −0 leaves")
        // Missing value drops the last entry so count never drifts from the mirrored ring.
        quantap_hpss_sorted_remove(&sorted, &count, 42)
        XCTAssertEqual(count, 4)
        XCTAssertEqual(Array(sorted.prefix(4)), [0, 1, 2, 3])
        var n = 3
        quantap_hpss_sorted_insert(nil, &n, 1)
        quantap_hpss_sorted_remove(nil, &n, 1)
        quantap_hpss_sorted_insert(&sorted, nil, 1)
        quantap_hpss_sorted_remove(&sorted, nil, 1)
        XCTAssertEqual(n, 3)
        XCTAssertEqual(count, 4)
        XCTAssertEqual(quantap_hpss_sorted_median(nil, 4), 0)
    }
}
