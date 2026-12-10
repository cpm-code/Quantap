import CoreAudio
@testable import Quantap
import XCTest

/// DSP-off synthetic TAP pattern coverage without Music / TCC / real AUHAL device.
///
/// DSP-on FIR / PEQ / sine / impulse goldens stay in `DSPLiveGoldenTests`,
/// `DSPKernelGoldenTests`, and `DSPToneGoldenTests` — DSP on is not bit-exact.
final class SyntheticTapPipelineTests: XCTestCase {
    func test24BitPatternSurvivesPipelineUncorrupted() throws {
        let frames = 256
        var generator = SyntheticTestPatternGenerator(depth: .int24, sampleRate: StreamFormat.cdRate)
        let packed = generator.nextPackedFrames(frames)
        generator.reset()
        let expected = generator.nextIntegerFrames(frames)
        XCTAssertEqual(TapProbeFixtures.storePacked(expected, bits: 24), [UInt8](packed))
        let converter = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 24
        )
        let planar = try converter.convertPacked(packed, frames: frames)
        let recoveredL = TapProbeFixtures.liveConvertInt24(planar.left)
        let recoveredR = TapProbeFixtures.liveConvertInt24(planar.right)
        XCTAssertEqual(recoveredL.count, frames)
        for i in 0..<frames {
            XCTAssertEqual(recoveredL[i], expected[i * 2], "L frame \(i)")
            XCTAssertEqual(recoveredR[i], expected[i * 2 + 1], "R frame \(i)")
        }
        var interleaved = [Int32](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            interleaved[i * 2] = recoveredL[i]
            interleaved[i * 2 + 1] = recoveredR[i]
        }
        let packedBack = TapProbeFixtures.storePacked(interleaved, bits: 24)
        XCTAssertEqual(packedBack, [UInt8](packed))
    }

    func testPackedInt24AndInt32BytesMatchSourceIntegers() throws {
        let frames = 512
        var generator = SyntheticTestPatternGenerator(depth: .int24, sampleRate: StreamFormat.cdRate)
        let sourcePacked24 = generator.nextPackedFrames(frames)
        generator.reset()
        let expectedI24 = generator.nextIntegerFrames(frames)
        XCTAssertEqual(TapProbeFixtures.storePacked(expectedI24, bits: 24), [UInt8](sourcePacked24))
        let converter = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 24
        )
        let planar = try converter.convertPacked(sourcePacked24, frames: frames)
        let recovered = TapProbeFixtures.zipChannels(
            TapProbeFixtures.liveConvertInt24(planar.left),
            TapProbeFixtures.liveConvertInt24(planar.right)
        )
        XCTAssertEqual(recovered, expectedI24)
        XCTAssertEqual(TapProbeFixtures.storePacked(recovered, bits: 24), [UInt8](sourcePacked24))
        XCTAssertEqual(TapProbeFixtures.packInt32ShiftInterleaved(recovered), TapProbeFixtures.packInt32ShiftInterleaved(expectedI24))
        XCTAssertEqual(TapProbeFixtures.packInt32ShiftInterleaved(expectedI24).count, frames * 2 * 4)
        XCTAssertEqual(TapProbeFixtures.packInt32ShiftMono([0x12_3456]), [0x00, 0x56, 0x34, 0x12, 0x00, 0x56, 0x34, 0x12])
        XCTAssertEqual(TapProbeFixtures.packInt32ShiftMono([-1]), [0x00, 0xFF, 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0xFF])
    }

    func test16BitPackedBytesMatchSourceIntegers() throws {
        let frames = 128
        var generator = SyntheticTestPatternGenerator(depth: .int16, sampleRate: StreamFormat.cdRate)
        let sourcePacked = generator.nextPackedFrames(frames)
        let converter = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 16
        )
        let planar = try converter.convertPacked(sourcePacked, frames: frames)
        let recovered = TapProbeFixtures.zipChannels(
            TapProbeFixtures.liveConvertInt16(planar.left),
            TapProbeFixtures.liveConvertInt16(planar.right)
        )
        XCTAssertEqual(TapProbeFixtures.storePacked16(recovered), [UInt8](sourcePacked))
    }

    func testLSBVoterDetectsFormatSwitching() throws {
        let frames = 2_048
        var gen16 = SyntheticTestPatternGenerator(depth: .int16, sampleRate: StreamFormat.cdRate, cycle: [12_345, -4_096, 256, 1])
        let packed16 = gen16.nextPackedFrames(frames)
        let conv16 = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 16
        )
        let f16 = try conv16.convertPacked(packed16, frames: frames)
        let probe16 = TapProbeFixtures.probe(f16.left, stride: 1)
        XCTAssertEqual(probe16.verdict, .onGrid)
        XCTAssertEqual(probe16.tapBitDepth, 16)
        XCTAssertEqual(probe16.padMaterialStrays, 0)
        XCTAssertGreaterThan(probe16.padConsidered, 16)
        XCTAssertLessThan(probe16.padConsidered, AudioFormatAnalyzer.windowFrames)
        XCTAssertEqual(
            AudioFormatAnalyzer.depthVerdict(
                padZeros: probe16.padZeros,
                padMaterialStrays: probe16.padMaterialStrays,
                padConsidered: probe16.padConsidered
            ),
            .modified24
        )

        var gen24 = SyntheticTestPatternGenerator(
            depth: .int24,
            sampleRate: StreamFormat.cdRate,
            cycle: [0x12_3456, 0x00_0080, -0x00_007F]
        )
        let packed24 = gen24.nextPackedFrames(frames)
        let conv24 = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 24
        )
        let f24 = try conv24.convertPacked(packed24, frames: frames)
        let probe24 = TapProbeFixtures.probe(f24.left, stride: 1)
        XCTAssertEqual(probe24.verdict, .onGrid)
        XCTAssertEqual(probe24.tapBitDepth, 24)
        XCTAssertGreaterThan(probe24.padMaterialStrays, 0)
        XCTAssertEqual(
            AudioFormatAnalyzer.depthVerdict(
                padZeros: probe24.padZeros,
                padMaterialStrays: probe24.padMaterialStrays,
                padConsidered: probe24.padConsidered
            ),
            .perfect24
        )
    }

    func testLSBVoterDoesNotCommitBeforeWindowFull() throws {
        XCTAssertEqual(AudioFormatAnalyzer.windowFrames, Int(quantap_grid_depth_window_frames(192_000)))
        var voter = TapLSBVote()
        var gen16 = SyntheticTestPatternGenerator(depth: .int16, sampleRate: StreamFormat.cdRate)
        let conv16 = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 16
        )
        for _ in 0..<2 {
            let block = try convertBlock(generator: &gen16, converter: conv16, frames: 512)
            XCTAssertNil(voter.absorbPlanar(left: block.left, right: block.right))
        }
        var gen24 = SyntheticTestPatternGenerator(depth: .int24, sampleRate: StreamFormat.cdRate)
        let conv24 = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 24
        )
        let mid = try convertBlock(generator: &gen24, converter: conv24, frames: 256)
        XCTAssertNil(voter.absorbPlanar(left: mid.left, right: mid.right))
        XCTAssertEqual(voter.commits, 0)
        XCTAssertNil(voter.lastDepth)
    }

    func testLSBVoterSwitches16To24OnNextWindow() throws {
        var voter = TapLSBVote()
        let halFrames = 512
        let callbacksPerWindow = AudioFormatAnalyzer.windowFrames / halFrames
        XCTAssertEqual(callbacksPerWindow, 32)

        var gen16 = SyntheticTestPatternGenerator(depth: .int16, sampleRate: StreamFormat.cdRate)
        let conv16 = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 16
        )
        var depth16: TapDepthKind?
        for i in 0..<callbacksPerWindow {
            let block = try convertBlock(generator: &gen16, converter: conv16, frames: halFrames)
            let depth = voter.absorbPlanar(left: block.left, right: block.right)
            if i + 1 < callbacksPerWindow {
                XCTAssertNil(depth, "window must not close before callback \(i + 1)")
            } else {
                depth16 = depth
            }
        }
        XCTAssertEqual(depth16, .perfect16)
        XCTAssertEqual(voter.lastDepth, .perfect16)

        var gen24 = SyntheticTestPatternGenerator(depth: .int24, sampleRate: StreamFormat.cdRate)
        let conv24 = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 24
        )
        var depth24: TapDepthKind?
        for i in 0..<callbacksPerWindow {
            let block = try convertBlock(generator: &gen24, converter: conv24, frames: halFrames)
            let depth = voter.absorbPlanar(left: block.left, right: block.right)
            if i + 1 < callbacksPerWindow {
                XCTAssertNil(depth, "second window must not close before callback \(i + 1)")
            } else {
                depth24 = depth
            }
        }
        XCTAssertEqual(depth24, .perfect24)
        XCTAssertEqual(voter.lastDepth, .perfect24)
        XCTAssertEqual(voter.commits, 2)
    }

    func testLSBVoterMixedWindowVotes24() throws {
        var voter = TapLSBVote()
        var gen16 = SyntheticTestPatternGenerator(depth: .int16, sampleRate: StreamFormat.cdRate)
        let conv16 = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 16
        )
        let early16 = try convertBlock(generator: &gen16, converter: conv16, frames: 1_000)
        XCTAssertNil(voter.absorbPlanar(left: early16.left, right: early16.right))

        var gen24 = SyntheticTestPatternGenerator(depth: .int24, sampleRate: StreamFormat.cdRate)
        let conv24 = try CoreAudioIntegerToFloatConverter(
            sampleRate: StreamFormat.cdRate,
            channels: 2,
            bitsPerChannel: 24
        )
        let rest = AudioFormatAnalyzer.windowFrames - 1_000
        let later24 = try convertBlock(generator: &gen24, converter: conv24, frames: rest)
        XCTAssertEqual(voter.absorbPlanar(left: later24.left, right: later24.right), .perfect24)
        XCTAssertEqual(voter.commits, 1)
    }
}

// Wraps production TapGridWindowVoterDoor absorb so LSB tests stay aligned with live depth vote.

// IOProc dump ranking: no `filter` / `sorted` arrays on the HAL workloop.
