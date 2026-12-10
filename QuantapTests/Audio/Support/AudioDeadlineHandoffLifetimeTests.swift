import AudioToolbox
@testable import Quantap
import XCTest

final class AudioDeadlineHandoffLifetimeTests: XCTestCase {
    func testHandoffRetireBlocksIOProcInflight() throws {
        let handoff = try XCTUnwrap(
            quantap_tap_handoff_create(unsafeBitCast(quantapTestTapNoopIngestPtr, to: QuantapTapIngestFn.self), nil)
        )
        defer { quantap_tap_handoff_finish_destroy(handoff) }
        quantap_tap_handoff_retire(handoff)
        XCTAssertNotEqual(quantap_tap_handoff_is_retired(handoff), 0)
        XCTAssertEqual(quantap_tap_handoff_retire_epoch(handoff), 1)
        XCTAssertEqual(quantap_tap_handoff_io_inflight(handoff), 0)
    }

    func testHandoffFinishDestroyDrainsPending() throws {
        let handoff = try XCTUnwrap(
            quantap_tap_handoff_create(unsafeBitCast(quantapTestTapNoopIngestPtr, to: QuantapTapIngestFn.self), nil)
        )
        var abl = AudioBufferList()
        var buffer = [UInt8](repeating: 0, count: 256)
        buffer.withUnsafeMutableBytes { raw in
            abl.mNumberBuffers = 1
            abl.mBuffers.mNumberChannels = 2
            abl.mBuffers.mDataByteSize = 256
            abl.mBuffers.mData = raw.baseAddress
            withUnsafeMutablePointer(to: &abl) { ptr in
                let pending = quantap_tap_handoff_belt_ensure_pending(handoff, ptr, Int32(quantapTapHandoffBeltEnsureMaxCalls))
                XCTAssertGreaterThan(pending, 0)
            }
        }
        quantap_tap_handoff_retire(handoff)
        quantap_tap_handoff_finish_destroy(handoff)
    }
}
