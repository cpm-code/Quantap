@testable import Quantap
import Testing

struct HPSSDSPTests {
    private let frames = 1_024

    @Test func measureFramesMatchTheLiveCFFTCap() {
        guard let atCap = quantap_hpss_create(frames) else {
            Issue.record("quantap_hpss_create")
            return
        }
        defer { quantap_hpss_destroy(atCap) }
        #expect(Int(quantap_hpss_fft_n(atCap)) == frames)
        #expect(Int(quantap_hpss_hop(atCap)) == frames / 2)
        guard let live = quantap_hpss_create(DSPLive.blockFrames) else {
            Issue.record("quantap_hpss_create live")
            return
        }
        defer { quantap_hpss_destroy(live) }
        #expect(Int(quantap_hpss_fft_n(live)) == frames)
        #expect(Int(quantap_hpss_hop(live)) == frames / 2)
    }

    @Test func sortedWindowTracksTheLiveMultisetAndItsMedian() {
        #expect(Int(quantap_hpss_history_hops()) == 17)
        #expect(Int(quantap_hpss_median_bins()) == 17)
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
            #expect(count == ref.count)
            #expect(Array(sorted.prefix(count)) == ref)
            let median = quantap_hpss_sorted_median(sorted, count)
            if ref.isEmpty {
                #expect(median == 0)
            } else if ref.count % 2 == 1 {
                oddSeen += 1
                #expect(median.bitPattern == ref[ref.count / 2].bitPattern)
            } else {
                evenSeen += 1
                let lo = ref[ref.count / 2 - 1]
                let hi = ref[ref.count / 2]
                #expect(median.bitPattern == (0.5 * (lo + hi)).bitPattern)
            }
        }
        #expect(evenSeen > 100)
        #expect(oddSeen > 100)
    }

    @Test func sortedWindowEdges() {
        var sorted = [Double](repeating: 0, count: 18)
        var count = 0
        #expect(quantap_hpss_sorted_median(sorted, 0) == 0)
        quantap_hpss_sorted_remove(&sorted, &count, 1)
        #expect(count == 0)
        quantap_hpss_sorted_insert(&sorted, &count, .nan)
        #expect(count == 1)
        #expect(quantap_hpss_sorted_median(sorted, 1).isNaN)
        quantap_hpss_sorted_insert(&sorted, &count, 3)
        quantap_hpss_sorted_insert(&sorted, &count, 1)
        quantap_hpss_sorted_insert(&sorted, &count, .infinity)
        quantap_hpss_sorted_insert(&sorted, &count, 2)
        #expect(Array(sorted.prefix(4)) == [1, 2, 3, .infinity])
        #expect(sorted[4].isNaN)
        #expect(count == 5)
        #expect(quantap_hpss_sorted_median(sorted, count) == 3)
        quantap_hpss_sorted_remove(&sorted, &count, .nan)
        #expect(count == 4)
        #expect(Array(sorted.prefix(4)) == [1, 2, 3, .infinity])
        quantap_hpss_sorted_insert(&sorted, &count, .nan)
        quantap_hpss_sorted_insert(&sorted, &count, Double(bitPattern: 0x7FF8_0000_0000_0001))
        #expect(count == 6)
        #expect(sorted[4].isNaN)
        #expect(sorted[5].bitPattern == 0x7FF8_0000_0000_0001)
        quantap_hpss_sorted_remove(&sorted, &count, Double(bitPattern: 0x7FF8_0000_0000_0001))
        quantap_hpss_sorted_remove(&sorted, &count, .nan)
        #expect(count == 4)
        quantap_hpss_sorted_insert(&sorted, &count, 0)
        quantap_hpss_sorted_insert(&sorted, &count, -0.0)
        #expect(count == 6)
        quantap_hpss_sorted_remove(&sorted, &count, -0.0)
        #expect(count == 5)
        #expect(sorted[0].sign == .plus, "the +0 stays when −0 leaves")
        // Missing value drops the last entry so count never drifts from the mirrored ring.
        quantap_hpss_sorted_remove(&sorted, &count, 42)
        #expect(count == 4)
        #expect(Array(sorted.prefix(4)) == [0, 1, 2, 3])
        var n = 3
        quantap_hpss_sorted_insert(nil, &n, 1)
        quantap_hpss_sorted_remove(nil, &n, 1)
        quantap_hpss_sorted_insert(&sorted, nil, 1)
        quantap_hpss_sorted_remove(&sorted, nil, 1)
        #expect(n == 3)
        #expect(count == 4)
        #expect(quantap_hpss_sorted_median(nil, 4) == 0)
    }
}
