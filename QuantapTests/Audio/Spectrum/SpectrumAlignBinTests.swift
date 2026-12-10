@testable import Quantap
import XCTest

final class SpectrumAlignBinTests: XCTestCase {
    func testHoldEndMatchingPipeLagFollowsShapedHop() {
        XCTAssertEqual(
            SpectrumLRebin.holdEndMatchingPipeLag(
                holdHead: 100_000,
                pipeHead: 400_000,
                pipeEnd: 400_000,
                stride: 4,
                tapDelayFrames: 1_000
            ),
            99_000
        )
        XCTAssertEqual(
            SpectrumLRebin.holdEndMatchingPipeLag(
                holdHead: 100_000,
                pipeHead: 400_000,
                pipeEnd: 400_000 - 1_024,
                stride: 4,
                tapDelayFrames: 1_000
            ),
            100_000 - 1_000 - 256
        )
        // Hold head ≫ stamp must stay on Hold's own head rather than indexing by stamp epoch.
        let skewedHoldHead: UInt64 = 5_000_000
        let stampAsAbsolute: UInt64 = 50_000
        XCTAssertNotEqual(skewedHoldHead > stampAsAbsolute ? skewedHoldHead - stampAsAbsolute : 0, 0, "sanity")
        let lagEnd = SpectrumLRebin.holdEndMatchingPipeLag(
            holdHead: skewedHoldHead,
            pipeHead: 200_000,
            pipeEnd: 200_000,
            stride: 4,
            tapDelayFrames: 2_000
        )
        XCTAssertEqual(lagEnd, skewedHoldHead - 2_000)
        XCTAssertNotEqual(lagEnd, stampAsAbsolute, "must not index Hold by DSP stamp epoch")
    }

    func testShapedAndSourceShareMixBinGridAfterAlign() {
        let mixBins = [Float](repeating: -6, count: 16_385)
        let pipeBins = [Float](repeating: -12, count: 65)
        let mix = SpectrumLane(db: mixBins, dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 32_768)
        let pipe = SpectrumLane(db: pipeBins, dbSecondary: [], sampleRate: 192_000, fftSize: 128)
        let aligned = pipe.hzAligned(onto: mix)
        XCTAssertEqual(aligned.sampleRate, mix.sampleRate, accuracy: 0.5)
        XCTAssertEqual(aligned.fftSize, mix.fftSize)
        XCTAssertEqual(aligned.db.count, mix.fftSize / 2 + 1)
        let same = SpectrumDisplayBinning.displayLane(pipe: mix, mix: mix, fMin: 20, fMax: 20_000, pixels: 800)
        XCTAssertEqual(same.fftSize, mix.fftSize)
        XCTAssertEqual(same.sampleRate, mix.sampleRate, accuracy: 0.5)
    }

    func testOutputMusicEndSubtractsDelay() {
        XCTAssertEqual(SpectrumLRebin.outputMusicEnd(tapFrames: 4_000, tapDelayFrames: 11), 3_989)
        XCTAssertEqual(SpectrumLRebin.outputMusicEnd(tapFrames: 10, tapDelayFrames: 50), 0)
    }

    func testSourceHoldEndSubtractsDelay() {
        XCTAssertEqual(SpectrumLRebin.sourceHoldEnd(musicEnd: 4_000, tapDelayFrames: 11), 3_989)
        XCTAssertEqual(SpectrumLRebin.sourceHoldEnd(musicEnd: 10, tapDelayFrames: 50), 0)
        XCTAssertEqual(SpectrumLRebin.sourceHoldEnd(musicEnd: 1_000, tapDelayFrames: 0), 1_000)
        XCTAssertEqual(SpectrumLRebin.sourceHoldEnd(musicEnd: 1_000, tapDelayFrames: -3), 1_000)
    }

    func testHoldEndFallsBackToSourceHoldEndViaStride() {
        XCTAssertEqual(
            SpectrumLRebin.holdEnd(pipeCursor: 16_000, stride: 4, tapDelayFrames: 11),
            SpectrumLRebin.sourceHoldEnd(musicEnd: 4_000, tapDelayFrames: 11)
        )
    }

    func testMusicEndForPipeNeverLeadsPipeOverL() {
        XCTAssertEqual(SpectrumLRebin.musicEndForPipe(pipeCursor: 17_024, stride: 4, stamped: 4_256), 4_256)
        XCTAssertEqual(SpectrumLRebin.musicEndForPipe(pipeCursor: 17_024, stride: 4, stamped: 5_000), 4_256)
        XCTAssertEqual(SpectrumLRebin.musicEndForPipe(pipeCursor: 17_024, stride: 4, stamped: 4_000), 4_000)
        XCTAssertEqual(SpectrumLRebin.musicEndForPipe(pipeCursor: 16_000, stride: 4, stamped: 0), 4_000)
    }

    func testRingSourceStampAdvancesOneToOneForTap() {
        let ring = SpectrumSampleRing(capacityFrames: 64)
        ring.setArmed(true)
        let buf = [Float](repeating: 0.25, count: 16)
        buf.withUnsafeBufferPointer { ptr in
            ring.writeInterleaved(ptr.baseAddress!, frames: 8, sampleRate: StreamFormat.dvdRate)
        }
        XCTAssertEqual(ring.publishedCount, 8)
        XCTAssertEqual(ring.publishedSourceCursor, 8)
        XCTAssertEqual(ring.sourceCursor(atFrames: 8), 8)
        XCTAssertEqual(ring.sourceCursor(atFrames: 4), 4, "TAP 1:1 — mid-ring source == frames cursor")
    }

    func testRingDSPAbsoluteMusicStampNotPipeFrames() {
        let ring = SpectrumSampleRing(capacityFrames: 256)
        ring.setArmed(true)
        let left = [Double](repeating: 0.1, count: 32)
        let right = [Double](repeating: -0.1, count: 32)
        left.withUnsafeBufferPointer { lp in
            right.withUnsafeBufferPointer { rp in
                ring.writePlanarDouble(
                    left: lp.baseAddress!,
                    right: rp.baseAddress!,
                    frames: 32,
                    sampleRate: 192_000,
                    sourceCursorEnd: 100
                )
            }
        }
        XCTAssertEqual(ring.publishedCount, 32)
        XCTAssertEqual(ring.publishedSourceCursor, 100, "DSP stamp is absolute music cursor, not pipe frames")
        XCTAssertEqual(ring.sourceCursor(atFrames: 32), 100)

        left.withUnsafeBufferPointer { lp in
            right.withUnsafeBufferPointer { rp in
                ring.writePlanarDouble(
                    left: lp.baseAddress!,
                    right: rp.baseAddress!,
                    frames: 32,
                    sampleRate: 192_000,
                    sourceCursorEnd: 108
                )
            }
        }
        XCTAssertEqual(ring.publishedCount, 64)
        XCTAssertEqual(ring.publishedSourceCursor, 108)
        XCTAssertEqual(ring.sourceCursor(atFrames: 32), 100)
        XCTAssertEqual(ring.sourceCursor(atFrames: 64), 108)

        let holdEnd = SpectrumLRebin.sourceHoldEnd(musicEnd: 108, tapDelayFrames: 11)
        XCTAssertEqual(holdEnd, 97)
        XCTAssertNotEqual(
            holdEnd,
            SpectrumLRebin.holdEnd(pipeCursor: 64, stride: 4, tapDelayFrames: 11),
            "stamp path diverges from free-running pipe/L when music cursor ≠ pipe/L"
        )
    }

    func testRingSourceCursorInterpolatesMidBlock() {
        let L = 4
        let ring = SpectrumSampleRing(capacityFrames: 64_000)
        ring.setArmed(true)
        let left = [Double](repeating: 0.1, count: 4_096 * L)
        let right = [Double](repeating: -0.1, count: 4_096 * L)
        left.withUnsafeBufferPointer { lp in
            right.withUnsafeBufferPointer { rp in
                ring.writePlanarDouble(
                    left: lp.baseAddress!,
                    right: rp.baseAddress!,
                    frames: 4_096 * L,
                    sampleRate: 192_000,
                    sourceCursorEnd: 4_096
                )
            }
        }
        left.withUnsafeBufferPointer { lp in
            right.withUnsafeBufferPointer { rp in
                ring.writePlanarDouble(
                    left: lp.baseAddress!,
                    right: rp.baseAddress!,
                    frames: 4_096 * L,
                    sampleRate: 192_000,
                    sourceCursorEnd: 8_192
                )
            }
        }
        XCTAssertEqual(ring.publishedCount, UInt64(8_192 * L))
        XCTAssertEqual(ring.sourceCursor(atFrames: UInt64(4_096 * L)), 4_096)
        XCTAssertEqual(ring.sourceCursor(atFrames: UInt64(8_192 * L)), 8_192)
        let mid = UInt64((4_096 + 256) * L)
        XCTAssertEqual(
            ring.sourceCursor(atFrames: mid),
            4_096 + 256,
            "mid-block music cursor must advance with pipe/L, not stick at 4096"
        )
        let quarter = UInt64((4_096 + 1_024) * L)
        XCTAssertEqual(ring.sourceCursor(atFrames: quarter), 4_096 + 1_024)
    }

    func testCopyEndingKeepsTheOldestWindowWhenStampLagExceedsCapacity() {
        // writeInterleaved caps one call at capacity, so advance head with two writes.
        let cap = 64
        let window = 8
        let ring = SpectrumSampleRing(capacityFrames: cap)
        ring.setArmed(true)
        let buf = [Float](repeating: 0.5, count: cap * 2)
        buf.withUnsafeBufferPointer {
            ring.writeInterleaved($0.baseAddress!, frames: cap, sampleRate: StreamFormat.dvdRate)
            ring.writeInterleaved($0.baseAddress!, frames: cap, sampleRate: StreamFormat.dvdRate)
        }
        XCTAssertEqual(ring.publishedCount, UInt64(cap * 2))
        var dest = [Float](repeating: 0, count: 16)
        let stale = UInt64(cap / 2)
        let kept = dest.withUnsafeMutableBufferPointer { ptr in
            ring.copyEnding(at: stale, into: ptr.baseAddress!, maxFrames: window)
        }
        let oldest = ring.publishedCount - UInt64(cap) + UInt64(window)
        XCTAssertEqual(kept.frames, window)
        XCTAssertEqual(kept.seq, oldest, "overwritten stamp must stay on the oldest retained window")
        XCTAssertNotEqual(kept.seq, ring.publishedCount)
    }

    func testCopyEndingPreservesStampWhenCapacityCoversLag() {
        let cap = 4_096
        let ring = SpectrumSampleRing(capacityFrames: cap)
        ring.setArmed(true)
        var buf = [Float](repeating: 0.25, count: cap * 2)
        for i in 0..<cap {
            buf[i * 2] = Float(i)
            buf[i * 2 + 1] = -Float(i)
        }
        buf.withUnsafeBufferPointer {
            ring.writeInterleaved($0.baseAddress!, frames: cap, sampleRate: StreamFormat.dvdRate)
        }
        let delay = 1_000
        let musicEnd = UInt64(cap)
        let end = SpectrumLRebin.sourceHoldEnd(musicEnd: musicEnd, tapDelayFrames: delay)
        XCTAssertEqual(end, UInt64(cap - delay))
        var dest = [Float](repeating: 0, count: 32)
        let got = dest.withUnsafeMutableBufferPointer { ptr in
            ring.copyEnding(at: end, into: ptr.baseAddress!, maxFrames: 16)
        }
        XCTAssertEqual(got.seq, end, "stamp-aligned cursor must survive when lag < capacity")
        XCTAssertEqual(got.frames, 16)
        XCTAssertEqual(dest[(got.frames - 1) * 2], Float(Int(end) - 1), accuracy: 0.5)
    }

    func testHybridSourceDelayUsesOutputTimeline() {
        let L = 16
        let taps = DSPSincKernel.TapLength.default
        let hybridPeak = DSPSincKernel.delayVisual(length: taps, multiplier: L, phase: .hybridTransient).peakIndex
        let linearPeak = DSPSincKernel.delayVisual(length: taps, multiplier: L, phase: .linear).peakIndex
        let minPeak = DSPSincKernel.delayVisual(length: taps, multiplier: L, phase: .minimum).peakIndex
        XCTAssertEqual(hybridPeak, linearPeak, "hybrid delayVisual = linear half-filter (output timeline)")
        let hybridDelay = SpectrumLRebin.outputDelayTapFrames(
            filterLength: taps,
            multiplier: L,
            phase: .hybridTransient,
            passband: .brickWall,
            allowImaging: false,
            limiterTapFrames: 0
        )
        let linearDelay = SpectrumLRebin.tapDelayFrames(peakIndex: linearPeak, stride: L)
        let minDelay = SpectrumLRebin.tapDelayFrames(peakIndex: minPeak, stride: L)
        XCTAssertEqual(hybridDelay, linearDelay)
        XCTAssertGreaterThan(hybridDelay, minDelay + 8_000, "forcing min-phase would under-delay Source")
        XCTAssertEqual(SpectrumLRebin.outputMusicEnd(tapFrames: 100_000, tapDelayFrames: hybridDelay), 100_000 - UInt64(hybridDelay))
        XCTAssertTrue(DSPPhase.hybridTransient.usesDualInterpolators)
        XCTAssertTrue(DSPPhase.hybridBands.usesDualInterpolators)
        XCTAssertFalse(DSPPhase.linear.usesDualInterpolators)
    }

    func testMixBinHz() {
        XCTAssertEqual(SpectrumDisplayBinning.mixBinHz(sampleRate: StreamFormat.dvdRate, fftSize: 4_096), StreamFormat.dvdRate / 4_096, accuracy: 1e-9)
        XCTAssertEqual(SpectrumDisplayBinning.mixBinHz(sampleRate: StreamFormat.dvdRate, fftSize: 0), .infinity)
    }

    func testNormalZoomCollapsesToMix() {
        let mixBin = SpectrumDisplayBinning.mixBinHz(sampleRate: StreamFormat.dvdRate, fftSize: 32_768)
        let hpp = SpectrumDisplayBinning.hzPerPixel(fMin: 20, fMax: 20_000, pixels: 800)
        XCTAssertGreaterThan(hpp, mixBin, "normal zoom is coarser than Mix bins")
        XCTAssertTrue(SpectrumDisplayBinning.shouldCollapseToMix(hzPerPixel: hpp, mixBinHz: mixBin, mixNyquist: 24_000, fMax: 20_000))
    }

    func testDeepZoomPastMixBinKeepsPipeDensity() {
        let mixBin = SpectrumDisplayBinning.mixBinHz(sampleRate: StreamFormat.dvdRate, fftSize: 32_768)
        let hpp = SpectrumDisplayBinning.hzPerPixel(fMin: 1_000, fMax: 1_020, pixels: 800)
        XCTAssertLessThan(hpp, mixBin, "deep zoom densifies past Mix bins")
        XCTAssertFalse(SpectrumDisplayBinning.shouldCollapseToMix(hzPerPixel: hpp, mixBinHz: mixBin, mixNyquist: 24_000, fMax: 1_020))
    }
}
