@testable import Quantap
import Testing

@MainActor
final class GridMixHuntTests {
    init() {
        IOProcAllowance.reset()
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
    }

    deinit {
        IOProcAllowance.reset()
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
    }
}

func measuredIOProc(_ samples: [Float]) -> (count: Int32, first: Int32) {
    let grid = quantap_sliding_grid_create()!
    defer { quantap_sliding_grid_destroy(grid) }
    let buf = samples
    buf.withUnsafeBufferPointer { ptr in
        quantap_sliding_grid_feed_float(grid, ptr.baseAddress, 1, nil, 1, Int32(buf.count), 1)
    }
    var snap = QuantapSlidingGridHuntSnapshot()
    quantap_sliding_grid_snapshot_hunt(grid, &snap)
    return (snap.ioprocBadCount, quantap_sliding_grid_ioproc_first_off(grid))
}
