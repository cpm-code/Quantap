@testable import Quantap
import Testing

extension SyntheticTapPipelineTests {
    func pad24To32(_ packed: Data, highAligned: Bool) -> Data {
        precondition(packed.count % 3 == 0)
        var out = Data(count: packed.count / 3 * 4)
        packed.withUnsafeBytes { srcRaw in
            out.withUnsafeMutableBytes { destRaw in
                guard let src = srcRaw.bindMemory(to: UInt8.self).baseAddress,
                      let dest = destRaw.bindMemory(to: UInt8.self).baseAddress else { return }
                let n = packed.count / 3
                for i in 0..<n {
                    let s = src.advanced(by: i * 3)
                    let d = dest.advanced(by: i * 4)
                    if highAligned {
                        d[0] = 0
                        d[1] = s[0]
                        d[2] = s[1]
                        d[3] = s[2]
                    } else {
                        d[0] = s[0]
                        d[1] = s[1]
                        d[2] = s[2]
                        d[3] = (s[2] & 0x80) != 0 ? 0xFF : 0
                    }
                }
            }
        }
        return out
    }

    func convertBlock(
        generator: inout SyntheticTestPatternGenerator,
        converter: CoreAudioIntegerToFloatConverter,
        frames: Int
    ) throws -> (left: [Float], right: [Float]) {
        let packed = generator.nextPackedFrames(frames)
        return try converter.convertPacked(packed, frames: frames)
    }
}
