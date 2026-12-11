import AudioToolbox
@testable import Quantap
import Testing

/// Shared feed helpers for TapSlidingGrid test extensions (GridProveMask, TapPath mailbox).
struct TapSlidingGridTests {
    let window = Int(quantap_sliding_grid_window_frames())

    func f24(_ word: Int32) -> Float {
        Float(Double(word) / Double(AudioFormatAnalyzer.scale24))
    }

    var gridMaterialLSB: Float {
        f24(0x12_3456)
    }

    let offUnitDyadicShapeBad: Float = 0.001

    func feedGood(
        _ grid: OpaquePointer,
        count: Int,
        sample: Float = 0,
        cadenceGood: Int32 = 1
    ) {
        guard count > 0 else { return }
        let s = sample == 0 ? gridMaterialLSB : sample
        let buf = [Float](repeating: s, count: count)
        buf.withUnsafeBufferPointer { ptr in
            quantap_sliding_grid_feed_float(grid, ptr.baseAddress, 1, nil, 1, Int32(count), cadenceGood)
        }
    }

    func feedOne(
        _ grid: OpaquePointer,
        sample: Float,
        cadenceGood: Int32 = 1
    ) {
        var s = sample
        withUnsafePointer(to: &s) { ptr in
            quantap_sliding_grid_feed_float(grid, ptr, 1, nil, 1, 1, cadenceGood)
        }
    }

    func feedBlock(
        _ grid: OpaquePointer,
        samples: [Float],
        cadenceGood: Int32 = 1
    ) {
        guard !samples.isEmpty else { return }
        let buf = samples
        buf.withUnsafeBufferPointer { ptr in
            quantap_sliding_grid_feed_float(grid, ptr.baseAddress, 1, nil, 1, Int32(samples.count), cadenceGood)
        }
    }

    func feedShapeBad(
        _ grid: OpaquePointer,
        count: Int,
        cadenceGood: Int32 = 1
    ) {
        feedBlock(grid, samples: [Float](repeating: offUnitDyadicShapeBad, count: count), cadenceGood: cadenceGood)
    }

    @Test func keepProveReleaseUsesDyOnOnly() {
        #expect(GridProveMask.mayReleaseKeep(state: .idle, kind: .keep), "armed keep is idle+keep (playing)")
        #expect(GridProveMask.mayReleaseKeep(state: .proving, kind: .keep))
        #expect(!(GridProveMask.mayReleaseKeep(state: .idle, kind: .none)))
        #expect(!(GridProveMask.mayReleaseKeep(state: .proving, kind: .scrub)))
    }

    @Test func gaplessPreFenceArmSkipsGridReset() {
        #expect(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: true))
        #expect(!(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: false)))
        #expect(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: true))
        #expect(!(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: false)))
    }
}
