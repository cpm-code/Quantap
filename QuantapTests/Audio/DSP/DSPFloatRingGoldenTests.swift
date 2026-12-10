import Foundation
@testable import Quantap
import XCTest

/// Locks the DSP input ring to interleaved Float32 stereo (8 bytes/frame).
/// Packed int32 uses the same 8-byte frame with `isFloat == false`.
final class DSPFloatRingGoldenTests: XCTestCase {
    func testPublicInitAllowsInteger32() {
        let packed = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)
        XCTAssertEqual(packed.bitDepth, 32)
        XCTAssertFalse(packed.isFloat)
        XCTAssertEqual(packed.bytesPerFrame, 8)
    }

    func testPublicInitStillClampsOddDepthsTo16Or24() {
        XCTAssertEqual(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 20, channels: 2).bitDepth, 16)
        XCTAssertEqual(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2).bitDepth, 24)
    }

    func testDSPIngressIsPackedInt32() {
        let format = StreamFormat.dspIngress(sampleRate: 96_000)
        XCTAssertEqual(format.bitDepth, 32)
        XCTAssertFalse(format.isFloat)
        XCTAssertEqual(format.channels, 2)
        XCTAssertEqual(format.bytesPerFrame, 8)
        XCTAssertEqual(format.sampleRate, 96_000, accuracy: 0.5)
        XCTAssertFalse(format.matches(.dspFloat32(sampleRate: 96_000)))
    }

    func testDSPFloat32RingIsEightByteStereo() {
        let format = StreamFormat.dspFloat32(sampleRate: StreamFormat.cdRate)
        XCTAssertEqual(format.bitDepth, 32)
        XCTAssertTrue(format.isFloat)
        XCTAssertEqual(format.channels, 2)
        XCTAssertEqual(format.bytesPerFrame, 8)
        XCTAssertEqual(format.sampleRate, StreamFormat.cdRate, accuracy: 0.5)
        XCTAssertFalse(format.matches(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)))
    }

    func testPackedInt32MeterIsNotFloat() {
        let packed = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)
        XCTAssertFalse(packed.isFloat)
        let ring = PCMRingBuffer(capacitySeconds: 1, format: packed)
        var word = Int32(0x4000_0000).littleEndian
        var bytes = [UInt8](repeating: 0, count: 8)
        withUnsafeBytes(of: &word) { src in
            bytes[0] = src[0]
            bytes[1] = src[1]
            bytes[2] = src[2]
            bytes[3] = src[3]
        }
        bytes.withUnsafeBytes { raw in
            guard let base = raw.baseAddress else {
                return XCTFail("no pointer")
            }
            ring.write(bytes: base, length: 8)
        }
        let peaks = ring.takeIngestPeaks()
        XCTAssertEqual(peaks.peakL, 0.5, accuracy: 0.001)
        XCTAssertEqual(peaks.peakR, 0, accuracy: 0.001)
        XCTAssertLessThan(peaks.peakL, 1.5, "float decode of 0x40000000 is 2.0")
    }

    func testFloat32StereoRoundTripIsNotSixByteAligned() {
        let ring = PCMRingBuffer(capacitySeconds: 1, format: .dspFloat32(sampleRate: StreamFormat.cdRate))
        XCTAssertEqual(ring.format.bytesPerFrame, 8)

        let frames: [Float] = [0.5, -0.25, 1.0, 0.125]
        let byteCount = frames.count * MemoryLayout<Float>.size
        XCTAssertEqual(byteCount, 16)
        frames.withUnsafeBytes { raw in
            guard let base = raw.baseAddress else {
                return XCTFail("no pointer")
            }
            ring.write(bytes: base, length: byteCount, peakL: 1, peakR: 0.25)
        }

        var out = [Float](repeating: -9, count: 4)
        let read = out.withUnsafeMutableBytes { dest -> Int in
            guard let base = dest.baseAddress else { return 0 }
            return ring.read(into: base, maxLength: byteCount)
        }
        XCTAssertEqual(read, 16, "6-byte 24-bit stride would drop or split float frames")
        XCTAssertEqual(out[0], 0.5, accuracy: 1e-7)
        XCTAssertEqual(out[1], -0.25, accuracy: 1e-7)
        XCTAssertEqual(out[2], 1.0, accuracy: 1e-7)
        XCTAssertEqual(out[3], 0.125, accuracy: 1e-7)
    }

    func testParkWritesDoNotCountOverflowWithoutConsumer() {
        let ring = PCMRingBuffer(capacitySeconds: 0.05, format: .dspFloat32(sampleRate: StreamFormat.cdRate))
        ring.setMode(.hold)
        let frames = [Float](repeating: 0.1, count: 2_048)
        let bytes = frames.count * MemoryLayout<Float>.size
        for _ in 0..<8 {
            frames.withUnsafeBytes { raw in
                ring.write(bytes: raw.baseAddress!, length: bytes, peakL: 0.1, peakR: 0.1)
            }
        }
        XCTAssertGreaterThan(ring.overflowDropCount, 0)
        ring.clearOverflowCount()
        XCTAssertEqual(ring.overflowDropCount, 0)
        frames.withUnsafeBytes { raw in
            ring.write(bytes: raw.baseAddress!, length: bytes, peakL: 0.1, peakR: 0.1, countOverflow: false)
        }
        XCTAssertEqual(ring.overflowDropCount, 0)
    }
}

/// Software leave-named: thin Swift owner over `quantap_integer_delay_*`.
final class DSPIntegerDelay: @unchecked Sendable {
    let length: Int
    private let cpp: OpaquePointer

    init(length: Int) {
        self.length = max(0, length)
        cpp = quantap_integer_delay_create(Int32(self.length))
    }

    deinit {
        quantap_integer_delay_destroy(cpp)
    }

    func reset() {
        quantap_integer_delay_reset(cpp)
    }

    func process(
        input: UnsafePointer<Double>,
        output: UnsafeMutablePointer<Double>,
        frames: Int
    ) {
        quantap_integer_delay_process(cpp, input, output, Int32(frames))
    }
}

// Software leave-named: Process path thin over quantap_dsp_block_process.

extension DSPLivePipeline {
    @discardableResult
    func processInterleavedFloat32(
        _ src: UnsafePointer<Float>,
        packed24: UnsafeMutablePointer<UInt8>,
        toneTap: UnsafeMutablePointer<Float>? = nil,
        grid: DSPTapGrid = .float,
        toneABBypass: Bool = false,
        nanos: UnsafeMutablePointer<DSPBlockNanos>? = nil
    ) -> (peakL: Float, peakR: Float) {
        var processed = QuantapDSPLiveProcessResult()
        quantap_dsp_live_graph_process(graph, src, packed24, toneTap, Int32(grid.rawValue), toneABBypass ? 1 : 0, -1, -1, &processed)
        let widenNs = processed.nanos.widen
        let peqNs = processed.nanos.peq
        let renderNs = processed.nanos.render
        let limitNs = processed.nanos.limit
        let packNs = processed.nanos.pack
        let peakL = processed.peakL
        let peakR = processed.peakR
        if let nanos {
            nanos.pointee = DSPBlockNanos(
                widen: widenNs,
                peq: peqNs,
                render: renderNs,
                limit: limitNs,
                pack: packNs
            )
        }
        return (peakL, peakR)
    }

    // processWords lives on DSPLivePipeline

    // packHold* → DSPLivePipelineClone.swift
}
